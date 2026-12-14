#!/usr/bin/env python3
"""v23 Cache-Provisionierung: WPA-Payload + Config blind auf /mnt/cache.
Laeuft auf dem Pi. Config-Inhalt wird nie angezeigt, nur Groesse+Hash.
Gates: Abbruch bei Hash-Mismatch (Tar/Config) oder fehlendem Supplicant.
Danach: wlan-connect.sh aus Cache starten (Test ohne Reboot) und Status pollen.
"""
import socket, hashlib, subprocess, sys, time, re

TAR = "/tmp/wpa-cache-payload.tar.gz"
CONF_LOCAL = "/tmp/wlan-netz.conf"
HOST = "192.168.42.2"
MARK = "PROVMARKER"

def log(*a):
    print(*a, flush=True)

def sha256_file(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()

tar_sha = sha256_file(TAR)
conf_sha = sha256_file(CONF_LOCAL)
log("TAR_SHA", tar_sha)
log("CONF_SHA", conf_sha)

subprocess.run(["sudo", "-n", "ip", "addr", "add", "192.168.42.1/24", "dev", "usb0"],
               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
deadline = time.time() + 60
up = False
while time.time() < deadline:
    if subprocess.run(["ping", "-c", "1", "-W", "2", HOST],
                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0:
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
    def run(self, cmd, timeout=90):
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

def transfer(local_path, remote_cmd):
    t = socket.create_connection((HOST, 2324), timeout=10)
    with open(local_path, "rb") as f:
        while True:
            chunk = f.read(262144)
            if not chunk:
                break
            t.sendall(chunk)
    t.shutdown(socket.SHUT_WR)
    t.close()

sh = Shell()

r = sh.run(r"printf '#!/bin/sh\nexit 0\n' > /bin/goto-recovery; chmod +x /bin/goto-recovery; /bin/goto-recovery; echo NOOP_RC_$?")
log("TIMER", r)
if "NOOP_RC_0" not in r:
    log("ABBRUCH: Timer-Disarm fehlgeschlagen")
    sys.exit(3)

# 1) Payload-Tar auf Stick
r = sh.run("rm -f /tmp/wpa.tar.gz; nc -lk -p 2324 > /tmp/wpa.tar.gz & echo RXOK")
log("RX_TAR", r)
transfer(TAR, None)
log("TAR_TRANSFER_FERTIG")
time.sleep(3)
r = sh.run("busybox sha256sum /tmp/wpa.tar.gz; ls -l /tmp/wpa.tar.gz", timeout=120)
log("STICK_TAR", r)
if tar_sha not in r:
    log("ABBRUCH: Tar-SHA-Mismatch auf Stick")
    sys.exit(4)
log("TAR_SHA_OK")

# 2) Entpacken nach /mnt/cache/wpa
r = sh.run("mkdir -p /mnt/cache/wpa; (tar -xzf /tmp/wpa.tar.gz -C /mnt/cache/wpa || busybox tar -xzf /tmp/wpa.tar.gz -C /mnt/cache/wpa); echo TAR_RC_$?; ls -l /mnt/cache/wpa/bin 2>&1", timeout=120)
log("EXTRACT", r)
if "TAR_RC_0" not in r or "wpa_supplicant" not in r:
    log("ABBRUCH: Entpacken/Supplicant fehlt")
    sys.exit(5)
r = sh.run("busybox chmod +x /mnt/cache/wpa/wlan-connect.sh /mnt/cache/wpa/wpa_cli.sh; ls -l /mnt/cache/wpa/wlan-connect.sh /mnt/cache/wpa/wpa_cli.sh")
log("CHMOD", r)

# 3) Config blind auf Cache uebertragen (nur Hash/Groesse anzeigen)
r = sh.run("nc -lk -p 2324 > /mnt/cache/wpa-active.conf & echo RXOK")
log("RX_CONF", r)
transfer(CONF_LOCAL, None)
log("CONF_TRANSFER_FERTIG")
time.sleep(2)
r = sh.run("busybox chmod 600 /mnt/cache/wpa-active.conf; ls -l /mnt/cache/wpa-active.conf; busybox sha256sum /mnt/cache/wpa-active.conf", timeout=60)
log("STICK_CONF", r)
if conf_sha not in r:
    log("ABBRUCH: Config-SHA-Mismatch auf Stick, kein Start")
    sys.exit(6)
log("CONF_SHA_OK")

# 4) Connect aus Cache starten und pollen (ohne Reboot)
r = sh.run("setsid /mnt/cache/wpa/wlan-connect.sh >/tmp/wlan-connect.log 2>&1 </dev/null & echo CONNECT_STARTED")
log("CONNECT", r)
wlan_ip = None
for wait in (20, 30, 40):
    time.sleep(wait)
    r1 = sh.run("cat /tmp/wlan-connect.log 2>/dev/null; busybox tail -5 /tmp/wpa-boot.log 2>/dev/null", timeout=30)
    r2 = sh.run("/mnt/cache/wpa/wpa_cli.sh -i wlan0 status 2>/dev/null | busybox grep -E 'wpa_state|ip_address'", timeout=30)
    r3 = sh.run("ip addr show wlan0 2>/dev/null | busybox grep inet", timeout=30)
    log("POLL_LOG", r1)
    log("POLL_STATE", r2)
    log("POLL_IP", r3)
    m = re.search(r"inet (\d+\.\d+\.\d+\.\d+)", r3)
    if m:
        wlan_ip = m.group(1)
        if "COMPLETED" in r2:
            break
log("WLAN_IP", wlan_ip)
if wlan_ip:
    rc = subprocess.run(["ping", "-c", "2", "-W", "2", wlan_ip],
                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode
    log("PING_WLAN_IP_RC", rc)
sh.close()
log("PROVISION_FERTIG")
