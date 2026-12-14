#!/usr/bin/env python3
"""PSF-Konsole-Schrift (8x16 bevorzugt) als C-Header ausgeben."""
import gzip, struct, glob, os, sys

candidates = []
for pat in ("LatGrkCyr*-Terminus16.psf.gz", "Lat15-Terminus16.psf.gz",
            "Terminus16*.psf.gz", "Lat15-Fixed16.psf.gz", "Fixed16.psf.gz",
            "*-Terminus*.psf.gz"):
    candidates += sorted(glob.glob("/usr/share/consolefonts/" + pat))

chosen = None
for path in candidates:
    raw = gzip.open(path, "rb").read()
    magic = struct.unpack_from("<I", raw, 0)[0]
    if magic == 0x864B50F2:  # PSF2
        version, headersize, flags, length, charsize = struct.unpack_from("<IIIII", raw, 4)
        height, width = struct.unpack_from("<HH", raw, 24)
        data_off = headersize
        glyphs, gsize, gw, gh = length, charsize, width, height
    elif raw[0:2] == b'\x36\x04':  # PSF1: magic2, mode, charsize
        mode, charsize = raw[2], raw[3]
        glyphs = 512 if (mode & 1) else 256
        gsize, gw, gh = charsize, 8, charsize
        data_off = 4
    else:
        continue
    print("candidate", os.path.basename(path), "glyphs", glyphs, "size", gsize, "w/h", gw, gh)
    if gw == 8 and gh in (16, 32):
        chosen = (path, raw[data_off:data_off + glyphs * gsize], glyphs, gsize, gw, gh)
        if gh == 16:
            break

if not chosen:
    print("KEINE PASSENDE SCHRIFT GEFUNDEN")
    sys.exit(1)

path, data, glyphs, gsize, gw, gh = chosen
print("CHOSEN", path, glyphs, gsize, gw, gh)
out = []
out.append(f"#define FONT_W {gw}")
out.append(f"#define FONT_H {gh}")
out.append(f"#define FONT_GLYPHS {glyphs}")
out.append(f"#define FONT_GSIZE {gsize}")
out.append("static const unsigned char font_data[] = {")
for i in range(0, len(data), 16):
    out.append(",".join(str(b) for b in data[i:i+16]) + ",")
out.append("};")
open("/tmp/opencode/font.h", "w").write("\n".join(out) + "\n")
print("font.h geschrieben", len(data), "bytes")
