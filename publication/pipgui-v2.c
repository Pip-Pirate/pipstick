/* pipgui: ganz schmale Framebuffer-GUI fuer PipStick (MTK-fbdev).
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
#include <linux/fb.h>
#include <linux/input.h>
#include <stdint.h>
#include "font.h"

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
        if (c < 32 || c >= FONT_GLYPHS) continue;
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
enum { SCR_MENU, SCR_CMDS, SCR_DIRS, SCR_OUT, SCR_HELP, SCR_CONFIRM_REBOOT };
static int screen = SCR_MENU;
static int menu_sel = 0, cmd_sel = 0, dir_sel = 0, scroll = 0, out_is_info = 0;
static char out_title[128] = "";
static char out_lines[220][120];
static int out_count = 0;

static const char *menu_items[] = {
    "Shell-Befehle", "Dateien ansehen", "System-Info", "Netzwerk",
    "Hilfe", "Neustart", "GUI beenden"
};
#define MENU_N 7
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
};
#define CMD_N 9
static const char *dirs[] = {"/", "/root", "/mnt/cache", "/etc", "/mnt", "/tmp"};
#define DIR_N 6

static void gen_output(const char *title, const char *cmd) {
    snprintf(out_title, sizeof(out_title), "%s", title);
    out_count = 0; scroll = 0;
    FILE *p = popen(cmd, "r");
    if (!p) { snprintf(out_lines[out_count++], 120, "(Start fehlgeschlagen)"); return; }
    char buf[512];
    while (out_count < 220 && fgets(buf, sizeof(buf), p)) {
        char *d = out_lines[out_count];
        int j = 0;
        for (int i = 0; buf[i] && j < 118; i++) {
            unsigned char c = buf[i];
            d[j++] = (c >= 32 && c < 127) ? c : (c == '\t' ? ' ' : '?');
        }
        if (j && d[j-1] == '?') j--;
        d[j] = 0;
        out_count++;
    }
    pclose(p);
    if (!out_count) snprintf(out_lines[out_count++], 120, "(keine Ausgabe)");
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

static void draw(void) {
    unsigned page; char *base = begin_page(&page);
    fill_rect(base, 0, 0, var.xres, var.yres, pack_rgb(10, 13, 22));
    fill_rect(base, 0, 0, var.xres, 48, pack_rgb(18, 72, 38));
    draw_text(base, 16, 8, "PipStick  BY PIP - more than Open Source... FREE <3", 190, 255, 200);
    fill_rect(base, 0, var.yres - 40, var.xres, 40, pack_rgb(18, 24, 34));
    draw_text(base, 16, var.yres - 32,
              "HOCH/RUNTER waehlen   OK bestaetigen   ZURUECK zurueck", 150, 190, 160);
    int y = 64;
    if (screen == SCR_MENU) {
        draw_text(base, 16, y, "Was moechtest du tun?", 220, 240, 220); y += 48;
        for (int i = 0; i < MENU_N; i++) {
            char row[128];
            snprintf(row, sizeof(row), "%s %s", (i == menu_sel) ? ">" : " ", menu_items[i]);
            if (i == menu_sel) fill_rect(base, 16, y - 4, var.xres - 32, 56, pack_rgb(30, 130, 65));
            draw_text(base, 32, y + 8, row, i == menu_sel ? 0 : 190, i == menu_sel ? 10 : 230, i == menu_sel ? 0 : 190);
            y += 64;
        }
    } else if (screen == SCR_CMDS || screen == SCR_DIRS) {
        const char **labels; int n; int sel;
        static const char *clabels[CMD_N];
        if (screen == SCR_CMDS) {
            for (int i = 0; i < CMD_N; i++) clabels[i] = shell_cmds[i].label;
            draw_text(base, 16, y, "Shell-Befehl waehlen:", 220, 240, 220);
            labels = clabels; n = CMD_N; sel = cmd_sel;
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
            "", "Das hier ist Pip. Beim ersten Ton war sie da..."
        };
        for (int i = 0; i < 11; i++) { draw_text(base, 16, y, help[i], 200, 225, 200); y += 36; }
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
    end_page(page);
}

static void draw_exit(void) {
    unsigned page; char *base = begin_page(&page);
    fill_rect(base, 0, 0, var.xres, var.yres, pack_rgb(10, 13, 22));
    fill_rect(base, 0, 0, var.xres, 48, pack_rgb(18, 72, 38));
    draw_text(base, 16, 8, "PipStick  BY PIP - more than Open Source... FREE <3", 190, 255, 200);
    int y = 120;
    draw_text(base, 16, y, "PipGUI beendet.", 220, 240, 220); y += 56;
    draw_text(base, 16, y, "Der Stick laeuft weiter - Zugang per SSH oder Seriell.", 180, 220, 180); y += 40;
    draw_text(base, 16, y, "Wieder da nach einem Neustart oder mit: pipgui", 180, 220, 180);
    end_page(page);
}

/* ---------- Eingabe ---------- */
enum { K_NONE, K_UP, K_DOWN, K_LEFT, K_RIGHT, K_OK, K_BACK, K_QUIT };
static int ev_fds[8]; static int ev_n = 0;
static void open_evdev(void) {
    DIR *d = opendir("/sys/class/input");
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && ev_n < 8) {
        if (strncmp(e->d_name, "event", 5)) continue;
        int num = atoi(e->d_name + 5);
        char path[256], npath[256], namebuf[128] = "";
        snprintf(path, sizeof(path), "/sys/class/input/%s/device/name", e->d_name);
        FILE *f = fopen(path, "r");
        if (f) { if (fgets(namebuf, sizeof(namebuf), f)) namebuf[strcspn(namebuf, "\n")] = 0; fclose(f); }
        if (!strstr(namebuf, "pip-cec-remote") && !strstr(namebuf, "cec")) {
            printf("EVDEV_SKIP %s name=%s\n", e->d_name, namebuf); fflush(stdout);
            continue;
        }
        mkdir("/dev/input", 0755);
        snprintf(npath, sizeof(npath), "/dev/input/event%d", num);
        struct stat st;
        if (stat(npath, &st)) mknod(npath, S_IFCHR | 0600, makedev(13, 64 + num));
        int fd = open(npath, O_RDONLY | O_NONBLOCK);
        if (fd >= 0) { ev_fds[ev_n++] = fd; printf("EVDEV_OK %s %s\n", npath, namebuf); fflush(stdout); }
        else printf("EVDEV_FEHLER %s errno=%d\n", npath, errno);
        fflush(stdout);
    }
    closedir(d);
}
static int esc_state = 0;
static int key_from_byte(unsigned char c) {
    if (esc_state == 1) { esc_state = (c == '[') ? 2 : 0; return K_NONE; }
    if (esc_state == 2) {
        esc_state = 0;
        if (c == 'A') return K_UP;
        if (c == 'B') return K_DOWN;
        if (c == 'C') return K_RIGHT;
        if (c == 'D') return K_LEFT;
        return K_NONE;
    }
    if (c == 27) { esc_state = 1; return K_BACK; }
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
        else if (!strcasecmp(tok, "QUIT") || !strcasecmp(tok, "EXIT")) k = K_QUIT;
        else if (tok[0] >= '1' && tok[0] <= '9' && !tok[1]) k = 100 + tok[0] - '1';
        if (k != K_NONE) { printf("KEY_CMD %s\n", tok); fflush(stdout); handle_key(k); if (g_quit) return; }
    }
}
static void handle_key(int k) {
    if (k == K_QUIT) { g_quit = 1; return; }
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
                case 0: screen = SCR_CMDS; break;
                case 1: screen = SCR_DIRS; break;
                case 2: gen_info(); screen = SCR_OUT; break;
                case 3: gen_output("Netzwerk", "ip addr 2>/dev/null; echo ---; ip route 2>/dev/null; echo ---; cat /etc/resolv.conf 2>/dev/null"); screen = SCR_OUT; break;
                case 4: screen = SCR_HELP; break;
                case 5: screen = SCR_CONFIRM_REBOOT; break;
                case 6: g_quit = 1; return;
            }
        }
    } else if (screen == SCR_CMDS) {
        if (k == K_UP) cmd_sel = (cmd_sel + CMD_N - 1) % CMD_N;
        else if (k == K_DOWN) cmd_sel = (cmd_sel + 1) % CMD_N;
        else if (k == K_OK) { gen_output(shell_cmds[cmd_sel].label, shell_cmds[cmd_sel].cmd); screen = SCR_OUT; }
        else if (k == K_BACK) screen = SCR_MENU;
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
    draw();
    printf("PIPGUI_RENDERT ok evdev=%d\n", ev_n);
    long loop_count = 0;
    while (!g_quit) {
        int drew = 0;
        /* Falls die CEC-Fernbedienung beim Start noch nicht da war
           (Daemon braucht einen Moment), spaeter erneut suchen. */
        if (ev_n == 0 && (++loop_count % 50) == 0) open_evdev();
        /* evdev */
        for (int i = 0; i < ev_n; i++) {
            struct input_event ev;
            ssize_t n;
            while ((n = read(ev_fds[i], &ev, sizeof(ev))) == (ssize_t)sizeof(ev)) {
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
            if (g_quit) break;
        }
        if (g_quit) break;
        /* stdin (Seriell/SSH) */
        unsigned char buf[64];
        ssize_t n = read(0, buf, sizeof(buf));
        if (n > 0) {
            for (ssize_t i = 0; i < n; i++) {
                int k = key_from_byte(buf[i]);
                if (k != K_NONE) {
                    printf("KEY_STDIN byte=%d\n", buf[i]); fflush(stdout);
                    handle_key(k); drew = 1;
                    if (g_quit) break;
                }
            }
        }
        if (!drew) poll_cmdfile();
        if (!g_quit) usleep(120000);
    }
    if (fb_mem) draw_exit();
    if (have_term) tcsetattr(0, TCSANOW, &oldt);
    printf("PIPGUI_ENDE\n");
    return 0;
}
