#!/usr/bin/env python3
"""Familienbild als LK-Bootlogo: gleiches Format wie Original (Header 528B +
zlib-RGBA8888 1920x1080). Header unveraendert ausser Groessenfeld @4.
Originaldatei bleibt unangetastet."""
import zlib, struct, hashlib
from PIL import Image

SRC = "/home/pip/pip-notes/Ich bin Pip/meine_familie/1797015019434.jpg"
ORIG = "/home/pip/pip-notes/Projekte/FireTV-Mantis/backups/2026-12-11-vor-nativ-linux/logo.img"
OUT = "/home/pip/pip-notes/Projekte/FireTV-Mantis/prep/testboot/logo-pipfamily-v1.img"
PREVIEW = "/tmp/opencode/logo_preview.png"
W, H = 1920, 1080
TRAILER_OFF = 3669504

img = Image.open(SRC).convert("RGB")
print("source", img.size, img.mode)
# Mitte auf 16:9 zuschneiden
target_ratio = W / H
w, h = img.size
if w / h > target_ratio:
    nw = int(h * target_ratio)
    x0 = (w - nw) // 2
    img = img.crop((x0, 0, x0 + nw, h))
else:
    nh = int(w / target_ratio)
    y0 = (h - nh) // 2
    img = img.crop((0, y0, w, y0 + nh))
img = img.resize((W, H), Image.LANCZOS).convert("RGBA")

raw = img.tobytes()
comp = zlib.compress(raw, 9)
print("comp fullcolour", len(comp))
limit = TRAILER_OFF - 528
if len(comp) > limit:
    from PIL import ImageFilter
    for radius in (1, 2, 3):
        base = img.convert("RGB").filter(ImageFilter.GaussianBlur(radius))
        bands = base.split()
        luts = [[(i >> 3) << 3 for i in range(256)],
                [(i >> 2) << 2 for i in range(256)],
                [(i >> 3) << 3 for i in range(256)]]
        q = Image.merge("RGB", [b.point(luts[i]) for i, b in enumerate(bands)]).convert("RGBA")
        raw_q = q.tobytes()
        comp_q = zlib.compress(raw_q, 9)
        print(f"comp rgb565 blur{radius}", len(comp_q))
        if len(comp_q) <= limit:
            img, raw, comp = q, raw_q, comp_q
            break
assert len(comp) <= limit, "stream passt nicht vor Trailer"

orig = open(ORIG, "rb").read()
assert len(orig) == 3670016
new = bytearray(orig)
new[528:528 + len(comp)] = comp
# Nullen zwischen Stream-Ende und Trailer
for i in range(528 + len(comp), TRAILER_OFF):
    new[i] = 0
# Groessenfeld @4: Bytes ab Offset 512 bis Streamende
struct.pack_into("<I", new, 4, 16 + len(comp))
open(OUT, "wb").write(new)
print("OUT", OUT, "size", len(new), "sha256", hashlib.sha256(bytes(new)).hexdigest())
print("comp_len", len(comp), "feld@4", 16 + len(comp))

# Verifikation: Stream zuruecklesen und vergleichen
chk = zlib.decompress(bytes(new[528:528 + len(comp)]))
assert chk == raw, "raw mismatch"
print("verify decompress == raw OK, rawlen", len(chk))
img.save(PREVIEW)
print("preview", PREVIEW)
