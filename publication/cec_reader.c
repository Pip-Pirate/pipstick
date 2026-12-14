/* CEC-Reader/Daemon fuer /dev/hdmitx (MTK-HAL-IOCTLs aus hdmi_cec.mt8695.so).
   Aktiviert CEC, setzt LA=4, sendet ImageViewOn+ActiveSource, pollt
   GET_CECCMD und injiziert User-Control-Tasten als uinput-Events
   (Virtuelle Tastatur "pip-cec-remote"). Frame: buf[0]=len, buf[8]=Header,
   buf[9]=Opcode, buf[10..]=Operanden. 0x44=Pressed(key), 0x45=Released. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <stdint.h>
#include <signal.h>
#include <ctype.h>
#include <time.h>
#include <poll.h>
#include <linux/uinput.h>
#include <linux/input.h>

#define MTK_HDMI_SETLA        0xc0084813u
#define MTK_HDMI_GET_CECCMD   0xc01c4814u
#define MTK_HDMI_SET_CECCMD   0xc0284815u
#define MTK_HDMI_CEC_ENABLE   0xc0044816u
#define MTK_HDMI_GET_CECADDR  0xc0044817u
#define MTK_HDMI_GET_CECSTS   0xc008481du

static void on_alarm(int sig) { (void)sig; _exit(0); }

static int map_key(unsigned int k) {
    switch (k) {
        case 0x00: return KEY_ENTER;
        case 0x01: return KEY_UP;
        case 0x02: return KEY_DOWN;
        case 0x03: return KEY_LEFT;
        case 0x04: return KEY_RIGHT;
        case 0x0d: return KEY_BACK;
        default: return -1;
    }
}

static int uinput_setup(void) {
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) { printf("UINPUT_OPEN_FEHLER errno=%d\n", errno); fflush(stdout); return -1; }
    ioctl(fd, UI_SET_EVBIT, EV_SYN);
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    int codes[] = {KEY_ENTER, KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_BACK};
    for (unsigned i = 0; i < sizeof(codes)/sizeof(codes[0]); i++)
        ioctl(fd, UI_SET_KEYBIT, codes[i]);
    struct uinput_user_dev udev;
    memset(&udev, 0, sizeof(udev));
    strncpy(udev.name, "pip-cec-remote", sizeof(udev.name) - 1);
    udev.id.bustype = BUS_VIRTUAL;
    udev.id.vendor = 0x7069;
    udev.id.product = 0x4345;
    udev.id.version = 1;
    if (write(fd, &udev, sizeof(udev)) < 0) {
        printf("UINPUT_WRITE_FEHLER errno=%d\n", errno); fflush(stdout);
        close(fd); return -1;
    }
    if (ioctl(fd, UI_DEV_CREATE) < 0) {
        printf("UINPUT_CREATE_FEHLER errno=%d\n", errno); fflush(stdout);
        close(fd); return -1;
    }
    system("mdev -s 2>/dev/null");
    usleep(200000);
    printf("UINPUT_OK pip-cec-remote erstellt\n"); fflush(stdout);
    return fd;
}

static int inject(int fd, int code, int value) {
    struct input_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = EV_KEY; ev.code = code; ev.value = value;
    int rc = write(fd, &ev, sizeof(ev));
    struct input_event syn;
    memset(&syn, 0, sizeof(syn));
    syn.type = EV_SYN; syn.code = SYN_REPORT; syn.value = 0;
    int rc2 = write(fd, &syn, sizeof(syn));
    printf("INJECT code=%d val=%d rc=%d/%d errno=%d\n", code, value, rc, rc2, errno);
    fflush(stdout);
    return (rc >= 0 && rc2 >= 0) ? 0 : -1;
}

static int find_event_node(void) {
    FILE *f = fopen("/proc/bus/input/devices", "r");
    if (!f) return -1;
    char line[256];
    int want = 0, ev = -1;
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, "Name=\"pip-cec-remote\"")) want = 1;
        else if (want && strstr(line, "Handlers=")) {
            char *p = strstr(line, "event");
            if (p) ev = atoi(p + 5);
            break;
        }
    }
    fclose(f);
    return ev;
}

static void readback_events(int evnode, int wait_ms) {
    if (evnode < 0) { printf("READBACK kein Event-Node gefunden\n"); fflush(stdout); return; }
    char path[64];
    snprintf(path, sizeof(path), "/dev/input/event%d", evnode);
    int efd = open(path, O_RDONLY | O_NONBLOCK);
    if (efd < 0) { printf("READBACK_OPEN_FEHLER %s errno=%d\n", path, errno); fflush(stdout); return; }
    struct pollfd pfd = { .fd = efd, .events = POLLIN };
    int pr = poll(&pfd, 1, wait_ms);
    printf("READBACK poll=%d revents=0x%x\n", pr, pfd.revents); fflush(stdout);
    if (pr > 0) {
        struct input_event ev;
        ssize_t n;
        while ((n = read(efd, &ev, sizeof(ev))) == (ssize_t)sizeof(ev)) {
            printf("EVENT type=%d code=%d value=%d\n", ev.type, ev.code, ev.value);
            fflush(stdout);
        }
    }
    close(efd);
}

/* Generisches Senden im selben HAL-Format wie ImageViewOn/ActiveSource:
   tx[0]=Opcode, tx[4]=unsere LA (4), tx[5]=Ziel, tx[6]=Opcode,
   Operanden ab tx[8], Port-Zahl als u32 bei tx+24. */
static int cec_send(int fd, unsigned int dest, unsigned int opcode,
                    const unsigned char *operands, unsigned int nops,
                    unsigned int hdmi_port) {
    unsigned char tx[40];
    memset(tx, 0, sizeof(tx));
    tx[0] = (unsigned char)opcode;
    tx[4] = 4;
    tx[5] = (unsigned char)dest;
    tx[6] = (unsigned char)opcode;
    for (unsigned int i = 0; i < nops && i < 14; i++) tx[8 + i] = operands[i];
    if (opcode == 0x84) {
        /* Report Physical Address: HAL-Feld bei +24 hier als gepackte
           physikalische Adresse (Port<<12) statt als Port-Zahl. */
        unsigned int pp = hdmi_port << 12;
        memcpy(tx + 24, &pp, 4);
    } else {
        memcpy(tx + 24, &hdmi_port, 4);
    }
    int rc = ioctl(fd, MTK_HDMI_SET_CECCMD, tx);
    printf("CEC_TX dest=%u op=0x%02x rc=%d errno=%d\n", dest, opcode, rc, errno);
    fflush(stdout);
    usleep(300000);
    return rc;
}

int main(int argc, char **argv) {
    int secs = (argc > 1) ? atoi(argv[1]) : 120;
    int selftest = 0;
    /* HDMI-Port als Zahlargument (unser cec-start.sh liest ihn aus
       /root/cec-port.txt). Die HAL liefert per GET_CECADDR immer 0,
       also kommt der Port von aussen statt fest "2" im Code. */
    unsigned int hdmi_port = 1;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--selftest") == 0) selftest = 1;
        else if (isdigit((unsigned char)argv[i][0])) {
            int p = atoi(argv[i]);
            if (p >= 1 && p <= 15) hdmi_port = (unsigned int)p;
        }
    }
    signal(SIGALRM, on_alarm);
    if (secs > 0) alarm(secs + 30);

    int fd = open("/dev/hdmitx", O_RDONLY);
    if (fd < 0) { printf("OPEN_FEHLER errno=%d\n", errno); fflush(stdout); return 1; }
    printf("OPEN_OK fd=%d\n", fd); fflush(stdout);

    unsigned int physbuf = 0;
    int rc = ioctl(fd, MTK_HDMI_GET_CECADDR, &physbuf);
    printf("GET_CECADDR rc=%d errno=%d bytes=%02x %02x %02x %02x phys16=0x%04x\n",
           rc, errno, physbuf & 0xff, (physbuf >> 8) & 0xff,
           (physbuf >> 16) & 0xff, (physbuf >> 24) & 0xff, physbuf & 0xffff);
    fflush(stdout);
    uint16_t phys = (uint16_t)(physbuf & 0xffff);

    rc = ioctl(fd, MTK_HDMI_CEC_ENABLE, (void *)1L);
    printf("CEC_ENABLE_1 rc=%d errno=%d\n", rc, errno); fflush(stdout);

    unsigned char setla[8];
    memset(setla, 0, sizeof(setla));
    setla[0] = 1;
    setla[1] = 4;
    memcpy(setla + 4, &phys, 2);
    rc = ioctl(fd, MTK_HDMI_SETLA, setla);
    printf("SETLA rc=%d errno=%d la=4 phys=0x%04x\n", rc, errno, phys); fflush(stdout);

    unsigned int phys2 = 0;
    rc = ioctl(fd, MTK_HDMI_GET_CECADDR, &phys2);
    printf("GET_CECADDR2 rc=%d errno=%d bytes=%02x %02x %02x %02x\n",
           rc, errno, phys2 & 0xff, (phys2 >> 8) & 0xff,
           (phys2 >> 16) & 0xff, (phys2 >> 24) & 0xff);
    fflush(stdout);

    unsigned char sts[8];
    memset(sts, 0, sizeof(sts));
    rc = ioctl(fd, MTK_HDMI_GET_CECSTS, sts);
    printf("GET_CECSTS rc=%d errno=%d bytes=%02x %02x %02x %02x %02x %02x %02x %02x\n",
           rc, errno, sts[0], sts[1], sts[2], sts[3], sts[4], sts[5], sts[6], sts[7]);
    fflush(stdout);

    int ufd = uinput_setup();

    /* Port lernen: Der TV sendet beim Einschalten/Inputwechsel ein
       <Active Source> (Opcode 0x82, Initiator 0) mit der physikalischen
       Adresse des aktiven Eingangs. Hoeren wir das kurz ab, kennen wir
       unseren eigenen Port und schreiben ihn fuer den naechsten Start
       nach /root/cec-port.txt. Ohne Signal gilt der uebergebene Port. */
    {
        unsigned char lprev[28];
        memset(lprev, 0, sizeof(lprev));
        time_t lend = time(NULL) + 10;
        while (time(NULL) < lend) {
            unsigned char buf[28];
            memset(buf, 0, sizeof(buf));
            rc = ioctl(fd, MTK_HDMI_GET_CECCMD, buf);
            if (rc >= 0 && memcmp(buf, lprev, sizeof(buf)) != 0) {
                memcpy(lprev, buf, sizeof(buf));
                unsigned int hdr = buf[8];
                unsigned int op = buf[9];
                printf("LEARN_FRAME init=%u dest=%u op=0x%02x op0=0x%02x\n",
                       hdr >> 4, hdr & 15, op, buf[10]);
                fflush(stdout);
                if (op == 0x82 && (hdr >> 4) == 0) {
                    unsigned int learned = buf[10] >> 4;
                    if (learned >= 1 && learned <= 15) {
                        hdmi_port = learned;
                        printf("LEARN_PORT port=%u operand=0x%02x\n", hdmi_port, buf[10]);
                        fflush(stdout);
                        FILE *pf = fopen("/root/cec-port.txt", "w");
                        if (pf) { fprintf(pf, "%u\n", hdmi_port); fclose(pf); }
                        break;
                    }
                }
            }
            usleep(200000);
        }
        printf("PORT_FINAL port=%u\n", hdmi_port);
        fflush(stdout);
    }

    /* Senden wie HAL sendImageViewOn/sendActiveSource.
       Port steht an ZWEI Stellen im Frame: als oberes Halbbyte in
       tx[8] (0x20 = Port 2) und als Zahl bei tx+24. Beides muss zum
       echten HDMI-Port passen, sonst springt der TV auf HDMI 2. */
    {
        unsigned char tx[40];
        memset(tx, 0, sizeof(tx));
        tx[0] = 0x04; tx[4] = 4; tx[5] = 0; tx[6] = 0x04;
        rc = ioctl(fd, MTK_HDMI_SET_CECCMD, tx);
        printf("TX_IMAGE_VIEW_ON rc=%d errno=%d\n", rc, errno); fflush(stdout);
        usleep(300000);
        memset(tx, 0, sizeof(tx));
        tx[0] = 0x82; tx[4] = 4; tx[5] = 15; tx[6] = 0x82;
        tx[8] = (unsigned char)(hdmi_port << 4); tx[9] = 0x00;
        memcpy(tx + 24, &hdmi_port, 4);
        rc = ioctl(fd, MTK_HDMI_SET_CECCMD, tx);
        printf("TX_ACTIVE_SOURCE rc=%d errno=%d\n", rc, errno); fflush(stdout);
    }

    /* CEC-Scan: uns beim TV vorstellen + TV ausfragen (Name, Version,
       Sprache, Adresse). Antworten kommen dann als Frames im Polling. */
    {
        unsigned char pa[3];
        pa[0] = (unsigned char)(hdmi_port << 4); pa[1] = 0x00; pa[2] = 0x04;
        cec_send(fd, 15, 0x84, pa, 3, hdmi_port); /* Report Physical Address */
        cec_send(fd, 0, 0x46, NULL, 0, hdmi_port); /* Give OSD Name */
        cec_send(fd, 0, 0x9F, NULL, 0, hdmi_port); /* Get CEC Version */
        cec_send(fd, 0, 0x91, NULL, 0, hdmi_port); /* Get Menu Language */
        cec_send(fd, 15, 0x8F, NULL, 0, hdmi_port); /* Give Physical Address */
        cec_send(fd, 0, 0x47, (const unsigned char *)"PipSticK", 8, hdmi_port); /* Set OSD Name */
    }

    if (selftest && ufd >= 0) {
        int ev = find_event_node();
        printf("SELFTEST event_node=%d\n", ev); fflush(stdout);
        int efd = -1;
        char path[64];
        if (ev >= 0) {
            snprintf(path, sizeof(path), "/dev/input/event%d", ev);
            efd = open(path, O_RDONLY | O_NONBLOCK);
            printf("SELFTEST open %s fd=%d errno=%d\n", path, efd, errno); fflush(stdout);
        }
        inject(ufd, KEY_UP, 1); usleep(300000); inject(ufd, KEY_UP, 0);
        usleep(300000);
        inject(ufd, KEY_ENTER, 1); usleep(300000); inject(ufd, KEY_ENTER, 0);
        printf("SELFTEST_INJECT_DONE\n"); fflush(stdout);
        if (efd >= 0) {
            struct pollfd pfd = { .fd = efd, .events = POLLIN };
            int pr = poll(&pfd, 1, 3000);
            printf("SELFTEST_READBACK_POLL pr=%d revents=0x%x\n", pr, pfd.revents); fflush(stdout);
            if (pr > 0) {
                struct input_event e;
                ssize_t n;
                while ((n = read(efd, &e, sizeof(e))) == (ssize_t)sizeof(e)) {
                    printf("EVENT type=%d code=%d value=%d\n", e.type, e.code, e.value);
                    fflush(stdout);
                }
                printf("SELFTEST_READBACK_ENDE n=%zd\n", n); fflush(stdout);
            }
            close(efd);
        }
    }

    printf("POLLING_START secs=%d\n", secs); fflush(stdout);
    time_t scan_until = time(NULL) + 120; /* Scanfenster: alle Frames loggen, danach nur Antworten+Tasten */
    int frames = 0, errors = 0, last_err = 0, last_code = -1;
    unsigned char prev[28];
    memset(prev, 0, sizeof(prev));
    int have_prev = 0;
    time_t endt = time(NULL) + secs;
    while (secs == 0 || time(NULL) < endt) {
        unsigned char buf[28];
        memset(buf, 0, sizeof(buf));
        rc = ioctl(fd, MTK_HDMI_GET_CECCMD, buf);
        if (rc >= 0 && have_prev && memcmp(buf, prev, sizeof(buf)) == 0) {
            usleep(200000);
            continue;
        }
        if (rc >= 0) {
            memcpy(prev, buf, sizeof(buf));
            have_prev = 1;
            frames++;
            unsigned int len = buf[0];
            unsigned int hdr = buf[8];
            unsigned int op = buf[9];
            if (op == 0x82 && (hdr >> 4) == 0 && len >= 3) {
                unsigned int learned = buf[10] >> 4;
                if (learned >= 1 && learned <= 15 && learned != hdmi_port) {
                    hdmi_port = learned;
                    printf("LEARN_PORT port=%u operand=0x%02x (im laufenden Betrieb gelernt)\n", hdmi_port, buf[10]);
                    fflush(stdout);
                    FILE *pf = fopen("/root/cec-port.txt", "w");
                    if (pf) { fprintf(pf, "%u\n", hdmi_port); fclose(pf); }
                }
            }
            if (op == 0x83 && (hdr & 15) == 4) {
                static time_t last_resp = 0;
                if (time(NULL) - last_resp >= 5) {
                    unsigned char pa[3];
                    last_resp = time(NULL);
                    pa[0] = (unsigned char)(hdmi_port << 4); pa[1] = 0x00; pa[2] = 0x04;
                    printf("ANTWORT Report Physical Address (Port %u) auf Give Physical Address vom TV\n", hdmi_port);
                    fflush(stdout);
                    cec_send(fd, 15, 0x84, pa, 3, hdmi_port);
                }
            }
            if (op != 0x44 && op != 0x45 &&
                (time(NULL) < scan_until || op == 0x47 || op == 0xA0 || op == 0x32 || op == 0x84)) {
                int n = (len >= 2) ? (int)(len - 2) : 0;
                if (n > 14) n = 14;
                printf("FRAME_RAW init=%u dest=%u op=0x%02x len=%u data=", hdr >> 4, hdr & 15, op, len);
                for (int i = 0; i < n; i++) printf("%02x ", buf[10 + i]);
                printf("ascii=");
                for (int i = 0; i < n; i++) { unsigned char c = buf[10 + i]; putchar((c >= 32 && c < 127) ? c : '.'); }
                printf("\n"); fflush(stdout);
            }
            if (op == 0x44 || op == 0x45) {
                int code = -1;
                if (op == 0x44) {
                    code = map_key(buf[10]);
                    last_code = code;
                } else {
                    code = last_code;
                }
                printf("FRAME rc=%d len=%u init=%u dest=%u opcode=0x%02x key0=0x%02x linuxcode=%d data=",
                       rc, len, hdr >> 4, hdr & 15, op, len > 2 ? buf[10] : 0, code);
                int n = (len >= 2) ? (int)(len - 2) : 0;
                if (n > 14) n = 14;
                for (int i = 0; i < n; i++) printf("%02x ", buf[10 + i]);
                printf("| raw=");
                for (int i = 0; i < 28; i++) printf("%02x", buf[i]);
                printf("\n"); fflush(stdout);
                if (ufd >= 0 && code > 0)
                    inject(ufd, code, op == 0x44 ? 1 : 0);
            }
        } else {
            errors++;
            if (errno != last_err && errors <= 5) {
                printf("POLL_ERR rc=%d errno=%d\n", rc, errno); fflush(stdout);
                last_err = errno;
            }
        }
        usleep(200000);
    }
    printf("POLLING_ENDE frames=%d errors=%d\n", frames, errors);
    fflush(stdout);
    if (ufd >= 0) { ioctl(ufd, UI_DEV_DESTROY); close(ufd); }
    close(fd);
    return 0;
}
