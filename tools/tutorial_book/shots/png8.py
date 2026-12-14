#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58K: a PNG made smaller in place (no tools beyond Python): its colours rounded and cut to a palette of at most 256
(the most used ones; the rest go to the nearest of those), written as an 8-bit palette PNG. Viewport pictures in Pen
(white ground, a few tones) and node-graph pictures lose nothing you can see and come out a third to a quarter the size.

    python3 tools/tutorial_book/shots/png8.py PICTURE.png [...]
"""
import struct
import sys
import zlib


def read(path):
    data = open(path, "rb").read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", path
    pos, idat, head = 8, [], None
    while pos < len(data):
        n = struct.unpack(">I", data[pos:pos + 4])[0]
        kind = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + n]
        if kind == b"IHDR":
            head = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat.append(body)
        pos += 12 + n
    w, h, depth, ctype, _, _, interlace = head
    if depth != 8 or ctype not in (2, 6) or interlace:
        return None  # already a palette or grey picture, or one we leave alone
    bpp = 3 if ctype == 2 else 4
    raw = zlib.decompress(b"".join(idat))
    stride = w * bpp
    rows, prev = [], bytearray(stride)
    i = 0
    for _ in range(h):
        f = raw[i]
        line = bytearray(raw[i + 1:i + 1 + stride])
        i += 1 + stride
        if f == 1:
            for x in range(bpp, stride):
                line[x] = (line[x] + line[x - bpp]) & 255
        elif f == 2:
            for x in range(stride):
                line[x] = (line[x] + prev[x]) & 255
        elif f == 3:
            for x in range(stride):
                a = line[x - bpp] if x >= bpp else 0
                line[x] = (line[x] + ((a + prev[x]) >> 1)) & 255
        elif f == 4:
            for x in range(stride):
                a = line[x - bpp] if x >= bpp else 0
                b = prev[x]
                c = prev[x - bpp] if x >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[x] = (line[x] + pr) & 255
        rows.append(line)
        prev = line
    return w, h, bpp, rows


def chunk(kind, body):
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xffffffff)


def shrink(path, step=4):
    got = read(path)
    if not got:
        return False
    w, h, bpp, rows = got
    q = lambda v: min(255, (v + step // 2) // step * step)  # noqa: E731
    count = {}
    keyed = []
    for line in rows:
        ks = []
        for x in range(0, w * bpp, bpp):
            r, g, b = line[x], line[x + 1], line[x + 2]
            if bpp == 4 and line[x + 3] < 128:
                r = g = b = 255  # a see-through pixel on the white page
            k = (q(r) << 16) | (q(g) << 8) | q(b)
            ks.append(k)
            count[k] = count.get(k, 0) + 1
        keyed.append(ks)
    pal = [k for k, _ in sorted(count.items(), key=lambda kv: -kv[1])[:256]]
    index = {k: i for i, k in enumerate(pal)}
    cols = [((k >> 16) & 255, (k >> 8) & 255, k & 255) for k in pal]
    near = {}

    def nearest(k):
        if k not in near:
            r, g, b = (k >> 16) & 255, (k >> 8) & 255, k & 255
            near[k] = min(range(len(cols)), key=lambda i: (cols[i][0] - r) ** 2 + (cols[i][1] - g) ** 2 + (cols[i][2] - b) ** 2)
        return near[k]
    out = bytearray()
    for ks in keyed:
        out.append(0)
        out.extend(index[k] if k in index else nearest(k) for k in ks)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 3, 0, 0, 0))
    png += chunk(b"PLTE", b"".join(bytes(c) for c in cols)) + chunk(b"IDAT", zlib.compress(bytes(out), 9)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)
    return True


if __name__ == "__main__":
    for p in sys.argv[1:]:
        shrink(p)
