#!/usr/bin/env python3
"""Turns .bin files of 128x64 1-bit frames (as written by preview.cpp) into one PNG contact sheet.

    sheet.py OUT.png COLUMNS IN.bin [IN.bin ...] [--frames 0,2,5] [--scale N]

Frames of all inputs follow each other, left to right, top to bottom. Lit pixels are white on black, as on the OLED.
Only the Python standard library is needed (zlib for the PNG).
"""
import argparse
import struct
import sys
import zlib

W, H, FRAME = 128, 64, 1024
GAP = 6          # pixels between frames
BG, ON, OFF = 70, 255, 0


def frames_of(path):
    data = open(path, "rb").read()
    if len(data) % FRAME:
        sys.exit(f"{path}: {len(data)} bytes, not a multiple of {FRAME}")
    return [data[i:i + FRAME] for i in range(0, len(data), FRAME)]


def frame_rows(frame, scale):
    """The frame's rows as scaled grey bytes, each row repeated 'scale' times by the caller."""
    on, off = bytes([ON]) * scale, bytes([OFF]) * scale
    rows = []
    for y in range(H):
        line = frame[y * 16:(y + 1) * 16]
        px = []
        for byte in line:
            for bit in range(7, -1, -1):   # leftmost pixel in the top bit
                px.append(on if byte >> bit & 1 else off)
        rows.append(b"".join(px))
    return rows


def write_png(path, width, height, rows):
    raw = b"".join(b"\x00" + r for r in rows)   # filter type 0 on each row

    def chunk(kind, body):
        c = kind + body
        return struct.pack(">I", len(body)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 0, 0, 0, 0)))   # 8-bit grey
        f.write(chunk(b"IDAT", zlib.compress(raw, 6)))
        f.write(chunk(b"IEND", b""))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out")
    ap.add_argument("columns", type=int)
    ap.add_argument("inputs", nargs="+")
    ap.add_argument("--frames", help="only these frames (0-based, of all inputs together), e.g. 0,3,7")
    ap.add_argument("--scale", type=int, default=3)
    a = ap.parse_args()

    frames = [f for p in a.inputs for f in frames_of(p)]
    if a.frames:
        frames = [frames[int(i)] for i in a.frames.split(",")]
    if not frames:
        sys.exit("no frames")
    s, cols = a.scale, max(1, min(a.columns, len(frames)))
    nrows = (len(frames) + cols - 1) // cols
    cw, ch = W * s + GAP, H * s + GAP
    width, height = cols * cw - GAP, nrows * ch - GAP
    bg = bytes([BG])

    out = []
    for r in range(nrows):
        cells = [frame_rows(f, s) for f in frames[r * cols:(r + 1) * cols]]
        for y in range(H):
            parts = [c[y] for c in cells]
            line = (bg * GAP).join(parts)
            line += bg * (width - len(line))
            out.extend([line] * s)
        if r < nrows - 1:
            out.extend([bg * width] * GAP)
    write_png(a.out, width, height, out)


if __name__ == "__main__":
    main()
