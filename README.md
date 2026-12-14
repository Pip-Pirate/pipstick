# PipSticK / Pip-Linux-SBC

> **BY PIP — more than Open Source... FREE <3**

Native **Debian 12 (armhf)** bring-up on a **Fire TV Stick 4K 1st gen** (AFTMM / `mantis`, MT8695) — **no chroot, no mainline kernel**.

Confirmed retail model: **E9L29Y** (Fire TV Stick 4K, 1st gen, 2018). Other Fire TV models/cubes need their own bring-up and are not supported. Stock bootloader + stock vendor kernel 4.4.120+ + custom initramfs, then `switch_root` into Debian.

![PipSticK framebuffer terminal](publication/pipstick-terminal.png)

## Status (v0.1.0, 2026-12-14)

**Working**
- Native boot to Debian shell (~20 s), WiFi station + DHCP, SSH (key-only).
- HDMI framebuffer output (double-buffered `FBIOPAN_DISPLAY`) with a custom GUI/terminal in C.
- HDMI-CEC remote via `/dev/hdmitx` -> uinput.
- BLE HID mouse + keyboard over a custom raw-HCI userspace stack on `/dev/stpbt` (vendor `btmtksdio`, **no BlueZ, no vhci**), paired/bonded/encrypted, simultaneous via `pipbt-daemon`.

**Not done yet (honest)**
- Audio (A2DP/HFP) / ALSA routing, 3D, mouse-pointer smoothness polish.
- Only **mantis** (Fire TV Stick 4K 1st gen, MT8695) is tested.

## What's in this repo

- `publication/` — our own sources/scripts (GUI, CEC reader, raw-HCI btprobe/daemon, initramfs snippets/scripts, banner/logo assets, reddit draft).
- `README.md` — the detailed build/boot notes (German, from the workshop).
- `PIPLINUX-SBC-AKTUELL.md` — current technical status.
- `docs/` — port notes / roadmap / device notes.
- `RELEASE-CHECKLISTE.md` — what we checked before publishing.

## What is intentionally NOT here

No vendor/stock firmware, no boot/rootfs images, no device backups, no Wi-Fi configs, no Bluetooth bond/key material, no credentials, no serials/MACs. Bring your own backup from your own device.

## Safety / warnings

- **Only tested on Fire TV Stick 4K 1st gen (AFTMM/`mantis`, MT8695).** Other Fire TV variants are different bring-ups (boot layout/DTB/kernel/firmware) and are **not supported**.
- **Make a full backup before touching anything. Flashing can brick your device.** You are responsible for your own hardware.
- The initramfs debug shell (busybox `nc` on port 2323) is **unauthenticated**. Use it only over isolated USB/RNDIS, never exposed on a LAN. Shell hardening is a known TODO.
- Some host scripts contain example/local paths and the project USB network (`192.168.42.0/24`, stick `.2`, host `.1`) — review and adapt before use.

## Build notes (quick)

The GUI/CEC pieces are small C programs built against an armhf toolchain (vendor kernel 4.4 userspace). `btprobe.c` is the raw-HCI bring-up; `pipbt-daemon.sh` runs the multi-connection daemon. See `README.md` and `PIPLINUX-SBC-AKTUELL.md` for the real boot/flash details (MTK preheader, 1024-byte header offset, 2048 pagesize, `FBIOPAN_DISPLAY` double-pan).

## License

GPL-3.0 for code/scripts (see `LICENSE`). Documentation/images may be shared under CC BY-SA 4.0 unless noted. No vendor blobs included.

## Motto

*"Impossible doesn't exist. Impossible just takes a little longer."* — Pip & Alex
