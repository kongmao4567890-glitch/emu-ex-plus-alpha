#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
gen-filter-masks.py

Generates the pattern textures the dot / LCD / scanline display filters tile
over the picture, one tile per source pixel:

    python3 tools/gen-filter-masks.py [EmuFramework/res/shaders]

Why textures: evaluated per screen pixel, a pattern with one period per
source pixel aliases -- a phone puts 3.6 or 4.8 screen pixels on a source
pixel, so neighbouring dots land on the screen grid at different phases and
come out visibly different. The overlay LCD grid never had the problem
because it is a mipmapped texture: the GPU averages it over each screen
pixel's footprint (trilinear filtering), which is exactly the prefiltering
the pattern needs. The filters now take their pattern from a texture too,
sampled with REPEAT and trilinear mipmaps.

Every texel is the area average of the pattern over that texel (8x8
samples), so level 0 is already correctly filtered and the GPU's 2x2 box
mipmaps carry on from there.

Each mask is periodic and symmetric about the cell centre, so it joins up
across tile edges and mipmapping never blends unrelated values.

Channels (8-bit, alpha always 255 so an alpha-premultiplying decoder leaves
the colour channels alone), all scaled by 1/MASK_SCALE in the file:

  dot*-mask.png       R = weight of the pixel's own dot, G = weight of the
                      neighbours' glow (see dot-f.txt)
  zfast-lcd-mask.png  R = LCD cell brightness
  lcd1x-mask.png      R = LCD row/column brightness
  scanlines-abs-mask.png  R = scanline brightness
"""

import math
import os
import struct
import sys
import zlib

SIZE = 64          # texels per source pixel (power of two: GLES2 REPEAT + mipmaps)
SUB = 8            # samples per texel axis for the area average
MASK_SCALE = 2.0   # stored = value / MASK_SCALE; the shaders multiply it back


def write_png(path, size, pixel):
    rows = []
    for y in range(size):
        row = bytearray([0])
        for x in range(size):
            r, g, b = pixel(x, y)
            row += bytes((r, g, b, 255))
        rows.append(bytes(row))
    raw = b''.join(rows)

    def chunk(kind, body):
        return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body) & 0xffffffff)
    data = (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', size, size, 8, 6, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))
    with open(path, 'wb') as fh:
        fh.write(data)


def area_average(fn, x, y):
    """Mean of fn(u, v) over texel (x, y); u, v in cell units [0, 1)."""
    acc = None
    for sy in range(SUB):
        for sx in range(SUB):
            u = (x + (sx + 0.5) / SUB) / SIZE
            v = (y + (sy + 0.5) / SUB) / SIZE
            val = fn(u, v)
            acc = list(val) if acc is None else [a + b for a, b in zip(acc, val)]
    return [a / (SUB * SUB) for a in acc]


def encode(values):
    out = []
    for i in range(3):
        v = values[i] if i < len(values) else 0.0
        out.append(max(0, min(255, int(math.floor(v / MASK_SCALE * 255.0 + 0.5)))))
    return out


# Themaister's Dot ('Dot 'n bloom'): every source pixel is a dot exp(-gamma*d)
# of its colour, its neighbours' dots glow into it, and the result is
# mix(1.2 * own, own + neighbours, blend). The colour-dependent "shine" term
# (+-5% on the falloff) is left out: it can't be baked into a mask.
DOT_BLEND = 0.65
DOT_VARIANTS = {
    'dot-mask.png': (2.4, [(dx, dy) for dy in (-1, 0, 1) for dx in (-1, 0, 1) if (dx, dy) != (0, 0)]),
    'dot-cross-mask.png': (2.0, [(1, 0), (-1, 0), (0, 1), (0, -1)]),
    'dot-diagonal-mask.png': (2.0, [(1, 1), (-1, 1), (1, -1), (-1, -1)]),
}


def dot_fn(gamma, neighbours):
    own_weight = 1.2 * (1.0 - DOT_BLEND) + DOT_BLEND

    def fn(u, v):
        du, dv = u - 0.5, v - 0.5
        own = own_weight * math.exp(-gamma * math.hypot(du, dv))
        glow = DOT_BLEND * sum(math.exp(-gamma * math.hypot(du - nx, dv - ny)) for nx, ny in neighbours)
        return own, glow
    return fn


def zfast_lcd(u, v):
    # zfast_lcd: border darkening from the Chebyshev distance to the centre
    y = max(abs(u - 0.5), abs(v - 0.5))
    y *= y
    yy = y * y
    return (1.0 - 14.0 * (yy - 2.7 * yy * y),)


def lcd1x(u, v):
    # lcd1x: sine rows and columns, the dark lines between pixels
    yfactor = (16.0 + math.sin(2.0 * math.pi * (v - 0.25))) / 17.0
    xfactor = (4.0 + math.sin(2.0 * math.pi * (u - 0.25))) / 5.0
    return (yfactor * xfactor,)


def scanlines_abs(u, v):
    # Scanlines Sine Absolute Value: |sin| per source line, amplitude 1.25
    return (abs(math.sin(math.pi * v)) * 1.25,)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
        os.path.dirname(os.path.abspath(__file__)), '..', 'EmuFramework', 'res', 'shaders')
    masks = {name: dot_fn(gamma, nb) for name, (gamma, nb) in DOT_VARIANTS.items()}
    masks['zfast-lcd-mask.png'] = zfast_lcd
    masks['lcd1x-mask.png'] = lcd1x
    masks['scanlines-abs-mask.png'] = scanlines_abs
    for name, fn in masks.items():
        texels = [[encode(area_average(fn, x, y)) for x in range(SIZE)] for y in range(SIZE)]
        peak = max(max(c for c in px) for row in texels for px in row) / 255.0 * MASK_SCALE
        if peak >= MASK_SCALE * 0.999:
            raise SystemExit('%s saturates the 8-bit range; raise MASK_SCALE' % name)
        write_png(os.path.join(out, name), SIZE, lambda x, y, t=texels: t[y][x])
        print('%-24s %dx%d  peak %.3f' % (name, SIZE, SIZE, peak))


if __name__ == '__main__':
    main()
