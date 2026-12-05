#!/usr/bin/env python3
"""Draws the FEZ app icon (a block of code as amber words on black, the current line a cyan band) and writes mac/FEZ.icns.
Plain Python, no libraries: the PNG is written by hand with zlib. Needs macOS's iconutil and sips for the last step.
Run from the repo root:   python3 mac/make_icon.py   (or with --ios out.png for the full-square iPad version)"""
import os, struct, subprocess, tempfile, zlib

SIZE = 1024
AMBER = (255, 210, 26)
CYAN = (0, 220, 230)           # the scope's colour in the app
BLACK = (0, 0, 0)

# The icon is one page of code, the way the editor shows a block: six lines made of words (bars), with the current line
# as a cyan band holding black words. The numbers below are in pixels of a plate 824 wide (the rounded square of the
# normal icon: 1024 with a 100 margin); draw() scales them for a different margin.
LINES = [[3, 2, 4], [5, 3], [2, 2, 3, 2], [6, 3], [4, 4], [3, 5]]   # each number is one word, that many units wide; a gap of one unit follows it
CURRENT = 3                    # the line shown as a cyan band
UNIT = 42                      # width of one unit
BAR_H = 62                     # height of one line
PITCH = 104                    # distance from one line to the next
WORDS_LEFT = 137               # from the plate's left edge to the first word
BAND_PAD_Y = 21                # the band is this much taller than the line, above and below
BAND_LEFT, BAND_W = 97, 631    # the band's left edge from the plate's left edge, and its width
CORNER = 6                     # rounded corner of each word

def draw(margin=100, radius=185):
    k = (SIZE - 2 * margin) / 824.0                 # 1.0 for the normal icon; a full-square icon (margin 0) is larger
    u, bar_h, pitch = round(UNIT * k), round(BAR_H * k), round(PITCH * k)
    pad_y, corner = round(BAND_PAD_Y * k), max(1, round(CORNER * k))
    # 1) the page is centred top to bottom: its height is five pitches and one bar
    page_h = (len(LINES) - 1) * pitch + bar_h
    top = margin + (SIZE - 2 * margin - page_h) // 2
    words_left = margin + round(WORDS_LEFT * k)
    band_left, band_right = margin + round(BAND_LEFT * k), margin + round((BAND_LEFT + BAND_W) * k)
    # 2) every word as a rectangle (x0, y0, x1, y1, colour); the band as one more, drawn first so the words sit on it
    bars = []
    for n, words in enumerate(LINES):
        y0 = top + n * pitch
        if n == CURRENT: bars.append((band_left, y0 - pad_y, band_right, y0 + bar_h + pad_y, CYAN, 4 * corner))
        x = words_left
        for w in words:
            colour = BLACK if n == CURRENT else AMBER
            bars.append((x, y0, x + w * u, y0 + bar_h, colour, corner))
            x += (w + 1) * u
    # 3) macOS icons are a rounded square, with a margin round it (the system draws no mask of its own).
    #    For iOS the picture is a plain full square (margin 0, radius 0): iOS rounds the corners itself
    lo, hi = margin, SIZE - margin
    def inside(x, y):
        if not (lo <= x < hi and lo <= y < hi): return False
        cx = min(max(x, lo + radius), hi - 1 - radius)      # nearest point of the inner rectangle
        cy = min(max(y, lo + radius), hi - 1 - radius)
        return (x - cx) ** 2 + (y - cy) ** 2 <= radius ** 2
    def in_bar(b, x, y):
        x0, y0, x1, y1, _, r = b
        if not (x0 <= x < x1 and y0 <= y < y1): return False
        cx = min(max(x, x0 + r), x1 - 1 - r)                # the same nearest-point test, for the rounded corners
        cy = min(max(y, y0 + r), y1 - 1 - r)
        return (x - cx) ** 2 + (y - cy) ** 2 <= r * r
    rows_out = []
    for y in range(SIZE):
        line = bytearray([0])                               # PNG filter byte: none
        here = [b for b in bars if b[1] <= y < b[3]]        # only the bars this row touches (later ones are drawn on top)
        for x in range(SIZE):
            if not inside(x, y):
                line += bytes((0, 0, 0, 0))                 # outside the square: transparent
                continue
            colour = BLACK
            for b in here:
                if in_bar(b, x, y): colour = b[4]
            line += bytes(colour + (255,))
        rows_out.append(bytes(line))
    return b"".join(rows_out)

def png(path, raw):
    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", SIZE, SIZE, 8, 6, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(raw, 9)))
        f.write(chunk(b"IEND", b""))

def header(path, raw, side=64):
    # The Linux window icon (desk/main.c hands it to SDL_SetWindowIcon): the rounded square shrunk to side x side, each
    # output pixel the average of the block of big pixels it covers (a box filter, so the bars stay smooth, not jagged).
    # Colours are averaged weighted by alpha, so the transparent corners do not darken the edge.
    stride, k = 1 + SIZE * 4, SIZE // side
    out = []
    for oy in range(side):
        for ox in range(side):
            r = g = b = a = 0
            for y in range(oy * k, oy * k + k):
                i = y * stride + 1 + ox * k * 4
                for x in range(k):
                    pa = raw[i + 3]; r += raw[i] * pa; g += raw[i + 1] * pa; b += raw[i + 2] * pa; a += pa; i += 4
            out += [r // a, g // a, b // a, a // (k * k)] if a else [0, 0, 0, 0]
    with open(path, "w") as f:
        f.write("/* GENERATED by mac/make_icon.py: do not edit. The app icon, %dx%d, RGBA bytes row by row (the Linux window icon). */\n" % (side, side))
        f.write("#define FEZ_ICON_SIZE %d\nstatic const unsigned char FEZ_ICON[%d] = {\n" % (side, side * side * 4))
        for n in range(0, len(out), 24): f.write("  " + ",".join(str(v) for v in out[n:n + 24]) + ",\n")
        f.write("};\n")

import sys
if len(sys.argv) == 2 and sys.argv[1] == "--header":     # python3 mac/make_icon.py --header: only desk/icon_pixels.h
    header(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "desk", "icon_pixels.h"), draw())
    print("wrote desk/icon_pixels.h")
    sys.exit(0)
if len(sys.argv) == 3 and sys.argv[1] == "--trimui":     # python3 mac/make_icon.py --trimui brick/icon.png: the TrimUI stock firmware's app icon
    # The launcher wants 200x200 artwork centred on a 300x300 canvas (its "icontop" field). The rounded square of the
    # normal icon (1024 with a 100 margin, so 824 across) is scaled to 200 by picking the nearest source pixel; the
    # 50 pixel border stays transparent.
    big, out, side, art, pad, lo = draw(), 300, 1024, 200, 50, 100
    stride = 1 + side * 4                                   # each source row: a filter byte, then RGBA pixels
    rows = []
    for y in range(out):
        line = bytearray([0])
        for x in range(out):
            if pad <= x < pad + art and pad <= y < pad + art:
                sx = lo + (x - pad) * (side - 2 * lo) // art
                sy = lo + (y - pad) * (side - 2 * lo) // art
                i = sy * stride + 1 + sx * 4
                line += big[i:i + 4]
            else: line += bytes((0, 0, 0, 0))
        rows.append(bytes(line))
    SIZE = out                                              # png() writes SIZE into the header
    png(sys.argv[2], b"".join(rows))
    print("wrote", sys.argv[2])
    sys.exit(0)
if len(sys.argv) == 3 and sys.argv[1] == "--ios":        # python3 mac/make_icon.py --ios <out.png>: the 1024 square for an iPad app's asset catalogue
    png(sys.argv[2], draw(0, 0))
    print("wrote", sys.argv[2])
    sys.exit(0)

here = os.path.dirname(os.path.abspath(__file__))
with tempfile.TemporaryDirectory() as tmp:
    big = os.path.join(tmp, "big.png")
    raw = draw()
    png(big, raw)
    header(os.path.join(here, "..", "desk", "icon_pixels.h"), raw)
    iconset = os.path.join(tmp, "FEZ.iconset")
    os.mkdir(iconset)
    # the sizes macOS asks for: each of 16, 32, 128, 256 and 512, at 1x and 2x
    for s in (16, 32, 128, 256, 512):
        for scale in (1, 2):
            px = s * scale
            name = "icon_%dx%d%s.png" % (s, s, "@2x" if scale == 2 else "")
            subprocess.run(["sips", "-z", str(px), str(px), big, "--out", os.path.join(iconset, name)],
                           check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["iconutil", "-c", "icns", iconset, "-o", os.path.join(here, "FEZ.icns")], check=True)
    # Windows icon: a .ico file is a small header, one directory entry per size, then the PNG pictures themselves (allowed since Vista)
    ico_sizes = (16, 32, 48, 64, 128, 256)
    pngs = []
    for px in ico_sizes:
        out = os.path.join(tmp, "ico%d.png" % px)
        subprocess.run(["sips", "-z", str(px), str(px), big, "--out", out], check=True, stdout=subprocess.DEVNULL)
        pngs.append(open(out, "rb").read())
    header = struct.pack("<HHH", 0, 1, len(pngs))                      # reserved, type 1 = icon, count
    offset = 6 + 16 * len(pngs)
    entries = b""
    for px, data in zip(ico_sizes, pngs):
        entries += struct.pack("<BBBBHHII", px % 256, px % 256, 0, 0, 1, 32, len(data), offset)   # 256 is stored as 0
        offset += len(data)
    open(os.path.join(here, "FEZ.ico"), "wb").write(header + entries + b"".join(pngs))
    # keep a PNG of the icon for the README and the GitHub page
    subprocess.run(["sips", "-z", "256", "256", big, "--out", os.path.join(here, "icon.png")],
                   check=True, stdout=subprocess.DEVNULL)
print("wrote mac/FEZ.icns, mac/FEZ.ico, mac/icon.png and desk/icon_pixels.h")
