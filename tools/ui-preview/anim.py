#!/usr/bin/env python3
"""Turns the shots of shots.cpp (or any .bin of 128x64 1-bit frames) into PNGs that look like the OLED up close:
one frame makes a PNG, more make an animated PNG (APNG, which every current browser plays).

    anim.py IN_DIR OUT_DIR [--only a,b] [--scale 4]      # every shot listed in IN_DIR/shots.txt
    anim.py --bin IN.bin OUT.png [--every MS]            # one .bin, MS millis a frame (default 100)

Each pixel of the screen becomes a 4x4 block: 3x3 lit, and a gap that is lit dimly between two lit pixels, so text
stays solid and the pixel grid shows. Frames that don't change are merged, and each frame after the first only
stores the rectangle that changed, so the files stay small. Only the Python standard library is used (zlib).
"""
import argparse
import os
import struct
import sys
import zlib

W, H, FRAME = 128, 64, 1024
SCALE = 4                                     # a pixel is a byte of 4 2-bit pixels: rows need no bit shifting
PALETTE = [(0x05, 0x07, 0x0a),                # 0: the gaps between pixels
           (0x10, 0x15, 0x1a),                # 1: a pixel that is off
           (0xe8, 0xf6, 0xff),                # 2: a pixel that is on
           (0x7c, 0x8e, 0x99)]                # 3: the gap between two lit pixels
BITS = [bytes((b >> (7 - i)) & 1 for i in range(8)) for b in range(256)]   # a byte of the frame as 8 pixels


def pack(c0, c1, c2, c3):
    return c0 << 6 | c1 << 4 | c2 << 2 | c3


# The byte for a pixel in its three lit rows, by (it, the one to its right)
CORE = bytes(pack(*([2 if p else 1] * 3), 3 if p and r else 0) for code in range(4) for p, r in [(code & 1, code >> 1)])
# ... and in the gap row under it, by (it, right, below, below right)
GAP = bytes(pack(*([3 if p and b else 0] * 3), 3 if p and r and b and br else 0)
            for code in range(16) for p, r, b, br in [(code & 1, code >> 1 & 1, code >> 2 & 1, code >> 3)])


def frames_of(path):
    data = open(path, "rb").read()
    if len(data) % FRAME:
        sys.exit(f"{path}: {len(data)} bytes, not a multiple of {FRAME}")
    frames = [data[i:i + FRAME] for i in range(0, len(data), FRAME)]
    # start on something: a viewer that doesn't animate shows the first frame (Live waits dark for packets)
    while len(frames) > 1 and not any(frames[0]):
        frames.pop(0)
    return frames


def scaled(frame):
    """The frame as 256 rows of 128 bytes (512 2-bit pixels each)."""
    px = [b"".join(BITS[b] for b in frame[y * 16:(y + 1) * 16]) + b"\0" for y in range(H)] + [bytes(W + 1)]
    rows = []
    for y in range(H):
        p, q = px[y], px[y + 1]
        core = bytes(CORE[p[x] | p[x + 1] << 1] for x in range(W))
        gap = bytes(GAP[p[x] | p[x + 1] << 1 | q[x] << 2 | q[x + 1] << 3] for x in range(W))
        rows += [core, core, core, gap]
    return rows


def chunk(kind, body):
    c = kind + body
    return struct.pack(">I", len(body)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)


def idat(rows, x0, x1):
    return zlib.compress(b"".join(b"\0" + r[x0:x1] for r in rows), 9)


def changed(a, b):
    """The box of logical pixels (x0, y0, x1, y1) that differ, grown by one up and left (the gaps there change too)."""
    ys = [y for y in range(H) if a[y * 16:(y + 1) * 16] != b[y * 16:(y + 1) * 16]]
    if not ys:
        return None
    xs = [x for x in range(16) if any(a[y * 16 + x] != b[y * 16 + x] for y in ys)]
    x0, x1 = xs[0] * 8, xs[-1] * 8 + 8
    return max(0, x0 - 1), max(0, ys[0] - 1), x1, ys[-1] + 1


def write(path, frames, every):
    """One frame: a PNG. More: an APNG that loops."""
    # merge the frames that don't change: (frame, millis)
    runs = []
    for f in frames:
        if runs and runs[-1][0] == f:
            runs[-1][1] += every
        else:
            runs.append([f, every])
    pw, ph = W * SCALE, H * SCALE
    out = [b"\x89PNG\r\n\x1a\n", chunk(b"IHDR", struct.pack(">IIBBBBB", pw, ph, 2, 3, 0, 0, 0)),
           chunk(b"PLTE", b"".join(bytes(c) for c in PALETTE))]
    if len(runs) == 1:
        out.append(chunk(b"IDAT", idat(scaled(runs[0][0]), 0, W)))
    else:
        out.append(chunk(b"acTL", struct.pack(">II", len(runs), 0)))
        seq = 0
        for i, (f, ms) in enumerate(runs):
            box = (0, 0, W, H) if i == 0 else changed(runs[i - 1][0], f)
            x0, y0, x1, y1 = box
            rows = scaled(f)[y0 * SCALE:y1 * SCALE]
            out.append(chunk(b"fcTL", struct.pack(">IIIIIHHBB", seq, (x1 - x0) * SCALE, (y1 - y0) * SCALE,
                                                  x0 * SCALE, y0 * SCALE, min(ms, 65535), 1000, 0, 0)))
            seq += 1
            data = idat(rows, x0, x1)
            if i == 0:
                out.append(chunk(b"IDAT", data))
            else:
                out.append(chunk(b"fdAT", struct.pack(">I", seq) + data))
                seq += 1
    out.append(chunk(b"IEND", b""))
    with open(path, "wb") as fh:
        fh.write(b"".join(out))
    return len(runs)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("src", nargs="?")
    ap.add_argument("dst", nargs="?")
    ap.add_argument("--bin", nargs=2, metavar=("IN", "OUT"), help="one .bin to one PNG")
    ap.add_argument("--every", type=int, default=100, help="with --bin: millis a frame")
    ap.add_argument("--only", help="only these shots, e.g. home,tour")
    a = ap.parse_args()
    if a.bin:
        n = write(a.bin[1], frames_of(a.bin[0]), a.every)
        print(f"{a.bin[1]}: {n} frames, {os.path.getsize(a.bin[1])} bytes")
        return
    if not a.src or not a.dst:
        ap.error("IN_DIR and OUT_DIR, or --bin IN OUT")
    only = set(a.only.split(",")) if a.only else None
    os.makedirs(a.dst, exist_ok=True)
    total = 0
    for line in open(os.path.join(a.src, "shots.txt")):
        name, every, _ = line.split()
        if only and name not in only:
            continue
        out = os.path.join(a.dst, name + ".png")
        n = write(out, frames_of(os.path.join(a.src, name + ".bin")), int(every))
        size = os.path.getsize(out)
        total += size
        print(f"{name + '.png':22s} {n:4d} frame{'s' if n > 1 else ' '} {size / 1024:7.1f} KB")
    print(f"{'total':22s}      {total / 1024:13.1f} KB")


if __name__ == "__main__":
    main()
