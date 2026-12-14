#!/usr/bin/env python3
"""v23 Flash aus der Netz-Shell (dd-Methode, bewiesen an v21/v22).
Sicherheits-Gates: Abbruch vor dd bei SHA-Mismatch auf dem Stick,
Abbruch vor Reboot bei dd-Fehler oder Readback-Mismatch.
Laeuft auf dem Pi, Stick per RNDIS 192.168.42.2, Shell TCP 2323.
"""
import socket, hashlib, subprocess, sys, time

IMG = "/tmp/boot-splice-custom-v26.img"
HOST = "192.168.42.2"
MARK = "FLASHMARKER"

def log(*a):
    print(*a, flush=True)

def sha256_file(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()

local_sha = sha256_file(IMG)
log("LOCAL_SHA", local_sha)

subprocess.run(["sudo", "-n", "ip", "addr", "add", "192.168.42.1/24", "dev", "usb0"],
               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
log("warte auf Stick .2 ...")
deadline = time.time() + 90
up = False
while time.time() < deadline:
    rc = subprocess.run(["ping", "-c", "1", "-W", "2", HOST],
                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode
    if rc == 0:
        up = True
        break
    time.sleep(2)
if not up:
    log("ABBRUCH: Stick .2 nicht erreichbar")
    sys.exit(2)
log("Stick antwortet")

class Shell:
    def __init__(self):
        self.s = socket.create_connection((HOST, 2323), timeout=10)
        self.buf = b""
    def run(self, cmd, timeout=60):
        m = MARK + str(int(time.time() * 1000) % 100000000)
        self.s.sendall((cmd + f"\n echo {m}\n").encode())
        self.s.settimeout(timeout)
        out = b""
        end = time.time() + timeout
        while m.encode() not in out and time.time() < end:
            try:
                chunk = self.s.recv(65536)
            except socket.timeout:
                break
            if not chunk:
                break
            out += chunk
        return out.decode(errors="ignore").replace(m, "").strip()
    def close(self):
        try: self.s.close()
        except Exception: pass

sh = Shell()

# 1) 20-min-Timer zur Laufzeit entschaerfen (No-op, Reboot stellt Schutz wieder her)
r = sh.run(r"printf '#!/bin/sh\nexit 0\n' > /bin/goto-recovery; chmod +x /bin/goto-recovery; /bin/goto-recovery; echo NOOP_RC_$?")
log("TIMER", r)
if "NOOP_RC_0" not in r:
    log("ABBRUCH: Timer-Disarm fehlgeschlagen")
    sys.exit(3)

# 2) Empfaenger auf dem Stick starten
r = sh.run("rm -f /tmp/v23.img; nc -lk -p 2324 > /tmp/v23.img & echo RXOK")
log("RX", r)

# 3) Image uebertragen
t = socket.create_connection((HOST, 2324), timeout=10)
with open(IMG, "rb") as f:
    while True:
        chunk = f.read(262144)
        if not chunk:
            break
        t.sendall(chunk)
t.shutdown(socket.SHUT_WR)
t.close()
log("TRANSFER_FERTIG")
time.sleep(3)

# 4) SHA auf dem Stick pruefen - Gate vor dd
r = sh.run("busybox sha256sum /tmp/v23.img", timeout=120)
log("STICK_SHA", r)
if local_sha not in r:
    log("ABBRUCH: SHA-Mismatch auf Stick, KEIN dd")
    sys.exit(4)
log("SHA_OK")

# 5) Boot-Partitions-Knoten sicherstellen + dd
r = sh.run("[ -e /dev/mmcblk0p4 ] || mknod /dev/mmcblk0p4 b 179 4; ls -l /dev/mmcblk0p4")
log("P4", r)
r = sh.run("dd if=/tmp/v23.img of=/dev/mmcblk0p4 bs=2048 conv=fsync; echo DD_RC_$?", timeout=180)
log("DD", r)
if "DD_RC_0" not in r:
    log("ABBRUCH: dd fehlgeschlagen, KEIN Reboot")
    sys.exit(5)

r = sh.run("sync; dd if=/dev/mmcblk0p4 bs=2048 count=4580 2>/dev/null | busybox sha256sum", timeout=180)
log("READBACK", r)
if local_sha not in r:
    log("ABBRUCH: Readback-Mismatch, KEIN Reboot")
    sys.exit(6)
log("READBACK_OK")

# 6) Reboot in v23
try:
    r = sh.run("sync; busybox reboot -f; echo REBOOT_SENT", timeout=15)
    log("REBOOT", r)
except Exception as e:
    log("REBOOT_VERBINDUNG_WEG (erwartet)", e)
sh.close()
log("FLASH_FERTIG")
