# Pip-Linux-SBC / PipSticK — aktueller Stand

Aktualisiert: 14.12.2026 (nach dem Abschluss der Bluetooth-Pairing-Arbeit mit Gemini im Export vom 14.12.2026)

Diese Datei ersetzt ältere Zwischenstände, insbesondere:
- `publication/reddit-post.md` (dortige BT-Zwischenstände sind durch den Abschnitt „Bluetooth — gelöst“ unten ersetzt)
- `legacy-los/natives-linux-mantis.md` (Recherche vom 11.12.2026, vor dem nativen Debian-Boot)
- `legacy-los/bluetooth-stick-offen.md` (LineageOS-/Bluedroid-Historie vom 26.11.–11.12.2026)

## Gerät und System

- Fire TV Stick 4K (1. Gen), AFTMM / `mantis`, MediaTek MT8695, 32-bit (`armeabi-v7a`/`armv7l`), ca. 1,3 GB RAM, 8 GB eMMC.
- Handelsmodell **E9L29Y** (Fire TV Stick 4K, 1. Gen, 2018) ist als Zielhardware bestätigt (Community-Rückmeldung 14.12.2026). Andere Sticks/Cubes (z. B. 4K Max, Cube 2, Stick 2) sind eigene Ports und nicht unterstützt.
- Projektname: **Pip-Linux-SBC**, Rufname: **PipStick** / **PipSticK**.
- Natives **Debian 12 (bookworm, armhf)** auf der `userdata`-Partition, kein Chroot.
- Boot: Stock-LK-Bootloader + gespleißtes Boot-Image (1024-Byte-Preheader, Android-Header bei Offset 1024, PageSize 2048), Vendor-Kernel **4.4.120+** unverändert, eigenes Initramfs (`publication/init-v26`), dann `switch_root`.
- Init: SysVinit statt systemd.

## Was läuft

- Nativer Boot zur Debian-Shell in ca. 20 Sekunden.
- WLAN Station Mode mit DHCP (`wpa_supplicant` + BusyBox `udhcpc`), SSH nur mit Key.
- Anzeige: 1920×1080 Framebuffer über `mtkfb`, doppelt gepuffert per `FBIOPAN_DISPLAY`; eigene TUXgui/Terminal in C (`publication/tuxgui.sh`, `publication/pipgui.c`).
- Eingabe über HDMI-CEC: Vendor-IOCTLs über `/dev/hdmitx` → `uinput`-Tastatur; die TV-Fernbedienung navigiert die GUI.
- USB-CDC/RNDIS-Recovery-Gadget: serielle Konsole + Root-Shell über USB, auch wenn das Rootfs defekt ist.

## Bluetooth — gelöst (raw HCI Userspace-Stack)

Kein BlueZ und kein vhci: Der Stack läuft als eigener Userspace-Code über rohes HCI-H4 auf `/dev/stpbt` mit dem Vendor-Treiber `btmtksdio`.

Die vier entscheidenden Fixes für erfolgreiches Pairing:

1. ACL-PB-Flag muss `0x00` sein (erster Fragment-Start), nicht `0x20`; zusammen mit korrekter Gesamtlänge (ACL-Länge + 5 Header-Bytes) statt des früheren Truncated-Length-Bugs.
2. `HCI_LE_Start_Encryption (0x2019)` braucht exakt **28 Parameter-Bytes** (Handle 2 + Random 8 + EDIV 2 + LTK/STK 16). 34 Bytes ergeben Status `0x12` (Geminis „Off-by-six“).
3. SMP-s1-Reihenfolge für den Initiator nach Linux-Logik: `smp_s1(tk, SRand, MRand)` bzw. in unserer Benennung `smp_s1(tk, rrnd, prnd)`.
4. `wait_cc` behandelt Command Status (`0x0F`) als Antwort auf `0x2019` und merkt sich das folgende Encryption-Change-Event (`0x08`); begrenzter Start-Drain (2 s) und Verwerfen übergroßer ACLs (>2048).

Ergebnis der Kette: `PAIRING_RESP` → `CONFIRM_R` → `CONFIRM_VERIFY_OK` → `LE_Start_Encryption` → Command Status `0x00` → Encryption Change `enabled=0x01` → LTK-/Key-Distribution → Bonds gespeichert (67 Byte, Mode 600: `mouse.bond`, `keyboard.bond`).

### Maus

- „BT5.2 Mouse“, NoIO → Just Works.
- Reports auf Handle `0x19`, 7 Byte: `[buttons][X int16 LE][Y int16 LE][wheel int8][pad]`.
- Live decodiert und als uinput-Device **PipBT-Mouse** injiziert.

### Tastatur

- „Lab31 - Keyboard“, KeyboardOnly im Pairing-Response auf NoIO → Just Works-Fallback.
- Reports im Boot-Keyboard-Format auf Handle `0x0d`, 8 Byte: `[modifier][reserved][6 usages]`; sie fließen über die Report-CCCDs, weil der Boot-Keyboard-CCCD mit ATT-Fehler `0x01` antwortet.
- Als uinput-Device **PipBT-Kbd** injiziert, inklusive Shift-Ebenen, RightAlt/AltGr, deutschem QWERTZ, Pfeiltasten 79–82 und Usage 100 für `< > |`.

### Gemeinsamer Daemon

- Ein Prozess / ein Reader-Loop auf `/dev/stpbt`, Demultiplexing über die unteren 12 Bit der Connection_Handle in getrennte Zustandsautomaten pro Gerät.
- Serialisierte Verbindungsversuche: kurze passive Scan-Fenster, gezieltes `LE_Create_Connection` auf das zuerst werbende Bond-Gerät; Supervision Timeout 6000 ms.
- L2CAP Connection Parameter Update (CID `0x0005`) wird mit `0x13` / Result `0x0000` beantwortet.
- Live verifiziert: Maus und Tastatur gleichzeitig verbunden und verschlüsselt (Tastatur Handle `0x0200`, Maus Handle `0x0201`), Tippen im Framebuffer-Terminal während Mausbewegung.
- Persistenter Start über `pipbt-daemon.sh` / `rc.local`, Reconnect mit gespeicherten LTKs nach Wake/Reboot.

Firmware-Hinweise: Nur Legacy LE Scan (`0x200B`/`0x200C`); Extended Scan (`0x2041`/`0x2042`) liefert auf dieser Firmware Unknown Command `0x01`. Das Firmware-Log `/dev/stpbtfwlog` war in den erfolgreichen Läufen leer (0 Byte).

## Noch offen

- Audio (A2DP/HFP) — der Stack ist bisher LE/HID only.
- 3D.
- Feinschliff der Mauszeiger-Glätte in der GUI.

## Quellen im Bestand

- `publication/reddit-post.md` (aktualisiert auf diesen Stand)
- `publication/os-release.txt`
- `publication/btprobe.c`, `publication/pipbt-daemon.sh`, `publication/cec_reader.c`, `publication/cec-start.sh`
- Exporte in `01_Exports/` (insbesondere 14.12.2026, Gemini-Austausch zum BT-Pairing)
