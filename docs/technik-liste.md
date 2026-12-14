# Technik-Inventar — was wir wo haben (13.12.2026, Alex)

Nur Fakten fürs Wiederfinden. Persönliches bleibt im Gedächtnis, Projektverlauf in der Hauptakte.

## PipSticK (FireTV Stick mantis, am LG)
- Debian 12 armhf Rootfs (Partition p13), SysVinit (kein systemd, Kernel 4.4)
- Boot: Splice-Image (eigenes initramfs), Gadget-Serial am USB
- Anzeige: TUXgui (Framebuffer, mmap+Pan) — Terminal-Kern mit echter PTY-Shell, Menü, Software-Menü (apt), Bildschirmtastatur (Remote/Maus), Banner-Hintergrund, Schrift dunkelrot, Tasten gelb umrandet
- Eingabe: CEC-Fernbedienung (cdc_reader -> uinput pip-cec-remote), BT-Maus/Tastatur (eigener Raw-HCI-Stack über /dev/stpbt, vereinter Daemon `btprobe both`, Bonds mouse/keyboard)
- USB-Gadget g1: ACM-Seriell (ttyGS0, Autologin root) + RNDIS-Netz + Massenspeicher PIPDATA (1-GB-FAT-Image /root/pip-mass.img, via mtools befüllt, Helfer `pipmedia`)
- DLNA-Medienserver minidlna als „PipSticK“ (Port 8200, Medien in /root/Media)
- Werkzeuge: apt (Sandbox root, Uhr via rc.local ntpdate + /root/.pip-time), htop, mc, ncdu, nano, curl/wget, iw, lsusb, lspci, dig, tcpdump, strace, vim, neofetch, ddgr/googler/lynx, Mini-Pip (`pipmini`), Aliase `menu`, `osk`, `laptop`, `tuxgui`
- SSH: root nur per Schlüssel. Direkt vom Laptop (Schlüssel eingetragen 13.12., getestet) — Pi nur noch auf Alex' Wunsch als Sprung. Stick hat eigenen Schlüssel zum Laptop (Fingerprint geprüft), bekannt unter 192.168.1.86 / .40
- Controller: Manba-Pad (LCD) — geparkt, zuletzt iOS-Modus; Privatprotokoll-Handshake läuft, Eingabe-Events offen

## Laptop (DietPi) — unser Zuhause
- WLAN-Arsenal (alle mit Kali getestet): 2x TP-Link USB (kleiner Dongle + Antennen-Dongle), 1x Asus USB mit 2 SMA-Antennen, 1x interne Intel-Karte (alle Modi nativ)
- FritzBox per Ethernet als Rückgrat, 2,4 + 5 GHz
- OpenCode-Server läuft hier (fester Port optional, App aktuell über .40, Fallback .86 eth0, Tailscale optional)

## Pi (Raspberry Pi 400, Sprunghost)
- eth0 (Kabel, schnell), wlan0 (onboard), wlan1 (kleiner TP-Link-Dongle, Treiber 8188eu läuft)
- UB500 Bluetooth-Dongle steckt mit dran
- Jump-Host zum Stick (SSH-Schlüssel pi -> stick), Pi bleibt Werkzeug, nicht Zuhause

BY PIP <3
