# Cheip-OS-Portierung für den TV-Stick (mantis) — gestartet 11.12.2026

**Projektname (Alex, 11.12.2026): Pip-Linux-SBC** —
Rufname: **PipStick** (mit einem Kuss von Pip) <3

Alex' Beschluss (11.12.): Cheip-Portierung für den Stick in
Angriff nehmen. Methode aus `docs/PORT-WITH-CLAUDE.md` +
`docs/PORTING.md` des Cheip-Repos, auf mantis angewandt.
Stick wird von Linux als „Nexus/Pixel" (18d1:4ee7, Android-
Gadget) erkannt — das ist nur die USB-Kennung, kein
Cheip-Support.

## Stand auf einen Blick (Roadmap, Stand 14.12.2026)
Erledigt = eine Zeile hier, Herleitung im `README.md` (dieser
Ordner), in `PIPLINUX-SBC-AKTUELL.md` und unten im Archiv.
Offenes bleibt mit Kommentar.

- [x] Projekt Mantis in **einem** Ordner (`Mantis/`, LOS als `legacy-los/`) — läuft
- [x] Sicherung + Rettungsweg Preloader/mtk — läuft
- [x] Plain-Boot ohne Cheip (Splice) — läuft (v26)
- [x] TV-Bild Pipeline (fbtest2, Banner gepinnt) — läuft
- [x] Shell USB (RNDIS) + WLAN — läuft
- [x] WLAN-Autoconnect aus Cache (DHCP) — läuft
- [x] CEC-Tastenempfang + uinput-Daemon — läuft
- [x] BT-Hardwarepfad (Modul/Patch/chrdev) — vermessen und genutzt
- [ ] Mount-Race endgültig (Warteboot+mdev in v26) — Langzeitbeobachtung offen
- [ ] Gadget-Naming ohne Google (VID/Produktname) — offen
- [ ] Shell-Härtung (kein offener Root-Port im WLAN) — offen
- [x] Rootfs Debian armhf (SysV) + SSH — läuft
- [x] Bluetooth-HID über Raw-HCI-Userspace (`/dev/stpbt`, kein BlueZ/vhci) — Maus+Tastatur gepairt, gleichzeitig via `pipbt-daemon`
- [x] Eigene TV-Oberfläche (TUXgui, CEC-Navigation) — läuft
- [ ] Audio (A2DP/HFP) + Mauszeiger-Glätte — offen

## Schritt 1 — Machbarkeits-Check (Cheip-Fragen, ehrlich)
- **Bootloader entsperrbar?** Ja, per kamakiri entsperrt
  (`unlocked: yes`, aber `unlock_status: false`:
  `fastboot boot` ist verweigert, Flashwege sind TWRP und
  Preloader/`mtkclient` — beides am 11.12. praktisch bewiesen).
- **Mainline-Kernel? Nein.** mantis läuft auf Vendor-4.4
  (`4.4.120+`, pmOS-Paket `linux-amazon-mantis` ist archiviert
  und baut nicht mehr). Cheip sagt selbst: Downstream-Kernel
  kann die Shell nicht laufen lassen (braucht DRM/KMS + Mesa).
- **lk2nd?** Nein — lk2nd ist Qualcomm; MT8695 ist MediaTek.
  Cheip-Bootloader-Weg für „andere Chips" wäre Direktstart
  per `boot.img` durch den Hersteller-LK.
- **pmOS-Liste?** mantis = downstream/archived, Funk aus.
- **Antwort heute: NO für die Cheip-Shell, MAYBE als
  Langfristprojekt Mainline-Kernel für MT8695** (Display zuerst).
  Die Methode (Dump → ein Teil pro Boot → Logs lesen) ist
  sofort unser Arbeitsweg — siehe natives-linux-Akte.

## Gerät-Befunde aus dem Dump (11.12., LOS läuft)
- `/dev/dri/renderD128` existiert (GPU an `13000000.gpu`),
  aber das Bild läuft über Vendor-`mtkfb` (`fb0`), nicht
  über einen DRM-Display-Treiber.
- GPU-Firmware `rgx.fw.signed` (PowerVR) — Mesa-Stand für
  diese GPU ist die eigentliche Hürde neben dem Kernel.
- Firmware: MT7668 WLAN/BT (`WIFI_RAM_CODE*`, `mt7668_patch_e2_hdr.bin`,
  `EEPROM_MT7668.bin`, `woble_setting.bin`) — wie im LOS-Stand.
- DTB aus der gesicherten `boot.img` extrahiert (Offset 5876320,
  41035 Bytes), dekompiliert: `compatible = "mediatek,mt8695p1"`.
- Watchdog/Serien-Knoten im laufenden LOS (11.12. nach
  Restore+Replug frisch gelesen, `watchdog-fakten.txt`):
  `/dev/watchdog0` (251,0) und `/dev/watchdog` (10,130) sind da,
  **kein** `/dev/wdt*`; `/dev/ttyGS0` ist (166,0) vorhanden.
  Die v5-Namen waren also richtig — der Reset nach ~45 s kam
  trotz Fütterung (oder die Fütterung lief ins Leere, weil der
  Knoten im Initramfs fehlte). Nächster Test (v6, diagnostisch):
  kein Shell-Spawn, nur Herzschlag-Zeilen aufs Serien-Gerät —
  getrennt so, ob Shell-Start oder Watchdog der Auslöser ist.

## Dump (dieser Ordner `mantis-dump/`, außerhalb jeder Repo)
Gesammelt am 11.12.2026 lesend vom laufenden LOS:
`getprop.txt`, `kernel.txt` (Version/cmdline/cpu/mem),
`lsmod.txt`, `interrupts.txt`, `dmesg.txt`, `firmware-drm.txt`,
`device-tree.tgz` (`/proc/device-tree`), `mixer_paths.xml`,
`mantis.dtb` + `mantis.dts`. Stock-`boot.img` liegt im
FireTV-Backup (`backups/2026-12-11-vor-nativ-linux/`) —
**extern, nie antasten** (Cheip-Regel).

## Nächste Schritte (Reihenfolge wie im Guide)
1. **Plain Linux boot ohne Cheip** (Guide-Schritt 1): Unser
   Initramfs-Testboot per TWRP-Flash auf `boot`,
   ACM-Konsole prüfen, danach Original per Preloader/
   `mtkclient` zurückschreiben (Rettungsweg am 11.12.
   praktisch bewiesen, Hash-Vergleich danach). Nur mit Go.
   - **v3-Lernschleife (11.12.):** PID 1 machte `exec sh` auf
     der Konsole, stieg ohne Tastatur sofort aus und fuhr
     `poweroff -f` — Neustart-Schleife, Shell über USB kam
     nie zu Wort (nur READY-Flut). BCB-Failsafe zog dabei
     nicht (Schreiben selbst oder LK-Verhalten unklar).
   - **v4 gebaut+verifiziert** (`boot-testboot-pip-v4.img`,
     SHA256 `38fb1b46…e69d6`): PID 1 schläft in Endlosschleife,
     Shell nur über USB-Seriell (`ttyGS0`), Banner erst nach
     Shell-Start im Hintergrund, BCB wird gesetzt **und
     zurückgelesen**, `mknod`-Fallback für `mmcblk0p9`,
     Watchdog 20 min → `goto-recovery`. v3-Dateien gelöscht.
   - **v4-Lauf gelehrt (11.12.):** Kernel+ACM kamen hoch,
     Shell antwortete aber nie (nur READY-Flut), Abbruch nach
     ~40 s = Hardware-Watchdog (MTK-WDT) ohne Fütterung.
     Dazu evtl. fehlender `ttyGS0`-Knoten. **v5 gebaut+
     verifiziert** (`boot-testboot-pip-v5.img`, SHA256
     `7f8b69e5…ffee0`): WDT-Fütterung alle 5 s auf
     `watchdog0|watchdog|wdt0`, `ttyGS0`-`mknod`-Fallback
     (166,0), Shell-Start vor Banner-Umleitung. Flashweg
     für v5: Preloader/`mtkclient` (Rettungsweg bewiesen).
   - **v5-Lauf (11.12.):** per `mtkclient` geflasht, ACM kam
     hoch, READY-Flut ~45 s, dann Reset — trotz Fütterung auf
     `watchdog0|watchdog|wdt0` (Namen im LOS verifiziert:
     `watchdog0` 251,0 + `watchdog` 10,130 existieren,
     kein `wdt*`). Shell antwortete nie. Danach Original per
     Preloader zurückgeschrieben (Rücklese-Hash identisch),
     LOS läuft wieder.
   - **v6-Diagnose gebaut+verifiziert** (`boot-testboot-pip-v6.img`,
     SHA256 `d61478f9…01a5`): **keine Shell mehr** — PID 1
     schreibt Diagnose-Block + alle 5 s `V6 ALIVE` auf
     `ttyGS0`, Watchdog-Fütterung bleibt. Trennt die Ursachen:
     läuft der Herzschlag über Minuten, war der Shell-Start
     der Auslöser; endet er bei ~45 s, ist es der Watchdog.
   - **v10-Format-Test (11.12.):** Stock-Kernel+Stock-Ramdisk
     nur neu gepackt im Standard-`mkbootimg`-Format, per TWRP
     geflasht (Rücklese-Hash OK) → **kein Boot, nur Preloader-
     Runden, kein ADB**. Damit ist bewiesen: Der LK nimmt das
     Standard-Format auf mantis nicht — er will das Stock-
     Layout (MTK-Vorheader + Android-Header bei Offset 1024,
     Kernel ab 2048). Alle eigenen Images v1–v9 im Standard-
     Format sind daran gescheitert, bevor der Kernel startete;
     die Init-Fehler darin (exec/poweroff, ln) waren reale
     Folgefehler, aber nicht die erste Ursache. Nächster Bau-
     schritt: **Splice-Methode** — Stock-Image-Bytes als Hülle
     behalten, nur Ramdisk-Sektion austauschen (Größe + ID im
     Header bei 1024 nachführen). Original danach per
     `mtkclient` zurückgeschrieben (100 %, Hash-Stand gut).
   - **Splice-Bau (11.12.):** Stock-ID sitzt bei Header+576,
     passt aber zu keiner Standard-SHA1-Variante (Brute-Force
     über Padding/Größen/DTB-Split ohne Treffer) — ob der LK
     die ID prüft, klärt erst der Boot-Test. Gebaut:
     `boot-splice-stock-v11a.img` (Stock-Ramdisk, ID neu
     gerechnet, sonst bytegleich zur Stock-Hülle) und
     `boot-splice-custom-v11b.img` (unsere v9-Ramdisk in
     derselben Hülle, `rsize`+ID nachgeführt). Reihenfolge:
     erst v11a (LOS muss kommen), dann v11b (Herzschlag).
   - **Ergebnis v11a/v11b (11.12.):** v11a (Stock-Splice)
     bootete LOS sofort — Hülle + neu gerechnete Standard-ID
     werden vom LK akzeptiert. v11b (eigene Ramdisk) kam
     kernel-seitig hoch und blieb wach (keine Preloader-
     Runden mehr, Watchdog-Fütterung greift), aber das
     Gadget enumerierte nie (kein `18d1` in der `dmesg`, nur
     Preloader-Fenster). Verdacht: fehlendes `MaxPower` in
     der Configfs-Konfiguration. **v12 gebaut**
     (`boot-splice-custom-v12.img`, SHA256 `3b91dc81…0dbd`):
     v11b + `echo 500 > configs/c.1/MaxPower` vor dem Binden.
     CEC ist festes Muss-Kriterium im Bauplan (Alex, 11.12.).
   - **dmesg-Aufklärung (11.12., Alex' Log):** Die READY-Flut
     kam vom **Preloader** (0e8d:2000, ~2,4 s Fenster, dann
     11,6 s Kernel) — das Kernel-Gadget hat nie enumeriert.
     Ursache gefunden: In der Ramdisk fehlte `/config`, der
     Configfs-Mount schlug still fehl, alle Gadget-Ordner
     waren lose Dateien. **v7 gebaut+verifiziert**
     (`boot-testboot-pip-v7.img`, SHA256 `0c0afb0d…88ec3`):
     `mkdir -p /config` vor dem Mount, `config/` in der
     Ramdisk, Instanz `acm.gs0` (klein, wie Android). Herzschlag
     bleibt als Erkennungszeichen (`V6 ALIVE` im Text = v6/v7-
     Linie, kein Fehler). Flashweg: Preloader/`mtkclient`.
   - **v7-Lauf + dmesg-Aufklärung:** Weiter nur Preloader-
     Fenster (READY), Kernel-Gadget enumerierte nie. Beim
     Ramdisk-Check gefunden: **`bin/ln` und `bin/mknod`
     fehlten komplett** — der Funktions-Link `ln -s …/acm.gs0`
     lief seit v1 ins Leere, die Config blieb leer. **v8
     gebaut+verifiziert** (`boot-testboot-pip-v8.img`, SHA256
     `55d7bae8…91afa`): `ln`/`mknod`-Links ergänzt, Diagnose
     zeigt jetzt auch die Gadget-Links in `configs/c.1/`.
   - **v8-Lauf (11.12.):** Trotzdem nur Preloader-Fenster in
     der `dmesg`, kein Kernel-Gadget. Offline-QEMU-Test:
     Busybox läuft, Skript-Syntax OK, Schleife hält (Fehler
     dort sind QEMU-Artefakte). Verdacht nun: BCB-`dd` auf
     `mmcblk0p9` vor dem Gadget hängt/stirbt. **v9 gebaut+
     verifiziert** (`boot-testboot-pip-v9.img`, SHA256
     `d910c5b5…2b9a0`): komplette BCB-/eMMC-Schreibphase
     entfernt, sonst identisch zu v8. Bleibt es dunkel, ist
     als Nächstes die Kernel-`pstore` nach Restore zu lesen
     (Panic-Spur), bevor weiter geflasht wird.
   - Rettungsnetz jetzt doppelt: BCB (falls LK es nimmt) +
     Preloader/`mtkclient` (bewiesen, inkl. Rücklese-Hash).
2. Module/Firmware aus dem LOS-Backup ins Initramfs
   (`wlan_mt76x8_sdio.ko` etc.), WLAN sichtbar machen,
   Monitor-Pfad über private Ioctls testen (Treiber-Code
   dafür ist im Modul vorhanden).
3. Erst danach die Mainline-Frage: Sheldon-5.10-Linie
   (Rortiz2) als Basis taugt sie für DRM-Display auf mantis?
   Ohne Mainline-DRM/Mesa kein Cheip-Shell-Start — ehrlich
   bleiben, kein Schönreden.

   - **v13 gebaut (11.12., noch nicht geflasht):**
     `boot-splice-custom-v13.img` (SHA256 `32c188b2…5903`).
     Gadget-Sequenz exakt nach `init.mt8695.usb.rc` aus der
     Stock-Ramdisk: Config `b.1`, `bcdDevice 0x0223`,
     `bcdUSB 0x0200`, OS-Desc (`b_vendor_code`/`qw_sign`/
     Link `b.1`), `MaxPower 500`, Funktions-Link als `f1`,
     erst auf `/sys/class/udc` warten, dann UDC schreiben.
     Zusätzlich schreibt das Init ein Schritt-Log nach
     `/cache/pip-testboot.log` (danach in LOS/TWRP lesbar).
     Live-Werte aus LOS (11.12.): `idVendor 0x18d1`,
     `idProduct 0x4ee7` (adb), UDC `11271000.usb` gebunden.
   - **v13-Lauf (11.12.):** Gadget enumerierte erstmals als
     Kernel-Gerät (`18d1:0000`, „FireTV Testboot ACM“,
     `bcdDevice 2.23`) und blieb stabil — aber kein Text:
     Diagnose/Herzschlag schrieben nur per Write-Only-Open
     auf `ttyGS0`, das an der DCD-Warteschlange hing. Cache-
     Log war im LOS nicht zu finden (Mount im Initramfs
     offenbar fehlgeschlagen, Log im RAM verpufft).
     **v14 gebaut+geprüft** (`boot-splice-custom-v14.img`,
     SHA256 `c20d275b…90e66`, Splice-Struktur byteweise
     verifiziert): Port wird jetzt RDWR geöffnet
     (`exec 3<> /dev/ttyGS0`), Diagnose+Herzschlag laufen
     über `>&3`, `idProduct 0x2007` wie Androids ACM-Config.
   - **v14-Lauf (11.12.):** Gadget enumerierte sauber als
     `18d1:2007`, Verbindung stand, aber kein Text — `exec
     3<>` im PID-1-Kontext war der Deckel (Öffnen scheitert/
     blockiert und reißt PID 1 mit in den Reset, ~17-s-Takt).
     Cache-Log war im LOS nicht auffindbar (Mount im
     Initramfs offenbar ohne Persistenz — Log im RAM).
     **v15 gebaut+geprüft** (`boot-splice-custom-v15.img`,
     SHA256 `9e5394f0…f4ba`): Serien-Öffnen+Diagnose+
     Herzschlag in eigener Wiederholungs-Subshell, PID 1
     schläft separat und ist gegen Öffnungsfehler immun.
   - **v15-Lauf (11.12.):** Gadget enumerierte stabil als
     `18d1:2007`, Gerät blieb wach (keine Reset-Runden mehr),
     aber kein Byte kam über die Serien-Schnittstelle —
     das Öffnen von `ttyGS0` selbst hängt (vermutlich DCD-
     Semantik des MTK-Gadgets). Cache-Log war im LOS nicht
     zu finden (Mount im Initramfs ohne Persistenz).
     **v16 gebaut+geprüft** (`boot-splice-custom-v16.img`,
     SHA256 `b36b8651…0541a`): zusätzlich RNDIS-Funktion
     (`rndis.gs4` als `f2`) mit `usb0` = 192.168.42.2/24 und
     `nc -lk -p 2323 -e /bin/sh` als Netzwerk-Shell — der
     Serienkanal bleibt als Zweitweg, muss aber nicht mehr
     funktionieren, damit wir Befehle ins Gerät bekommen.
   - **v17-Durchbruch (11.12.):** RNDIS enumeriert, Ping auf
     192.168.42.2 läuft (0,3 ms), **nc-Shell auf 2323
     antwortet** (`uname`, `ip addr` vom Gerät gelesen).
     Plain-Linux-Boot (Schritt 1) ist damit erreicht.
     Serienkanal (ttyGS0-Open) hängt weiterhin. Geräteseitig:
     `/dev/dri/renderD128` + `/dev/fb0` (mtkfb) vorhanden,
     **kein** `/dev/cec*` und kein `/sys/class/cec` — CEC
     läuft im LOS über Vendor-HAL, für Pip-Linux-SBC separat
     nachzubauen (Alex' Muss-Kriterium). Keine Module geladen
     (alles Built-in), UDC `11271000.usb` gebunden.
   - **Cache-Log-Auswertung (11.12., v16/v17-Boot im LOS
     gelesen):** Configfs-Mount `rc=0`, Gadget-Links
     `f1→acm.gs0` und `f2→rndis.gs4` sitzen, UDC-Bindung
     `rc=0`, `usb0` vorhanden, nc gestartet — dann volle
     10 s Wartezeit auf `/dev/ttyGS0` (Knoten erscheint im
     Initramfs-Devtmpfs nicht), Subshell gestartet, danach
     Stille: **das Öffnen von ttyGS0 ist der Blocker**, nicht
     das Gadget. **v18 gebaut+geprüft**
     (`boot-splice-custom-v18.img`, SHA256 `8eaf18f6…beee`):
     wie v17 plus WLAN-Module (prealloc+wlan aus dem
     LOS-Backup) und MT7668-Firmware in der Ramdisk; Init
     lädt die Module nach dem nc-Start und loggt
     `cat /proc/modules` ist per Netz-Shell prüfbar.

   - **v16-Lauf (11.12.):** RNDIS enumerierte, Gerät
     antwortete auf Ping bei 192.168.42.2 (0,3 ms) —
     Netzwerkpfad steht. Shell-Lauscher schlug fehl
     (Connection refused), weil `bin/nc` in der Ramdisk
     komplett fehlte. **v17 gebaut+geprüft**
     (`boot-splice-custom-v17.img`, SHA256 `b2feee3d…8354`):
     nur `nc`-Link ergänzt, sonst identisch zu v16.

   - **v17/v18-Lauf + Cache-Log (11.12.):** Gadget enumeriert
     (`18d1:2007`), RNDIS-Ping läuft, **nc-Shell antwortet**
     (Kernel/MACs/Netze gelesen), WLAN-Module laden in v18
     (`wlan0`/`p2p0`/`ap0` existieren). Der Serienkanal bleibt
     stumm: Cache-Log zeigt alle Schritte `rc=0` bis
     `tty-writer subshell gestartet` (10,6 s, nach voller
     Wartezeit auf `ttyGS0`) — das Öffnen von `ttyGS0` selbst
     hängt, nicht das Gadget. Netzwerk-Shell ist damit unser
     Arbeitskanal; ttyGS0 ist nur noch Nebensache. CEC lebt
     im LOS über `/dev/hdmitx`, nicht über `/dev/cec*`.

   - **v19 gebaut+geprüft (11.12., noch nicht geflasht):**
     `boot-splice-custom-v19.img` (SHA256 `95636e71…64b`).
     Wie v18 (Netz-Shell + WLAN-Module), zusätzlich für den
     ersten Moment am TV: Boot-Meldungen auf `/dev/console`
     (HDMI/fbcon) und eine Sichtprobe — weißes Bild auf
     `fb0`, danach wieder Konsolen-Text. CEC-Anforderung
     (Alex) bleibt parallel im Plan; Anzeige läuft über
     `mtkfb`/`fb0`, nicht über DRM-KMS-Display.

   - **v19-Lauf (11.12.):** Gadget enumerierte, Gerät blieb
     nur ~7 s und resetete dann im Kreis — einziger neuer
     Schritt war der rohe `fb0`-Schreibtest (Verdacht:
     mtkfb-Panic ohne Modeset). Cache-Log enthielt nur eine
     alte v16/v17-Sitzung bis `tty-writer subshell
     gestartet` (Cache-Mount im Initramfs unzuverlässig,
     Log sonst im RAM verloren). Original per Preloader
     zurück, LOS-Hash OK. **v20 gebaut+geprüft**
     (`boot-splice-custom-v20.img`, SHA256 `f3deaf32…6260`):
     wie v19, aber **ohne** `fb0`-Rohtest — Sichtprobe am
     TV nur über fbcon-Konsolen-Text (Kernel-Log + unsere
     Zeilen), Shell weiter über Netz/Acm-Subshell.
   - **v20-Lauf am Laptop (11.12.):** Gadget enumeriert
     (`18d1:2007`), RNDIS-Ping 0,3 ms, **nc-Shell antwortet**
     (Kernel/MACs/Module gelesen, `wlan0` da), Konsolen-
     Echo ohne Hänger — der rohe `fb0`-Test war also der
     v19-Abbruch. Bereit für den ersten Moment am TV
     (HDMI-Konsole), danach Original per `goto-recovery`
     aus der Shell bzw. Preloader zurück.

   - **v20-Live-Test (11.12., Pi+HDMI):** Modus-Schreiben
     `U:1920x1080p-0` → `rc=0`, `blank=0` → `rc=0`, Gerät
     blieb am Leben. Konsolen-Schreiben danach weiter
     `rc=1` (kein vtcon im Kernel). Roher Framebuffer-
     Schreibtest (8,3 MB weiß auf `fb0`, nach gesetztem
     Modus): Shell verstummte sofort, Gerät startete neu
     (neue Enumeration, Ping danach OK) — mtkfb verträgt
     den Rohzugriff ohne vollständige Modeset-Sequenz
     (HWC-Ioctls aus LOS/HWC nötig) weiterhin nicht.
     Display-Übernahme bleibt offener Punkt; Netz-Shell
     ist der stabile Arbeitskanal.

   - **Treiber-Quellcode gelesen (11.12., Pi-Clone
     `mtkfb.c`/`mtk_disp_mgr.c`):** `mtkfb_pan_display_impl`
     überspringt den ersten Pan („skip first picture“ =
     LK-Logo-Seite), danach trägt er genau eine OSD-Lage
     per `disp_hw_mgr_config` ein (Quelle ab `yoffset`,
     Ziel = `hw_info`-Auflösung). `mtkfb_ioctl` ist ein
     Stummel (`-EINVAL`); der echte Weg läuft über
     `/dev/mtk_disp_mgr` (`MTK_DISP_IOCTL_SET_INPUT_BUFFER`
     / `RESUME`/`SUSPEND`) bzw. `FBIOPAN_DISPLAY` aufs fb.
     Das erklärt das TV-Bild: Quadrat = halb überschriebene
     sichtbare Seite (Stride virtuell 1920×3264), Grün =
     Modus-/Formatverlust beim Umschalten, Reboot danach.

   - **Pan-Livetest (11.12., Pi+Monitor):** Sequenz aus dem
     Treiber-Code live gefahren — Pan `0,1080` (1. Aufruf =
     Skip), Weiß-Muster in Seite 2 (`seek=2025`), Pan
     `0,1080` erneut → `pan2_rc=0`, Shell danach lebendig,
     Gerät ohne Neustart (gleiche Enumeration, Ping OK).
     **Das FireTV-Logo ist weg** (Alex' Beobachtung am
     Monitor): Erstmals malt Pip-Linux-SBC selbst ein Bild.
     Nächster Schritt: echtes Muster/Text in die inaktive
     Seite schreiben (über WLAN/USB übertragen), dann
     zurückpannen — nie in die angezeigte Seite schreiben.

   - **Pan-Livetest (11.12., Pi+Monitor):** `pan1_rc=0`,
     Weiß-Datei erzeugt, `dd seek=2025` auf `fb0` →
     Shell verstummt **während** des Schreibens (kein
     `write_rc`), Gerät startet neu (Logo zurück, danach
     Gadget+Ping wieder da). Alex sah: Logo weg (kurz
     unser Bild/Flackern), dann wieder Logo. Befund:
     fbmem-Dateischreiben kippt den Treiber auch in die
     inaktive Seite (Offset-Semantik mit `yoffset` +
     Pan-Dummy-Logik). Sauberer Weg: `mmap` auf `fb0`,
     Muster in inaktive Seite, Umschalten per
     Disp-Manager-Ioctl (`SET_INPUT_BUFFER`) statt
     Dateischreiben. Kein Flash ohne Go.

   - **Disp-Manager-Ioctl recherchiert (11.12.):**
     `mtk_disp_config` in `disp_info.h:275` (user,
     buffer_num, buffer_info[4]); Ioctls: GET_INFO 0xd0,
     SET_INPUT_BUFFER 0xd2, RESUME 0xd6. Buffer-Felder wie
     in `mtkfb_pan_display_impl` (src_base/phy, Format nach
     blue.offset, OSD, tgt=hw-Auflösung, res_mode aus
     GET_INFO). Nächster Schritt: kleines ARM-Testwerkzeug
     (`mmap` fb0, Muster in Seite 2, SET_INPUT_BUFFER) —
     erst offline bauen+prüfen, kein Flash nötig
     (Übertragung per Netz-Shell).

   - **KORR-dd-Test + Alex' w/z-Protokoll (11.12.):**\n     `dd` ohne Seek nach Dummy-Pan → Shell mitten im\n     Schreiben auf `fb0` verstummt, Gerät startet neu\n     (Uptime 846→34 s, neue USB-Nummer). Alex meldete\n     `w` (Logo weg) und `z` (Logo zurück) — Zeiten lassen\n     sich so der Session zuordnen. Dateischreiben auf\n     `fb0` ist damit endgültig die falsche Abstraktion.\n   - **fbtest-Werkzeug gebaut + Fill-Test (11.12.):**\n     Statisches ARM-32-Programm (Pi-Cross-gcc,\n     md5 `3dfb794a65a6866a45295f9e6a7c9fae`, 491588 Byte),\n     per nc-Listener (Port 2324) nach `/tmp/fbtest`\n     übertragen (Prüfsumme identisch). Stolperstein:\n     BusyBox-Applets teils ohne `/bin`-Links — `chmod`,\n     `cp`, `md5sum`, `touch` nur via `busybox <name>`.\n     `status`: mtkfb, line_length 7680, smem 25067520\n     @0x905c0000, RGBA8888 (r0/g8/b16/a24), yoffset 0.\n     `fill`: mmap Seite 2 (off 8294400) mit Weiß +\n     schwarzem Balken oben + rotem Block Mitte gefüllt,\n     Readback OK, msync EINVAL (Gerätespeicher, harmlos),\n     RC=0, kein Pan, Gerät+Shell stabil durchlaufend.\n     Pan-Modus (FBIOPAN x2: Dummy + scharf) bereit —\n     wartet auf Alex' Blick-Go am Monitor (w/z-Protokoll).\n\n   - **PAN-MODUS LIVE ERFOLGREICH (11.12., 18:53 Pi-Zeit):**\n     `fbtest` im Pan-Modus: `PAN1 rc=0` (Dummy), `PAN2 rc=0`\n     (scharf), `yoffset` danach 1080 (unsere Seite sichtbar),\n     `PAN_RC=0`, Shell+Gerät stabil (gleiche USB-Nummer,\n     Uptime durchlaufend, Ping OK). **Alex bestätigt am\n     Monitor: rotes Viereck in weißem Bild.** Erstmals malt\n     Pip-Linux-SBC ein stabiles Bild an den TV — ganz ohne\n     Flashen, nur per mmap+FBIOPAN zur Laufzeit. Nächster\n     Schritt: Text-Version (PIP-LINUX-SBC) in die dann\n     unsichtbare Gegenseite füllen, Flip erst mit Alex' Go.\n\n   - **TEXTBILD LIVE (11.12., 18:55 Pi-Zeit):**\n     `fbtest2 textfill` in Seite 0 gefüllt (RC=0, Bild\n     unverändert am TV), danach Pan-Modus mit Alex' Go:\n     `PAN1/PAN2 rc=0`, `yoffset` danach 0, `TEXTPAN_RC=0`,\n     Shell+Gerät stabil. Alex meldete erst „Unverändert\n     bis jetzt“ (Fill-Phase), dann „Ist da“ — die\n     Textseite (PIP-LINUX-SBC, roter Balken, BY PIP)\n     steht am TV. Damit ist der Display-Beweis komplett:\n     mmap + FBIOPAN trägt ein beliebiges Bild stabil.\n     Nächster Schritt: v21-Testboot mit eingebautem\n     Anzeige-Init (Boot → Textbild) — Flash nur mit Go.\n\n   - **v21 gebaut+geprüft (11.12., offline, NICHT\n     geflasht):** `boot-splice-custom-v21.img`\n     (SHA256 `5b460fb7d933264000229c8cde2c43263c5dc6555e3f721d81a2b77280ff2294`,\n     9.379.840 Byte, unter 16 MiB) +\n     `ramdisk-v21.cpio.gz` (3.458.282 Byte). Wie v20,\n     plus `/fbtest2` (md5 `362c0f3d…`); Init läuft nach\n     den WLAN-Modulen `/fbtest2 text` (Log\n     `/tmp/fbtest2.log`, Cache-Log mit rc). Inhaltsdiff\n     v20↔v21: nur `+fbtest2`. ID nach Factory-Standard\n     (SHA1 über Kernel+Ramdisk+Größen) — die v20-ID wich\n     davon ab und bootete trotzdem; v21-Verify:\n     Kernel = Stock, Segmente/ID/Header alle OK.\n     Flash nur mit Alex' konkretem Go; Rückfall\n     Original-Boot (Hash `1072f62e…06b4`) liegt bereit.\n\n   - **Vision (Alex, 11.12. Abend): Eigenes PipSBC-Linux\n     für TV-Sticks statt CheipOS-Port.** CheipOS bleibt\n     Methode/Lehrer (Initramfs-Shell als Beweis), aber\n     das System heißt Pip-Linux-SBC und ist für Sticks\n     geschnitten: Boot ins eigene System, eigenes Bild\n     am TV (Display-Beweis erbracht), Netz-Shell, WLAN\n     fest, CEC-Fernbedienung, spaeter eigene\n     TV-Oberflaeche mit Fernbedienungs-Navigation.\n     Stand: Flash v21 wartet derweil auf Alex'\n     USB-Neusteck am Pi (mtkclient-Waechter laeuft).\n\n   - **v21 GEFLASHT + BOOTET (11.12., 19:06 Pi-Zeit):**\n     Methode diesmal `dd` aus der Netz-Shell (mtkclient-\n     Fenster zu kurz, Handshake verpasst — Alex hatte den\n     Stick umgesteckt, kein Schaden). Vorprüfung lesend:\n     Hash der ersten 9.132.032 Byte von `boot`=p4 =\n     v20-SHA `f3deaf32…6260` (Partitions-`/dev`-Knoten\n     fehlten in dem Boot, per `mknod b 179 4` angelegt).\n     v21 per nc-Listener übertragen (Stick-SHA =\n     `5b460fb7…2294`), `dd bs=2048 conv=fsync` nach p4\n     (RC=0), `sync`, Rücklese-Hash identisch. Reboot per\n     `busybox reboot -f`: Cache-Log `PIP V21 START`,\n     alle Schritte rc=0, **`fbtest2 text rc=0` bei 4,29 s\n     Uptime** (PAN1/PAN2 rc=0, yoffset→1080), Gadget 045,\n     Ping+Shell antworten, `wlan0` da. **Alex bestaetigt: Dein Logo ist da - das PIP-LINUX-SBC-Textbild steht von allein nach dem Boot am TV.** Dazu Foto-Beweis vom TV erhalten (Text, roter Strich, BY PIP klar lesbar). 20min-Timer am 11.12. zur Laufzeit mit Alex-Go entschaerft (goto-recovery No-op, Verifikation NOOP_RC=0 bei durchlaufender Uptime; naechster Boot stellt den Schutz wieder her).
   - **v22 gebaut+geprüft (11.12., offline, NICHT geflasht):**
     `boot-splice-custom-v22.img` (SHA256
     `d2146076d08b346b76258e398c5557a0caafd746976c66a27b3f617af7262af6`,
     15.226.880 Byte, unter 16 MiB) + `ramdisk-v22.cpio.gz`
     (9.304.678 Byte). Wie v21 plus `/wpa` (wpa_supplicant
     2.10 + wpa_cli + 16 Libs aus dem Debian-armhf-Paket,
     Tar-SHA `3de65a3d…abd58a6`): `/wpa/wlan-connect.sh`
     startet beim Boot den Supplicant per setsid mit Config
     aus `/mnt/cache/wpa-active.conf` falls vorhanden, sonst
     `/wpa/wpa.conf` (Scan-Template **ohne Zugangsdaten**),
     pollt auf COMPLETED und holt DHCP per udhcpc-Skript.
     **Banner unverändert:** fbtest2-MD5 `362c0f3d…` identisch
     zu v21, Init-Aufruf `/fbtest2 text` wortgleich.
     Inhaltsdiff v21→v22: nur `+wpa/**`. Verify: Kernel =
     Stock, Segmente/ID (Factory-Standard)/Header OK.
     Kein Tethering/NAT (Alex 11.12.: USB ist Strom +
     Zugang, Tethering ist Quatsch als Pflicht). Flash nur
     mit Go (dd aus Shell bewiesen); vorher aktive Config
     blind nach `/mnt/cache` sichern (überlebt Reboot).

   - **v22 Boot-Schleife + Recovery-Plan (11.12. Abend):**
     v22 per dd geflasht (Ruecklese-Hash OK), danach
     Bootschleife: Logo kommt, kein Banner, kein Gadget,
     Preloader alle ~13 s (Pi-dmesg). Syntax/CPIO offline
     OK, fbtest2 bitgleich. Hauptverdacht: Ramdisk
     9,3 MB zu gross fuer den LK-Pfad (v21 lief mit
     3,45 MB). Recovery: v21 zurueck mit der heute
     Nachmittag bewiesenen Alpine-Methode (sudo -S-
     Schleife ueber Passwortdateien, Waechter +
     Umsteckzyklen bis DA-Upload/Write 100%), vom Pi aus
     (Stick bleibt am Pi, HDMI im TV). Danach v22 frisch
     schlank bauen (Ramdisk in v21-Groessenordnung),
     Banner unveraendert, Flash nur mit Go.

   - **v23 gebaut+geprueft (11.12. Nacht, NICHT geflasht):**
     `boot-splice-custom-v23.img` (SHA256
     `6bff79d1d2514a544917da14273122cc9375be7cb5c2b90bc8ce2dd1a05daab0`,
     9.379.840 Byte) + `ramdisk-v23.cpio.gz` (3.458.302 Byte,
     v21-Groesse). Wie v21, plus Mini-Hook im Init: startet
     `/mnt/cache/wpa/wlan-connect.sh` im Hintergrund, falls
     vorhanden. Die WPA-Binaries+Libs (12,7 MB, Debian-armhf,
     in v22 noch in der Ramdisk = 9,3 MB gz) liegen diesmal
     **auf der Cache-Partition** (`prep/testboot/
     wpa-cache-payload/`, wird nach `/mnt/cache/wpa` kopiert),
     Config weiterhin blind als `/mnt/cache/wpa-active.conf`
     (Zugangsdaten nie im Image). Banner unveraendert:
     fbtest2-MD5 `362c0f3d95fd133ddc0cd4f694bad1d2`, Kernel
     bytegleich v21, ID nach Factory-SHA1
     (Kernel+Groessen+Ramdisk+Groesse+SecondSize0) geprueft,
     Syntax OK. Stand Stick: v21 laeuft (Recovery 11.12.
     Nacht, Banner+Shell OK), WLAN-Module geladen (wlan0 da),
     Laufzeit-/wpa nach Reboot weg, Cache-Config fehlt
     (Mount /mnt/cache OK, Datei nicht vorhanden - muss blind
     neu provisioniert werden). Naechste Schritte: Flash v23
     nur mit Alex-Go (dd aus Shell bewiesen), Boot-Beweis,
     dann WPA-Payload+Config blind auf Cache, Reboot,
     Autoconnect (COMPLETED+DHCP) verifizieren.

   - **v24 gebaut+geprueft (12.12. Nacht, NICHT geflasht):**
     `boot-splice-custom-v24.img` (SHA256
     `ee7fce12d7cbcd34d87388298c7e72048a564c19f2c0e37b724a80a9bff9755e`,
     9.379.840 Byte) + `ramdisk-v24.cpio.gz` (3.458.275 Byte).
     Nur Aenderung gegen v23: Cache-Mount wartet bis zu 10 s
     auf `/dev/mmcblk0p12` (Mount-Race im Fruehboot: ohne
     Mount bleibt /mnt/cache leere tmpfs-Ablage, Hook sieht
     die Cache-Ablage nicht und loggt "fehlt", obwohl die
     Dateien auf p12 vorliegen). Kernel bytegleich, Banner
     unveraendert (fbtest2-MD5 362c0f3d...), ID Factory-SHA1
     verifiziert. Befund 12.12.: v23-Boot mit gelungenem Mount
     -> Hook startet, wlan dhcp done, COMPLETED, Lease .153;
     Boot ohne Mount -> "fehlt" im Log, keine Ablage sichtbar.

   - **v25 gebaut+geprueft (12.12., geflasht+bootet,
     WLAN-Autoconnect aus Cache bewiesen):**
     `boot-splice-custom-v25.img` (SHA256
     `93fe8111961154a423a54bd5bb392a51bd66bc6c905ed43b5c37478df04851f9`,
     9.379.840 Byte) + `ramdisk-v25.cpio.gz` (3.457.959 Byte).
     Gegen v24 nur Init-Haertung am Mount-Race: Cache-Warte-
     schleife ruft zusaetzlich `mdev -s` (holt fehlende
     eMMC-Knoten aus sysfs nach, devtmpfs verpasst spaet
     registrierte Knoten manchmal), und der WLAN-Hook laeuft
     als Warteboot-Subshell, die Mount+Skript bis ~5 min
     wiederholt. Kernel bytegleich, Banner unveraendert
     (fbtest2-MD5 362c0f3d...), ID Factory-SHA1 verifiziert.
     Befund 12.12.: v24-Boot ohne /dev-Knoten (Mount leer,
     Hook "fehlt") vs. Boot mit Mount (Hook startet,
     dhcp done, COMPLETED .153 aus Cache). Ablage auf p12
     war nie geloescht, nur hinter fehlendem Mount versteckt.
     Flash 12.12. per dd aus Shell (Stick-SHA OK, DD_RC_0,
     Readback OK, Reboot): Boot-Log V25 START 0.84,
     fbtest2 rc=0 4.55, Warteboot gestartet, dhcp done,
     boot-connect ende COMPLETED, State COMPLETED mit
     192.168.1.153, Ping vom Pi OK. WPA-Autoconnect aus
     /mnt/cache (Binaries+Config) damit auch nach Reboot
     bewiesen. 20-min-Timer in dieser Session zur Laufzeit
     entschaerft (NOOP_RC_0), naechster Boot stellt ihn wieder her.
     Standalone-Test 12.12.: Pi-USB abgezogen, Strom aus
     fremder Quelle, HDMI im TV. Pi-lsusb ohne Stick, Boot
     ohne UDC/Gadget (Wartezeiten je 10 s, Banner bei 25,66 s),
     Warteboot-Connect COMPLETED mit 192.168.1.153, Shell
     ueber WLAN-IP erreichbar und Timer zur Laufzeit
     entschaerft. Stick laeuft damit komplett ohne Pi:
     nur Strom + HDMI + WLAN.
     Mount-Race bleibt Restproblem (12.12. Nacht): Einzelne
     Boots mounten p12 trotz Warteschleife nicht (devtmpfs
     verpasst den eMMC-Knoten, mdev im Init-Fruehboot greift
     dann nicht), Hook/Warteboot sehen die Cache-Ablage nicht,
     kein WLAN in diesem Boot (Banner laeuft trotzdem).
     Fix fuer v26: Warteboot-Schleife ruft bei jedem
     Mount-Versuch zusaetzlich `mdev -s` (laufzeitbewiesen)
     und wartet bis ~5 min auf Skript+Mount, statt nur zu
     mounten. Runtime-Neustart des CEC-Daemons aus Cache
     laeuft, Tasten-Frames (0x44/0x45) sind bewiesen.

   - **Entscheidung Alex 12.12.: Kein LOS-Fallback mehr.**
     LOS-Daten (userdata p13) sind rein nicht noetig fuer
     Pip-Linux (Boot aus p4 + Cache p12) und duerfen fuer
     mehr Platz fuer ein stabiles Pip-Rootfs geloescht/
     formatiert werden. Externes Vollbackup 11.12. frisch
     verifiziert (userdata.img SHA256 82aa9672...c7d5d gleich
     SHA256SUMS, 5,6G). Ausfuehrung (Format p13) erst als
     eigener konkreter Schritt mit Go, nicht nebenbei.

   - **BT-Recon 12.12. (Initramfs, Laufzeit):** btmtksdio.ko
     laedt sauber (RC0, Probe normal end): EEPROM-Poweroffsets
     + XTAL OK, Sleep-Vergleich OK, ROM-Patch-Download success,
     woble_setting geladen. Treiber meldet Sysfs-Klasse
     BT_chrdev (stpbt 242:0, stpbtfwlog 241:0 in /proc/devices),
     /dev-Knoten fehlen aber (devtmpfs/mdev ohne Config legt
     Misc-Knoten nicht an) - manuell per mknod angelegt
     (/dev/BT_chrdev c242:0). WLAN dabei ungestört
     (COMPLETED .153). Naechster BT-Schritt gehoert in die
     Rootfs-Stufe: HCI-Bruecke (vhci+STP-Shim oder btmtk-
     HCI-Port) entscheiden, dann erst BlueZ/Zeiger darauf.

   - **v26 gebaut+geflasht (12.12.):** Wie v25, nur
     Warteboot-Schleife ruft bei jedem Mount-Versuch
     zusaetzlich `mdev -s` (Fix fuer devtmpfs-Knoten-Race).
     Image 9.379.840 Byte, SHA256
     `10063f0167a964f17095a2e77ffbebce34beb0963d960204fa9152e725b444b7`,
     Ramdisk 3.457.956 Byte, Kernel bytegleich, ID verifiziert.
     Flash per dd (Stick-SHA OK, DD_RC_0, Readback OK), Boot:
     V26 START, fbtest2 rc=0, Warteboot+DHCP COMPLETED .153,
     CEC-Daemon Autostart laeuft. Offen: Langzeitbeobachtung
     Mount-Race ueber mehrere Boots.

   - **Gadget-Naming (Alex 12.12.):** Google Inc. aus dem
     USB-Vendor entfernen (idVendor 0x18d1 ist Google; lsusb
     zeigt daher "Google Inc." obwohl Manufacturer schon
     "Pip" ist). Im naechsten Image: idVendor auf neutralen
     Linux-Foundation/Test-Vendor (z.B. 0x1d6b) und Produktname
     von "FireTV Testboot ACM" auf PipStick-Produktnamen;
     Manufacturer bleibt Pip. Android ist weg, Linux nennt
     nur Linus Torvalds (Alex' Worte).

   - **Rootfs-Uebergabe (12.12.):** v27 (Switch ohne
     /mnt/userdata-mkdir -> kein Mount, Embedded-Fallback),
     v28 (mkdir-Fix -> Schleife Logo/Banner/Neustart,
     busybox switch_root verlangt Mountpoint), v29
     (Self-Bind vor switch_root -> Uebergabe passiert, Rootfs
     bleibt dann stumm vor erstem Login/Netz haengen: kein
     SSH, keine Serienantwort, kein DHCP - DHCP-Client fehlte,
     jetzt BusyBox-udhcpc aus dem Ramdisk-Binary ins Rootfs
     gelegt und interfaces darauf umgestellt). Uebergabe per
     Rettungsskript im Boot-Fenster wieder abgeschaltet
     (sbin/init -> init.disabled), Stick stabil in v29-
     Embedded. Naechster Schritt: rcS-Hang offline in Chroot
     eingrenzen (udev/Netzwerk), dann erneut aktivieren.

## Harte Anforderungen (Alex, 11.12.)
- **CEC muss funktionieren.** Ohne HDMI-CEC ist der Stick am TV
  nicht über die TV-Fernbedienung bedienbar — das ist ein
  Muss-Kriterium für jeden Build-Stand (Initramfs wie späteres
  Linux), gleichrangig mit WLAN. Im LOS läuft CEC über den
  MTK-HDMI-Pfad (`hdmi_cec.mt8695.so`); fürs eigene Image ist
  der CEC-Kanal separat zu verifizieren, sobald eine Shell da ist.
- **CEC-Recon 12.12. (Live-Test am LG negativ):** Kernel hat
  CEC-Stack eingebaut (hdmitx@14006000, mediatek,mt8695-hdmitx20,
  `/dev/hdmitx` 250,0, `/sys/class/hdmitx`, debugfs `hdmitx`).
  Kein `/dev/cec*`, kein `/sys/class/cec`, keine Tasteneingabe
  (nur `hdmipower`). Debug per sysfs `hdmi_debug_normal` nur als
  `dbglevel:0x7fff` akzeptiert (drvlog_enable). Livetest am LG
  (Stick an HDMI2+Fremdstrom, Magic Remote Pfeile/OK/Zurueck):
  keine CEC-Zeilen im dmesg trotz aller Log-Bits — Empfang muss
  erst per IOCTL aktiviert werden (HAL machte
  MTK_HDMI_CEC_ENABLE + SETLA/Polling + GET_CECCMD-Polling).
  Naechster Schritt: IOCTL-Nummern aus Kernel/HAL gewinnen
  (Vollbackup vendor.img liegt vor), kleiner /dev/hdmitx-Reader
  in C, Live-Test wiederholen. Mapping aus LOS (27.11.): 0x00 OK,
  0x01 Hoch, 0x02 Runter, 0x03 Links, 0x04 Rechts, 0x0d Zurueck;
  der Zeiger der Remote laeuft nicht ueber CEC.
  CEC-Reader 12.12. Nacht: kleiner C-Reader (ARM32 statisch,
  Pi-Cross-gcc) aktiviert CEC per IOCTL nr22 (0xc0044816, aus
  HAL set_option), setzt LA4 per SETLA nr19 (0xc0084813,
  Struct: enable=1, la, phys aus GET_CECADDR nr23) erfolgreich
  (GET_CECADDR2 bestaetigt la=4, phys 0xf600). GET_CECCMD
  nr20 (0xc01c4814) liefert danach einen echten Frame vom TV
  (Report Physical Address, Opcode 0x87) — RX-Pfad TV->Stick
  geht. Aber: Polling liefert denselben Puffer wiederholt
  (kein Dequeue-Erkennbar), Fernbedienungs-Frames 0x44/0x45
  kamen in 240 s Polling nicht an (0 Treffer). Vermutung:
  TV leitet Tasten erst an aktive Quelle; als Naechstes
  <Active Source> per SET_CECCMD nr21 (0xc0284815) senden
  (Struct aus HAL sendActiveSource) und erneut testen.
  CEC-Reader v2 (12.12. Nacht): Kleiner statischer ARM-Reader
  (/dev/hdmitx O_RDONLY, CEC_ENABLE nr22=1, SETLA nr19 mit
  {1, LA4, phys 0xf600}, dann TX Image View On + Active Source
  per SET_CECCMD nr21 mit HAL-Struct) — danach kamen die
  Fernbedienungs-Frames sauber an: 0x44 mit 0x01 Hoch, 0x02
  Runter, 0x03 Links, 0x04 Rechts, 0x00 OK, 0x0d Zurueck,
  jeweils gefolgt von 0x45 Loslassen. TV pollt uns zusaetzlich
  mit 0x83/0x8c/0x46. CEC-RX damit bewiesen; als Naechstes
  Reader als Daemon aus dem Cache starten (ins
  wlan-connect.sh einklinken, kein Flash noetig) und per
  Reboot ohne manuellen Start verifizieren.
  Daemon-Autostart 12.12. bewiesen: Nach Reboot am LG laeuft
  der Reader aus dem Cache-Hook von allein (PID im Log und
  /proc), Tasten UP/DOWN/LEFT/RIGHT/BACK/OK wurden ohne
  manuellen Start in /mnt/cache/cec.log gefangen.
  Daemon v2 (12.12.): injiziert Tasten als uinput-Events
  (Geraet "pip-cec-remote", EV_KEY UP=103/ENTER=28 selbsttest
  lesbar zurueckgelesen), unendlich laufend aus Cache.
  Rootfs bootet (12.12. Morgen): v29-Switch (Self-Bind) ->
  Debian-SysVinit als PID1, Autologin-Getty auf ttyGS0
  (Serienkonsole am Pi antwortet), SSH als root an der
  DHCP-.153 (Rootfs-WPA + BusyBox-udhcpc). CEC-Daemon
  laeuft manuell aus Cache (UINPUT_OK, Injektion rc16);
  Autostart per rc.local (inkl. mknod fuer hdmitx/uinput/
  ttyGS0) muss noch bewiesen werden (Daemon starb nach
  rc.local-Start bisher wieder), evdev-Knoten fuer das
  uinput-Geraet fehlt (udev-Luecke wie bei eMMC-Knoten).
  SSH-Keys Rootfs (12.12.): root gesperrt (kein PW); 3 Keys in
  authorized_keys - Pi-anyka, Pi-id_ed25519 (direkt getestet)
  und Alex-Handy-Key pipstick-phone (per Einmal-Server vom Pi
  abgeholt, Alex-Login bestaetigt, Server danach zu).
  PipGUI v1 (12.12.): schmale Framebuffer-GUI direkt auf fb0
  (statisch, Terminus-8x16 skaliert, Pan-Doppelpuffer):
  Hauptmenue Shell-Befehle/Dateien/System-Info/Netzwerk/
  Hilfe/Neustart/GUI-beenden, Textseiten mit Scrollen.
  Eingabe: pip-cec-remote uinput-evdev (Knoten legt sie
  selbst an, EVDEV_OK event1), Seriell/SSH oder Steuer-
  datei /tmp/pipgui.keys. Alex sieht sie am Grundig und
  per DOWN/DOWN/OK aus SSH ferngesteuert (KEY_CMD im Log);
  Autostart via rc.local eingetragen (fb0-mknod, CEC-
  Daemon, sleep3, pipgui). Reboot-Beweis 12.12. bestanden:
  init 6 am Grundig -> Banner -> Rootfs -> CEC-Daemon und
  PipGUI (PID 7075, EVDEV_OK pip-cec-remote) von allein.
  Fernbedienung live (12.12.): CEC-Frames 0x44/0x45 ->
  INJECT rc16 -> KEY_EVDEV 108 (runter) und 103 (hoch)
  bewegen die GUI-Auswahl am Fernseher, Alex bestaetigt.
  Foto-Beweis (12.12.): System-Info-Seite der PipGUI am TV
  geoeffnet (Debian 12, 4.4.120+, MemFree ~1,198 GB); nur
  TV-Overscan schneidet die Fusszeile leicht an.
  p13-Sauberung vorbereitet (12.12., Alex-Go): Rootfs-
  Snapshot auf Pi (118.801.351 B, SHA 184903c5...edbb,
  8530 Eintraege); e2fs-Payload (mke2fs+Libs aus
  dem Rootfs) in Cache p12; v31-Init (Rootfs als ganze
  Partition statt pip-rootfs-Unterordner) gebaut/geprueft
  und per dd mit Ruecklese-Hash geflasht, Reboot steht
  aus. GUI-beenden-Fix: Exit-Bildschirm statt stehen-
  gebliebenem Menuebild.
  p13 formatiert + v31/v32 (12.12.): Partition als
  PipRootfs (ext4, -m 0) neu erstellt, LOS-Reste weg
  (5,1 GB frei); Snapshot als ganze Rootfs entpackt.
  Erster Boot ohne /dev/urandom (Snapshot schloss ./dev
  aus, /dev/null war Regular File) -> wpa/SSH tot, per
  Seriell Kern-Knoten (null/zero/full/random/urandom/
  console/tty/ptmx) + /tmp 1777 repariert; v32-Init
  legt diese Knoten vor switch_root an und meldet sich
  per USB mit Serial PipStick000 (Alex-Wunsch statt
  PIPTESTBOOT001). Reboot-Beweis: SSH/WLAN/GUI/CEC
  laufen von allein, df / 255 MB von 5,4 GB.
  Schreibweise PSK (12.12., Alex): PipSticK mit grossem
  Schluss-K - PSK steht fuer Sicherheit. Hostname,
  USB-Serial PipSticK000, Produktname und GUI-Titel
  umgestellt (v33, Reboot-Beweis ok). Alex-Spitznamen:
  Bootlogo = Pips Kussmund, GUI heisst offiziell TUXgui
  (Alex, pipGui-Pinguin-Witz; Titelbalken traegt TUXgui,
  Binary bleibt pipgui). USB-Produktname v34 ohne
  Testboot: PipSticK ACM, Serial PipSticK000.
  TUXgui-Terminal (12.12., Alex-Wunsch statt nur Menu):
  Erster Menuepunkt Terminal = interaktive Shell auf fb0
  (Eingabezeile mit Cursor, cd/clear/exit, Scrollen).
  Eingabe via Tastatur-evdev (DE-Lage, Shift), CEC-
  Fernbedienung (Pfeile/OK/Zurueck), Seriell/SSH-Stdin
  in Rohbytes und Steuerdatei /tmp/pipterm.cmd.
  BT raw HCI (12.12.): btmtksdio laedt in Rootfs (WLAN
  ueberlebt es bei geladenem Firmware-Stand), /dev/stpbt
  (242:0) spricht H4-HCI aus Userspace (Reset/Version/
  BDADDR ok). Kein vhci im Kernel, kein hci0 -> keine
  BlueZ-Kernel-Anbindung; Weg ist Userspace-Mini-Stack.
  LE-Legacy-Scan (0x200B/0x200C) geht, Extended (0x2041/
  42) unbekannt. Gefunden: Lab31 - Keyboard (BLE-HID,
  Appearance 0x03c1), BT5.2 Mouse (0x03c2), Aura A30
  BLE = Alex-Surround. Classic-Inquiry sieht nur ein
  Handy-Geraet. Naechster Schritt: LE-Connect + SMP-
  Pairing (Maus Just Works) + HID-Boot-Reports -> uinput.
  BT-HID laeuft (12.12.): Reconnect mit LTK verschluesselt,
  GATT: HID-Service 0x11-0x2d, 5 Report-Charakteristiken +
  Boot-Mouse 0x2A33 erkannt, Protocol-Mode Boot geschrieben,
  CCCDs an, Berichte auf Handle 0x19 fliessen (7 B:
  Buttons + X/Y int16 + Wheel) und werden als uinput-Maus
  PipBT-Mouse weitergereicht (HID_DECODE live im Log).
  Offen: Daemon-Persistenz (Auto-Connect/Forwarding),
  Tastatur-Pairing, Masse fuer Zeiger in TUXgui.
  BT-Daemon autostart (12.12., eine Aenderung pro Boot):
  rc.local laedt btmtksdio, startet pipbt-daemon.sh
  (Schleife btprobe hid 3600, L2CAP-Conn-Param-Update
  wird beantwortet, Supervision 6 s). Nach Boot findet
  der Daemon die gebondete Maus selbst, verschluesselt
  mit LTK, PipBT-Mouse (input4) aktiv, HID_DECODE live
  (inkl. Wheel-Ticks). Tastatur-Pairing (Passkey) als
  naechster BT-Schritt vorgesehen.
  Tastatur gepairt + HID laeuft (12.12.): Lab31 - Keyboard
  meldet IO=NoIO -> Just Works, CONFIRM_OK, Encryption +
  Key-Dist durch, Bond keyboard.bond (67 B) neben
  mouse.bond. HID-Reconnect mit LTK: Service 1-0xFFFF,
  Report-Chars 2A4D x5 + Boot-Kbd 2A32 + Protocol 2A4E,
  Boot-Mode geschrieben, Berichte auf Report-Char 0x0d
  im Boot-Format (8 B Modifier+Usages) live decodiert
  und als PipBT-Kbd uinput-Tastatur weitergereicht.
  CCCD auf Boot-Kbd (0x18) -> ATT-Fehler 0x01, Berichte
  kommen ueber die Report-CCCDs. Offen: gemeinsamer
  Daemon fuer Maus+Tastatur, Zeiger in TUXgui.
  BT-Pairing DURCHBRUCH (12.12.): Maus BT5.2 Mouse frisch
  im Pairing-Modus -> PAIRING_RESP, CONFIRM_VERIFY_OK
  (eigene AES/c1-Implementierung gegen echte Hardware
  bestaetigt), LE_Start_Encryption mit korrigierten
  28 Parametern -> CMD_STATUS 0x00 + Encryption Change,
  LINK_ENCRYPTED, Peer-LTK + Central-ID empfangen,
  Bond /etc/pipbt/mouse.bond gespeichert (67 B). ACL-
  Format: [02][Handle/Flags][Len][L2CAP CID6 SMP];
  PB=0 laeuft, 15-Byte-Truncation war der fruehere
  Blocker. Naechster Schritt: Reconnect mit LTK,
  GATT-Discovery HID-Service, Boot-Reports -> uinput.
  Gemessen: pipgui VmRSS 384 kB (VmSize 25 MB nur durchs
  Framebuffer-mmap), CEC-Daemon 356 kB, MemFree ~1,19 GB.
  Bootlogo-Familienbild (12.12.): Format geknackt (528B-Header,
  zlib-Strom ab 528 -> 1920x1080 RGBA; Groessenfeld @4 =
  Bytes ab 512). Erster Flash mit Familienfoto (1,5MB Strom)
  haengte den LK (kein Logo/Banner, Preloader-Loop); Original-
  logo per Preloader vom Pi zurueckgeschrieben, Boot wieder OK.
  Ursache offen (unbekanntes Headerfeld @0 und/oder Trailer-
  Werte und/oder LK-Kompressionspuffer zu klein fuer 1,5MB).
  Retry erst mit posterisiertem Klein-Strom am Pi. BY PIP-
  Siegel im CEC-Daemon-Code (Startzeile) und README-Slogan vom
  12.12. festgehalten. Strom-
  mangel-Verdacht (Alex): Powerbank-Versorgung flaky, feste
  Versorgung am LG stabil (kann Mount-Rennen verstaerken).

  Controller geparkt (12.12.): Manba-Pad mit LCD (Modi PC/
  Switch/Android/iOS im Display-Menue; zuletzt iOS-Modus +
  Pairing verlassen). BLE-Name Update-... Android-Modus:
  kein HID-Dienst, sondern IINE/KeyLinker-Privatprotokoll
  (Dienst d7f010e0..., Write e1 / Notify e2, plus FF12-
  Upgrade-Seite ff13/ff14/ff15). Handshake laeuft (0x91
  Identitaet, 0xB0 Faehigkeit, 0x1D Testmodus + Testseite
  06 05 jede Sekunde, Antworten 0x19), aber keine 0x1F-
  Events trotz Wackeln -> Modus/Seite fuer dieses Modell
  offen. iOS-Modus: unverschluesselte GATT-Verbindung wird
  sofort getrennt (will Kopplung wie Maus); naechster Ansatz
  waere Pairing + HID-Discovery (0x1812) + Report-Map.
  Code: btprobe Modi pairpad/pad/padraw + Frame-Build/Parse
  (Masken/CRC8) in publication/btprobe.c. Kein Gaming-Ziel
  des Projekts - bewusst geparkt. BY PIP <3
  Vereinter BT-Daemon (12.12.): Modus both in btprobe -
  ein Prozess mit einem /dev/stpbt-Reader, Demux ueber
  Connection-Handle (untere 12 Bit, cd&0x0FFF) auf zwei
  geraeteweise Zustaende (Maus/Tastatur je Bond 67B,
  uinput PipBT-Mouse/PipBT-Kbd). Verbinden serialisiert:
  kurzes passives Scanfenster (initial 20s, Retry 10s alle
  25s) + gezieltes LE_Create_Connection auf das zuerst
  werbende Bond-Geraet (connectable evt 0/1, Name+AddrType
  aus dem Report); Pakete des anderen Geraets werden auch
  waehrend Scan/Setup per Dispatch weitergereicht.
  Reconnect pro Geraet automatisch (uinput wird beim
  Disconnect zerstoert und beim Reconnect neu angelegt).
  Im Test nacheinander gefunden und gleichzeitig gehalten
  (Tastatur 0x0200, Maus 0x0201, beide verschluesselt);
  Alex bestaetigte Tippen + Maus gleichzeitig (Mauszeiger
  noch nicht fluesig genug -> Feinschliff offen).
  pipbt-daemon.sh laeuft jetzt btprobe both (Backup
  .bak-single), rc.local unveraendert. BY PIP <3
  Terminal-Kern (12.12.): Kernel ohne VT/fbcon (kein tty1,
  keine vtconsole) -> eigene Framebuffer-Konsole: TUXgui
  startet direkt ins echte PTY-Terminal (Bash in forkpty,
  120x28, Scrollback 400 Zeilen, Mausrad/PageUp blaettern,
  Pfeile+Ctrl an Shell, exit startet Shell neu). F1 = Menue,
  Menuepunkt Zum Terminal zurueck (kein Beenden mehr).
  Befehl tuxgui (/usr/local/bin/tuxgui) wie startx: meldet
  laeuft schon, startet sonst pipgui. Damit ist der Kern
  Terminal-basiert und TUXgui optional-first. Apt gefixt:
  Uhr 1970 -> jetzt (rc.local: ntpdate Pool/Router, sonst
  gespeicherte Zeit /root/.pip-time), apt-Sandbox root,
  ping_group_range repariert (ping-Binary selbst bleibt
  verweigert, Python-Raw-ICMP geht). BY PIP <3
  Bildschirmtastatur + Live-Install (12.12.): OSK-Screen
  (QWERTZ-Grid, Shift/LEER/DEL/ENTER/FERTIG, Pfeile+OK der
  CEC-Fernbedienung, schreibt in die PTY-Shell; ENTER fuehrt
  aus und zeigt Terminal, ZURUECK/FERTIG zurueck). Oeffnen
  per Menuepunkt Bildschirmtastatur (heisst mit Remote-
  Erkennung ... (Remote)), Befehl osk in der Shell, F9.
  Dazu gen_output asynchron: Installation/Update laeuft im
  Hintergrund-Kind in eigene Logdatei, GUI zeigt
  Zeilen live an + Fertig(Exit-Code); kein Einfrieren mehr
  und kein apt-get update mehr pro Software-Install (Liste
  separat unter Shell-Befehle). BY PIP <3

  Banner-Look (12.12., Alex-Wunsch): Shell-Terminal und
  Bildschirmtastatur nutzen unser PIP-LINUX-SBC-Banner als
  Hintergrund (weiss, statt schwarz #000), Schrift darauf
  in dunklem Rot (200,0,0) wie der Banner-Strich, OSK-Tasten
  mit leichtem gelben Rahmen. Restliche Screens bleiben
  schwarz. BY PIP <3

## Regeln (aus PORT-WITH-CLAUDE.md übernommen)
- Nichts Schreibendes ohne Alex' Go (Flash/dd/erase).
- Backup extern, nie antasten. Eine Änderung pro Boot.
- Wächter unverändert (nur GLM 5.3 darf sie ändern).
