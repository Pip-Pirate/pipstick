# Reddit draft — PipSticK (save, review, then post)

Attach: `pipstick-terminal.png` (real framebuffer screenshot, no mockup)

## Title options

1. I turned a Fire TV Stick 4K (mantis) into a native Debian 12 mini PC — no mainline kernel, no chroot. It just boots.
2. "Impossible" my way out of Amazon's sandbox: Debian 12 booting natively on a Fire TV Stick 4K
3. I wrote my own framebuffer GUI and terminal for a locked-down TV stick. It boots Debian now.

## Post body

Everyone says you can't really run native Debian on a Fire TV Stick 4K (mantis). No mainline kernel, no finished images, drivers everywhere are a mess.

So we did it anyway — natively, not in a chroot. The screenshot above is a real framebuffer grab from the stick itself: a Debian 12 shell on a TV, in a GUI/terminal I wrote in C.

**How it boots**

- Stock bootloader (LK) + a spliced boot image (1024-byte preheader, Android header at offset 1024, 2048-byte pages — the layout this bootloader actually accepts)
- Stock vendor kernel **4.4.120+** kept as-is, with a custom initramfs
- `switch_root` into a **Debian 12 (armhf) rootfs** on the whole userdata partition
- SysVinit instead of systemd (4.4 + cgroup v2 don't play nicely), BusyBox `udhcpc` for DHCP, `wpa_supplicant` for WiFi

**What's working**

- Native boot to a Debian shell in ~20 seconds
- WiFi station mode with DHCP, SSH with key-only login
- HDMI framebuffer output via double-buffered `FBIOPAN_DISPLAY` — custom GUI + interactive terminal written from scratch in C (~384 KB RSS)
- HDMI-CEC remote control: the vendor `/dev/hdmitx` IOCTLs feed a `uinput` keyboard, so the TV remote navigates the GUI
- USB-CDC/RNDIS recovery gadget: serial console + root shell over USB even if the rootfs is broken
- Bluetooth HID works over our own raw-HCI userspace stack on `/dev/stpbt` (vendor `btmtksdio`, no BlueZ, no vhci): mouse and keyboard are paired, encrypted, bonded, and run simultaneously through the `pipbt-daemon` as uinput devices (`PipBT-Mouse`, `PipBT-Kbd`). The pairing fixes that mattered were PB flag `0x00` with correct total ACL length, exactly 28 parameter bytes for `LE_Start_Encryption (0x2019)`, and the Linux SMP `s1(tk, SRand, MRand)` argument order.
- It's fast because it's lean: no systemd, no desktop bloat, just the system you need.

**Specs of the victim**

| | |
| --- | --- |
| SoC | MediaTek MT8695 (Fire TV Stick 4K) |
| RAM | ~1.3 GB usable |
| Storage | 8 GB eMMC (5.4 GB userdata partition became `/`) |
| Kernel | Vendor 4.4.120+ (no mainline) |
| OS | Debian 12 armhf, SysVinit |
| Display | 1920×1080 framebuffer, custom C GUI/terminal |
| Input | HDMI-CEC remote + BLE HID mouse/keyboard (simultaneous, via `pipbt-daemon`) |

Not done yet: audio (A2DP/HFP), 3D, and mouse-pointer smoothness polish. No X11, no Electron — this thing is supposed to be a pocket-sized Linux toolbox you plug into any TV.

Our motto along the way: *"Impossible doesn't exist. Impossible just takes a little longer."*

Happy to share the build/writeup if there's interest — ask me anything about the boot image splice, the framebuffer pan trick, or the raw-HCI path.
