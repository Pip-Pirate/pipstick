# Pip-Linux-SBC (PipStick) — README

**BY PIP — more than Open Source... FREE <3**

Eigenes Embedded-Linux (Initramfs, Vendor-Kernel 4.4) für den
Fire-TV-Stick `mantis` (MT8695). Kein CheipOS-Port: Cheips Guide
(`PORT-WITH-CLAUDE.md`) ist nur Methode/Lehrer — ein Teil pro Boot,
Logs lesen, Rettungsweg immer bereithalten.

Roadmap-Stand (eine Zeile je Punkt): siehe „Stand auf einen Blick“
in `cheip-os-mantis-port.md`. Dieses README enthält das **Wie**
zu den erledigten Punkten. Keine Zugangsdaten, keine Schlüssel,
keine Seriennummern in dieser Datei oder im Chat.

## 1. Rettungsweg: Preloader-Flash vom Pi

- Werkzeug ist `mtkclient` (Alpine-Build 2.1.3, `/tmp/mtk-alpine`)
  mit dem System-Python des Pi; unter `sudo` fehlt sonst das
  `pyusb`-Modul aus dem Pi-User-site-packages — es wird deshalb in
  die Staging-Umgebung kopiert. `Cryptodome` liegt im System.
- Genau **ein** Schreiber läuft; alte Halteprozesse vorher beenden.
- Stick bleibt per USB am Pi, HDMI am TV. Geflasht wird im
  Preloader-Fenster des Bootloops bzw. nach kurzem Abziehen.
- Danach sitzt der Stick im Preloader — ein Stromzyklus startet
  das neue System. Nachweis: Write 100 %, Sektormeldung, Readback.

## 2. Boot-Image im Splice-Verfahren

Standard-`mkbootimg` bootet auf diesem LK nicht. Bewährt:

- 1024 Byte MTK-Vorheader behalten, Android-Header bei Offset 1024,
  Kernel ab Offset 2048, `pagesize = 2048`.
- Nur die Ramdisk-Sektion tauschen, `ramdisk_size` im Header führen.
- ID (20 Byte bei Header+576) als Factory-SHA1:
  `SHA1(kernel || LE32(kernel_size) || ramdisk || LE32(ramdisk_size) || LE32(0))`.
- Ramdisk ist `newc`-cpio (Einträge ohne `./`), gzip-9.
- Eine Änderung pro Boot; Backup der Original-Boot-Images liegt
  extern und wird nie angetastet.

## 3. TV-Bild (Framebuffer)

- Anzeige nur per `mmap` auf `/dev/fb0` in die **unsichtbare** Seite
  schreiben, dann zweimal `FBIOPAN_DISPLAY` (erster Aufruf ist der
  Dummy des Treibers, zweiter ist scharf).
- Direktes `dd` auf `/dev/fb0` kippt den Treiber — verboten.
- Unser PIP-LINUX-SBC-Banner ist gepinnt und wird niemals verändert.

## 4. Shell-Kanäle

- USB-Gadget (configfs, Android-Sequenz mit `b.1`, `MaxPower 500`,
  auf UDC warten): RNDIS `usb0` (Stick `192.168.42.2/24` statisch,
  Host `.1` — am Pi als feste NetworkManager-Route `pipstick-host`
  hinterlegt, sonst entfernt der NM die manuelle Adresse wieder).
- Shell per `nc` auf Port 2323 (BusyBox-`nc -lk -e /bin/sh`):
  blinde Shell ohne Prompt. Serienkanal `ttyGS0` hängt beim Öffnen.
- BusyBox-Applets fehlen teils als `/bin`-Links (`grep`, `sha256sum`,
  `mount`/`umount`, `basename` u.a.) — dann `busybox <applet>` nutzen.
- **Offene Härtung:** Die Shell lauscht ohne Authentifizierung;
  vor mobilem Einsatz nur über USB binden oder tokenisieren.

## 5. WLAN fest aus dem Cache

- Module+Firmware (MT7668) stecken in der Ramdisk; `wlan0` entsteht
  beim Laden von `prealloc` dann `wlan` (Reihenfolge wie im LOS).
- Supplicant ist *nicht* in der Ramdisk (hielt diese sonst auf
  ~9,3 MB und der Boot scheiterte). Binaries+Libs (Debian-armhf)
  liegen stattdessen persistent auf der Cache-Partition:
  `/mnt/cache/wpa/` (Loader-Aufruf wie die WPA-Binaries es brauchen,
  Start per `setsid` im Hintergrund; `-B`-Daemonstart steigt aus).
- Konfiguration liegt blind als `/mnt/cache/wpa-active.conf` (600)
  auf dem Cache — nie im Image, nie im Chat anzeigen.
- Das Boot-Skript erzeugt eine Runtime-Conf mit passendem
  `ctrl_interface=/mnt/cache/wpa/ctrl`, pollt `COMPLETED` und
  holt DHCP per `udhcpc`-Skript.
- **Mount-Race** (wichtigster Stolperstein): Beim Frühboot kann
  `/dev/mmcblk0p12` fehlen, obwohl sysfs die Partition schon
  sieht — devtmpfs verpasst spät registrierte eMMC-Knoten
  manchmal. Gegenmittel: beim Mounten auf den Knoten warten und
  `mdev -s` nachziehen; der WLAN-Hook läuft als Warteboot und
  wiederholt Mount+Start bis ~5 min.
- Ergebnis: Nach jedem Boot meldet sich der Stick per DHCP selbst
  im WLAN (Beispiel-Lease `.153`), Shell auch über WLAN-IP.

## 6. CEC (Fernbedienung über HDMI)

Kernel hat den vollen MTK-CEC-Stack eingebaut (`/dev/hdmitx`,
sysfs `hdmitx`, debugfs `hdmitx`); es gibt **kein** `/dev/cec*`
und keine CEC-Eingabe im Kernel — Android machte das früher über
die HAL (`hdmi_cec.mt8695.so`, `/dev/hdmitx`-IOCTLs mit Typ `'H'`):

| Zweck | IOCTL (komplett) |
|---|---|
| SETLA (Adresse sets) | `0xc0084813` (nr19, size8, Struct {1, LA, 0, phys16, 0}) |
| GET_CECCMD (empfangen) | `0xc01c4814` (nr20, size28) |
| SET_CECCMD (senden) | `0xc0284815` (nr21, size40) |
| CEC_ENABLE | `0xc0044816` (nr22, Wert 1) |
| GET_CECADDR | `0xc0044817` (nr23, size4: phys16 + LA) |
| GET_CECSTS | `0xc008481d` (nr29, size8) |

- Empfangs-Struct (28 B): Byte0 = Framelänge, Byte8 = Header
  (Initiator<<4 | Ziel), Byte9 = Opcode, ab Byte10 Operanden.
  `GET_CECCMD` liefert Erfolg auch ohne neue Frame (letzter
  Puffer bleibt stehen) — im Daemon gegen den Vorgängerpuffer
  deduplizieren und nur `0x44`/`0x45` (User Control Pressed/
  Released) weiterverarbeiten.
- Sende-Struct (40 B, aus HAL `sendActiveSource`/`sendImageViewOn`
  nachgebaut): +0 u32 Opcode, +4 Quelle-LA, +5 Ziel-LA,
  +6 u16 Opcode, +8 Operand0, +24 u32 Operandenanzahl.
  Erst `<Image View On>` (0x04, an TV-LA 0) und `<Active Source>`
  (0x82, Broadcast, 2 Operanden) senden — danach leitet der TV
  Fernbedienungs-Tasten an uns weiter. Vorher: keine `0x44`-Frames.
- Tasten-Mapping (LOS, 27.11. bestätigt):
  `0x00` OK, `0x01` Hoch, `0x02` Runter, `0x03` Links,
  `0x04` Rechts, `0x0d` Zurück. Released (`0x45`) trägt keinen
  Key — letzten gedrückten Key im Daemon merken und loslassen.
- Unser Daemon (cache-resident, `setsid` aus `wlan-connect.sh`)
  aktiviert CEC, setzt LA 4, sendet ImageViewOn+ActiveSource,
  erzeugt ein `uinput`-Gerät `pip-cec-remote` (EV_KEY:
  ENTER 28, UP 103, DOWN 108, LEFT 105, RIGHT 106, BACK 158)
  und injiziert Press/Release. Debug-Logs für CEC im Kernel
  per sysfs `hdmi_debug_normal` mit `dbglevel:0x7fff` scharf.
- Der Zeiger der Magic Remote läuft **nicht** über CEC
  (BLE-Vendor-Report an den TV) — eigenes BT-Thema (s. u.).

## 7. Bluetooth — Raw-HCI-Userspace-Stack, HID gelöst

- `btmtksdio.ko` lädt sauber: EEPROM-Werte, XTAL, Sleep-Abgleich,
  **ROM-Patch-Download erfolgreich**, Woble-Setting geladen.
- Treiber meldet Sysfs-Klasse `BT_chrdev` (`stpbt` Major 242,
  `stpbtfwlog` Major 241). `/dev`-Knoten fehlen wie die
  eMMC-Knoten (devtmpfs-Lücke); per `mknod` oder `mdev`-Config
  nachziehen. Für die Rootfs gehört das in `udev`/`mdev`-Regeln.
- Gelöst **ohne BlueZ und ohne vhci**: eigener Userspace-Stack
  spricht rohes HCI-H4 über `/dev/stpbt` (Legacy LE Scan
  `0x200B/0x200C`; Extended Scan liefert auf dieser Firmware
  Unknown Command `0x01`). Entscheidende Pairing-Fixes:
  ACL-PB-Flag `0x00` mit korrekter Gesamtlänge,
  `HCI_LE_Start_Encryption (0x2019)` mit exakt 28 Parametern,
  SMP-`s1(tk, SRand, MRand)` für den Initiator.
- Ergebnis: Maus + Tastatur gepairt, verschlüsselt und gebondet
  (`mouse.bond`/`keyboard.bond`, 67 Byte, Mode 600). Der
  vereinte `pipbt-daemon` hält beide Verbindungen gleichzeitig
  (ein Reader-Loop, Demultiplexing über die Connection_Handle,
  serialisierte Scan-/Connect-Versuche, Supervision 6000 ms,
  L2CAP-Parameter-Update CID `0x0005` beantwortet) und gibt
  sie als uinput-Geräte `PipBT-Mouse` und `PipBT-Kbd` weiter.
  Details: `PIPLINUX-SBC-AKTUELL.md`, Code: `publication/btprobe.c`.

## 8. Stolpersteine (Kurzfassung)

- 20-Minuten-Wachhund im Init: nach 1200 s `goto-recovery`
  (BCB in Misc setzen, TWRP). Zur Laufzeit per No-op-Skript
  entschärfbar (nächster Boot stellt den Schutz wieder her).
- Strom: Lange/flaky Versorgungen (Powerbank) machen Boots und
  Funk unzuverlässig — feste Versorgung für Flash- und
  Mount-sensible Phasen nutzen.
- Host-Seite Pi: `usb0`-Adresse nur als NM-Profil (`pipstick-host`)
  setzen, manuelles `ip addr add` überlebt kein Re-Enumerieren.
- Cache-Mount nie als gegeben annehmen (s. WLAN-Punkt 5).

## 9. Nächste Schritte

Siehe Roadmap-Block in `cheip-os-mantis-port.md` (eine Zeile je
Punkt). Erledigt sind inzwischen Rootfs (Debian armhf, SysV-Init
wegen Kernel 4.4, `switch_root`), TV-Oberfläche (TUXgui) und
Bluetooth-HID über Raw-HCI. Offen bleiben: Mount-Race
Langzeitbeobachtung (Warteboot+`mdev`), Gadget-Naming ohne
Google, Shell-Härtung (kein unauthentifizierter Root-Port im
WLAN), Audio (A2DP/HFP) sowie Mauszeiger-Glätte-Polish.
