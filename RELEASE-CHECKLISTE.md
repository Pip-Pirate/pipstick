# Release-Checkliste — Pip-Linux-SBC / PipSticK (lokal, noch NICHT gepostet)

Stand: 14.12.2026. Externes Posten (GitHub/XDA/Reddit) erst nach Alex' ausdrücklichem Go für den konkreten Schritt.

## Geprüft / erledigt

- [x] Aktueller Stand in den Akten bereinigt: `PIPLINUX-SBC-AKTUELL.md`, `README.md` §7/§9, `cheip-os-mantis-port.md` (Roadmap).
- [x] Reddit-Entwurf aktualisiert: BT-HID ist gelöst (Maus+Tastatur, `pipbt-daemon`), offen nur Audio/3D/Mauszeiger-Glätte.
- [x] Secret-Scan der `publication/`-Dateien (nur Fundstellen-Kategorien, keine Werte im Chat):
  - Keine privaten Schlüssel im Scan gefunden.
  - `mouse.bond`/`keyboard.bond` kommen nur als Dateinamen im Code vor (6 Treffer in `btprobe.c`), keine Bond-Dateien/Inhalte in `publication/`.
  - Zu parametrisieren/dokumentieren: feste RNDIS-Adressen in `flash_pipstick.py`, `provision_wpa_cache.py`, `init-v26`, `pip-time.snippet` (bewusstes Projektnetz `192.168.42.0/24`, Stick `.2`, Host `.1`) sowie `/home/...`-Pfad in `build_logo.py` und `/tmp`-Arbeitsdateien der Host-Skripte.
- [x] Release-Umfang definiert: nur eigene Quellen, Skripte, Doku und Screenshots. **Keine** Stock-/Vendor-Binaries, keine Boot-/Rootfs-Images, keine Firmware-Dateien, keine Bonds/Schlüssel/Backups/Buchhaltungs-Exporte.

## Vor dem Push noch zu tun

- [ ] LICENSE auswählen (Alex entscheidet; Vorschlag: GPL-3.0 für Code, Doku gesondert kennzeichnen). Vendor-/Stock-Anteile bleiben ausgeschlossen und werden nur als „vom Nutzer aus eigenem Backup zu beschaffen“ beschrieben.
- [ ] Host-Skripte parametrisieren oder als Beispiele kennzeichnen (RNDIS-Host/Stick-Adresse, Bildpfad statt `/tmp/...`, Logo-Ausgabepfad statt festem Home).
- [ ] Clean-Build aus gestagter Kopie verifizieren (mind. Syntax-/Kompilier-Check für `pipgui.c`, `btprobe.c`, `cec_reader.c` mit dokumentierter Toolchain; keine Geräte-/Flash-Aktion dafür nötig).
- [ ] Sicherheits-Hinweis im README schärfen: Initramfs-Shell auf TCP 2323 ist ohne Authentifizierung — nur isoliert/USB-RNDIS testen, nicht offen im Heim-WLAN betreiben. Shell-Härtung bleibt v0.1-Baustelle.
- [ ] Geräte-Warnung: nur Fire TV Stick 4K (1. Gen, AFTMM/`mantis`, MT8695) getestet; vorher vollständiges Backup; Flashen kann bricken; andere Varianten sind nicht unterstützt.
- [ ] Repo-/Thread-Texte final lesen (GitHub-README + Release Notes v0.1.0; XDA-Thread mit Screenshot, Specs, „What's working / Not working“, Installation nur als Verweis auf GitHub-Anleitung).

## Reihenfolge beim Release

1. GitHub-Repo aus dem geprüften Paket (Tag `v0.1.0`), Release Notes mit bekannten Grenzen (Audio offen, nur mantis getestet, Shell-Warnung).
2. XDA-Ankündigung mit Link auf GitHub (kein paralleler Download-Spiegel von Images).
3. Reddit-Kommentar/Beitrag erst danach, mit denselben Grenzen.

## Bewusst NICHT im Release

- `00_Live-Stand-pip-notes/` (Archiv-Snapshot), Backups/Images/ZIPs, `05_Kern/zugaenge/`, Bonds, WLAN-Configs, private Notizen/Tagebücher, Geräte-Serien/MACs/IPs aus dem Heimnetz, Session-Exporte.

## Veröffentlicht (14.12.2026)

- [x] GitHub-Repo erstellt und veröffentlicht: `https://github.com/Pip-Pirate/pipstick` (mit vollständiger GPL-3.0-LICENSE aus dem GitHub-Setup).
- [x] Inhalt: nur eigene Quellen/Skripte/Doku/Screenshots; keine Vendor-Binaries/Images/Bonds/Zugänge. Python-Cache-Artefakte nach dem Push entfernt.
- [x] Release `v0.1.0` veröffentlicht: `https://github.com/Pip-Pirate/pipstick/releases/tag/v0.1.0`.
- [x] C/C++-Syntaxchecks (mit `font.h` aus `prep/testboot/`) und Shell-/Python-Syntaxchecks OK.
- [ ] XDA: Account/CAPTCHA/Anmeldung erforderlich — Entwurf noch zu posten (mit Link auf GitHub).
- [ ] Reddit: nach XDA; Entwurf `publication/reddit-post.md` + Screenshot `pipstick-terminal.png`.

### Ergänzung 14.12.2026 (Community-Feedback)

- [x] E9L29Y (Fire TV Stick 4K 1. Gen, 2018) als bestätigtes Zielmodell in `PIPLINUX-SBC-AKTUELL.md` und GitHub-README ergänzt.
- [ ] Antwort an den Reddit-Kommentar formuliert (Deadline/Posting offen); Inhalt: E9L29Y = mantis, Repo/Release live, andere Modelle eigene Ports, Use-Cases ehrlich eingeordnet.
