/* btprobe: Roh-HCI-Probe ueber /dev/stpbt (MT7668, H4-Framing).
   basic: Reset, Local Version, Read BD_ADDR (Adresse wird NICHT ausgegeben).
   scan:  zusaetzlich Classic-Inquiry + LE-Scan, meldet nur Klassen/Namen.
   BY PIP - more than Open Source... FREE <3 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/ioctl.h>
#include <linux/input.h>
#include <linux/uinput.h>

static int fd = -1;
static unsigned char our_addr[6];
static int have_our_addr = 0;
static const char *target_sub = "Mouse";
static unsigned char buf[16384];
static int buflen = 0;

static long now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000;
}

/* Ein H4-Paket aus dem Stream holen: gibt 1 zurueck, wenn eins da ist.
   type/ payload/ code (Event-Code bzw. ACL-Handle) werden gesetzt. */
static int next_packet(int timeout_ms, int *type, unsigned char *payload, int *paylen, int *code) {
    long end = now_ms() + timeout_ms;
    for (;;) {
        /* versuche zu parsen */
        while (buflen >= 2) {
            int t = buf[0];
            if (t == 0x04) {
                if (buflen < 3) break;
                int ln = buf[2];
                if (buflen < 3 + ln) break;
                *type = t; *code = buf[1]; *paylen = ln;
                memcpy(payload, buf + 3, ln);
                memmove(buf, buf + 3 + ln, buflen - (3 + ln));
                buflen -= 3 + ln;
                return 1;
            } else if (t == 0x02) {
                if (buflen < 5) break;
                int ln = buf[3] | (buf[4] << 8);
                if (buflen < 5 + ln) break;
                if (ln > 2048) {
                    memmove(buf, buf + 5 + ln, buflen - (5 + ln));
                    buflen -= 5 + ln;
                    continue;
                }
                *type = t; *code = buf[1] | (buf[2] << 8); *paylen = ln;
                memcpy(payload, buf + 5, ln);
                memmove(buf, buf + 5 + ln, buflen - (5 + ln));
                buflen -= 5 + ln;
                return 1;
            } else if (t == 0x01 || t == 0x03) {
                printf("UNERWARTETES_PAKET type=0x%02x\n", t); fflush(stdout);
                memmove(buf, buf + 1, buflen - 1); buflen -= 1;
            } else {
                int i = 1;
                while (i < buflen && buf[i] != 0x01 && buf[i] != 0x02 && buf[i] != 0x04) i++;
                memmove(buf, buf + i, buflen - i); buflen -= i;
            }
        }
        long remain = end - now_ms();
        if (remain <= 0) return 0;
        struct pollfd p = { .fd = fd, .events = POLLIN };
        int r = poll(&p, 1, remain > 500 ? 500 : remain);
        if (r > 0 && (p.revents & POLLIN)) {
            unsigned char tmp[4096];
            ssize_t n = read(fd, tmp, sizeof(tmp));
            if (n > 0 && buflen + n <= (int)sizeof(buf)) {
                memcpy(buf + buflen, tmp, n);
                buflen += n;
            }
        }
    }
}

static int send_raw(const unsigned char *pkt, int len) {
    int off = 0;
    while (off < len) {
        ssize_t n = write(fd, pkt + off, len - off);
        if (n < 0) { if (errno == EAGAIN) { usleep(20000); continue; } return -1; }
        off += n;
    }
    return 0;
}
static int send_cmd(int ogf, int ocf, const unsigned char *params, int plen, const char *label) {
    unsigned char pkt[300];
    int opcode = (ogf << 10) | ocf;
    pkt[0] = 0x01;
    pkt[1] = opcode & 0xff; pkt[2] = (opcode >> 8) & 0xff;
    pkt[3] = plen;
    if (plen) memcpy(pkt + 4, params, plen);
    printf("SEND %s opcode=0x%04x plen=%d\n", label, opcode, plen); fflush(stdout);
    return send_raw(pkt, 4 + plen);
}
/* Wartet auf Command Complete fuer opcode; gibt Status zurueck oder -1.
   rest (ab Byte 3) wird in out/outlen kopiert. Andere Events werden gedruckt. */
static int g_enc_change = 0;
static int bt_quiet = 0;
static int g_is_keyboard = 0;
static int g_is_controller = 0;
static int g_already_encrypted = 0;
static int g_padraw = 0;
static int hid_listen_secs = 25;
static int g_enc_enabled = 0;
static int wait_cc(int opcode, int timeout_ms, unsigned char *out, int *outlen) {
    long end = now_ms() + timeout_ms;
    unsigned char pl[2048]; int type, plen, code;
    while (now_ms() < end) {
        if (next_packet(500, &type, pl, &plen, &code)) {
            if (type == 0x04 && code == 0x08 && plen >= 4) {
                g_enc_change = 1; g_enc_enabled = pl[3];
                printf("EV_ENC_CHANGE status=0x%02x enabled=0x%02x\n", pl[0], pl[3]); fflush(stdout);
            }
            if (type == 0x04 && code == 0x0E && plen >= 3) {
                int ccopc = pl[1] | (pl[2] << 8);
                printf("CC opcode=0x%04x status=0x%02x restlen=%d rest=", ccopc, pl[0], plen - 3);
                for (int i = 3; i < plen; i++) printf("%02x", pl[i]);
                printf("\n"); fflush(stdout);
                if (ccopc == opcode) {
                    if (out) { memcpy(out, pl + 3, plen - 3); *outlen = plen - 3; }
                    return pl[0];
                }
            } else if (type == 0x04 && code == 0x0F) {
                printf("CMD_STATUS evt_sub=%02x payload=", pl[0]);
                for (int i = 0; i < plen; i++) printf("%02x", pl[i]);
                printf("\n"); fflush(stdout);
                if (plen >= 4 && (pl[2] | (pl[3] << 8)) == opcode) return pl[0];
            } else {
                printf("EVT type=0x%02x code=0x%02x len=%d\n", type, code, plen); fflush(stdout);
            }
        }
    }
    printf("TIMEOUT_CC opcode=0x%04x\n", opcode); fflush(stdout);
    return -1;
}

/* ---------- AES-128 (nur Encrypt) + SMP-Legacy-Helfer ---------- */
static unsigned char aes_sbox[256];
static int aes_ready = 0;
static unsigned char gf_xtime(unsigned char x) { return (x << 1) ^ ((x & 0x80) ? 0x1b : 0); }
static unsigned char gf_mul(unsigned char a, unsigned char b) {
    unsigned char r = 0;
    while (b) { if (b & 1) r ^= a; a = gf_xtime(a); b >>= 1; }
    return r;
}
static unsigned char gf_pow(unsigned char a, int e) {
    unsigned char r = 1;
    while (e) { if (e & 1) r = gf_mul(r, a); a = gf_mul(a, a); e >>= 1; }
    return r;
}
static void aes_init(void) {
    if (aes_ready) return;
    for (int i = 0; i < 256; i++) {
        unsigned char inv = i ? gf_pow((unsigned char)i, 254) : 0;
        unsigned char s = inv;
        s ^= (unsigned char)((inv << 1) | (inv >> 7));
        s ^= (unsigned char)((inv << 2) | (inv >> 6));
        s ^= (unsigned char)((inv << 3) | (inv >> 5));
        s ^= (unsigned char)((inv << 4) | (inv >> 4));
        s ^= 0x63;
        aes_sbox[i] = s;
    }
    aes_ready = 1;
}
static void aes_encrypt_block(const unsigned char key[16], const unsigned char in[16], unsigned char out[16]) {
    aes_init();
    static const unsigned char rcon[10] = {0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80,0x1b,0x36};
    unsigned char rk[176];
    memcpy(rk, key, 16);
    int bytes = 16;
    while (bytes < 176) {
        unsigned char t[4];
        memcpy(t, rk + bytes - 4, 4);
        if (bytes % 16 == 0) {
            unsigned char tt = t[0];
            t[0] = aes_sbox[t[1]] ^ rcon[bytes / 16 - 1];
            t[1] = aes_sbox[t[2]];
            t[2] = aes_sbox[t[3]];
            t[3] = aes_sbox[tt];
        }
        for (int i = 0; i < 4; i++) { rk[bytes] = rk[bytes - 16] ^ t[i]; bytes++; }
    }
    unsigned char st[16];
    memcpy(st, in, 16);
    for (int i = 0; i < 16; i++) st[i] ^= rk[i];
    for (int round = 1; round <= 10; round++) {
        for (int i = 0; i < 16; i++) st[i] = aes_sbox[st[i]];
        unsigned char tmp[16];
        for (int c = 0; c < 4; c++) tmp[c * 4] = st[c * 4];
        for (int r = 1; r < 4; r++)
            for (int c = 0; c < 4; c++)
                tmp[c * 4 + r] = st[((c + r) % 4) * 4 + r];
        if (round < 10) {
            for (int c = 0; c < 4; c++) {
                unsigned char *s = tmp + c * 4;
                unsigned char a0 = s[0], a1 = s[1], a2 = s[2], a3 = s[3];
                s[0] = gf_mul(a0, 2) ^ gf_mul(a1, 3) ^ a2 ^ a3;
                s[1] = a0 ^ gf_mul(a1, 2) ^ gf_mul(a2, 3) ^ a3;
                s[2] = a0 ^ a1 ^ gf_mul(a2, 2) ^ gf_mul(a3, 3);
                s[3] = gf_mul(a0, 3) ^ a1 ^ a2 ^ gf_mul(a3, 2);
            }
        }
        memcpy(st, tmp, 16);
        for (int i = 0; i < 16; i++) st[i] ^= rk[round * 16 + i];
    }
    memcpy(out, st, 16);
}
static void smp_e(const unsigned char k[16], unsigned char r[16]) {
    unsigned char data[16], out[16];
    for (int i = 0; i < 16; i++) data[i] = r[15 - i];
    aes_encrypt_block(k, data, out);
    for (int i = 0; i < 16; i++) r[i] = out[15 - i];
}
static void smp_c1(const unsigned char k[16], const unsigned char r[16],
                   const unsigned char preq[7], const unsigned char pres[7],
                   int iat, const unsigned char *ia, int rat, const unsigned char *ra,
                   unsigned char res[16]) {
    unsigned char p1[16] = {0}, p2[16];
    p1[0] = (unsigned char)iat;
    p1[1] = (unsigned char)rat;
    memcpy(p1 + 2, preq, 7);
    memcpy(p1 + 9, pres, 7);
    for (int i = 0; i < 16; i++) res[i] = r[i] ^ p1[i];
    smp_e(k, res);
    memcpy(p2, ra, 6);
    memcpy(p2 + 6, ia, 6);
    memset(p2 + 12, 0, 4);
    for (int i = 0; i < 16; i++) res[i] ^= p2[i];
    smp_e(k, res);
}
static void smp_s1(const unsigned char k[16], const unsigned char r1[16], const unsigned char r2[16], unsigned char out[16]) {
    memcpy(out, r2, 8);
    memcpy(out + 8, r1, 8);
    smp_e(k, out);
}
static int aes_selftest(void) {
    unsigned char key[16], pt[16], ct[16], expect[16];
    for (int i = 0; i < 16; i++) { key[i] = i; pt[i] = (unsigned char)(i * 0x11); }
    unsigned char expct[16] = {0x69,0xc4,0xe0,0xd8,0x6a,0x7b,0x04,0x30,0xd8,0xcd,0xb7,0x80,0x70,0xb4,0xc5,0x5a};
    memcpy(expect, expct, 16);
    aes_encrypt_block(key, pt, ct);
    int ok = memcmp(ct, expect, 16) == 0;
    printf("AES_TEST %s\n", ok ? "OK" : "FEHLER"); fflush(stdout);
    return ok ? 0 : -1;
}
static int send_l2cap(int handle, int cid, const unsigned char *data, int len) {
    unsigned char pkt[600];
    int total = 9 + len;
    if (total > (int)sizeof(pkt)) return -1;
    pkt[0] = 0x02;
    pkt[1] = handle & 0xff;
    pkt[2] = ((handle >> 8) & 0x0f) | 0x00; /* PB=0-Variante (Gemini-Hinweis) */
    pkt[3] = (4 + len) & 0xff;
    pkt[4] = ((4 + len) >> 8) & 0xff;
    pkt[5] = len & 0xff;
    pkt[6] = (len >> 8) & 0xff;
    pkt[7] = cid & 0xff;
    pkt[8] = (cid >> 8) & 0xff;
    memcpy(pkt + 9, data, len);
    printf("ACL_TX cid=0x%04x total=%d bytes=", cid, total);
    for (int i = 0; i < total; i++) printf("%02x", pkt[i]);
    printf("\n"); fflush(stdout);
    return send_raw(pkt, total);
}
static void handle_conn_param_update(int handle, unsigned char *pl, int pln) {
    if (pln < 9) return;
    int code = pl[4];
    if (code == 0x12) {
        int id = pl[5];
        unsigned char resp[6] = {0x13, (unsigned char)id, 0x02, 0x00, 0x00, 0x00};
        printf("L2CAP_CONN_PARAM_UPDATE_REQ id=%d -> antworte akzeptiert\n", id); fflush(stdout);
        send_l2cap(handle, 0x0005, resp, 6);
    } else {
        printf("L2CAP_SIGNALING code=0x%02x len=%d\n", code, pln - 4); fflush(stdout);
    }
}
static int send_smp(int handle, const unsigned char *pkt, int len) {
    return send_l2cap(handle, 0x0006, pkt, len);
}
/* Wartet auf SMP-Opcode (CID 6). Gibt 1 bei Treffer, 0 Timeout, -1 Disconnect.
   Enc-Change-Events werden vermerkt in *enc_seen (0=nein, sonst Enabled-Byte). */
static int wait_smp(int handle, int want_op, unsigned char *out, int *outlen, int timeout_ms, int *enc_seen) {
    long end = now_ms() + timeout_ms;
    while (now_ms() < end) {
        unsigned char pl[2048]; int ty, pln, cd;
        if (!next_packet(500, &ty, pl, &pln, &cd)) continue;
        if (ty == 0x04 && cd == 0x05) { printf("EV_DISCONNECT_Bei_Pairing status=0x%02x handle=0x%04x reason=0x%02x\n", pl[0], pl[1] | (pl[2] << 8), pln >= 4 ? pl[3] : 0); fflush(stdout); return -1; }
        if (ty == 0x04 && cd == 0x08) {
            printf("EV_ENCRYPTION_CHANGE status=0x%02x enabled=0x%02x\n", pl[0], pl[3]); fflush(stdout);
            if (enc_seen) *enc_seen = pl[3];
            continue;
        }
        if (ty == 0x02) {
            int cid = (pln >= 4) ? (pl[2] | (pl[3] << 8)) : -1;
            int dl = (pln >= 2) ? (pl[0] | (pl[1] << 8)) : 0;
            if (cid == 0x0005) { handle_conn_param_update(cd & 0x0FFF, pl, pln); continue; }
            if (cid == 0x0006 && dl >= 1 && pln >= 5) {
                int op = pl[4];
                if (op == want_op) {
                    *outlen = dl;
                    memcpy(out, pl + 4, dl < 256 ? dl : 256);
                    return 1;
                }
                printf("SMP_UNEXPECTED op=0x%02x len=%d data=", op, dl);
                for (int i = 0; i < dl && i < 20; i++) printf("%02x", pl[4 + i]);
                printf("\n"); fflush(stdout);
                if (op == 0x0B) return 2; /* Security Request: Caller sendet Pairing erneut */
            }
            continue;
        }
        printf("EV_WAEHREND_PAIRING code=0x%02x len=%d byte0=0x%02x\n", cd, pln, pln > 0 ? pl[0] : 0); fflush(stdout);
    }
    return 0;
}
static int do_pairing(int handle, int rat, const unsigned char *ra, int iocap, unsigned char authreq, int use_passkey) {
    unsigned char tk[16] = {0};
    unsigned char preq[7] = {0x01, 0x03, 0x00, 0x01, 0x10, 0x01, 0x01};
    preq[1] = (unsigned char)iocap;
    preq[3] = authreq;
    unsigned char pres[7] = {0};
    unsigned char rand_i[16], rand_r[16], conf_i[16], conf_r[16], calc[16], stk[16];
    unsigned char pktbuf[64]; int pktlen = 0; int enc_seen = 0;
    if (aes_selftest() != 0) return -1;
    if (!have_our_addr) { printf("PAIRING_ABBRUCH ohne eigene Adresse\n"); return -1; }
    int ur = open("/dev/urandom", O_RDONLY);
    if (ur < 0) { printf("URANDOM_FEHLER\n"); return -1; }
    if (read(ur, rand_i, 16) != 16) { close(ur); return -1; }
    close(ur);
    printf("PAIRING_START handle=0x%04x\n", handle); fflush(stdout);
    int r = 0;
    for (int attempt = 0; attempt < 3 && r != 1; attempt++) {
        send_smp(handle, preq, 7);
        r = wait_smp(handle, 0x02, pktbuf, &pktlen, 15000, &enc_seen);
        if (r == 2) printf("SECURITY_REQUEST_ERHALTEN versuch=%d sende Pairing erneut\n", attempt);
        if (r == 0) printf("RESP_TIMEOUT versuch=%d sende erneut\n", attempt);
        if (r == -1) { printf("VERBINDUNG_WEG Abbruch\n"); break; }
    }
    if (r != 1 || pktlen < 7) { printf("PAIRING_RESP_TIMEOUT r=%d len=%d\n", r, pktlen); return -1; }
    memcpy(pres, pktbuf, 7);
    printf("PAIRING_RESP io=0x%02x oob=0x%02x auth=0x%02x maxkey=0x%02x initdist=0x%02x respdist=0x%02x\n",
           pres[1], pres[2], pres[3], pres[4], pres[5], pres[6]); fflush(stdout);
    if (pres[2] != 0) { printf("PAIRING_ABBRUCH OOB vorhanden, kein JustWorks\n"); return -1; }
    if (use_passkey) {
        if (pres[1] == 0x03) {
            printf("MODELL_JUSTWORKS_STATT_PASSKEY io_resp=NoIO\n"); fflush(stdout);
        } else {
            int ur2 = open("/dev/urandom", O_RDONLY);
            unsigned char rb[4] = {0,0,0,0};
            if (ur2 >= 0) { if (read(ur2, rb, 4) != 4) {} close(ur2); }
            unsigned int pk = ((unsigned int)rb[0] | (rb[1] << 8) | (rb[2] << 16) | ((unsigned int)rb[3] << 24)) % 1000000;
            tk[0] = pk & 0xff; tk[1] = (pk >> 8) & 0xff; tk[2] = (pk >> 16) & 0xff; tk[3] = (pk >> 24) & 0xff;
            printf("PASSKEY_ZUM_EINGEBEN=%06u BITTE_AUF_TASTATUR_TIPPEN\n", pk); fflush(stdout);
        }
    }
    /* Ohne Passkey: Just Works (TK=0) */
    smp_c1(tk, rand_i, preq, pres, 0, our_addr, rat, ra, conf_i);
    pktbuf[0] = 0x03; memcpy(pktbuf + 1, conf_i, 16);
    send_smp(handle, pktbuf, 17);
    r = wait_smp(handle, 0x03, pktbuf, &pktlen, use_passkey ? 60000 : 10000, &enc_seen);
    if (r != 1 || pktlen < 17) { printf("PAIRING_CONFIRM_R_TIMEOUT\n"); return -1; }
    memcpy(conf_r, pktbuf + 1, 16);
    printf("CONFIRM_R_EMPFANGEN\n"); fflush(stdout);
    pktbuf[0] = 0x04; memcpy(pktbuf + 1, rand_i, 16);
    send_smp(handle, pktbuf, 17);
    r = wait_smp(handle, 0x04, pktbuf, &pktlen, 10000, &enc_seen);
    if (r != 1 || pktlen < 17) { printf("PAIRING_RANDOM_R_TIMEOUT\n"); return -1; }
    memcpy(rand_r, pktbuf + 1, 16);
    smp_c1(tk, rand_r, preq, pres, 0, our_addr, rat, ra, calc);
    if (memcmp(calc, conf_r, 16) != 0) {
        printf("CONFIRM_VERIFY_FEHLER\n"); fflush(stdout);
        unsigned char fail[2] = {0x05, 0x04};
        send_smp(handle, fail, 2);
        return -1;
    }
    printf("CONFIRM_VERIFY_OK\n"); fflush(stdout);
    smp_s1(tk, rand_r, rand_i, stk); /* Linux-Initiator-Reihenfolge: r1=SRand, r2=MRand */
    /* LE Start Encryption mit STK: Handle, Rand=0, EDIV=0, STK */
    {
        unsigned char ep[34];
        ep[0] = handle & 0xff; ep[1] = (handle >> 8) & 0xff;
        memset(ep + 2, 0, 10);
        memcpy(ep + 12, stk, 16);
        /* ep[2..9]=Random(8)=0, ep[10..11]=EDIV(2)=0 - memset oben deckt 2..11 ab */
        send_cmd(0x08, 0x0019, ep, 28, "LE_START_ENCRYPTION_STK");
        wait_cc(0x2019, 6000, NULL, NULL);
    }
    if (!enc_seen && g_enc_change) enc_seen = g_enc_enabled;
    if (!enc_seen) {
        long ende = now_ms() + 8000;
        while (now_ms() < ende && !enc_seen) {
            unsigned char pl[2048]; int ty, pln, cd;
            if (next_packet(500, &ty, pl, &pln, &cd) && ty == 0x04 && cd == 0x08) {
                printf("EV_ENCRYPTION_CHANGE status=0x%02x enabled=0x%02x\n", pl[0], pl[3]); fflush(stdout);
                enc_seen = pl[3];
            }
        }
    }
    if (!enc_seen) { printf("ENCRYPTION_TIMEOUT\n"); return -1; }
    printf("LINK_ENCRYPTED\n"); fflush(stdout);
    /* Phase 3: eigene Keys verteilen */
    unsigned char my_ltk[16], my_ediv[2], my_rand[8];
    {
        int u2 = open("/dev/urandom", O_RDONLY);
        if (u2 < 0) return -1;
        if (read(u2, my_ltk, 16) != 16 || read(u2, my_ediv, 2) != 2 || read(u2, my_rand, 8) != 8) { close(u2); return -1; }
        close(u2);
    }
    if (pres[5] & 0x01) {
        pktbuf[0] = 0x06; memcpy(pktbuf + 1, my_ltk, 16);
        send_smp(handle, pktbuf, 17);
        pktbuf[0] = 0x07; memcpy(pktbuf + 1, my_ediv, 2); memcpy(pktbuf + 3, my_rand, 8);
        send_smp(handle, pktbuf, 11);
        printf("KEY_DIST_EIGENE_GESENDET\n"); fflush(stdout);
    } else {
        memset(my_ltk, 0, 16); memset(my_ediv, 0, 2); memset(my_rand, 0, 8);
        printf("KEY_DIST_EIGENE_ENTFAELLT initdist=0\n"); fflush(stdout);
    }
    /* Peer-Keys einsammeln (bis zu 10s, nur wenn Peer LTK verteilen will) */
    unsigned char peer_ltk[16]; int have_peer_ltk = 0; int have_peer_central = 0;
    unsigned char peer_ediv[2] = {0, 0}, peer_rand[8] = {0};
    long ende = now_ms() + ((pres[6] & 0x01) ? 10000 : 0);
    while (now_ms() < ende) {
        unsigned char pl[2048]; int ty, pln, cd;
        if (!next_packet(500, &ty, pl, &pln, &cd)) continue;
        if (ty == 0x02 && pln >= 5) {
            int cid = pl[2] | (pl[3] << 8);
            int dl = pl[0] | (pl[1] << 8);
            if (cid == 0x0006 && dl >= 1) {
                int op = pl[4];
                printf("SMP_DIST op=0x%02x len=%d\n", op, dl); fflush(stdout);
                if (op == 0x06 && dl >= 17) { memcpy(peer_ltk, pl + 5, 16); have_peer_ltk = 1; }
                if (op == 0x07 && dl >= 11) { memcpy(peer_ediv, pl + 5, 2); memcpy(peer_rand, pl + 7, 8); have_peer_central = 1; }
                if (op == 0x05) { printf("PAIRING_FAILED_VOM_GERAET reason=0x%02x\n", pl[5]); fflush(stdout); return -1; }
                if (have_peer_ltk && have_peer_central) break;
            }
        }
    }
    printf("PEER_LTK %s\n", have_peer_ltk ? "EMPFANGEN" : "FEHLT"); fflush(stdout);
    if (have_peer_ltk) {
        mkdir("/etc/pipbt", 0700);
        const char *bondpath = g_is_controller ? "/etc/pipbt/controller.bond" : (strstr(target_sub, "Keyboard") ? "/etc/pipbt/keyboard.bond" : "/etc/pipbt/mouse.bond");
        FILE *f = fopen(bondpath, "wb");
        if (f) {
            unsigned char hdr[8] = {'P','I','P','B','T','0','0','1'};
            fwrite(hdr, 1, 8, f);
            unsigned char at = (unsigned char)rat;
            fwrite(&at, 1, 1, f);
            fwrite(ra, 1, 6, f);
            fwrite(peer_ltk, 1, 16, f);
            fwrite(peer_ediv, 1, 2, f);
            fwrite(peer_rand, 1, 8, f);
            fwrite(my_ltk, 1, 16, f);
            fwrite(my_ediv, 1, 2, f);
            fwrite(my_rand, 1, 8, f);
            fclose(f);
            chmod(bondpath, 0600);
            printf("BOND_GESPEICHERT %s\n", bondpath); fflush(stdout);
        }
    }
    printf("PAIRING_OK_ENCRYPTED\n"); fflush(stdout);
    g_already_encrypted = 1; g_enc_change = 1;
    return 0;
}


/* ---------- HID-Modus: Reconnect mit LTK, GATT, Boot-Reports ---------- */
static int att_tx(int handle, const unsigned char *pkt, int len) { return send_l2cap(handle, 0x0004, pkt, len); }
static int att_recv(int want_op, unsigned char *out, int *outlen, int timeout_ms) {
    long end = now_ms() + timeout_ms;
    while (now_ms() < end) {
        unsigned char pl[2048]; int ty, pln, cd;
        if (!next_packet(500, &ty, pl, &pln, &cd)) continue;
        if (ty == 0x04 && cd == 0x05) { printf("ATT_DISCONNECT_EVENT\n"); fflush(stdout); return -1; }
        if (ty == 0x04 && cd == 0x08) { g_enc_change = 1; g_enc_enabled = pl[3]; continue; }
        if (ty == 0x02 && pln >= 5) {
            int cid = pl[2] | (pl[3] << 8);
            int dl = pl[0] | (pl[1] << 8);
            if (cid == 0x0005) { handle_conn_param_update(cd & 0x0FFF, pl, pln); continue; }
            if (cid != 0x0004 || dl < 1) continue;
            int op = pl[4];
            if (op == 0x01) {
                if (out) { int c = dl < 256 ? dl : 256; memcpy(out, pl + 4, c); *outlen = dl; }
                printf("ATT_ERROR reqop=0x%02x handle=0x%04x code=0x%02x\n", pl[5], pl[6] | (pl[7] << 8), pln > 8 ? pl[8] : 0);
                fflush(stdout);
                return -2;
            }
            if (op == want_op) {
                if (out) { int c = dl < 256 ? dl : 256; memcpy(out, pl + 4, c); *outlen = dl; }
                return 1;
            }
            if (op == 0x1B || op == 0x1D) {
                printf("ATT_NOTIF_EATEN op=0x%02x len=%d bytes=", op, dl);
                for (int i = 0; i < dl && i < 40 && 4 + i < pln; i++) printf("%02x", pl[4 + i]);
                printf("\n"); fflush(stdout);
                continue;
            }
            printf("ATT_UNEXPECTED op=0x%02x len=%d\n", op, dl); fflush(stdout);
        }
    }
    return 0;
}
static int att_read(int handle, int ahnd, unsigned char *out, int *outlen) {
    unsigned char req[3] = {0x0A, (unsigned char)(ahnd & 0xff), (unsigned char)(ahnd >> 8)};
    att_tx(handle, req, 3);
    return att_recv(0x0B, out, outlen, 8000);
}
static int att_write(int handle, int ahnd, const unsigned char *val, int vlen) {
    unsigned char req[64];
    req[0] = 0x12; req[1] = ahnd & 0xff; req[2] = (ahnd >> 8) & 0xff;
    memcpy(req + 3, val, vlen);
    att_tx(handle, req, 3 + vlen);
    unsigned char resp[64]; int rl = 0;
    return att_recv(0x13, resp, &rl, 8000);
}
static int uinput_mouse_setup(void) {
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) { printf("UINPUT_MAUS_OPEN_FEHLER errno=%d\n", errno); return -1; }
    ioctl(fd, UI_SET_EVBIT, EV_SYN);
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_EVBIT, EV_REL);
    int keys[] = {BTN_LEFT, BTN_RIGHT, BTN_MIDDLE};
    for (unsigned i = 0; i < sizeof(keys)/sizeof(keys[0]); i++) ioctl(fd, UI_SET_KEYBIT, keys[i]);
    int rels[] = {REL_X, REL_Y, REL_WHEEL};
    for (unsigned i = 0; i < sizeof(rels)/sizeof(rels[0]); i++) ioctl(fd, UI_SET_RELBIT, rels[i]);
    struct uinput_user_dev udev;
    memset(&udev, 0, sizeof(udev));
    strncpy(udev.name, "PipBT-Mouse", sizeof(udev.name) - 1);
    udev.id.bustype = BUS_VIRTUAL;
    udev.id.vendor = 0x7069;
    udev.id.product = 0x424d;
    udev.id.version = 1;
    if (write(fd, &udev, sizeof(udev)) < 0) { printf("UINPUT_MAUS_WRITE_FEHLER errno=%d\n", errno); close(fd); return -1; }
    if (ioctl(fd, UI_DEV_CREATE) < 0) { printf("UINPUT_MAUS_CREATE_FEHLER errno=%d\n", errno); close(fd); return -1; }
    system("mdev -s 2>/dev/null");
    usleep(200000);
    return fd;
}
static void mouse_inject(int fd, int prev_buttons, int buttons, int x, int y, int wheel) {
    struct input_event ev;
    memset(&ev, 0, sizeof(ev));
    if (x) { ev.type = EV_REL; ev.code = REL_X; ev.value = x; write(fd, &ev, sizeof(ev)); memset(&ev,0,sizeof(ev)); }
    if (y) { ev.type = EV_REL; ev.code = REL_Y; ev.value = y; write(fd, &ev, sizeof(ev)); memset(&ev,0,sizeof(ev)); }
    if (wheel) { ev.type = EV_REL; ev.code = REL_WHEEL; ev.value = wheel; write(fd, &ev, sizeof(ev)); memset(&ev,0,sizeof(ev)); }
    int ch = prev_buttons ^ buttons;
    if (ch & 1) { ev.type = EV_KEY; ev.code = BTN_LEFT; ev.value = buttons & 1; write(fd, &ev, sizeof(ev)); memset(&ev,0,sizeof(ev)); }
    if (ch & 2) { ev.type = EV_KEY; ev.code = BTN_RIGHT; ev.value = (buttons >> 1) & 1; write(fd, &ev, sizeof(ev)); memset(&ev,0,sizeof(ev)); }
    if (ch & 4) { ev.type = EV_KEY; ev.code = BTN_MIDDLE; ev.value = (buttons >> 2) & 1; write(fd, &ev, sizeof(ev)); memset(&ev,0,sizeof(ev)); }
    ev.type = EV_SYN; ev.code = SYN_REPORT; ev.value = 0;
    write(fd, &ev, sizeof(ev));
}
static int hid_usage_to_linux(int u) {
    if (u >= 4 && u <= 29) {
        static const unsigned char codes[26] = {
            KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J, KEY_K, KEY_L, KEY_M,
            KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z};
        return codes[u - 4];
    }
    if (u >= 30 && u <= 39) return KEY_1 + (u - 30);
    if (u >= 58 && u <= 67) return KEY_F1 + (u - 58);
    if (u >= 89 && u <= 98) {
        static const unsigned char kpc[10] = {KEY_KP1, KEY_KP2, KEY_KP3, KEY_KP4, KEY_KP5, KEY_KP6, KEY_KP7, KEY_KP8, KEY_KP9, KEY_KP0};
        return kpc[u - 89];
    }
    switch (u) {
        case 40: return KEY_ENTER; case 41: return KEY_ESC; case 42: return KEY_BACKSPACE;
        case 43: return KEY_TAB; case 44: return KEY_SPACE; case 45: return KEY_MINUS;
        case 46: return KEY_EQUAL; case 47: return KEY_LEFTBRACE; case 48: return KEY_RIGHTBRACE;
        case 49: return KEY_BACKSLASH; case 51: return KEY_SEMICOLON; case 52: return KEY_APOSTROPHE;
        case 53: return KEY_ESC; case 54: return KEY_COMMA; case 55: return KEY_DOT;
        case 56: return KEY_SLASH; case 57: return KEY_CAPSLOCK;
        case 68: return KEY_F11; case 69: return KEY_F12;
        case 70: return KEY_SYSRQ; case 71: return KEY_SCROLLLOCK; case 72: return KEY_PAUSE;
        case 73: return KEY_INSERT; case 74: return KEY_HOME; case 75: return KEY_PAGEUP;
        case 76: return KEY_DELETE; case 77: return KEY_END; case 78: return KEY_PAGEDOWN;
        case 79: return KEY_RIGHT; case 80: return KEY_LEFT; case 81: return KEY_DOWN;
        case 82: return KEY_UP; case 83: return KEY_NUMLOCK; case 84: return KEY_KPSLASH;
        case 85: return KEY_KPASTERISK; case 86: return KEY_KPMINUS; case 87: return KEY_KPPLUS;
        case 88: return KEY_KPENTER;
        case 89: return KEY_KP1; case 99: return KEY_KPDOT; case 100: return KEY_102ND;
        case 224: return KEY_LEFTCTRL; case 225: return KEY_LEFTSHIFT; case 226: return KEY_LEFTALT;
        case 227: return KEY_GRAVE; case 228: return KEY_RIGHTCTRL; case 229: return KEY_RIGHTSHIFT;
        case 230: return KEY_RIGHTALT; case 231: return KEY_RIGHTMETA;
        default: return 0;
    }
}
static int uinput_kbd_setup(void) {
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) { printf("UINPUT_KBD_OPEN_FEHLER errno=%d\n", errno); return -1; }
    ioctl(fd, UI_SET_EVBIT, EV_SYN);
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    static const int ranges[][2] = {
        {KEY_ESC, KEY_TAB}, {KEY_Q, KEY_P}, {KEY_LEFTBRACE, KEY_ENTER}, {KEY_LEFTCTRL, KEY_L},
        {KEY_A, KEY_L}, {KEY_LEFTSHIFT, KEY_LEFTSHIFT}, {KEY_BACKSLASH, KEY_M}, {KEY_COMMA, KEY_SLASH},
        {KEY_RIGHTSHIFT, KEY_KPASTERISK}, {KEY_LEFTALT, KEY_SPACE}, {KEY_CAPSLOCK, KEY_F10},
        {KEY_NUMLOCK, KEY_KPDOT}, {KEY_102ND, KEY_102ND}, {KEY_F11, KEY_F12}, {KEY_KPENTER, KEY_KPENTER}, {KEY_RIGHTCTRL, KEY_RIGHTALT},
        {KEY_SEMICOLON, KEY_APOSTROPHE}, {KEY_GRAVE, KEY_GRAVE}, {KEY_HOME, KEY_DELETE}, {KEY_PAUSE, KEY_PAUSE}, {KEY_LEFTMETA, KEY_RIGHTMETA}};
    for (unsigned r = 0; r < sizeof(ranges)/sizeof(ranges[0]); r++)
        for (int c = ranges[r][0]; c <= ranges[r][1]; c++) ioctl(fd, UI_SET_KEYBIT, c);
    struct uinput_user_dev udev;
    memset(&udev, 0, sizeof(udev));
    strncpy(udev.name, "PipBT-Kbd", sizeof(udev.name) - 1);
    udev.id.bustype = BUS_VIRTUAL;
    udev.id.vendor = 0x7069;
    udev.id.product = 0x4b44;
    udev.id.version = 1;
    if (write(fd, &udev, sizeof(udev)) < 0) { printf("UINPUT_KBD_WRITE_FEHLER errno=%d\n", errno); close(fd); return -1; }
    if (ioctl(fd, UI_DEV_CREATE) < 0) { printf("UINPUT_KBD_CREATE_FEHLER errno=%d\n", errno); close(fd); return -1; }
    system("mdev -s 2>/dev/null");
    usleep(200000);
    return fd;
}
static void kbd_inject(int fd, unsigned char prev_mod, unsigned char *prev_keys, int prev_n,
                       unsigned char mod, unsigned char *keys, int nkeys) {
    static const int modcodes[8] = {KEY_LEFTCTRL, KEY_LEFTSHIFT, KEY_LEFTALT, KEY_GRAVE,
                                    KEY_RIGHTCTRL, KEY_RIGHTSHIFT, KEY_RIGHTALT, KEY_RIGHTMETA};
    struct input_event ev;
    for (int b = 0; b < 8; b++) {
        if (((prev_mod ^ mod) >> b) & 1) {
            memset(&ev, 0, sizeof(ev));
            ev.type = EV_KEY; ev.code = modcodes[b]; ev.value = (mod >> b) & 1;
            write(fd, &ev, sizeof(ev));
        }
    }
    for (int i = 0; i < prev_n; i++) {
        int found = 0;
        for (int j = 0; j < nkeys; j++) if (keys[j] == prev_keys[i]) found = 1;
        if (!found) {
            int lc = hid_usage_to_linux(prev_keys[i]);
            if (lc) { memset(&ev,0,sizeof(ev)); ev.type = EV_KEY; ev.code = lc; ev.value = 0; write(fd, &ev, sizeof(ev)); }
        }
    }
    for (int j = 0; j < nkeys; j++) {
        int found = 0;
        for (int i = 0; i < prev_n; i++) if (prev_keys[i] == keys[j]) found = 1;
        if (!found) {
            int lc = hid_usage_to_linux(keys[j]);
            if (lc) { memset(&ev,0,sizeof(ev)); ev.type = EV_KEY; ev.code = lc; ev.value = 1; write(fd, &ev, sizeof(ev)); }
        }
    }
    memset(&ev, 0, sizeof(ev));
    ev.type = EV_SYN; ev.code = SYN_REPORT; ev.value = 0;
    write(fd, &ev, sizeof(ev));
}
/* ---------- Pad-Privatprotokoll (IINE/KeyLinker-Familie) ---------- */
static const unsigned char pad_mask[40] = {
    161,82,213,163,245,137,246,143,240,157,72,147,234,52,49,186,195,77,198,235,
    73,96,216,163,218,42,83,141,244,97,24,191,174,215,111,81,228,160,217,146};
static const unsigned char pad_payload_mask[15] = {51,99,157,121,242,219,162,26,170,33,139,232,116,211,88};
static unsigned char pad_checksum(const unsigned char *bytes, int length) {
    unsigned char value = 0;
    for (int i = 0; i < length; i++) {
        value ^= bytes[i];
        for (unsigned bit = 0; bit < 8; bit++)
            value = (unsigned char)((value >> 1) ^ ((value & 1) ? 0xeb : 0));
    }
    return value;
}
static int pad_counter = 0;
static int pad_next_serial(void) {
    pad_counter++;
    int n = pad_counter;
    return (n % 2 == 0) ? (n % 128) + 128 : (n % 128);
}
static unsigned char pad_next_nonce(void) {
    unsigned char b = 0;
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd >= 0) { if (read(fd, &b, 1) != 1) b = 0; close(fd); }
    if (!b) b = (unsigned char)(pad_counter * 37 + 11);
    return b;
}
static int pad_build(unsigned char *wire, unsigned char opcode, unsigned char serial,
                     unsigned char nonce, const unsigned char *payload, int length) {
    unsigned char frame[20];
    frame[0] = opcode; frame[1] = (unsigned char)(length + 5); frame[2] = serial; frame[3] = nonce;
    if (length > 0) memcpy(frame + 4, payload, length);
    frame[length + 4] = pad_checksum(frame, length + 4);
    unsigned char sum = (unsigned char)(serial + nonce);
    frame[0] ^= (unsigned char)(sum - 154);
    frame[1] ^= (unsigned char)(sum + 155);
    frame[2] = (unsigned char)(serial - 173) ^ nonce;
    frame[3] = (unsigned char)(nonce + 191) ^ 219;
    for (int i = 0; i < length; i++) frame[4 + i] ^= (unsigned char)(sum - pad_payload_mask[i]);
    unsigned offset = (frame[3] & 2) ? 20 : 0;
    for (int i = 0; i < length + 5; i++) wire[i] = frame[i] ^ pad_mask[offset + i];
    return length + 5;
}
static int pad_parse(const unsigned char *wire, int length, int *opcode, int *serial,
                     unsigned char *payload, int *paylen) {
    if (length < 5 || length > 20) return 0;
    unsigned char frame[20];
    unsigned offset = ((wire[3] ^ pad_mask[3]) & 2) ? 20 : 0;
    for (int i = 0; i < length; i++) frame[i] = wire[i] ^ pad_mask[offset + i];
    frame[3] = (unsigned char)((frame[3] ^ 219) - 191);
    frame[2] = (unsigned char)((frame[2] ^ frame[3]) + 173);
    unsigned char sum = (unsigned char)(frame[2] + frame[3]);
    frame[0] ^= (unsigned char)(sum - 154);
    frame[1] ^= (unsigned char)(sum + 155);
    for (int i = 4; i + 1 < length; i++) frame[i] ^= (unsigned char)(sum - pad_payload_mask[i - 4]);
    if ((frame[1] & 31) != length || pad_checksum(frame, length - 1) != frame[length - 1]) return 0;
    *opcode = frame[0]; *serial = frame[2]; *paylen = length - 5;
    if (*paylen > 0) memcpy(payload, frame + 4, *paylen);
    return 1;
}
static int pad_send_raw(int handle, int vh, unsigned char opcode,
                        const unsigned char *payload, int length, int *serial_used) {
    int serial = pad_next_serial();
    unsigned char nonce = pad_next_nonce();
    unsigned char wire[20];
    int wl = pad_build(wire, opcode, (unsigned char)serial, nonce, payload, length);
    unsigned char req[32];
    req[0] = 0x12; req[1] = (unsigned char)(vh & 0xff); req[2] = (unsigned char)(vh >> 8);
    memcpy(req + 3, wire, wl);
    att_tx(handle, req, 3 + wl);
    if (serial_used) *serial_used = serial;
    printf("PAD_SEND op=0x%02x serial=%d len=%d wire=", opcode, serial, length);
    for (int i = 0; i < wl; i++) printf("%02x", wire[i]);
    printf("\n"); fflush(stdout);
    return serial;
}
static void pad_print_frame(int opcode, int serial, const unsigned char *pay, int paylen) {
    printf("PAD_FRAME op=0x%02x serial=%d payload=", opcode, serial);
    for (int i = 0; i < paylen; i++) printf("%02x", pay[i]);
    printf("\n"); fflush(stdout);
    if (opcode == 0x1F && paylen >= 1) {
        int cursor = 1;
        while (cursor + 1 < paylen + 0 && cursor < paylen) {
            if (paylen - cursor < 2) break;
            int active = pay[cursor], code = pay[cursor + 1];
            int rec = (code == 0x12 || code == 0x13) ? 6 : (code == 7 || code == 8) ? 4 : 2;
            if (paylen - cursor < rec) break;
            if (rec == 6) printf("PAD_INPUT stick code=0x%02x active=%d px=%d py=%d rx=%d ry=%d\n", code, active, pay[cursor+2], pay[cursor+3], pay[cursor+4], pay[cursor+5]);
            else if (rec == 4) printf("PAD_INPUT trigger code=0x%02x active=%d val=%d extra=%d\n", code, active, pay[cursor+2], pay[cursor+3]);
            else printf("PAD_INPUT button code=0x%02x active=%d\n", code, active);
            fflush(stdout);
            cursor += rec;
        }
    }
}
static int pad_wait_frame(int handle, int e2vh, int want_op, int want_serial, int timeout_ms,
                          int *got_op, int *got_serial, unsigned char *pay, int *paylen) {
    long end = now_ms() + timeout_ms;
    while (now_ms() < end) {
        unsigned char pl[2048]; int ty, pln, cd;
        if (!next_packet(500, &ty, pl, &pln, &cd)) continue;
        if (ty == 0x04 && cd == 0x05) { printf("PAD_WAIT_DISCONNECT\n"); fflush(stdout); return -1; }
        if (ty == 0x02 && pln >= 5) {
            int cid = pl[2] | (pl[3] << 8);
            int dl = pl[0] | (pl[1] << 8);
            if (cid == 0x0005) { handle_conn_param_update(cd & 0x0FFF, pl, pln); continue; }
            if (cid != 0x0004 || dl < 3) continue;
            int op = pl[4];
            if (op != 0x1B && op != 0x1D) continue;
            int vh = pl[5] | (pl[6] << 8);
            int vlen = dl - 3;
            if (vh != e2vh) continue;
            int fop, fser, fpaylen; unsigned char fpay[16];
            if (!pad_parse(pl + 7, vlen, &fop, &fser, fpay, &fpaylen)) {
                printf("PAD_FRAME_BAD len=%d bytes=", vlen);
                for (int i = 0; i < vlen && i < 24; i++) printf("%02x", pl[7 + i]);
                printf("\n"); fflush(stdout);
                continue;
            }
            pad_print_frame(fop, fser, fpay, fpaylen);
            if (op == 0x1D) { unsigned char conf[1] = {0x1E}; att_tx(handle, conf, 1); }
            if (fop == want_op && (want_serial < 0 || fser == want_serial)) {
                *got_op = fop; *got_serial = fser; *paylen = fpaylen;
                if (fpaylen > 0) memcpy(pay, fpay, fpaylen);
                return 1;
            }
        }
    }
    return 0;
}
static int do_hid(int handle) {
    if (g_already_encrypted) {
        printf("HID_LINK_BEREITS_VERSCHLUESSELT\n"); fflush(stdout);
        goto hid_discovery;
    }
    unsigned char bond[67];
    const char *bondpath = g_is_controller ? "/etc/pipbt/controller.bond" : (g_is_keyboard ? "/etc/pipbt/keyboard.bond" : "/etc/pipbt/mouse.bond");
    FILE *f = fopen(bondpath, "rb");
    if (!f) { printf("HID_BOND_FEHLT\n"); return -1; }
    int n = fread(bond, 1, 67, f); fclose(f);
    if (n < 67) { printf("HID_BOND_KURZ n=%d\n", n); return -1; }
    unsigned char *peer_ltk = bond + 15;
    unsigned char *peer_ediv = bond + 31;
    unsigned char *peer_rand = bond + 33;
    unsigned char ep[28];
    ep[0] = handle & 0xff; ep[1] = (handle >> 8) & 0xff;
    memcpy(ep + 2, peer_rand, 8);
    memcpy(ep + 10, peer_ediv, 2);
    memcpy(ep + 12, peer_ltk, 16);
    send_cmd(0x08, 0x0019, ep, 28, "LE_START_ENCRYPTION_LTK");
    wait_cc(0x2019, 6000, NULL, NULL);
    if (!g_enc_change) {
        long ende = now_ms() + 8000;
        while (now_ms() < ende && !g_enc_change) {
            unsigned char pl[2048]; int ty, pln, cd;
            if (!next_packet(500, &ty, pl, &pln, &cd)) continue;
            if (ty == 0x04 && cd == 0x08) {
                g_enc_change = 1; g_enc_enabled = pl[3];
                printf("EV_ENC_CHANGE status=0x%02x enabled=0x%02x\n", pl[0], pl[3]); fflush(stdout);
            } else if (ty == 0x04 && cd == 0x05) {
                printf("EV_DISC_ENC status=0x%02x handle=0x%04x reason=0x%02x\n", pl[0], pl[1] | (pl[2] << 8), pln >= 4 ? pl[3] : 0);
                fflush(stdout);
                break;
            } else if (ty == 0x04) {
                printf("EV_ENC_WAIT code=0x%02x len=%d b0=0x%02x\n", cd, pln, pln > 0 ? pl[0] : 0); fflush(stdout);
            } else if (ty == 0x02) {
                printf("ACL_ENC_WAIT len=%d\n", pln); fflush(stdout);
            }
        }
    }
    if (!g_enc_change) { printf("HID_ENC_TIMEOUT\n"); return -1; }
    printf("HID_LINK_ENCRYPTED\n"); fflush(stdout);
hid_discovery: ;
    unsigned char resp[600]; int rl = 0; int rr;
    {
        unsigned char mtu_req[3] = {0x02, 0xF7, 0x01};
        att_tx(handle, mtu_req, 3);
        rr = att_recv(0x03, resp, &rl, 8000);
        if (rr == 1 && rl >= 3) printf("ATT_MTU_SERVER=%d\n", resp[1] | (resp[2] << 8));
        else printf("ATT_MTU_FEHLER rr=%d\n", rr);
        fflush(stdout);
    }
    int hid_start = 0, hid_end = 0, req_start = 1;
    for (int round = 0; round < 12; round++) {
        unsigned char req[7] = {0x10, (unsigned char)(req_start & 0xff), (unsigned char)(req_start >> 8), 0xFF, 0xFF, 0x00, 0x28};
        att_tx(handle, req, 7);
        rr = att_recv(0x11, resp, &rl, 8000);
        if (rr == -2) { printf("SVC_ENDE code=0x%02x\n", rl >= 5 ? resp[4] : 0); fflush(stdout); break; }
        if (rr != 1) { printf("SVC_TIMEOUT\n"); break; }
        printf("SVC_RAW len=%d bytes=", rl);
        for (int i = 0; i < rl && i < 64; i++) printf("%02x", resp[i]);
        printf("\n"); fflush(stdout);
        if (rl < 2) break;
        int dlen = resp[1];
        if (!dlen) break;
        int last_end = req_start;
        for (int off = 2; off + dlen <= rl; off += dlen) {
            int starth = resp[off] | (resp[off + 1] << 8);
            int endh = resp[off + 2] | (resp[off + 3] << 8);
            int uuid16 = (dlen >= 6) ? (resp[off + 4] | (resp[off + 5] << 8)) : -1;
            printf("SVC start=0x%04x end=0x%04x uuid16=0x%04x\n", starth, endh, uuid16); fflush(stdout);
            if (uuid16 == 0x1812) { hid_start = starth; hid_end = endh; }
            last_end = endh;
        }
        if (last_end >= 0xFFFF) break;
        req_start = last_end + 1;
    }
    if (!hid_start && g_is_controller) {
        printf("PAD_KEIN_HID_SERVICE - Vendor-GATT komplett entdecken\n"); fflush(stdout);
        hid_start = 1; hid_end = 0xFFFF;
    }
    if (!hid_start) { printf("HID_SERVICE_NICHT_GEFUNDEN\n"); return -1; }
    printf("HID_SERVICE start=0x%04x end=0x%04x\n", hid_start, hid_end); fflush(stdout);
    int report_handle = 0, reportmap_handle = 0, protocol_handle = 0, hidinfo_handle = 0, nreport = 0, bootmouse_handle = 0, bootkbd_handle = 0;
    int report_handles[8]; int nreport_handles = 0;
    int all_vh[64]; int all_props[64]; int nall_chars = 0;
    int pad_e1 = 7, pad_e2 = 9, pad_handshake_done = 0, pad_e1_found = 0, pad_e2_found = 0;
    req_start = hid_start;
    for (int round = 0; round < 12; round++) {
        unsigned char req[7] = {0x08, (unsigned char)(req_start & 0xff), (unsigned char)(req_start >> 8),
                                (unsigned char)(hid_end & 0xff), (unsigned char)(hid_end >> 8), 0x03, 0x28};
        att_tx(handle, req, 7);
        rr = att_recv(0x09, resp, &rl, 8000);
        if (rr == -2) { printf("CHAR_ENDE code=0x%02x\n", rl >= 5 ? resp[4] : 0); fflush(stdout); break; }
        if (rr != 1) { printf("CHAR_TIMEOUT\n"); break; }
        if (rl < 2) break;
        if (g_is_controller) { printf("CHAR_RAW len=%d bytes=", rl); for (int i = 0; i < rl && i < 160; i++) printf("%02x", resp[i]); printf("\n"); fflush(stdout); }
        int dlen = resp[1];
        if (!dlen) break;
        int lastvh = req_start;
        for (int off = 2; off + dlen <= rl; off += dlen) {
            int declh = resp[off] | (resp[off + 1] << 8);
            int props = resp[off + 2];
            int vh = resp[off + 3] | (resp[off + 4] << 8);
            int u16 = (dlen >= 7) ? (resp[off + 5] | (resp[off + 6] << 8)) : -1;
            if (vh == 0 || declh == 0) break;
            printf("CHAR decl=0x%04x props=0x%02x valhandle=0x%04x uuid=0x%04x\n", declh, props, vh, u16); fflush(stdout);
            if (nall_chars < 64) { all_vh[nall_chars] = vh; all_props[nall_chars] = props; nall_chars++; }
            if (g_is_controller && vh < 11) {
                if ((props & 0x08) && !pad_e1_found) { pad_e1 = vh; pad_e1_found = 1; }
                if ((props & 0x10) && !pad_e2_found) { pad_e2 = vh; pad_e2_found = 1; }
            }
            if (g_is_controller && dlen > 7) { printf("PAD_UUID decl=0x%04x bytes=", declh); for (int i = 0; i < 16 && off + 5 + i < rl; i++) printf("%02x", resp[off + 5 + i]); printf("\n"); fflush(stdout); }
            if (u16 == 0x2A4D) { if (!report_handle) report_handle = vh; nreport++; if (nreport_handles < 8) report_handles[nreport_handles++] = vh; }
            else if (u16 == 0x2A33) bootmouse_handle = vh;
            else if (u16 == 0x2A32) bootkbd_handle = vh;
            else if (u16 == 0x2A4B) reportmap_handle = vh;
            else if (u16 == 0x2A4E) protocol_handle = vh;
            else if (u16 == 0x2A4A) hidinfo_handle = vh;
            lastvh = resp[off] | (resp[off + 1] << 8);
        }
        if (lastvh >= hid_end) break;
        req_start = lastvh + 1;
    }
    printf("HID_CHARS report=0x%04x(n=%d) bootmouse=0x%04x bootkbd=0x%04x map=0x%04x proto=0x%04x info=0x%04x\n",
           report_handle, nreport, bootmouse_handle, bootkbd_handle, reportmap_handle, protocol_handle, hidinfo_handle); fflush(stdout);
    if (protocol_handle) {
        rr = att_read(handle, protocol_handle, resp, &rl);
        if (rr == 1 && rl >= 2) printf("PROTOCOL_MODE_IST=%d (0=Boot 1=Report)\n", resp[1]);
        unsigned char bootmode = g_is_controller ? 0x01 : 0x00;
        rr = att_write(handle, protocol_handle, &bootmode, 1);
        printf("PROTOCOL_MODE_GESCHRIEBEN wert=%d rr=%d\n", bootmode, rr); fflush(stdout);
    }
    if (reportmap_handle) {
        rr = att_read(handle, reportmap_handle, resp, &rl);
        printf("REPORT_MAP_READ rr=%d len=%d\n", rr, rl); fflush(stdout);
        if (rr == 1 && rl > 1) {
            printf("REPORT_MAP_BYTES=");
            int show = g_is_controller ? (rl < 240 ? rl : 240) : (rl < 25 ? rl : 25);
            for (int i = 1; i < show; i++) printf("%02x", resp[i]);
            printf("\n"); fflush(stdout);
        }
    }
    if (!g_is_controller && !report_handle && !bootmouse_handle && !bootkbd_handle) { printf("KEIN_REPORT_CHAR\n"); return -1; }
    {
        unsigned char cccd[2] = {0x01, 0x00};
        if (g_is_keyboard && bootkbd_handle) {
            rr = att_write(handle, bootkbd_handle + 1, cccd, 2);
            printf("CCCD_BOOTKBD handle=0x%04x rr=%d\n", bootkbd_handle + 1, rr); fflush(stdout);
        }
        if (bootmouse_handle) {
            rr = att_write(handle, bootmouse_handle + 1, cccd, 2);
            printf("CCCD_BOOT handle=0x%04x rr=%d\n", bootmouse_handle + 1, rr); fflush(stdout);
        }
        for (int i = 0; i < nreport_handles; i++) {
            rr = att_write(handle, report_handles[i] + 1, cccd, 2);
            printf("CCCD_REPORT handle=0x%04x rr=%d\n", report_handles[i] + 1, rr); fflush(stdout);
        }
        if (g_is_controller) {
            for (int i = 0; i < nall_chars; i++) {
                if (!(all_props[i] & 0x30)) continue;
                unsigned char cc[2] = {(all_props[i] & 0x20) ? 0x02 : 0x01, 0x00};
                rr = att_write(handle, all_vh[i] + 1, cc, 2);
                printf("PAD_CCCD handle=0x%04x val=%02x%02x rr=%d\n", all_vh[i] + 1, cc[0], cc[1], rr); fflush(stdout);
            }
        }
    }
    if (g_is_controller) {
        for (int i = 0; i < nall_chars; i++) {
            if (!(all_props[i] & 0x02)) continue;
            rr = att_read(handle, all_vh[i], resp, &rl);
            printf("PAD_READ handle=0x%04x rr=%d len=%d bytes=", all_vh[i], rr, rl);
            if (rr == 1) for (int j = 1; j < rl && j < 48; j++) printf("%02x", resp[j]);
            printf("\n"); fflush(stdout);
        }
    }
    if (g_is_controller) {
        int ser, gop = 0, gser = 0, gpaylen = 0, wr; unsigned char gpay[16];
        printf("PAD_HANDSHAKE start e1=0x%04x e2=0x%04x\n", pad_e1, pad_e2); fflush(stdout);
        ser = pad_send_raw(handle, pad_e1, 0x91, NULL, 0, NULL);
        wr = pad_wait_frame(handle, pad_e2, 0x19, ser, 3000, &gop, &gser, gpay, &gpaylen);
        printf("PAD_IDENT wr=%d\n", wr); fflush(stdout);
        unsigned char cappay[2] = {0x00, 0x01};
        ser = pad_send_raw(handle, pad_e1, 0xB0, cappay, 2, NULL);
        wr = pad_wait_frame(handle, pad_e2, 0x19, ser, 3000, &gop, &gser, gpay, &gpaylen);
        printf("PAD_CAP wr=%d\n", wr); fflush(stdout);
        unsigned char modepay[3] = {0x02, 0xDF, 0xAB};
        pad_send_raw(handle, pad_e1, 0x1D, modepay, 3, NULL);
        wr = pad_wait_frame(handle, pad_e2, -1, -1, 800, &gop, &gser, gpay, &gpaylen);
        printf("PAD_TESTMODE wr=%d\n", wr); fflush(stdout);
        usleep(500000);
        unsigned char testpay[6] = {0x05, 0xDF, 0xAB, 0x00, 0x06, 0x05};
        pad_send_raw(handle, pad_e1, 0x1D, testpay, 6, NULL);
        pad_handshake_done = 1;
        printf("PAD_HANDSHAKE fertig\n"); fflush(stdout);
    }
    int ufd = g_is_controller ? -1 : (g_is_keyboard ? uinput_kbd_setup() : uinput_mouse_setup());
    printf("UINPUT_GERAET fd=%d keyboard=%d\n", ufd, g_is_keyboard); fflush(stdout);
    printf("HID_LISTEN_START %ds - Maus bewegen/klicken!\n", hid_listen_secs); fflush(stdout);
    long ende = now_ms() + (long)hid_listen_secs * 1000L;
    long last_poll = 0;
    int prev_buttons = 0, nreports = 0;
    unsigned char prev_mod = 0; unsigned char prev_keys[32]; int prev_nkeys = 0;
    while (now_ms() < ende) {
        if (g_is_controller && pad_handshake_done && now_ms() - last_poll > 1000) {
            last_poll = now_ms();
            unsigned char testpay[6] = {0x05, 0xDF, 0xAB, 0x00, 0x06, 0x05};
            pad_send_raw(handle, pad_e1, 0x1D, testpay, 6, NULL);
        }
        unsigned char pl[2048]; int ty, pln, cd;
        if (!next_packet(500, &ty, pl, &pln, &cd)) continue;
        if (ty == 0x04 && cd == 0x05) { printf("HID_DISCONNECT_EVENT status=0x%02x handle=0x%04x reason=0x%02x\n", pl[0], pl[1] | (pl[2] << 8), pln >= 4 ? pl[3] : 0); fflush(stdout); break; }
        if (ty == 0x02 && pln >= 5) {
            int cid = pl[2] | (pl[3] << 8);
            int dl = pl[0] | (pl[1] << 8);
            if (cid == 0x0005) { handle_conn_param_update(cd & 0x0FFF, pl, pln); continue; }
            if (cid != 0x0004 || dl < 3) continue;
            int op = pl[4];
            if (op == 0x1B || op == 0x1D) {
                int vh = pl[5] | (pl[6] << 8);
                int vlen = dl - 3;
                unsigned char *val = pl + 7;
                if (!bt_quiet) {
                    printf("HID_REPORT op=0x%02x handle=0x%04x len=%d bytes=", op, vh, vlen);
                    for (int i = 0; i < vlen && i < (g_is_controller ? 64 : 24); i++) printf("%02x", val[i]);
                    printf("\n"); fflush(stdout);
                }
                if (op == 0x1D) { unsigned char conf[1] = {0x1E}; att_tx(handle, conf, 1); }
                if (g_is_controller && vh == pad_e2) {
                    int fop, fser, fpaylen; unsigned char fpay[16];
                    if (pad_parse(val, vlen, &fop, &fser, fpay, &fpaylen)) pad_print_frame(fop, fser, fpay, fpaylen);
                    else printf("PAD_FRAME_BAD listen len=%d\n", vlen);
                    fflush(stdout);
                }
                nreports++;
                int is_report = (vh == bootmouse_handle || vh == bootkbd_handle);
                for (int i = 0; i < nreport_handles; i++) if (vh == report_handles[i]) is_report = 1;
                if (g_is_keyboard && ufd >= 0 && is_report && vlen >= 3) {
                    int off = 0;
                    unsigned char mod = val[0];
                    unsigned char cur_keys[64]; int ncur = 0;
                    if (vh == bootkbd_handle) {
                        off = 0;
                    } else if (vlen >= 9) {
                        off = 1; /* Report-ID-Byte ueberspringen */
                    }
                    if (vlen - off >= 8 && vh == bootkbd_handle) {
                        mod = val[off];
                        for (int i = 0; i < 6; i++) if (val[off + 2 + i]) cur_keys[ncur++] = val[off + 2 + i];
                    } else if (vlen - off >= 8) {
                        mod = val[off];
                        for (int i = 0; i < 6; i++) if (val[off + 2 + i]) cur_keys[ncur++] = val[off + 2 + i];
                    } else {
                        /* NKRO-Bitmap: Modifier + Bitmap ab Byte 2 */
                        mod = val[off];
                        for (int i = off + 2; i < vlen && ncur < 64; i++)
                            for (int b = 0; b < 8; b++)
                                if (val[i] & (1 << b)) cur_keys[ncur++] = (unsigned char)((i - (off + 2)) * 8 + b + 4);
                    }
                    printf("HID_KBD_DECODE handle=0x%04x mod=0x%02x keys=", vh, mod);
                    for (int i = 0; i < ncur; i++) printf("%02x ", cur_keys[i]);
                    printf("\n"); fflush(stdout);
                    kbd_inject(ufd, prev_mod, prev_keys, prev_nkeys, mod, cur_keys, ncur);
                    prev_mod = mod;
                    memcpy(prev_keys, cur_keys, ncur);
                    prev_nkeys = ncur;
                }
                if (!g_is_keyboard && !g_is_controller && ufd >= 0 && is_report && vlen >= 3) {
                    int buttons, x, y, wheel;
                    if (vh != bootmouse_handle && vlen == 7) {
                        buttons = val[0];
                        x = (int16_t)(val[1] | (val[2] << 8));
                        y = (int16_t)(val[3] | (val[4] << 8));
                        wheel = (int8_t)val[5];
                    } else {
                        buttons = val[0];
                        x = (int8_t)val[1];
                        y = (int8_t)val[2];
                        wheel = vlen > 3 ? (int8_t)val[3] : 0;
                    }
                    printf("HID_DECODE handle=0x%04x buttons=%d x=%d y=%d wheel=%d\n", vh, buttons, x, y, wheel); fflush(stdout);
                    mouse_inject(ufd, prev_buttons, buttons, x, y, wheel);
                    prev_buttons = buttons;
                }
            } else if (op == 0x01) {
                printf("ATT_ERROR_UNERWARTET code=0x%02x\n", pln > 8 ? pl[8] : 0); fflush(stdout);
            }
        }
    }
    if (g_is_controller && pad_handshake_done) {
        unsigned char normpay[3] = {0x02, 0xDF, 0xAB};
        pad_send_raw(handle, pad_e1, 0x1E, normpay, 3, NULL);
        usleep(200000);
    }
    printf("HID_REPORTS_GESAMT=%d\n", nreports); fflush(stdout);
    if (ufd >= 0) { ioctl(ufd, UI_DEV_DESTROY); close(ufd); }
    return 0;
}

/* ---------- Vereinter Daemon: Maus + Tastatur gleichzeitig ---------- */
typedef struct {
    const char *name;
    const char *bondpath;
    int is_kbd;
    int handle;
    int connected;
    int ufd;
    unsigned char addr[6];
    int addr_type;
    int report_handles[8]; int nreport_handles;
    int boot_mouse, boot_kbd;
    int prev_buttons;
    unsigned char prev_mod; unsigned char prev_keys[32]; int prev_nkeys;
    long next_try;
} BtDev;
static BtDev *both_find(BtDev *devs, int n, int handle) {
    for (int i = 0; i < n; i++) if (devs[i].connected && devs[i].handle == handle) return &devs[i];
    return NULL;
}
static void both_drop(BtDev *d) {
    if (d->handle >= 0) {
        unsigned char dp[3] = {(unsigned char)(d->handle & 0xff), (unsigned char)(d->handle >> 8), 0x13};
        send_cmd(0x01, 0x0006, dp, 3, "DISCONNECT");
    }
    if (d->ufd >= 0) { ioctl(d->ufd, UI_DEV_DESTROY); close(d->ufd); d->ufd = -1; }
    d->connected = 0; d->handle = -1; d->next_try = now_ms() + 8000;
}
static void both_dispatch(BtDev *devs, int ndev, int ty, unsigned char *pl, int pln, int cd) {
    if (ty == 0x04 && cd == 0x05 && pln >= 4) {
        int h = pl[1] | (pl[2] << 8);
        BtDev *d = both_find(devs, ndev, h);
        if (d) {
            printf("BOTH_DISC name=%s handle=0x%04x reason=0x%02x\n", d->name, h, pl[3]); fflush(stdout);
            if (d->ufd >= 0) { ioctl(d->ufd, UI_DEV_DESTROY); close(d->ufd); d->ufd = -1; }
            d->connected = 0; d->handle = -1; d->next_try = now_ms() + 3000;
        }
        return;
    }
    if (ty != 0x02 || pln < 5) return;
    int conn = cd & 0x0FFF;
    BtDev *d = both_find(devs, ndev, conn);
    if (!d) return;
    int cid = pl[2] | (pl[3] << 8);
    int dl = pl[0] | (pl[1] << 8);
    if (cid == 0x0005) { handle_conn_param_update(conn, pl, pln); return; }
    if (cid != 0x0004 || dl < 3) return;
    int op = pl[4];
    if (op != 0x1B && op != 0x1D) return;
    int vh = pl[5] | (pl[6] << 8);
    int vlen = dl - 3;
    unsigned char *val = pl + 7;
    if (op == 0x1D) { unsigned char conf[1] = {0x1E}; att_tx(conn, conf, 1); }
    int is_report = (vh == d->boot_mouse || vh == d->boot_kbd);
    for (int i = 0; i < d->nreport_handles; i++) if (vh == d->report_handles[i]) is_report = 1;
    if (!is_report || d->ufd < 0 || vlen < 3) return;
    if (d->is_kbd) {
        int off = 0;
        unsigned char mod = val[0];
        unsigned char cur_keys[64]; int ncur = 0;
        if (vh == d->boot_kbd) off = 0;
        else if (vlen >= 9) off = 1;
        if (vlen - off >= 8) {
            mod = val[off];
            for (int i = 0; i < 6; i++) if (val[off + 2 + i]) cur_keys[ncur++] = val[off + 2 + i];
        } else {
            mod = val[off];
            for (int i = off + 2; i < vlen && ncur < 64; i++)
                for (int b = 0; b < 8; b++)
                    if (val[i] & (1 << b)) cur_keys[ncur++] = (unsigned char)((i - (off + 2)) * 8 + b + 4);
        }
        if (!bt_quiet) {
            printf("BOTH_KBD_DECODE mod=0x%02x keys=", mod);
            for (int i = 0; i < ncur; i++) printf("%02x ", cur_keys[i]);
            printf("\n"); fflush(stdout);
        }
        kbd_inject(d->ufd, d->prev_mod, d->prev_keys, d->prev_nkeys, mod, cur_keys, ncur);
        d->prev_mod = mod;
        memcpy(d->prev_keys, cur_keys, ncur);
        d->prev_nkeys = ncur;
    } else {
        int buttons, x, y, wheel;
        if (vh != d->boot_mouse && vlen == 7) {
            buttons = val[0];
            x = (int16_t)(val[1] | (val[2] << 8));
            y = (int16_t)(val[3] | (val[4] << 8));
            wheel = (int8_t)val[5];
        } else {
            buttons = val[0];
            x = (int8_t)val[1];
            y = (int8_t)val[2];
            wheel = vlen > 3 ? (int8_t)val[3] : 0;
        }
        if (!bt_quiet) printf("BOTH_MOUSE_DECODE buttons=%d x=%d y=%d wheel=%d\n", buttons, x, y, wheel), fflush(stdout);
        mouse_inject(d->ufd, d->prev_buttons, buttons, x, y, wheel);
        d->prev_buttons = buttons;
    }
}
static int both_scan_connect(BtDev *devs, int ndev, BtDev *d, int scan_ms) {
    unsigned char bond_addr[6]; int have_bond = 0;
    {
        FILE *bf = fopen(d->bondpath, "rb");
        if (bf) {
            unsigned char bh[16];
            if (fread(bh, 1, 15, bf) >= 15 && !memcmp(bh, "PIPBT001", 8)) { memcpy(bond_addr, bh + 9, 6); have_bond = 1; }
            fclose(bf);
        }
    }
    unsigned char sp[7] = {0x01, 0x10, 0x00, 0x10, 0x00, 0x00, 0x00};
    send_cmd(0x08, 0x000B, sp, 7, "LE_SET_SCAN_PARAMS");
    wait_cc(0x200B, 4000, NULL, NULL);
    unsigned char en[2] = {0x01, 0x00};
    send_cmd(0x08, 0x000C, en, 2, "LE_SCAN_ENABLE_ON");
    wait_cc(0x200C, 4000, NULL, NULL);
    unsigned char faddr[6]; int ftype = -1, found = 0;
    long end = now_ms() + scan_ms;
    while (now_ms() < end && !found) {
        unsigned char pl[2048]; int ty, pln, cd;
        if (!next_packet(500, &ty, pl, &pln, &cd)) continue;
        if (ty == 0x04 && cd == 0x3E && pln >= 10 && pl[0] == 0x02) {
            int ln = pl[10];
            unsigned char *data = pl + 11;
            if (ln > pln - 11) ln = pln - 11;
            char name[64] = "";
            for (int off = 0; off < ln;) {
                int flen = data[off];
                if (flen == 0 || off + 1 + flen > ln) break;
                int ftype2 = data[off + 1];
                unsigned char *fv = data + off + 2;
                int fvlen = flen - 1;
                if ((ftype2 == 0x09 || ftype2 == 0x08) && fvlen > 0) {
                    int c = fvlen < 63 ? fvlen : 63;
                    memcpy(name, fv, c); name[c] = 0;
                    for (int i = 0; i < c; i++) if ((unsigned char)name[i] < 32) name[i] = '?';
                }
                off += 1 + flen;
            }
            int evt = pl[2], atype = pl[3];
            int name_match = (name[0] && strstr(name, d->name));
            int addr_match = (have_bond && memcmp(pl + 4, bond_addr, 6) == 0);
            if ((name_match || addr_match) && (evt == 0 || evt == 1)) {
                memcpy(faddr, pl + 4, 6); ftype = atype; found = 1;
                printf("BOTH_FOUND name=%s evt=%d addrtype=%d per=%s\n", d->name, evt, atype, addr_match ? "bondaddr" : "name"); fflush(stdout);
            }
            continue;
        }
        both_dispatch(devs, ndev, ty, pl, pln, cd);
    }
    unsigned char dis[2] = {0x00, 0x00};
    send_cmd(0x08, 0x000C, dis, 2, "LE_SCAN_ENABLE_OFF");
    wait_cc(0x200C, 3000, NULL, NULL);
    if (!found) { printf("BOTH_NOTFOUND name=%s\n", d->name); fflush(stdout); return 0; }
    unsigned char cp[25];
    cp[0]=0x06; cp[1]=0x00; cp[2]=0x06; cp[3]=0x00; cp[4]=0x00;
    cp[5]=(unsigned char)ftype;
    memcpy(cp+6, faddr, 6);
    cp[12]=0x00;
    cp[13]=0x06; cp[14]=0x00; cp[15]=0x10; cp[16]=0x00;
    cp[17]=0x00; cp[18]=0x00; cp[19]=0x58; cp[20]=0x02;
    cp[21]=0x00; cp[22]=0x00; cp[23]=0x00; cp[24]=0x00;
    send_cmd(0x08, 0x000D, cp, 25, "LE_CREATE_CONNECTION");
    long endc = now_ms() + 15000;
    int handle = -1;
    while (now_ms() < endc && handle < 0) {
        unsigned char pl[2048]; int ty, pln, cd;
        if (!next_packet(500, &ty, pl, &pln, &cd)) continue;
        if (ty == 0x04 && cd == 0x3E && pln >= 4 && (pl[0] == 0x01 || pl[0] == 0x0A)) {
            if (pl[1] == 0) handle = pl[2] | (pl[3] << 8);
        } else {
            both_dispatch(devs, ndev, ty, pl, pln, cd);
        }
    }
    if (handle < 0) {
        printf("BOTH_CONN_TIMEOUT name=%s\n", d->name); fflush(stdout);
        send_cmd(0x08, 0x000E, NULL, 0, "LE_CREATE_CONN_CANCEL");
        return 0;
    }
    d->handle = handle; d->connected = 1;
    memcpy(d->addr, faddr, 6); d->addr_type = ftype;
    printf("BOTH_CONNECTED name=%s handle=0x%04x\n", d->name, handle); fflush(stdout);
    return 1;
}
static int both_dev_setup(BtDev *devs, int ndev, BtDev *d) {
    int handle = d->handle;
    unsigned char bond[67];
    FILE *f = fopen(d->bondpath, "rb");
    if (!f) { printf("BOTH_BOND_FEHLT %s\n", d->bondpath); fflush(stdout); both_drop(d); return 0; }
    int n = fread(bond, 1, 67, f); fclose(f);
    if (n < 67) { printf("BOTH_BOND_KURZ %s\n", d->bondpath); fflush(stdout); both_drop(d); return 0; }
    unsigned char ep[28];
    ep[0] = handle & 0xff; ep[1] = (handle >> 8) & 0xff;
    memcpy(ep + 2, bond + 33, 8);
    memcpy(ep + 10, bond + 31, 2);
    memcpy(ep + 12, bond + 15, 16);
    g_enc_change = 0;
    send_cmd(0x08, 0x0019, ep, 28, "LE_START_ENCRYPTION_LTK");
    wait_cc(0x2019, 6000, NULL, NULL);
    if (!g_enc_change) {
        long ende = now_ms() + 8000;
        while (now_ms() < ende && !g_enc_change) {
            unsigned char pl[2048]; int ty, pln, cd;
            if (!next_packet(500, &ty, pl, &pln, &cd)) continue;
            if (ty == 0x04 && cd == 0x08 && pln >= 4 && (pl[1] | (pl[2] << 8)) == handle) {
                g_enc_change = 1; g_enc_enabled = pl[3];
            } else if (ty == 0x04 && cd == 0x05 && pln >= 4 && (pl[1] | (pl[2] << 8)) == handle) {
                break;
            } else {
                both_dispatch(devs, ndev, ty, pl, pln, cd);
            }
        }
    }
    if (!g_enc_change) { printf("BOTH_ENC_TIMEOUT %s\n", d->name); fflush(stdout); both_drop(d); return 0; }
    printf("BOTH_ENC_OK %s\n", d->name); fflush(stdout);
    unsigned char resp[600]; int rl = 0, rr;
    {
        unsigned char mtu_req[3] = {0x02, 0xF7, 0x01};
        att_tx(handle, mtu_req, 3);
        rr = att_recv(0x03, resp, &rl, 8000);
        printf("BOTH_MTU %s rr=%d %s\n", d->name, rr, (rr == 1 && rl >= 3) ? "ok" : "fehler"); fflush(stdout);
    }
    int hid_start = 0, hid_end = 0, req_start = 1;
    for (int round = 0; round < 12; round++) {
        unsigned char req[7] = {0x10, (unsigned char)(req_start & 0xff), (unsigned char)(req_start >> 8), 0xFF, 0xFF, 0x00, 0x28};
        att_tx(handle, req, 7);
        rr = att_recv(0x11, resp, &rl, 8000);
        if (rr != 1) break;
        if (rl < 2) break;
        int dlen = resp[1];
        if (!dlen) break;
        int last_end = req_start;
        for (int off = 2; off + dlen <= rl; off += dlen) {
            int starth = resp[off] | (resp[off + 1] << 8);
            int endh = resp[off + 2] | (resp[off + 3] << 8);
            int uuid16 = (dlen >= 6) ? (resp[off + 4] | (resp[off + 5] << 8)) : -1;
            if (uuid16 == 0x1812) { hid_start = starth; hid_end = endh; }
            last_end = endh;
        }
        if (last_end >= 0xFFFF) break;
        req_start = last_end + 1;
    }
    if (!hid_start) { printf("BOTH_KEIN_HID %s\n", d->name); fflush(stdout); both_drop(d); return 0; }
    int reportmap_handle = 0, protocol_handle = 0;
    d->nreport_handles = 0; d->boot_mouse = 0; d->boot_kbd = 0;
    req_start = hid_start;
    for (int round = 0; round < 12; round++) {
        unsigned char req[7] = {0x08, (unsigned char)(req_start & 0xff), (unsigned char)(req_start >> 8),
                                (unsigned char)(hid_end & 0xff), (unsigned char)(hid_end >> 8), 0x03, 0x28};
        att_tx(handle, req, 7);
        rr = att_recv(0x09, resp, &rl, 8000);
        if (rr != 1) break;
        if (rl < 2) break;
        int dlen = resp[1];
        if (!dlen) break;
        int lastvh = req_start;
        for (int off = 2; off + dlen <= rl; off += dlen) {
            int declh = resp[off] | (resp[off + 1] << 8);
            int props = resp[off + 2];
            int vh = resp[off + 3] | (resp[off + 4] << 8);
            int u16 = (dlen >= 7) ? (resp[off + 5] | (resp[off + 6] << 8)) : -1;
            if (vh == 0 || declh == 0) break;
            (void)props;
            if (u16 == 0x2A4D) { if (d->nreport_handles < 8) d->report_handles[d->nreport_handles++] = vh; }
            else if (u16 == 0x2A33) d->boot_mouse = vh;
            else if (u16 == 0x2A32) d->boot_kbd = vh;
            else if (u16 == 0x2A4B) reportmap_handle = vh;
            else if (u16 == 0x2A4E) protocol_handle = vh;
            lastvh = declh;
        }
        if (lastvh >= hid_end) break;
        req_start = lastvh + 1;
    }
    printf("BOTH_CHARS %s bootmouse=0x%04x bootkbd=0x%04x reports=%d\n", d->name, d->boot_mouse, d->boot_kbd, d->nreport_handles);
    fflush(stdout);
    if (protocol_handle) {
        unsigned char bootmode = 0x00;
        rr = att_write(handle, protocol_handle, &bootmode, 1);
        printf("BOTH_PROTOCOL_BOOT %s rr=%d\n", d->name, rr); fflush(stdout);
    }
    if (reportmap_handle) {
        rr = att_read(handle, reportmap_handle, resp, &rl);
        printf("BOTH_REPORTMAP %s rr=%d len=%d\n", d->name, rr, rl); fflush(stdout);
    }
    if (!d->nreport_handles && !d->boot_mouse && !d->boot_kbd) { printf("BOTH_KEIN_REPORT %s\n", d->name); fflush(stdout); both_drop(d); return 0; }
    {
        unsigned char cccd[2] = {0x01, 0x00};
        if (d->is_kbd && d->boot_kbd) { rr = att_write(handle, d->boot_kbd + 1, cccd, 2); printf("BOTH_CCCD_BOOTKBD %s rr=%d\n", d->name, rr); }
        if (d->boot_mouse) { rr = att_write(handle, d->boot_mouse + 1, cccd, 2); printf("BOTH_CCCD_BOOT %s rr=%d\n", d->name, rr); }
        for (int i = 0; i < d->nreport_handles; i++) { rr = att_write(handle, d->report_handles[i] + 1, cccd, 2); printf("BOTH_CCCD_REPORT %s h=0x%04x rr=%d\n", d->name, d->report_handles[i] + 1, rr); }
        fflush(stdout);
    }
    d->ufd = d->is_kbd ? uinput_kbd_setup() : uinput_mouse_setup();
    if (d->ufd < 0) { printf("BOTH_UINPUT_FEHLER %s\n", d->name); fflush(stdout); both_drop(d); return 0; }
    d->prev_buttons = 0; d->prev_mod = 0; d->prev_nkeys = 0;
    printf("BOTH_DEV_OK name=%s handle=0x%04x ufd=%d\n", d->name, handle, d->ufd); fflush(stdout);
    return 1;
}
static int do_both(void) {
    bt_quiet = 1;
    BtDev devs[2];
    memset(devs, 0, sizeof(devs));
    devs[0].name = "Mouse"; devs[0].bondpath = "/etc/pipbt/mouse.bond"; devs[0].is_kbd = 0; devs[0].handle = -1; devs[0].ufd = -1;
    devs[1].name = "Keyboard"; devs[1].bondpath = "/etc/pipbt/keyboard.bond"; devs[1].is_kbd = 1; devs[1].handle = -1; devs[1].ufd = -1;
    printf("BOTH_START vereinter Daemon Maus+Tastatur\n"); fflush(stdout);
    for (int i = 0; i < 2; i++) {
        BtDev *d = &devs[i];
        if (both_scan_connect(devs, 2, d, 20000) && both_dev_setup(devs, 2, d)) {
            d->next_try = 0;
        } else {
            d->connected = 0; d->handle = -1; d->next_try = now_ms() + 8000;
            printf("BOTH_INITIAL_FAIL name=%s retry spaeter\n", d->name); fflush(stdout);
        }
    }
    printf("BOTH_RUN mouse=%d kbd=%d\n", devs[0].connected, devs[1].connected); fflush(stdout);
    while (1) {
        for (int i = 0; i < 2; i++) {
            BtDev *d = &devs[i];
            if (!d->connected && now_ms() >= d->next_try) {
                printf("BOTH_RETRY name=%s\n", d->name); fflush(stdout);
                if (!(both_scan_connect(devs, 2, d, 10000) && both_dev_setup(devs, 2, d))) {
                    d->connected = 0; d->handle = -1; d->next_try = now_ms() + 8000;
                    printf("BOTH_RETRY_FAIL %s\n", d->name); fflush(stdout);
                }
            }
        }
        unsigned char pl[2048]; int ty, pln, cd;
        if (!next_packet(500, &ty, pl, &pln, &cd)) continue;
        both_dispatch(devs, 2, ty, pl, pln, cd);
    }
    return 0;
}
int main(int argc, char **argv) {
    int att_mode = (argc > 1 && strcmp(argv[1], "att") == 0);
    int hid_mode = (argc > 1 && strcmp(argv[1], "hid") == 0);
    if (hid_mode && argc > 2) { hid_listen_secs = atoi(argv[2]); if (hid_listen_secs > 600) bt_quiet = 1; }
    int hidkbd_mode = (argc > 1 && strcmp(argv[1], "hidkbd") == 0);
    if (hidkbd_mode) { target_sub = "Keyboard"; g_is_keyboard = 1; }
    int pairkbd_mode = (argc > 1 && strcmp(argv[1], "pairkbd") == 0);
    if (pairkbd_mode) { target_sub = "Keyboard"; }
    int pairpad_mode = (argc > 1 && strcmp(argv[1], "pairpad") == 0);
    int hidpad_mode = (argc > 1 && strcmp(argv[1], "hidpad") == 0);
    int pad_mode = (argc > 1 && strcmp(argv[1], "pad") == 0);
    int padraw_mode = (argc > 1 && strcmp(argv[1], "padraw") == 0);
    int both_mode = (argc > 1 && strcmp(argv[1], "both") == 0);
    if (pairpad_mode || hidpad_mode || pad_mode || padraw_mode) { target_sub = "Update"; g_is_controller = 1; }
    if (padraw_mode) g_padraw = 1;
    if (hidpad_mode && argc > 2) { hid_listen_secs = atoi(argv[2]); }
    if (pad_mode && argc > 2) { hid_listen_secs = atoi(argv[2]); }
    if (padraw_mode && argc > 2) { hid_listen_secs = atoi(argv[2]); }
    if (hidkbd_mode && argc > 2) { hid_listen_secs = atoi(argv[2]); if (hid_listen_secs > 600) bt_quiet = 1; }
    int pair_mode = pairkbd_mode || pairpad_mode || pad_mode || (argc > 1 && strcmp(argv[1], "pair") == 0);
    int connect_mode = hidkbd_mode || hid_mode || hidpad_mode || padraw_mode || att_mode || pair_mode || (argc > 1 && strcmp(argv[1], "connect") == 0);
    int scan = connect_mode || (argc > 1 && strcmp(argv[1], "scan") == 0);
    fd = open("/dev/stpbt", O_RDWR | O_NONBLOCK);
    if (fd < 0) { printf("OPEN_FEHLER /dev/stpbt errno=%d\n", errno); return 1; }
    printf("BT_OPEN_OK PROBE2 scan=%d\nBY PIP - more than Open Source... FREE <3\n", scan); fflush(stdout);
    unsigned char dummy[2048]; int type, plen, code;
    {
        long drain_end = now_ms() + 2000;
        while (now_ms() < drain_end && next_packet(200, &type, dummy, &plen, &code)) { /* Start-Reste leeren (max 2s) */ }
        printf("DRAIN_FERTIG buflen_rest=%d\n", buflen); fflush(stdout);
    }

    send_cmd(0x03, 0x0003, NULL, 0, "RESET");
    wait_cc(0x0003, 6000, NULL, NULL);

    send_cmd(0x04, 0x0001, NULL, 0, "VERSION");
    wait_cc(0x1001, 6000, NULL, NULL);

    send_cmd(0x04, 0x0009, NULL, 0, "BDADDR");
    {
        unsigned char out[32]; int outl = 0;
        int st = wait_cc(0x1009, 6000, out, &outl);
        printf("BDADDR_STATUS=0x%02x BYTES=%d (Adresse nicht ausgegeben)\n", st, outl); fflush(stdout);
        if (outl >= 7) { memcpy(our_addr, out + 1, 6); have_our_addr = 1; }
    }

    if (scan) {
        /* Classic Inquiry (Opcode 0x0401, LAP 9e8b33, Len 8, Num 0) */
        unsigned char inq[5] = {0x33, 0x8B, 0x9E, 0x08, 0x00};
        unsigned char pkt[16];
        pkt[0] = 0x01; pkt[1] = 0x01; pkt[2] = 0x04; pkt[3] = 5;
        memcpy(pkt + 4, inq, 5);
        printf("SEND INQUIRY (10s)\n"); fflush(stdout);
        send_raw(pkt, 9);
        long end = now_ms() + 12000;
        int found = 0;
        unsigned char first_addr[6]; unsigned char first_clock[2]; int have_first = 0;
        while (now_ms() < end) {
            unsigned char pl[2048]; int ty, pln, cd;
            if (next_packet(500, &ty, pl, &pln, &cd)) {
                if (ty == 0x04 && cd == 0x02) {
                    int n = pln ? pl[0] : 0;
                    found += n;
                    printf("INQUIRY_RESULT num=%d bytes=%d\n", n, pln);
                    if (n >= 1 && pln >= 13) {
                        if (!have_first) {
                            memcpy(first_addr, pl + 1, 6);
                            memcpy(first_clock, pl + 10, 2);
                            have_first = 1;
                        }
                        printf("  GERAET cod=%02x%02x%02x\n", pl[7], pl[8], pl[9]);
                    }
                    fflush(stdout);
                } else if (ty == 0x04 && cd == 0x01) {
                    printf("INQUIRY_COMPLETE\n"); fflush(stdout);
                } else if (ty == 0x04 && cd == 0x0F) {
                    printf("CMD_STATUS len=%d\n", pln); fflush(stdout);
                }
            }
        }
        printf("INQUIRY_GERAETE_GESAMT=%d\n", found); fflush(stdout);
        send_cmd(0x01, 0x0002, NULL, 0, "INQUIRY_CANCEL");
        if (have_first) {
            /* Remote Name Request: Opcode 0x0419, Addr(6) Mode(1) Clock(2) */
            unsigned char rp[9];
            memcpy(rp, first_addr, 6); rp[6] = 0x01; memcpy(rp + 7, first_clock, 2);
            send_cmd(0x01, 0x0019, rp, 9, "REMOTE_NAME_REQUEST");
            long end2 = now_ms() + 8000;
            while (now_ms() < end2) {
                unsigned char pl[2048]; int ty, pln, cd;
                if (next_packet(500, &ty, pl, &pln, &cd)) {
                    if (ty == 0x04 && cd == 0x07 && pln >= 8) {
                        char name[249];
                        int nl = pln - 8; if (nl > 248) nl = 248;
                        memcpy(name, pl + 8, nl); name[nl] = 0;
                        for (int i = 0; i < nl; i++) if ((unsigned char)name[i] < 32) name[i] = '?';
                        printf("REMOTE_NAME status=0x%02x name=%s\n", pl[0], name); fflush(stdout);
                        break;
                    } else if (ty == 0x04 && cd == 0x0F) {
                        printf("NAME_CMD_STATUS len=%d\n", pln); fflush(stdout);
                    }
                }
            }
        }
        /* LE-Support pruefen: Read Local Supported Features (0x2003) */
        send_cmd(0x08, 0x0003, NULL, 0, "LE_READ_FEATURES");
        wait_cc(0x2003, 4000, NULL, NULL);

        /* LE Legacy Scan: Params (0x200B) = Type(1) Interval(2) Window(2)
           OwnAddr(1) Filter(1). Enable (0x200C) = Enable(1) FilterDup(1). */
        unsigned char sp[7] = {0x01, 0x10, 0x00, 0x10, 0x00, 0x00, 0x00};
        send_cmd(0x08, 0x000B, sp, 7, "LE_SET_SCAN_PARAMS");
        wait_cc(0x200B, 4000, NULL, NULL);
        unsigned char en[2] = {0x01, 0x00};
        send_cmd(0x08, 0x000C, en, 2, "LE_SCAN_ENABLE_ON");
        wait_cc(0x200C, 4000, NULL, NULL);
        end = now_ms() + 12000;
        int adv = 0;
        unsigned char mouse_addr[6]; int mouse_type = -1; int mouse_found = 0; /* Zielgeraet generisch */
        unsigned char target_addr[6]; int have_target = 0;
        /* Dedup-Tabelle nach Adresse (Adresse selbst wird nie ausgegeben) */
        static unsigned char seen_addr[64][6];
        static char seen_name[64][64];
        static unsigned short seen_app[64];
        static unsigned char seen_uuid[64][16];
        static int seen_n = 0;
        while (now_ms() < end) {
            unsigned char pl[2048]; int ty, pln, cd;
            if (next_packet(500, &ty, pl, &pln, &cd)) {
                if (ty == 0x04 && cd == 0x3E && pln >= 10 && pl[0] == 0x02) {
                    adv++;
                    /* Legacy-Report (MTK-Dispatch mit Extra-Byte):
                       [sub][evt][addrtype][addr6][extra][len][data][rssi] */
                    int ln = pl[10];
                    unsigned char *data = pl + 11;
                    if (ln > pln - 11) ln = pln - 11;
                    char name[64] = "";
                    unsigned short appearance = 0;
                    unsigned char uuids[16]; int nuid = 0;
                    for (int off = 0; off < ln;) {
                        int flen = data[off];
                        if (flen == 0 || off + 1 + flen > ln) break;
                        int ftype = data[off + 1];
                        unsigned char *fv = data + off + 2;
                        int fvlen = flen - 1;
                        if ((ftype == 0x09 || ftype == 0x08) && fvlen > 0) {
                            int c = fvlen < 63 ? fvlen : 63;
                            memcpy(name, fv, c); name[c] = 0;
                            for (int i = 0; i < c; i++) if ((unsigned char)name[i] < 32) name[i] = '?';
                        } else if (ftype == 0x19 && fvlen >= 2) {
                            appearance = fv[0] | (fv[1] << 8);
                        } else if ((ftype == 0x03 || ftype == 0x02) && nuid < 16) {
                            for (int i = 0; i + 1 < fvlen && nuid < 16; i += 2) uuids[nuid++] = fv[i];
                        }
                        off += 1 + flen;
                    }
                    unsigned char *addr = pl + 4;
                    int evt_type = pl[2];
                    int addr_type = pl[3];
                    int name_match = (name[0] && strstr(name, target_sub));
                    if (name_match) { memcpy(target_addr, addr, 6); have_target = 1; }
                    if ((evt_type == 0 || evt_type == 1) &&
                        (name_match || (have_target && memcmp(addr, target_addr, 6) == 0))) {
                        memcpy(mouse_addr, addr, 6);
                        mouse_type = addr_type;
                        mouse_found = 1;
                        printf("TARGET_LAYOUT pln=%d evt=%d addrtype=%d p10=%02x p11=%02x p12=%02x\n",
                               pln, evt_type, addr_type, pl[10], pl[11], pl[12]);
                        fflush(stdout);
                    }
                    int idx = -1;
                    for (int i = 0; i < seen_n; i++) if (memcmp(seen_addr[i], addr, 6) == 0) { idx = i; break; }
                    if (idx < 0 && seen_n < 64) {
                        idx = seen_n++;
                        memcpy(seen_addr[idx], addr, 6);
                    }
                    if (idx >= 0 && (name[0] || appearance)) {
                        int neu = (name[0] && strcmp(seen_name[idx], name) != 0) ||
                                  (appearance && seen_app[idx] != appearance);
                        if (name[0]) { strncpy(seen_name[idx], name, 63); seen_name[idx][63] = 0; }
                        if (appearance) seen_app[idx] = appearance;
                        if (neu) {
                            printf("LE_GERAET name=%s appearance=0x%04x uuid16=", seen_name[idx], seen_app[idx]);
                            for (int i = 0; i < nuid; i++) printf("%02x ", uuids[i]);
                            printf("\n"); fflush(stdout);
                        }
                    }
                }
            }
            if (connect_mode && mouse_found) break;
        }
        printf("LE_ADV_GESAMT=%d EINZIGARTIG=%d\n", adv, seen_n); fflush(stdout);
        for (int i = 0; i < seen_n; i++) {
            if (seen_name[i][0] || seen_app[i])
                printf("LE_SUMMARY name=%s appearance=0x%04x\n", seen_name[i], seen_app[i]);
        }
        fflush(stdout);
        unsigned char dis[2] = {0x00, 0x00};
        send_cmd(0x08, 0x000C, dis, 2, "LE_SCAN_ENABLE_OFF");
        wait_cc(0x200C, 3000, NULL, NULL);
        if (connect_mode) {
            if (!mouse_found) {
                printf("CONNECT_ABBRUCH keine Maus im Scan\n"); fflush(stdout);
            } else {
                unsigned char cp[25];
                cp[0]=0x06; cp[1]=0x00; cp[2]=0x06; cp[3]=0x00; cp[4]=0x00;
                cp[5]=mouse_type;
                memcpy(cp+6, mouse_addr, 6);
                cp[12]=0x00;
                cp[13]=0x06; cp[14]=0x00; cp[15]=0x10; cp[16]=0x00;
                cp[17]=0x00; cp[18]=0x00; cp[19]=0x58; cp[20]=0x02;
                cp[21]=0x00; cp[22]=0x00; cp[23]=0x00; cp[24]=0x00;
                send_cmd(0x08, 0x000D, cp, 25, "LE_CREATE_CONNECTION");
                long endc = now_ms() + 15000;
                int handle = -1;
                while (now_ms() < endc && handle < 0) {
                    unsigned char pl[2048]; int ty, pln, cd;
                    if (next_packet(500, &ty, pl, &pln, &cd)) {
                        if (ty == 0x04 && cd == 0x3E && pln >= 4 && (pl[0] == 0x01 || pl[0] == 0x0A)) {
                            printf("LE_CONN_COMPLETE sub=0x%02x status=0x%02x handle=0x%04x b4=0x%02x b5=0x%02x\n", pl[0], pl[1], pl[2] | (pl[3] << 8), pln > 4 ? pl[4] : 0, pln > 5 ? pl[5] : 0);
                            fflush(stdout);
                            if (pl[1] == 0) handle = pl[2] | (pl[3] << 8);
                        } else if (ty == 0x04 && cd == 0x0F) {
                            printf("LE_CONN_CMD_STATUS len=%d bytes=%02x %02x %02x %02x\n", pln, pl[0], pl[1], pl[2], pl[3]); fflush(stdout);
                        } else if (ty == 0x04) {
                            printf("LE_CONN_EV code=0x%02x len=%d sub=%02x b1=%02x b2=%02x b3=%02x\n", cd, pln, pl[0], pl[1], pl[2], pl[3]); fflush(stdout);
                        }
                    }
                }
                if (handle >= 0 && pair_mode) {
                    int pr = do_pairing(handle, mouse_type, mouse_addr, pairkbd_mode ? 0x04 : 0x03, pairkbd_mode ? 0x03 : 0x01, pairkbd_mode ? 1 : 0);
                    printf("PAIRING_ERGEBNIS=%d\n", pr); fflush(stdout);
                }
                if (handle >= 0 && (hid_mode || hidkbd_mode || hidpad_mode || padraw_mode || (pad_mode && g_already_encrypted))) {
                    if (padraw_mode) g_already_encrypted = 1;
                    int hr = do_hid(handle);
                    printf("HID_ERGEBNIS=%d\n", hr); fflush(stdout);
                }
                if (handle >= 0 && att_mode) {
                    unsigned char att[3] = {0x02, 0xF7, 0x01};
                    printf("SEND ATT_EXCHANGE_MTU cid=0x0004 bytes=02f701\n"); fflush(stdout);
                    send_l2cap(handle, 0x0004, att, 3);
                    long enda = now_ms() + 10000;
                    while (now_ms() < enda) {
                        unsigned char pl[2048]; int ty, pln, cd;
                        if (!next_packet(500, &ty, pl, &pln, &cd)) continue;
                        if (ty == 0x02 && pln >= 4) {
                            int cid2 = pl[2] | (pl[3] << 8);
                            int dl2 = pl[0] | (pl[1] << 8);
                            printf("ACL_RX cid=0x%04x len=%d data=", cid2, dl2);
                            for (int i = 0; i < dl2 && i < 24 && 4 + i < pln; i++) printf("%02x", pl[4 + i]);
                            printf("\n"); fflush(stdout);
                            if (cid2 == 0x0004) break;
                        } else if (ty == 0x04) {
                            printf("EV_WAEHREND_ATT code=0x%02x len=%d\n", cd, pln); fflush(stdout);
                        }
                    }
                }
                if (handle >= 0) {
                    printf("CONNECT_OK handle=0x%04x - trenne gleich\n", handle); fflush(stdout);
                    unsigned char dp[3] = {(unsigned char)(handle & 0xff), (unsigned char)(handle >> 8), 0x13};
                    send_cmd(0x01, 0x0006, dp, 3, "DISCONNECT");
                    long endd = now_ms() + 6000;
                    while (now_ms() < endd) {
                        unsigned char pl[2048]; int ty, pln, cd;
                        if (next_packet(500, &ty, pl, &pln, &cd)) {
                            if (ty == 0x04 && cd == 0x05 && pln >= 3) {
                                printf("DISCONNECTED status=0x%02x handle=0x%04x reason=0x%02x\n", pl[0], pl[1] | (pl[2] << 8), pl[3]); fflush(stdout);
                                break;
                            }
                        }
                    }
                } else {
                    printf("CONNECT_TIMEOUT keine Verbindung\n"); fflush(stdout);
                    send_cmd(0x08, 0x000E, NULL, 0, "LE_CREATE_CONN_CANCEL");
                }
            }
        }
    }

    if (both_mode) {
        int br = do_both();
        printf("BOTH_ERGEBNIS=%d\n", br); fflush(stdout);
    }
    close(fd);
    printf("HCI_PROBE_FERTIG\n");
    return 0;
}
