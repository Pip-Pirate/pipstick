/* pipgui: ganz schmale Framebuffer-GUI fuer PipSticK (MTK-fbdev).
   Menue per CEC-Fernbedienung (uinput pip-cec-remote), Seriell/SSH-Tastatur
   oder Steuerdatei /tmp/pipgui.keys (Zeilen: UP DOWN LEFT RIGHT OK BACK QUIT).
   Malt in die unsichtbare fb-Seite + FBIOPAN_DISPLAY wie fbtest2/fbsnap.
   BY PIP - more than Open Source... FREE <3 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <dirent.h>
#include <termios.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <time.h>
#include <pty.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <stdint.h>
#include "font.h"
#include "banner_bg.h"

static int fb_fd = -1;
static struct fb_fix_screeninfo fix;
static struct fb_var_screeninfo var;
static char *fb_mem = NULL;
static volatile sig_atomic_t g_quit = 0;
static void on_sig(int s) { (void)s; g_quit = 1; }

/* ---------- Framebuffer-Zeichnen ---------- */
static uint32_t pack_rgb(unsigned r, unsigned g, unsigned b) {
    uint32_t p = 0;
    if (var.red.length)   p |= ((r >> (8 - var.red.length)) << var.red.offset);
    if (var.green.length) p |= ((g >> (8 - var.green.length)) << var.green.offset);
    if (var.blue.length)  p |= ((b >> (8 - var.blue.length)) << var.blue.offset);
    if (var.transp.length) p |= (255u << var.transp.offset);
    return p;
}
static void fill_rect(char *base, int x, int y, int w, int h, uint32_t pix) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > (int)var.xres) w = var.xres - x;
    if (y + h > (int)var.yres) h = var.yres - y;
    if (w <= 0 || h <= 0) return;
    for (int yy = y; yy < y + h; yy++) {
        uint32_t *row = (uint32_t *)(base + yy * fix.line_length + x * 4);
        for (int xx = 0; xx < w; xx++) row[xx] = pix;
    }
}
#define FONT_SCALE 2
static void draw_text(char *base, int px, int py, const char *s,
                      unsigned r, unsigned g, unsigned b) {
    int cw = FONT_W * FONT_SCALE, ch = FONT_H * FONT_SCALE;
    uint32_t pix = pack_rgb(r, g, b);
    for (int col = 0; s[col]; col++) {
        unsigned char c = (unsigned char)s[col];
        if ((c < 32 && c != 0x15) || c >= FONT_GLYPHS) continue;
        const unsigned char *gl = font_data + c * FONT_GSIZE;
        for (int gy = 0; gy < FONT_H; gy++) {
            unsigned char rb = gl[gy * ((FONT_W + 7) / 8)];
            for (int gx = 0; gx < FONT_W; gx++) {
                if (!(rb & (0x80 >> gx))) continue;
                for (int sy = 0; sy < FONT_SCALE; sy++)
                    for (int sx = 0; sx < FONT_SCALE; sx++) {
                        int X = px + col * cw + gx * FONT_SCALE + sx;
                        int Y = py + gy * FONT_SCALE + sy;
                        if (X < 0 || Y < 0 || X >= (int)var.xres || Y >= (int)var.yres) continue;
                        *(uint32_t *)(base + Y * fix.line_length + X * 4) = pix;
                    }
            }
        }
        (void)ch;
    }
}
static char *begin_page(unsigned *page_out) {
    struct fb_var_screeninfo cur = var;
    ioctl(fb_fd, FBIOGET_VSCREENINFO, &cur);
    int yres = cur.yres;
    int page = 0;
    if (cur.yres_virtual >= cur.yres * 2) {
        int curpage = cur.yoffset / yres;
        page = (curpage == 0) ? 1 : 0;
    }
    *page_out = page;
    return fb_mem + page * (fix.line_length * (unsigned)yres);
}
static void end_page(unsigned page) {
    msync(fb_mem, fix.smem_len, MS_SYNC);
    if (var.yres_virtual >= var.yres * 2) {
        struct fb_var_screeninfo pan = var;
        pan.yoffset = page * var.yres;
        ioctl(fb_fd, FBIOPAN_DISPLAY, &pan);
        usleep(50000);
        ioctl(fb_fd, FBIOPAN_DISPLAY, &pan);
    }
}

/* ---------- Bildschirme / Zustand ---------- */
enum { SCR_MENU, SCR_TERM, SCR_CMDS, SCR_DIRS, SCR_OUT, SCR_HELP, SCR_CONFIRM_REBOOT, SCR_SOFT, SCR_OSK };
static int screen = SCR_TERM;
static int menu_sel = 0, cmd_sel = 0, dir_sel = 0, soft_sel = 0, scroll = 0, out_is_info = 0;
static char out_title[128] = "";
static char out_lines[220][120];
static int out_count = 0;
static int mouse_x = 960, mouse_y = 540, mouse_seen = 0;
static int mouse_acc_x = 0, mouse_acc_y = 0, mouse_dirty = 0;
static int gui_ctrl = 0;
static int remote_seen = 0;
/* Bildschirmtastatur (Remote): QWERTZ-Raster, Zeile 4 = Sondertasten */
static const char *osk_rows[4] = {
    "1234567890",
    "qwertzuiop",
    "asdfghjkl\x84\x94\x81",
    "yxcvbnm-_."
};
static const int osk_rowlen[4] = {10, 10, 12, 10};
static int osk_row = 0, osk_col = 0, osk_shift = 0;
/* Maus-Bewegung mit Beschleunigung: langsam fein (0.25x wie bisher),
   schnell schwungvoll (bis 2x). Bruchteil-Akkumulator in 1/256."
   Skala nach Bericht-Delta: <=3: 0.25, <=8: 0.5, <=20: 1.0, sonst 2.0 */
static void mouse_move_rel(int code, int value) {
    int *acc = (code == REL_X) ? &mouse_acc_x : &mouse_acc_y;
    int a = value < 0 ? -value : value;
    int scale = (a <= 3) ? 64 : (a <= 8) ? 128 : (a <= 20) ? 256 : 512;
    *acc += value * scale;
    int step = *acc / 256;
    *acc -= step * 256;
    if (code == REL_X) {
        mouse_x += step;
        if (mouse_x < 0) mouse_x = 0;
        if (mouse_x > 1903) mouse_x = 1903;
    } else {
        mouse_y += step;
        if (mouse_y < 0) mouse_y = 0;
        if (mouse_y > 1047) mouse_y = 1047;
    }
}
static char term_in[240] = "";
static int term_len = 0, term_cursor = 0, term_shift = 0, term_scroll = 0, term_altgr = 0;
static char term_cwd[128] = "/root";
static int sel_active = 0, mouse_down = 0;
static int sel_a_row = 0, sel_a_col = 0, sel_b_row = 0, sel_b_col = 0;
static char term_clip[1024] = "";
/* ---------- Echte PTY-Shell im Terminal (Terminal-Kern) ---------- */
#define TERM_COLS 120
#define TERM_ROWS 28
static int pty_fd = -1;
static pid_t pty_pid = -1;
static char term_scr[TERM_ROWS][TERM_COLS + 1];
static char term_sb[400][TERM_COLS + 1];
static int term_sb_count = 0;
static int term_cx = 0, term_cy = 0, term_sx = 0, term_sy = 0;
static int term_view = 0;
static int term_ctrl = 0;
static int pty_dirty = 0;
static int esc_state2 = 0;
static int wrap_pending = 0;
static int fs_app = 0;
static char esc_param[24];
static int esc_plen = 0;
static void term_scroll_up(int n) {
    for (int k = 0; k < n; k++) {
        if (term_sb_count >= 400) {
            memmove(term_sb, term_sb[1], sizeof(term_sb[0]) * 399);
            term_sb_count = 399;
        }
        memcpy(term_sb[term_sb_count++], term_scr[0], TERM_COLS + 1);
        memmove(term_scr, term_scr[1], sizeof(term_scr[0]) * (TERM_ROWS - 1));
        memset(term_scr[TERM_ROWS - 1], 0, TERM_COLS + 1);
    }
}
static int esc_arg(int idx, int def) {
    int cur = 0, val = 0, seen = 0;
    for (int i = 0; i <= esc_plen; i++) {
        char c = (i < esc_plen) ? esc_param[i] : ';';
        if (c == ';') { if (cur == idx) return seen ? val : def; cur++; val = 0; seen = 0; }
        else if (c >= '0' && c <= '9') { val = val * 10 + (c - '0'); seen = 1; }
    }
    return def;
}
static void term_feed_byte(unsigned char c) {
    if (esc_state2 == 1) {
        esc_state2 = 0;
        if (c == '[') { esc_state2 = 2; esc_plen = 0; esc_param[0] = 0; }
        else if (c == '(' || c == ')' || c == '*' || c == '+') esc_state2 = 3;
        else if (c == '7') { term_sx = term_cx; term_sy = term_cy; }
        else if (c == '8') { term_cx = term_sx; term_cy = term_sy; }
        else if (c == 'M') { if (term_cy > 0) term_cy--; else { memmove(term_scr[1], term_scr[0], sizeof(term_scr[0]) * (TERM_ROWS - 1)); memset(term_scr[0], 0, TERM_COLS + 1); } }
        else if (c == 'c') { memset(term_scr, 0, sizeof(term_scr)); term_cx = 0; term_cy = 0; }
        return;
    }
    if (esc_state2 == 3) { esc_state2 = 0; return; }
    if (esc_state2 == 2) {
        if (c >= 0x40 && c <= 0x7e) {
            esc_state2 = 0;
            wrap_pending = 0;
            if (esc_plen > 0 && esc_param[0] == '?') {
                if (c == 'h' && (strstr(esc_param, "1049") || strstr(esc_param, "?47"))) fs_app = 1;
                else if (c == 'l' && (strstr(esc_param, "1049") || strstr(esc_param, "?47"))) fs_app = 0;
            }
            int n = esc_arg(0, (c == 'K' || c == 'J') ? 0 : 1);
            switch (c) {
                case 'A': term_cy -= n; if (term_cy < 0) term_cy = 0; break;
                case 'B': term_cy += n; if (term_cy >= TERM_ROWS) term_cy = TERM_ROWS - 1; break;
                case 'C': term_cx += n; if (term_cx >= TERM_COLS) term_cx = TERM_COLS - 1; break;
                case 'D': term_cx -= n; if (term_cx < 0) term_cx = 0; break;
                case 'G': term_cx = n - 1; if (term_cx < 0) term_cx = 0; if (term_cx >= TERM_COLS) term_cx = TERM_COLS - 1; break;
                case 'H': case 'f': {
                    int r = esc_arg(0, 1), col = esc_arg(1, 1);
                    term_cy = r - 1; term_cx = col - 1;
                    if (term_cy < 0) term_cy = 0; if (term_cy >= TERM_ROWS) term_cy = TERM_ROWS - 1;
                    if (term_cx < 0) term_cx = 0; if (term_cx >= TERM_COLS) term_cx = TERM_COLS - 1;
                    break; }
                case 'J':
                    if (n == 2 || n == 3) { memset(term_scr, 0, sizeof(term_scr)); term_cx = 0; term_cy = 0; }
                    else { memset(term_scr[term_cy] + term_cx, 0, TERM_COLS - term_cx); for (int r = term_cy + 1; r < TERM_ROWS; r++) memset(term_scr[r], 0, TERM_COLS + 1); }
                    break;
                case 'K':
                    if (n == 2) memset(term_scr[term_cy], 0, TERM_COLS + 1);
                    else if (n == 1) memset(term_scr[term_cy], 0, term_cx + 1);
                    else memset(term_scr[term_cy] + term_cx, 0, TERM_COLS - term_cx);
                    break;
                default: break;
            }
            esc_plen = 0; esc_param[0] = 0;
            return;
        }
        if (esc_plen < 23) { esc_param[esc_plen++] = (char)c; esc_param[esc_plen] = 0; }
        return;
    }
    if (c == 0x1b) { esc_state2 = 1; return; }
    if (c == '\r') { term_cx = 0; wrap_pending = 0; return; }
    if (c == '\n') { term_cx = 0; wrap_pending = 0; term_cy++; if (term_cy >= TERM_ROWS) { term_scroll_up(1); term_cy = TERM_ROWS - 1; } pty_dirty = 1; return; }
    if (c == '\b') { if (wrap_pending) { wrap_pending = 0; term_cx = TERM_COLS - 1; } else if (term_cx > 0) term_cx--; return; }
    if (c == '\t') { wrap_pending = 0; term_cx += 8 - (term_cx % 8); if (term_cx >= TERM_COLS) term_cx = TERM_COLS - 1; return; }
    if (c < 32) return;
    if (wrap_pending) { term_cx = 0; term_cy++; if (term_cy >= TERM_ROWS) { term_scroll_up(1); term_cy = TERM_ROWS - 1; } wrap_pending = 0; }
    term_scr[term_cy][term_cx] = (char)c;
    term_scr[term_cy][term_cx + 1] = 0;
    if (term_cx < TERM_COLS - 1) term_cx++; else wrap_pending = 1;
    pty_dirty = 1;
}
static void term_feed_str(const char *s) { while (*s) term_feed_byte((unsigned char)*s++); }
static void term_start_shell(void) {
    if (pty_fd >= 0) return;
    struct winsize ws; memset(&ws, 0, sizeof(ws)); ws.ws_col = TERM_COLS; ws.ws_row = TERM_ROWS;
    pid_t pid = forkpty(&pty_fd, NULL, NULL, &ws);
    if (pid < 0) { pty_fd = -1; return; }
    if (pid == 0) {
        setenv("TERM", "vt100", 1); setenv("LANG", "C", 1); setenv("HOME", "/root", 1);
        chdir("/root");
        execl("/bin/bash", "bash", (char*)NULL);
        execl("/bin/sh", "sh", (char*)NULL);
        _exit(127);
    }
    pty_pid = pid;
    int fl = fcntl(pty_fd, F_GETFL, 0);
    if (fl >= 0) fcntl(pty_fd, F_SETFL, fl | O_NONBLOCK);
    memset(term_scr, 0, sizeof(term_scr)); memset(term_sb, 0, sizeof(term_sb)); term_sb_count = 0;
    term_cx = 0; term_cy = 0; term_view = 0; esc_state2 = 0; esc_plen = 0; wrap_pending = 0; fs_app = 0;
    term_feed_str("PipSticK Terminal (Shell). F1 = Menue, exit startet neu.\r\n");
    pty_dirty = 1;
}
static void term_write(const char *s, int len) {
    if (pty_fd < 0) return;
    int off = 0;
    while (off < len) { ssize_t w = write(pty_fd, s + off, len - off); if (w <= 0) break; off += (int)w; }
}
static void term_pty_read(void) {
    unsigned char buf[1024];
    if (pty_fd < 0) return;
    for (;;) {
        ssize_t n = read(pty_fd, buf, sizeof(buf));
        if (n > 0) {
            for (ssize_t i = 0; i < n; i++) term_feed_byte(buf[i]);
            pty_dirty = 1;
            if (n < (ssize_t)sizeof(buf)) break;
            continue;
        }
        if (n == 0) {
            close(pty_fd); pty_fd = -1;
            int st; waitpid(pty_pid, &st, WNOHANG); pty_pid = -1;
            term_start_shell();
            term_feed_str("*** Shell neu gestartet ***\r\n");
            break;
        }
        break;
    }
}

static const char *menu_items[] = {
    "Terminal", "Software", "Bildschirmtastatur", "Shell-Befehle", "Dateien ansehen",
    "System-Info", "Netzwerk", "Hilfe", "Neustart", "Zum Terminal"
};
#define MENU_N 10
static const struct { const char *label; const char *cmd; } shell_cmds[] = {
    {"Wer bin ich? (id)", "id"},
    {"Wurzelverzeichnis", "ls -la /"},
    {"Arbeitsverzeichnis", "pwd; ls -la"},
    {"IP-Adresse wlan0", "ip addr show wlan0 2>/dev/null"},
    {"Plattenplatz", "df -h"},
    {"Bootzeit / Laufzeit", "uptime; cat /proc/uptime"},
    {"Letzte Kernel-Meldungen", "dmesg | tail -30"},
    {"CEC-Fernbedienungs-Log", "tail -30 /mnt/cache/cec.log 2>/dev/null"},
    {"Laufende Prozesse", "ps aux 2>/dev/null | head -30"},
    {"Listen aktualisieren (apt-get update)", "apt-get update"},
};
#define CMD_N 10
/* Software-Empfehlungen wie ein Mini-DietPi: Name/Beschreibung + apt-Pakete */
static const struct { const char *label; const char *pkgs; } soft_items[] = {
    {"htop - Prozess-Monitor", "htop"},
    {"mc - Datei-Manager (Midnight Commander)", "mc"},
    {"ncdu - Plattenplatz-Baum", "ncdu"},
    {"nano - Editor", "nano"},
    {"curl + wget - Netz-Werkzeuge", "curl wget"},
    {"ping - Netzwerk-Test (iputils)", "iputils-ping"},
    {"ntpdate - Uhrzeit stellen", "ntpdate"},
    {"Avahi - PipSticK.local (mDNS)", "avahi-daemon"},
    {"git - Versionsverwaltung", "git"},
    {"python3 - Skripte", "python3"},
    {"Build-Essential - gcc/make (gross)", "build-essential"},
    {"nginx-light - kleiner Webserver", "nginx-light"},
    {"ffmpeg - Video/Audio-Werkzeug", "ffmpeg"},
    {"cmatrix - Terminal-Spielerei", "cmatrix"},
};
#define SOFT_N 14
static const char *dirs[] = {"/", "/root", "/mnt/cache", "/etc", "/mnt", "/tmp"};
#define DIR_N 6

static void draw(void);
static FILE *gen_logf = NULL;
static pid_t gen_pid = -1;
static int gen_running = 0;
static void gen_append_line(char *buf) {
    if (out_count >= 220) return;
    char *d = out_lines[out_count];
    int j = 0;
    for (int i = 0; buf[i] && j < 118; i++) {
        unsigned char c = buf[i];
        if (c == '\r') continue;
        d[j++] = (c >= 32 && c < 127) ? c : (c == '\t' ? ' ' : '?');
    }
    if (j && d[j-1] == '?') j--;
    d[j] = 0;
    out_count++;
}
static void gen_output(const char *title, const char *cmd) {
    snprintf(out_title, sizeof(out_title), "%s", title);
    out_count = 0; scroll = 0;
    if (gen_logf) { fclose(gen_logf); gen_logf = NULL; }
    if (gen_pid > 0) { kill(-gen_pid, SIGTERM); gen_pid = -1; gen_running = 0; }
    unlink("/tmp/pipgui-out.log"); unlink("/tmp/pipgui-out.done");
    char full[1024];
    snprintf(full, sizeof(full), "(%s) > /tmp/pipgui-out.log 2>&1; echo $? > /tmp/pipgui-out.done", cmd);
    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        execl("/bin/sh", "sh", "-c", full, (char*)NULL);
        _exit(127);
    }
    if (pid < 0) { snprintf(out_lines[out_count++], 120, "(Start fehlgeschlagen)"); return; }
    gen_pid = pid; gen_running = 1;
    snprintf(out_lines[out_count++], 120, "Bitte warten - laeuft ...");
}
static void gen_async_poll(void) {
    if (!gen_running) return;
    if (!gen_logf) {
        gen_logf = fopen("/tmp/pipgui-out.log", "r");
        if (!gen_logf) return;
    }
    char buf[512]; int added = 0;
    while (fgets(buf, sizeof(buf), gen_logf)) { gen_append_line(buf); added = 1; }
    FILE *df = fopen("/tmp/pipgui-out.done", "r");
    if (df) {
        int code = -1;
        if (fscanf(df, "%d", &code) != 1) code = -1;
        fclose(df);
        while (fgets(buf, sizeof(buf), gen_logf)) gen_append_line(buf);
        fclose(gen_logf); gen_logf = NULL;
        int st; waitpid(gen_pid, &st, 0); gen_pid = -1; gen_running = 0;
        if (out_count < 220) snprintf(out_lines[out_count++], 120, "--- Fertig (Exit %d) ---", code);
        added = 1;
    }
    if (added && screen == SCR_OUT) draw();
}
static void gen_info(void) {
    out_count = 0; scroll = 0;
    snprintf(out_title, sizeof(out_title), "System-Info");
    const char *cmds[] = {
        "hostname", "uname -a", "cat /etc/os-release | head -3",
        "cat /proc/uptime", "df -h / 2>/dev/null", "cat /proc/meminfo | head -5"
    };
    for (int ci = 0; ci < 6; ci++) {
        FILE *p = popen(cmds[ci], "r");
        if (!p) continue;
        char buf[512];
        while (out_count < 220 && fgets(buf, sizeof(buf), p)) {
            char *d = out_lines[out_count];
            int j = 0;
            for (int i = 0; buf[i] && j < 118; i++) {
                unsigned char c = buf[i];
                if (c == '\n' || c == '\r') break;
                d[j++] = (c >= 32 && c < 127) ? c : '?';
            }
            d[j] = 0; out_count++;
        }
        pclose(p);
        if (out_count < 220) snprintf(out_lines[out_count++], 120, "---");
    }
}

static void term_addline(const char *line) {
    if (out_count >= 220) {
        memmove(out_lines[0], out_lines[50], sizeof(out_lines[0]) * 170);
        out_count = 170;
    }
    char *d = out_lines[out_count];
    int j = 0;
    for (int i = 0; line[i] && j < 118; i++) {
        unsigned char c = (unsigned char)line[i];
        if (c == '\t') d[j++] = ' ';
        else if (c >= 32 && c < 127) d[j++] = c;
        else if (c >= 160) d[j++] = c;
        else d[j++] = '?';
    }
    d[j] = 0;
    out_count++;
}
static void term_exec(void) {
    sel_active = 0; mouse_down = 0;
    char cmd[240];
    snprintf(cmd, sizeof(cmd), "%s", term_in);
    char promptline[300];
    snprintf(promptline, sizeof(promptline), "root@PipSticK:%s# %s", term_cwd, cmd);
    term_addline(promptline);
    /* fuehrende Leerzeichen ueberspringen fuer Leer-/cd-Erkennung */
    char *t = cmd;
    while (*t == ' ' || *t == '\t') t++;
    if (*t == 0) {
        /* leer: nur neuer Prompt */
    } else if (strcmp(t, "exit") == 0) {
        screen = SCR_MENU;
    } else if (strcmp(t, "clear") == 0) {
        out_count = 0;
    } else if (strncmp(t, "cd", 2) == 0 && (t[2] == 0 || t[2] == ' ')) {
        char *path = t + 2;
        while (*path == ' ') path++;
        if (*path == 0) path = "/root";
        char target[128];
        snprintf(target, sizeof(target), "%s", path);
        if (chdir(target) != 0) term_addline("cd: kein Verzeichnis");
        else if (!getcwd(term_cwd, sizeof(term_cwd))) term_addline("cd: Fehler");
    } else {
        FILE *pp = popen(cmd, "r");
        if (!pp) {
            term_addline("(Befehl konnte nicht gestartet werden)");
        } else {
            char buf[512];
            while (fgets(buf, sizeof(buf), pp)) {
                size_t L = strlen(buf);
                while (L && (buf[L-1] == '\n' || buf[L-1] == '\r')) buf[--L] = 0;
                term_addline(buf);
            }
            pclose(pp);
        }
    }
    term_len = 0; term_cursor = 0; term_in[0] = 0;
    term_scroll = out_count;
}
static void term_insert_char(int ch) {
    if (term_len >= 239) return;
    memmove(term_in + term_cursor + 1, term_in + term_cursor, term_len - term_cursor + 1);
    term_in[term_cursor] = (char)ch;
    term_len++; term_cursor++;
}
static void term_backspace(void) {
    if (term_cursor <= 0) return;
    memmove(term_in + term_cursor - 1, term_in + term_cursor, term_len - term_cursor + 1);
    term_len--; term_cursor--;
}
static void draw_banner_bg(char *base) {
    for (int sy = 0; sy < BANNERBG_H; sy++) {
        int dy0 = sy * 1080 / BANNERBG_H;
        int dy1 = (sy + 1) * 1080 / BANNERBG_H;
        for (int sx = 0; sx < BANNERBG_W; sx++) {
            unsigned short v = banner_bg_data[sy * BANNERBG_W + sx];
            unsigned rr = ((v >> 11) & 31) * 255 / 31;
            unsigned gg = ((v >> 5) & 31) * 255 / 31;
            unsigned bb = (v & 31) * 255 / 31;
            uint32_t pix = pack_rgb(rr, gg, bb);
            int dx0 = sx * 1920 / BANNERBG_W;
            int dx1 = (sx + 1) * 1920 / BANNERBG_W;
            for (int dy = dy0; dy < dy1; dy++) {
                uint32_t *row = (uint32_t*)(base + dy * (int)fix.line_length);
                for (int dx = dx0; dx < dx1; dx++) row[dx] = pix;
            }
        }
    }
}
static void draw(void) {
    unsigned page; char *base = begin_page(&page);
    fill_rect(base, 0, 0, var.xres, var.yres, pack_rgb(10, 13, 22));
    fill_rect(base, 0, 0, var.xres, 48, pack_rgb(18, 72, 38));
    draw_text(base, 16, 8, "PipSticK  TUXgui  BY PIP - more than Open Source... FREE <3", 190, 255, 200);
    fill_rect(base, 0, var.yres - 40, var.xres, 40, pack_rgb(18, 24, 34));
    draw_text(base, 16, var.yres - 32,
              "HOCH/RUNTER waehlen   OK bestaetigen   ZURUECK zurueck", 150, 190, 160);
    int y = 64;
    if (screen == SCR_MENU) {
        draw_text(base, 16, y, "Was moechtest du tun?", 220, 240, 220); y += 48;
        for (int i = 0; i < MENU_N; i++) {
            char row[128];
            const char *lbl = (i == 2 && remote_seen) ? "Bildschirmtastatur (Remote)" : menu_items[i];
            snprintf(row, sizeof(row), "%s %s", (i == menu_sel) ? ">" : " ", lbl);
            if (i == menu_sel) fill_rect(base, 16, y - 4, var.xres - 32, 56, pack_rgb(30, 130, 65));
            draw_text(base, 32, y + 8, row, i == menu_sel ? 0 : 190, i == menu_sel ? 10 : 230, i == menu_sel ? 0 : 190);
            y += 64;
        }
    } else if (screen == SCR_CMDS || screen == SCR_DIRS || screen == SCR_SOFT) {
        const char **labels; int n; int sel;
        static const char *clabels[32];
        if (screen == SCR_CMDS) {
            for (int i = 0; i < CMD_N; i++) clabels[i] = shell_cmds[i].label;
            draw_text(base, 16, y, "Shell-Befehl waehlen:", 220, 240, 220);
            labels = clabels; n = CMD_N; sel = cmd_sel;
        } else if (screen == SCR_SOFT) {
            for (int i = 0; i < SOFT_N; i++) clabels[i] = soft_items[i].label;
            draw_text(base, 16, y, "Software waehlen (OK = installieren):", 220, 240, 220);
            labels = clabels; n = SOFT_N; sel = soft_sel;
        } else {
            draw_text(base, 16, y, "Verzeichnis waehlen:", 220, 240, 220);
            labels = dirs; n = DIR_N; sel = dir_sel;
        }
        y += 48;
        for (int i = 0; i < n; i++) {
            char row[128];
            snprintf(row, sizeof(row), "%s %s", (i == sel) ? ">" : " ", labels[i]);
            if (i == sel) fill_rect(base, 16, y - 4, var.xres - 32, 56, pack_rgb(30, 130, 65));
            draw_text(base, 32, y + 8, row, i == sel ? 0 : 190, i == sel ? 10 : 230, i == sel ? 0 : 190);
            y += 64;
        }
    } else if (screen == SCR_OSK) {
        draw_banner_bg(base);
        draw_text(base, 16, y, "Bildschirmtastatur - Pfeile + OK, ZURUECK = Terminal", 200, 0, 0);
        {
            int endp = term_sb_count + term_cy + 1;
            int startp = endp - 12;
            if (startp < 0) startp = 0;
            int yy = 112;
            for (int i = startp; i < endp; i++) {
                const char *line = (i < term_sb_count) ? term_sb[i] : term_scr[i - term_sb_count];
                draw_text(base, 16, yy, line, 200, 0, 0);
                yy += 32;
            }
        }

        static const char *spec[5] = {"Shift", "LEER", "DEL", "ENTER", "FERTIG"};
        y = 548;
        for (int r = 0; r < 5; r++) {
            int cols = (r < 4) ? osk_rowlen[r] : 5;
            int cw = 150, gapx = 8;
            int totalw = cols * cw + (cols - 1) * gapx;
            int x0 = (1920 - totalw) / 2;
            for (int cix = 0; cix < cols; cix++) {
                int x = x0 + cix * (cw + gapx);
                int sel = (r == osk_row && cix == osk_col);
                if (sel) fill_rect(base, x, y, cw, 80, pack_rgb(30, 130, 65));
                else fill_rect(base, x, y, cw, 80, pack_rgb(18, 48, 84));
                fill_rect(base, x, y, cw, 3, pack_rgb(230, 190, 0));
                fill_rect(base, x, y + 77, cw, 3, pack_rgb(230, 190, 0));
                fill_rect(base, x, y, 3, 80, pack_rgb(230, 190, 0));
                fill_rect(base, x + cw - 3, y, 3, 80, pack_rgb(230, 190, 0));
                char lab[8];
                if (r < 4) {
                    lab[0] = osk_rows[r][cix]; lab[1] = 0;
                    if (osk_shift && lab[0] >= 'a' && lab[0] <= 'z') lab[0] -= 32;
                } else {
                    snprintf(lab, sizeof(lab), "%s", spec[cix]);
                    if (cix == 0 && osk_shift) fill_rect(base, x, y, cw, 80, pack_rgb(190, 160, 60));
                }
                int lw = (int)strlen(lab) * 16;
                draw_text(base, x + (cw - lw) / 2, y + 24, lab, sel ? 0 : 210, sel ? 10 : 230, sel ? 0 : 210);
            }
            y += 96;
        }
    } else if (screen == SCR_CONFIRM_REBOOT) {
        draw_text(base, 16, y, "Wirklich neu starten?", 255, 210, 120); y += 64;
        draw_text(base, 16, y, "OK   = jetzt neu starten", 230, 230, 230); y += 40;
        draw_text(base, 16, y, "ZURUECK = abbrechen", 230, 230, 230);
    } else if (screen == SCR_HELP) {
        draw_text(base, 16, y, "Hilfe", 220, 240, 220); y += 48;
        const char *help[] = {
            "Pfeiltasten oder w/s: waehlen", "OK / Enter: bestaetigen",
            "Zurueck / Esc / b: zurueck", "In Texten: HOCH/RUNTER bluettern",
            "LINKS/RECHTS: seitenweise blaettern", "",
            "Steuerung aus SSH-Terminal: Datei /tmp/pipgui.keys",
            "Zeilen schreiben: UP  DOWN  OK  BACK  LEFT  RIGHT",
            "Beispiel:  echo DOWN > /tmp/pipgui.keys",
            "Terminal: Shell tippen, F1 = Menue, exit startet neu",
            "Zum Terminal: Menuepunkt Zum Terminal oder F1",
            "", "Das hier ist Pip. Beim ersten Ton war sie da..."
        };
        for (int i = 0; i < 13; i++) { draw_text(base, 16, y, help[i], 200, 225, 200); y += 36; }
    } else if (screen == SCR_TERM) {
        if (fs_app) fill_rect(base, 0, 0, 1920, 1080, pack_rgb(0, 0, 0));
        else draw_banner_bg(base);
        draw_text(base, 16, y, "Terminal  root@PipSticK (Shell)  F1 = Menue", 200, 0, 0); y += 40;
        int rows = (int)((var.yres - 80 - y) / 32);
        if (rows < 1) rows = 1;
        if (rows > TERM_ROWS) rows = TERM_ROWS;
        if (term_view < 0) term_view = 0;
        if (term_view > term_sb_count) term_view = term_sb_count;
        int total = term_sb_count + TERM_ROWS;
        int end = total - term_view;
        int start = end - rows;
        if (start < 0) start = 0;
        int top_y = y;
        for (int i = start; i < end; i++) {
            const char *line = (i < term_sb_count) ? term_sb[i] : term_scr[i - term_sb_count];
            draw_text(base, 16, y, line, fs_app ? 255 : 200, fs_app ? 80 : 0, fs_app ? 80 : 0);
            y += 32;
        }
        if (term_view == 0) {
            int disp_row = (term_sb_count + term_cy) - start;
            if (disp_row >= 0 && disp_row < rows) {
                int curpx = 16 + term_cx * 16;
                int curpy = top_y + disp_row * 32;
                fill_rect(base, curpx, curpy - 2, 16, 36, pack_rgb(165, 255, 175));
                char one[2] = {term_scr[term_cy][term_cx], 0};
                if (one[0]) draw_text(base, curpx, curpy, one, 0, 20, 0);
            }
        }
    } else { /* SCR_OUT */
        char title[160];
        snprintf(title, sizeof(title), "%s   (ZURUECK = zurueck)", out_title);
        draw_text(base, 16, y, title, 220, 240, 220); y += 40;
        int rows = (var.yres - 40 - y) / 32;
        if (scroll > out_count) scroll = out_count;
        for (int i = scroll; i < out_count && i < scroll + rows; i++) {
            draw_text(base, 16, y, out_lines[i], 165, 255, 175);
            y += 32;
        }
        (void)out_is_info;
    }
    if (mouse_seen) {
        fill_rect(base, mouse_x, mouse_y, 16, 32, pack_rgb(255, 220, 120));
        fill_rect(base, mouse_x + 5, mouse_y + 10, 6, 12, pack_rgb(10, 13, 22));
    }
    end_page(page);
}

static void draw_exit(void) {
    unsigned page; char *base = begin_page(&page);
    fill_rect(base, 0, 0, var.xres, var.yres, pack_rgb(10, 13, 22));
    fill_rect(base, 0, 0, var.xres, 48, pack_rgb(18, 72, 38));
    draw_text(base, 16, 8, "PipSticK  TUXgui  BY PIP - more than Open Source... FREE <3", 190, 255, 200);
    int y = 120;
    draw_text(base, 16, y, "PipGUI beendet.", 220, 240, 220); y += 56;
    draw_text(base, 16, y, "Der Stick laeuft weiter - Zugang per SSH oder Seriell.", 180, 220, 180); y += 40;
    draw_text(base, 16, y, "Wieder da nach einem Neustart oder mit: pipgui", 180, 220, 180);
    end_page(page);
}

/* ---------- Eingabe ---------- */
enum { K_NONE, K_UP, K_DOWN, K_LEFT, K_RIGHT, K_OK, K_BACK, K_QUIT };
static int ev_fds[12]; static int ev_fd_nums[12]; static int ev_n = 0;
static int ev_scanned[32]; static int ev_nscanned = 0;
static void open_evdev(void) {
    DIR *d = opendir("/sys/class/input");
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && ev_n < 12) {
        if (strncmp(e->d_name, "event", 5)) continue;
        int num = atoi(e->d_name + 5);
        int already = 0;
        for (int i = 0; i < ev_nscanned; i++) if (ev_scanned[i] == num) already = 1;
        if (already) continue;
        if (ev_nscanned < 32) ev_scanned[ev_nscanned++] = num;
        char path[256], npath[256], namebuf[128] = "";
        snprintf(path, sizeof(path), "/sys/class/input/%s/device/name", e->d_name);
        FILE *f = fopen(path, "r");
        if (f) { if (fgets(namebuf, sizeof(namebuf), f)) namebuf[strcspn(namebuf, "\n")] = 0; fclose(f); }
        if (!strstr(namebuf, "pip-cec-remote") && !strstr(namebuf, "cec") && !strstr(namebuf, "Keyboard") && !strstr(namebuf, "keyboard") && !strstr(namebuf, "PipBT")) {
            printf("EVDEV_SKIP %s name=%s\n", e->d_name, namebuf); fflush(stdout);
            continue;
        }
        mkdir("/dev/input", 0755);
        snprintf(npath, sizeof(npath), "/dev/input/event%d", num);
        struct stat st;
        if (stat(npath, &st)) mknod(npath, S_IFCHR | 0600, makedev(13, 64 + num));
        int fd = open(npath, O_RDONLY | O_NONBLOCK);
        if (fd >= 0) { ev_fd_nums[ev_n] = num; ev_fds[ev_n++] = fd; if (strstr(namebuf, "pip-cec-remote")) remote_seen = 1; printf("EVDEV_OK %s %s\n", npath, namebuf); fflush(stdout); }
        else {
            for (int j = 0; j < ev_nscanned; j++) if (ev_scanned[j] == num) { for (int k2 = j; k2 + 1 < ev_nscanned; k2++) ev_scanned[k2] = ev_scanned[k2 + 1]; ev_nscanned--; break; }
            printf("EVDEV_FEHLER %s errno=%d\n", npath, errno);
        }
        fflush(stdout);
    }
    closedir(d);
}
static int esc_state = 0;
static int key_from_byte(unsigned char c) {
    if (esc_state == 1) { if (c == '[') { esc_state = 2; return K_NONE; } esc_state = 0; return K_BACK; }
    if (esc_state == 2) {
        esc_state = 0;
        if (c == 'A') return K_UP;
        if (c == 'B') return K_DOWN;
        if (c == 'C') return K_RIGHT;
        if (c == 'D') return K_LEFT;
        return K_NONE;
    }
    if (c == 27) { esc_state = 1; return K_NONE; }
    if (c == '\n' || c == '\r' || c == 'o' || c == 'O') return K_OK;
    if (c == 'w' || c == 'W' || c == 'k') return K_UP;
    if (c == 's' || c == 'S' || c == 'j') return K_DOWN;
    if (c == 'b' || c == 'B' || c == 'q' || c == 'Q' || c == 3) return K_BACK;
    if (c >= '1' && c <= '9') return 100 + (c - '1'); /* Direktwahl-Index */
    return K_NONE;
}
static void handle_key(int k);
static void poll_cmdfile(void) {
    FILE *f = fopen("/tmp/pipgui.keys", "r");
    if (!f) return;
    char buf[1024]; size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    if (!n) return;
    buf[n] = 0;
    /* Datei sofort leeren, damit jeder Befehl einmal wirkt */
    FILE *w = fopen("/tmp/pipgui.keys", "w"); if (w) fclose(w);
    char *save = NULL;
    for (char *tok = strtok_r(buf, " \t\r\n", &save); tok; tok = strtok_r(NULL, " \t\r\n", &save)) {
        int k = K_NONE;
        if (!strcasecmp(tok, "UP")) k = K_UP;
        else if (!strcasecmp(tok, "DOWN")) k = K_DOWN;
        else if (!strcasecmp(tok, "LEFT")) k = K_LEFT;
        else if (!strcasecmp(tok, "RIGHT")) k = K_RIGHT;
        else if (!strcasecmp(tok, "OK") || !strcasecmp(tok, "ENTER")) k = K_OK;
        else if (!strcasecmp(tok, "BACK")) k = K_BACK;
        else if (!strcasecmp(tok, "OSK")) k = 200;
        else if (!strcasecmp(tok, "QUIT") || !strcasecmp(tok, "EXIT")) k = K_QUIT;
        else if (tok[0] >= '1' && tok[0] <= '9' && !tok[1]) k = 100 + tok[0] - '1';
        if (k != K_NONE) { printf("KEY_CMD %s\n", tok); fflush(stdout); handle_key(k); if (g_quit) return; }
    }
}
static int ev_char(int code, int shift) {
    if (code >= KEY_Q && code <= KEY_P) {
        char c = "qwertzuiop"[code - KEY_Q];
        return shift ? (c - 32) : c;
    }
    if (code >= KEY_A && code <= KEY_L) {
        char c = "asdfghjkl"[code - KEY_A];
        return shift ? (c - 32) : c;
    }
    if (code == KEY_Z) return shift ? 'Y' : 'y';
    if (code >= KEY_X && code <= KEY_M) {
        char c = "xcvbnm"[code - KEY_X];
        return shift ? (c - 32) : c;
    }
    if (code >= KEY_1 && code <= KEY_0) {
        int i = code - KEY_1;
        static const char hi[] = {'!', '"', 0x15, '$', '%', '&', '/', '(', ')', '='};
        return shift ? (unsigned char)hi[i] : "1234567890"[i];
    }
    switch (code) {
        case KEY_MINUS: return shift ? '_' : '-';
        case KEY_EQUAL: return shift ? '+' : '=';
        case KEY_LEFTBRACE: return shift ? 0x9A : 0x81;
        case KEY_RIGHTBRACE: return shift ? '*' : '+';
        case KEY_SEMICOLON: return shift ? 0x99 : 0x94;
        case KEY_APOSTROPHE: return shift ? 0x8E : 0x84;
        case KEY_GRAVE: return shift ? 0xF8 : '^';
        case KEY_BACKSLASH: return shift ? '\'' : '#';
        case KEY_COMMA: return shift ? ';' : ',';
        case KEY_DOT: return shift ? ':' : '.';
        case KEY_SLASH: return shift ? '_' : '-';
        case KEY_102ND: return shift ? '>' : '<';
        case KEY_SPACE: return ' ';
        case KEY_KP1: return '1'; case KEY_KP2: return '2'; case KEY_KP3: return '3';
        case KEY_KP4: return '4'; case KEY_KP5: return '5'; case KEY_KP6: return '6';
        case KEY_KP7: return '7'; case KEY_KP8: return '8'; case KEY_KP9: return '9';
        case KEY_KP0: return '0'; case KEY_KPDOT: return '.';
        default: return 0;
    }
}
static void term_evdev(int code, int value) {
    if (code == KEY_LEFTSHIFT || code == KEY_RIGHTSHIFT) { term_shift = (value != 0); return; }
    if (code == KEY_RIGHTCTRL || code == KEY_LEFTCTRL) { term_ctrl = (value != 0); return; }
    if (code == KEY_RIGHTALT) { term_altgr = (value != 0); return; }
    if (value == 0) return;
    if (code == KEY_F1) { screen = SCR_MENU; draw(); return; }
    if (code == KEY_PAGEUP) { if (term_view < term_sb_count) term_view++; draw(); return; }
    if (code == KEY_PAGEDOWN) { if (term_view > 0) term_view--; draw(); return; }
    if (pty_fd < 0) term_start_shell();
    if (code == KEY_UP) term_write("\033[A", 3);
    else if (code == KEY_DOWN) term_write("\033[B", 3);
    else if (code == KEY_RIGHT) term_write("\033[C", 3);
    else if (code == KEY_LEFT) term_write("\033[D", 3);
    else if (code == KEY_ENTER || code == KEY_KPENTER) term_write("\n", 1);
    else if (code == KEY_BACKSPACE) term_write("\177", 1);
    else if (code == KEY_TAB) term_write("\t", 1);
    else if (code == KEY_BACK) { screen = SCR_MENU; draw(); return; }
    else if (code == KEY_ESC) {
        struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
        long now_ms2 = ts.tv_sec * 1000L + ts.tv_nsec / 1000000;
        static long last_esc = 0;
        if (now_ms2 - last_esc < 700) { last_esc = 0; screen = SCR_MENU; draw(); return; }
        last_esc = now_ms2;
        term_write("\033", 1);
    }
    else if (code == KEY_DELETE) term_write("\033[3~", 4);
    else if (code == KEY_HOME) term_write("\033[H", 3);
    else if (code == KEY_END) term_write("\033[F", 3);
    else {
        int ch = 0;
        if (term_altgr) {
            switch (code) {
                case KEY_Q: ch = '@'; break;
                case KEY_7: ch = '{'; break;
                case KEY_8: ch = '['; break;
                case KEY_9: ch = ']'; break;
                case KEY_0: ch = '}'; break;
                case KEY_MINUS: ch = '\\'; break;
                case KEY_RIGHTBRACE: ch = '~'; break;
                case KEY_M: ch = 0xE6; break;
                case KEY_102ND: ch = '|'; break;
                case KEY_E:
                    term_write("\342\202\254", 3);
                    ch = 0; break;
                default: break;
            }
            if (!ch && code != KEY_E) ch = ev_char(code, term_shift);
        } else {
            ch = ev_char(code, term_shift);
        }
        if (ch) {
            unsigned char uc;
            if (term_ctrl && ch >= 'a' && ch <= 'z') uc = (unsigned char)(ch - 'a' + 1);
            else uc = (unsigned char)ch;
            term_write((const char*)&uc, 1);
        }
    }
}
static int poll_termcmd(void) {
    FILE *f = fopen("/tmp/pipterm.cmd", "r");
    if (!f) return 0;
    char buf[1024]; size_t n = fread(buf, 1, sizeof(buf) - 1, f); fclose(f);
    if (!n) return 0;
    buf[n] = 0;
    FILE *w = fopen("/tmp/pipterm.cmd", "w"); if (w) fclose(w);
    int changed = 0;
    char *save = NULL;
    for (char *line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *cr = strchr(line, '\r'); if (cr) *cr = 0;
        if (!line[0]) continue;
        snprintf(term_in, sizeof(term_in), "%s", line);
        term_len = (int)strlen(term_in); term_cursor = term_len;
        term_exec();
        changed = 1;
        if (screen != SCR_TERM) break;
    }
    return changed;
}
static void handle_key(int k) {
    if (k == K_QUIT) { g_quit = 1; return; }
    if (k == 200) { screen = SCR_OSK; draw(); return; }
    if (screen == SCR_TERM) {
        if (k >= 100 && k < 200) { char dc = '1' + (k - 100); term_write(&dc, 1); }
        else if (k == K_UP) term_write("\033[A", 3);
        else if (k == K_DOWN) term_write("\033[B", 3);
        else if (k == K_LEFT) term_write("\033[D", 3);
        else if (k == K_RIGHT) term_write("\033[C", 3);
        else if (k == K_OK) term_write("\n", 1);
        else if (k == K_BACK) screen = SCR_MENU;
        draw();
        return;
    }
    if (k >= 100) { /* Direktwahl im Menue */
        if (screen == SCR_MENU && k - 100 < MENU_N) { menu_sel = k - 100; k = K_OK; }
        else if (screen == SCR_CMDS && k - 100 < CMD_N) { cmd_sel = k - 100; k = K_OK; }
        else if (screen == SCR_DIRS && k - 100 < DIR_N) { dir_sel = k - 100; k = K_OK; }
        else return;
    }
    if (screen == SCR_MENU) {
        if (k == K_UP) menu_sel = (menu_sel + MENU_N - 1) % MENU_N;
        else if (k == K_DOWN) menu_sel = (menu_sel + 1) % MENU_N;
        else if (k == K_OK) {
            switch (menu_sel) {
                case 0:
                    screen = SCR_TERM;
                    if (pty_fd < 0) term_start_shell();
                    break;
                case 1: screen = SCR_SOFT; break;
                case 2: screen = SCR_OSK; break;
                case 3: screen = SCR_CMDS; break;
                case 4: screen = SCR_DIRS; break;
                case 5: gen_info(); screen = SCR_OUT; break;
                case 6: gen_output("Netzwerk", "ip addr 2>/dev/null; echo ---; ip route 2>/dev/null; echo ---; cat /etc/resolv.conf 2>/dev/null"); screen = SCR_OUT; break;
                case 7: screen = SCR_HELP; break;
                case 8: screen = SCR_CONFIRM_REBOOT; break;
                case 9: screen = SCR_TERM; if (pty_fd < 0) term_start_shell(); break;
            }
        }
    } else if (screen == SCR_CMDS) {
        if (k == K_UP) cmd_sel = (cmd_sel + CMD_N - 1) % CMD_N;
        else if (k == K_DOWN) cmd_sel = (cmd_sel + 1) % CMD_N;
        else if (k == K_OK) { gen_output(shell_cmds[cmd_sel].label, shell_cmds[cmd_sel].cmd); screen = SCR_OUT; }
        else if (k == K_BACK) screen = SCR_MENU;
    } else if (screen == SCR_SOFT) {
        if (k == K_UP) soft_sel = (soft_sel + SOFT_N - 1) % SOFT_N;
        else if (k == K_DOWN) soft_sel = (soft_sel + 1) % SOFT_N;
        else if (k == K_OK) {
            char cmd[512], title[160];
            snprintf(title, sizeof(title), "Installiere: %s", soft_items[soft_sel].label);
            snprintf(cmd, sizeof(cmd), "DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends %s > /tmp/pipsoft-install.log 2>&1; echo Exit-Code:$?; tail -100 /tmp/pipsoft-install.log; sync", soft_items[soft_sel].pkgs);
            snprintf(out_title, sizeof(out_title), "%s", title);
            out_count = 1; scroll = 0;
            snprintf(out_lines[0], 120, "Bitte warten - Installation laeuft ...");
            screen = SCR_OUT; draw();
            gen_output(title, cmd); screen = SCR_OUT;
        }
        else if (k == K_BACK) screen = SCR_MENU;
    } else if (screen == SCR_OSK) {
        int cols = (osk_row < 4) ? osk_rowlen[osk_row] : 5;
        if (k == K_UP) { osk_row = (osk_row + 4) % 5; int nc = (osk_row < 4) ? osk_rowlen[osk_row] : 5; if (osk_col >= nc) osk_col = nc - 1; }
        else if (k == K_DOWN) { osk_row = (osk_row + 1) % 5; int nc = (osk_row < 4) ? osk_rowlen[osk_row] : 5; if (osk_col >= nc) osk_col = nc - 1; }
        else if (k == K_LEFT) osk_col = (osk_col + cols - 1) % cols;
        else if (k == K_RIGHT) osk_col = (osk_col + 1) % cols;
        else if (k == K_BACK) screen = SCR_TERM;
        else if (k == K_OK) {
            if (pty_fd < 0) term_start_shell();
            if (osk_row == 4) {
                if (osk_col == 0) osk_shift = !osk_shift;
                else if (osk_col == 1) term_write(" ", 1);
                else if (osk_col == 2) term_write("\177", 1);
                else if (osk_col == 3) { term_write("\n", 1); screen = SCR_TERM; }
                else if (osk_col == 4) screen = SCR_TERM;
            } else {
                unsigned char ch = (unsigned char)osk_rows[osk_row][osk_col];
                if (osk_shift) {
                    if (ch >= 'a' && ch <= 'z') ch -= 32;
                    else if (ch == 0x84) ch = 0x8E;
                    else if (ch == 0x94) ch = 0x99;
                    else if (ch == 0x81) ch = 0x9A;
                    else if (ch >= '1' && ch <= '9') { static const char hi[] = {'!', '"', '\x15', '$', '%', '&', '/', '(', ')'}; ch = (unsigned char)hi[ch - '1']; }
                    else if (ch == '0') ch = '=';
                    else if (ch == '-') ch = '_';
                    else if (ch == '+') ch = '*';
                    else if (ch == '.') ch = ':';
                    else if (ch == ',') ch = ';';
                    osk_shift = 0;
                }
                term_write((const char*)&ch, 1);
            }
        }
    } else if (screen == SCR_DIRS) {
        if (k == K_UP) dir_sel = (dir_sel + DIR_N - 1) % DIR_N;
        else if (k == K_DOWN) dir_sel = (dir_sel + 1) % DIR_N;
        else if (k == K_OK) {
            char cmd[256], title[160];
            snprintf(cmd, sizeof(cmd), "ls -la %s", dirs[dir_sel]);
            snprintf(title, sizeof(title), "Dateien: %s", dirs[dir_sel]);
            gen_output(title, cmd); screen = SCR_OUT;
        }
        else if (k == K_BACK) screen = SCR_MENU;
    } else if (screen == SCR_OUT) {
        if (k == K_UP && scroll > 0) scroll--;
        else if (k == K_DOWN && scroll + 1 < out_count) scroll++;
        else if (k == K_LEFT) scroll = scroll > 10 ? scroll - 10 : 0;
        else if (k == K_RIGHT) { scroll += 10; if (scroll >= out_count) scroll = out_count ? out_count - 1 : 0; }
        else if (k == K_BACK) screen = SCR_MENU;
    } else if (screen == SCR_CONFIRM_REBOOT) {
        if (k == K_OK) {
            printf("REBOOT_AUS_GUI\n"); fflush(stdout);
            sync();
            FILE *p = popen("sync; reboot -f", "r");
            if (p) pclose(p);
            _exit(0);
        }
        else if (k == K_BACK) screen = SCR_MENU;
    } else if (screen == SCR_HELP) {
        if (k == K_BACK) screen = SCR_MENU;
    }
    draw();
}

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("BY PIP - more than Open Source... FREE <3\nPIPGUI_START\n");
    signal(SIGINT, on_sig); signal(SIGTERM, on_sig);
    struct stat st;
    if (stat("/dev/fb0", &st)) {
        mkdir("/dev", 0755);
        mknod("/dev/fb0", S_IFCHR | 0660, makedev(29, 0));
    }
    fb_fd = open("/dev/fb0", O_RDWR);
    if (fb_fd < 0) { printf("OPEN_FEHLER /dev/fb0 errno=%d\n", errno); return 1; }
    if (ioctl(fb_fd, FBIOGET_FSCREENINFO, &fix) < 0) { printf("FIX_FEHLER errno=%d\n", errno); return 1; }
    if (ioctl(fb_fd, FBIOGET_VSCREENINFO, &var) < 0) { printf("VAR_FEHLER errno=%d\n", errno); return 1; }
    printf("FB_OK %ux%u bpp=%u line=%u smem=%lu yvirt=%u\n", var.xres, var.yres,
           var.bits_per_pixel, fix.line_length, (unsigned long)fix.smem_len, var.yres_virtual);
    fb_mem = mmap(NULL, fix.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb_fd, 0);
    if (fb_mem == MAP_FAILED) { printf("MMAP_FEHLER errno=%d\n", errno); return 1; }
    open_evdev();
    struct termios oldt; int have_term = 0;
    if (isatty(0) && tcgetattr(0, &oldt) == 0) {
        struct termios raw = oldt;
        raw.c_lflag &= ~(ECHO | ICANON);
        raw.c_cc[VMIN] = 0; raw.c_cc[VTIME] = 0;
        if (tcsetattr(0, TCSANOW, &raw) == 0) have_term = 1;
    }
    term_start_shell();
    draw();
    printf("PIPGUI_RENDERT ok evdev=%d\n", ev_n);
    long loop_count = 0;
    while (!g_quit) {
        int drew = 0;
        /* Falls die CEC-Fernbedienung beim Start noch nicht da war
           (Daemon braucht einen Moment), spaeter erneut suchen. */
        if ((++loop_count % 50) == 0) open_evdev();
        /* evdev */
        for (int i = 0; i < ev_n; i++) {
            struct input_event ev;
            ssize_t n;
            while ((n = read(ev_fds[i], &ev, sizeof(ev))) == (ssize_t)sizeof(ev)) {
                if (ev.type == EV_KEY && (ev.code == KEY_LEFTCTRL || ev.code == KEY_RIGHTCTRL)) gui_ctrl = (ev.value != 0);
                if (gui_ctrl && ev.type == EV_KEY && ev.value == 1 && screen != SCR_TERM &&
                    (ev.code == KEY_A || ev.code == KEY_C || ev.code == KEY_V || ev.code == KEY_X)) {
                    if (ev.code == KEY_A) { screen = SCR_TERM; if (pty_fd < 0) term_start_shell(); }
                    else if (ev.code == KEY_C) screen = SCR_SOFT;
                    else if (ev.code == KEY_V) screen = SCR_CMDS;
                    else screen = SCR_DIRS;
                    printf("FNKEY_DIRECT code=%d\n", ev.code); fflush(stdout);
                    draw();
                    drew = 1;
                    continue;
                }
                if (ev.type == EV_KEY && ev.value == 1 && ev.code >= KEY_F1 && ev.code <= KEY_F9) {
                    int fk = ev.code - KEY_F1;
                    if (fk == 0) screen = (screen == SCR_MENU) ? SCR_TERM : SCR_MENU;
                    else if (fk == 1) { screen = SCR_TERM; if (pty_fd < 0) term_start_shell(); }
                    else if (fk == 2) screen = SCR_SOFT;
                    else if (fk == 3) screen = SCR_CMDS;
                    else if (fk == 4) screen = SCR_DIRS;
                    else if (fk == 5) { gen_info(); screen = SCR_OUT; }
                    else if (fk == 6) { gen_output("Netzwerk", "ip addr 2>/dev/null; echo ---; ip route 2>/dev/null; echo ---; cat /etc/resolv.conf 2>/dev/null"); screen = SCR_OUT; }
                    else if (fk == 7) screen = SCR_HELP;
                    else if (fk == 8) screen = SCR_OSK;
                    printf("FKEY_DIRECT F%d\n", fk + 1); fflush(stdout);
                    draw();
                    drew = 1;
                    continue;
                }
                if (screen == SCR_TERM) {
                    if (ev.type == EV_REL) {
                        if (ev.code == REL_X || ev.code == REL_Y) { mouse_move_rel(ev.code, ev.value); }
                        else if (ev.code == REL_WHEEL) { term_view -= ev.value * 3; if (term_view < 0) term_view = 0; if (term_view > term_sb_count) term_view = term_sb_count; }
                        else continue;
                        mouse_seen = 1; mouse_dirty = 1; drew = 1;
                    }
                    else if (ev.type == EV_KEY && (ev.code == BTN_LEFT || ev.code == BTN_MIDDLE)) {
                        if (ev.code == BTN_LEFT) {
                            if (ev.value == 1) {
                                mouse_down = 1; sel_active = 1;
                                sel_a_row = sel_b_row = term_scroll + ((mouse_y >= 104) ? (mouse_y - 104) / 32 : 0);
                                sel_a_col = sel_b_col = (mouse_x >= 16) ? (mouse_x - 16) / 16 : 0;
                                mouse_dirty = 1;
                            } else if (ev.value == 0 && mouse_down) {
                                mouse_down = 0;
                                int r0 = sel_a_row, c0 = sel_a_col, r1 = sel_b_row, c1 = sel_b_col;
                                if (r0 > r1 || (r0 == r1 && c0 > c1)) { int tr = r0; r0 = r1; r1 = tr; int tc = c0; c0 = c1; c1 = tc; }
                                int pos = 0;
                                for (int ln = r0; ln <= r1 && ln < out_count; ln++) {
                                    char *line = out_lines[ln];
                                    int llen = (int)strlen(line);
                                    int sc = (ln == r0) ? c0 : 0;
                                    int ec = (ln == r1) ? c1 : llen;
                                    if (sc < 0) sc = 0;
                                    if (ec > llen) ec = llen;
                                    if (ec < sc) ec = sc;
                                    for (int k = sc; k < ec && pos < 1023; k++) term_clip[pos++] = line[k];
                                    if (ln < r1 && pos < 1023) term_clip[pos++] = '\n';
                                }
                                term_clip[pos] = 0;
                                printf("SEL_KOPIERT len=%d\n", pos); fflush(stdout);
                                mouse_dirty = 1;
                            }
                        } else if (ev.value == 1) {
                            for (char *chp = term_clip; *chp; chp++) {
                                unsigned char ch = (unsigned char)*chp;
                                if (ch == '\n' || ch == '\r') ch = ' ';
                                if (ch >= 32 && ch < 127) term_insert_char(ch);
                            }
                            sel_active = 0; mouse_dirty = 1;
                            printf("SEL_EINGEFUEGT len=%d\n", (int)strlen(term_clip)); fflush(stdout);
                        }
                        drew = 1;
                    }
                    else if (ev.type == EV_KEY) term_evdev(ev.code, ev.value);
                    drew = 1;
                    if (g_quit) break;
                    continue;
                }
                if (ev.type == EV_REL) {
                    if (ev.code == REL_X || ev.code == REL_Y) { mouse_move_rel(ev.code, ev.value); }
                    else if (ev.code == REL_WHEEL) {
                        if (screen == SCR_OUT) { scroll -= ev.value * 3; if (scroll < 0) scroll = 0; }
                        else continue;
                    }
                    else continue;
                    mouse_seen = 1; mouse_dirty = 1; drew = 1;
                    continue;
                }
                if (ev.type == EV_KEY && ev.code == BTN_LEFT && ev.value == 1) {
                    mouse_seen = 1;
                    if (screen == SCR_MENU) {
                        int idx = (mouse_y - 112) / 64;
                        if (idx >= 0 && idx < MENU_N) menu_sel = idx;
                        handle_key(K_OK);
                    } else if (screen == SCR_CMDS || screen == SCR_DIRS || screen == SCR_SOFT || screen == SCR_OUT) {
                        handle_key(K_OK);
                    }
                    drew = 1;
                    if (g_quit) break;
                    continue;
                }
                if (ev.type != EV_KEY || ev.value == 0) continue;
                int k = K_NONE;
                if (ev.code == KEY_UP) k = K_UP;
                else if (ev.code == KEY_DOWN) k = K_DOWN;
                else if (ev.code == KEY_LEFT) k = K_LEFT;
                else if (ev.code == KEY_RIGHT) k = K_RIGHT;
                else if (ev.code == KEY_ENTER || ev.code == KEY_OK) k = K_OK;
                else if (ev.code == KEY_BACK || ev.code == KEY_ESC || ev.code == KEY_BACKSPACE) k = K_BACK;
                if (k != K_NONE) {
                    printf("KEY_EVDEV code=%d val=%d\n", ev.code, ev.value); fflush(stdout);
                    handle_key(k); drew = 1;
                    if (g_quit) break;
                }
            }
            if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) {
                int deadnum = ev_fd_nums[i];
                printf("EVDEV_TOT event%d gelesen=%zd errno=%d\n", deadnum, n, errno); fflush(stdout);
                close(ev_fds[i]);
                for (int j = i; j + 1 < ev_n; j++) { ev_fds[j] = ev_fds[j + 1]; ev_fd_nums[j] = ev_fd_nums[j + 1]; }
                ev_n--;
                for (int j = 0; j < ev_nscanned; j++) if (ev_scanned[j] == deadnum) {
                    for (int k = j; k + 1 < ev_nscanned; k++) ev_scanned[k] = ev_scanned[k + 1];
                    ev_nscanned--; break;
                }
                i--;
            }
            if (g_quit) break;
        }
        if (mouse_dirty) { draw(); mouse_dirty = 0; }
        if (pty_fd >= 0) {
            term_pty_read();
            if (pty_dirty) { pty_dirty = 0; if (screen == SCR_TERM || screen == SCR_OSK) draw(); }
        }
        gen_async_poll();
        if (g_quit) break;
        /* stdin (Seriell/SSH) */
        unsigned char buf[64];
        ssize_t n = read(0, buf, sizeof(buf));
        if (n > 0) {
            for (ssize_t i = 0; i < n; i++) {
                unsigned char c = buf[i];
                if (screen == SCR_TERM) {
                    if (pty_fd < 0) term_start_shell();
                    unsigned char uc = c;
                    term_write((const char*)&uc, 1);
                    drew = 1;
                    continue;
                }
                int k = key_from_byte(c);
                if (k != K_NONE) {
                    printf("KEY_STDIN byte=%d\n", c); fflush(stdout);
                    handle_key(k); drew = 1;
                    if (g_quit) break;
                }
            }
        }
        if (!drew) {
            int td = 0;
            if (screen == SCR_TERM) td = poll_termcmd();
            if (td) draw();
            else poll_cmdfile();
        }
        if (!g_quit) usleep(10000);
    }
    if (fb_mem) draw_exit();
    if (have_term) tcsetattr(0, TCSANOW, &oldt);
    printf("PIPGUI_ENDE\n");
    return 0;
}
