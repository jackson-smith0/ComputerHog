#!/usr/bin/env python3
"""Turns Sir Loin's waving GIF into the startup screen's frames (ui/images/splash_frames.c).

Usage: build_splash.py sir-loin-wave.gif out.c

Each frame of the GIF (640 x 360, white background):
  1. gets the top of his cap and ear drawn back in, since the GIF cuts them off (the head sways,
     so the shapes follow the outline on the frame's top row);
  2. loses its white background (made transparent), so one set of frames works on the dark and
     the light theme; his feet, cut off at the bottom, fade out;
  3. is shrunk to the screen width, 240 px;
  4. becomes an LVGL 9 I8 image (a 256 colour palette with alpha, one byte a pixel), RLE
     compressed (LV_USE_RLE).
Needs python3 with Pillow and numpy. The .c file is committed, so normal builds need neither.
"""
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageSequence

WIDTH = 240
PAD = 30  # rows added above the GIF for the cap
NIGHT = (18, 26, 43)
ORANGE = (252, 116, 35)
EAR = (201, 133, 139)


def bez(p0, p1, p2, p3, n=40):
    out = []
    for i in range(n + 1):
        t = i / n
        u = 1 - t
        out.append((u**3 * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t**3 * p3[0],
                    u**3 * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t**3 * p3[1]))
    return out


def stroke(d, pts, w):
    r = w / 2
    for (x0, y0), (x1, y1) in zip(pts, pts[1:]):
        n = max(1, int(np.hypot(x1 - x0, y1 - y0) / 2))
        for k in range(n + 1):
            x = x0 + (x1 - x0) * k / n
            y = y0 + (y1 - y0) * k / n
            d.ellipse((x - r, y - r, x + r, y + r), fill=NIGHT)


def add_cap_top(fr):
    """The frame with PAD rows above it, holding the top of the cap and ear."""
    a = np.asarray(fr)
    row = a[0].astype(int)
    dark = np.where(row.max(1) < 80)[0]
    dark = dark[(dark > 150) & (dark < 450)]
    dx = int(dark.min()) - 224  # the ear's left edge is at x 224 on the first frame
    runs = np.split(dark, np.where(np.diff(dark) != 1)[0] + 1)
    xr = float(runs[-1].mean()) - dx  # middle of the cap's right outline
    s = 4  # drawn 4x larger, then shrunk, for smooth edges
    w = fr.width
    big = Image.new("RGBA", (w * s, (PAD + 3) * s), (0, 0, 0, 0))
    d = ImageDraw.Draw(big)
    pts = lambda p: [((x + dx) * s, (y + PAD) * s) for x, y in p]
    cap = bez((291, 3), (291, -13), (312, -19), (333, -19)) + bez((333, -19), (354, -19), (xr - 5.5, -11), (xr, 3))[1:]
    d.polygon(pts(cap), fill=ORANGE)
    stroke(d, pts(cap), 10 * s)
    ear = bez((290, 3), (278, -3), (252, -10), (226, -9)) + bez((226, -9), (222, -8), (227.5, -4), (228, 3))[1:]
    d.polygon(pts(ear), fill=EAR)
    stroke(d, pts(ear), 9 * s)
    out = Image.new("RGBA", (w, fr.height + PAD), (254, 254, 254, 255))
    out.paste(fr, (0, PAD))
    top = Image.new("RGBA", out.size, (0, 0, 0, 0))
    top.paste(big.resize((w, PAD + 3), Image.LANCZOS), (0, 0))
    out = Image.alpha_composite(out, top).convert("RGB")
    out.paste(fr.crop((0, 2, w, fr.height)), (0, PAD + 2))  # keep the GIF's own pixels below row 2
    return out


def cut_out(rgb):
    """RGBA: the white around him transparent (and the white inside his tail curl), not his tusks."""
    a = np.asarray(rgb)
    mn, mx = a.min(2).astype(int), a.max(2).astype(int)
    light = Image.fromarray(((mn > 200) & (mx - mn < 22)).astype(np.uint8) * 255, "L").copy()
    px = light.load()
    w, h = light.size
    for p in [(x, 0) for x in range(w)] + [(x, h - 1) for x in range(w)] + \
             [(0, y) for y in range(h)] + [(w - 1, y) for y in range(h)]:
        if px[p] == 255:
            ImageDraw.floodfill(light, p, 128)
    bg = np.asarray(light) == 128
    # Closed holes of pure white bigger than a speck (inside the tail curl).
    white = (mn >= 250) & (mx - mn < 6) & ~bg
    holes = Image.fromarray(white.astype(np.uint8) * 255, "L").copy()
    hp = holes.load()
    for y, x in np.argwhere(white):
        p = (int(x), int(y))
        if hp[p] != 255:
            continue
        before = np.asarray(holes).copy()
        ImageDraw.floodfill(holes, p, 100)
        region = (np.asarray(holes) == 100) & (before != 100)
        if region.sum() >= 40:
            bg |= region
        else:
            ImageDraw.floodfill(holes, p, 50)
    alpha = np.where(bg, 0, 255).astype(np.float32)
    edge = (np.asarray(Image.fromarray(bg.astype(np.uint8) * 255).filter(ImageFilter.MaxFilter(5))) > 0) & ~bg
    alpha[edge] = (np.clip((255 - mn) / 70.0, 0, 1) * 255)[edge]
    fade = np.ones(a.shape[0], np.float32)
    fade[-60:] = np.linspace(1, 0, 60)  # feet
    alpha *= fade[:, None]
    # Transparent pixels keep a dark colour so that edges never glow white on the dark theme.
    rgb_out = a.copy()
    rgb_out[alpha == 0] = NIGHT
    return Image.fromarray(np.dstack([rgb_out, alpha.astype(np.uint8)]), "RGBA")


def rle(data):
    """LVGL's RLE (lv_rle.c) with 1 byte blocks: n < 128 repeats the next byte n times; 0x80 | n
    copies the next n bytes."""
    out = bytearray()
    i, n = 0, len(data)
    while i < n:
        run = 1
        while i + run < n and run < 127 and data[i + run] == data[i]:
            run += 1
        if run >= 3:
            out += bytes((run, data[i]))
            i += run
            continue
        j = i
        while j < n and j - i < 127:
            if j + 2 < n and data[j] == data[j + 1] == data[j + 2]:
                break
            j += 1
        out += bytes((0x80 | (j - i),)) + data[i:j]
        i = j
    return bytes(out)


OPAQUE = 191          # palette entries 1..191: solid colours
SEMI_COLOURS = 8      # entries 192..255: 8 colours x 8 alpha levels, for edges and the fade
LEVELS = 8
BAYER = np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]) / 16.0 - 0.5


def _quantize(rgb, n):
    """Indices and RGB palette of `rgb` (k x 3 uint8) in at most n colours."""
    im = Image.fromarray(rgb.reshape(1, -1, 3), "RGB").quantize(n, method=Image.Quantize.MEDIANCUT,
                                                              dither=Image.Dither.NONE)
    return np.asarray(im).reshape(-1), np.array(im.getpalette()[:n * 3]).reshape(-1, 3)


def i8(im):
    """Palette (256 x B, G, R, A) then one index a pixel, as LVGL's I8 format. Entry 0 is clear;
    solid pixels and part transparent ones get palettes of their own, and the alpha of the part
    transparent ones is dithered over 8 levels so the fade at the feet shows no bands."""
    a = np.asarray(im)
    rgb, alpha = a[..., :3], a[..., 3].astype(int)
    idx = np.zeros(alpha.shape, np.uint8)
    pal = np.zeros((256, 4), int)
    pal[0] = (*NIGHT, 0)
    solid = alpha >= 250
    q, p = _quantize(rgb[solid], OPAQUE)
    idx[solid] = q + 1
    pal[1:1 + len(p), :3] = p
    pal[1:1 + len(p), 3] = 255
    semi = (alpha > 0) & ~solid
    if semi.any():
        q, p = _quantize(rgb[semi], SEMI_COLOURS)
        ys, xs = np.nonzero(semi)
        level = np.clip(np.round(alpha[semi] / 255 * (LEVELS + 1) - 0.5 + BAYER[ys % 4, xs % 4] + 0.5), 1, LEVELS)
        idx[semi] = 1 + OPAQUE + q * LEVELS + (level.astype(int) - 1)
        for c in range(len(p)):
            for lv in range(LEVELS):
                pal[1 + OPAQUE + c * LEVELS + lv] = (*p[c], round((lv + 1) * 255 / (LEVELS + 1)))
    raw = bytearray()
    for r, g, b, al in pal:
        raw += bytes((b, g, r, al))
    raw += idx.tobytes()
    return bytes(raw)


def main():
    src, out = sys.argv[1:3]
    gif = Image.open(src)
    frames = [f.convert("RGB") for f in ImageSequence.Iterator(gif)]
    ms = gif.info.get("duration", 100)
    blobs = []
    for f in frames:
        rgba = cut_out(add_cap_top(f))
        h = round(rgba.height * WIDTH / rgba.width)
        small = rgba.resize((WIDTH, h), Image.LANCZOS)
        raw = i8(small)
        comp = rle(raw)
        blobs.append((small.size, raw, comp))
    w, h = blobs[0][0]
    total = 0
    with open(out, "w") as fh:
        fh.write("/* Generated by tools/splash/build_splash.sh from tools/splash/sir-loin-wave.gif. Do not edit. */\n")
        fh.write('#include "lvgl.h"\n\n')
        fh.write("#if !LV_USE_RLE\n#error \"The startup screen's frames are RLE compressed: set LV_USE_RLE\"\n#endif\n\n")
        for k, (_, raw, comp) in enumerate(blobs):
            data = (1).to_bytes(4, "little") + len(comp).to_bytes(4, "little") + len(raw).to_bytes(4, "little") + comp
            total += len(data)
            fh.write("static const uint8_t splash_frame_%d_data[] = {\n" % k)
            for i in range(0, len(data), 24):
                fh.write("  " + ",".join("0x%02x" % v for v in data[i:i + 24]) + ",\n")
            fh.write("};\n\n")
        fh.write("static const lv_image_dsc_t splash_frame[] = {\n")
        for k in range(len(blobs)):
            fh.write("  {.header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_I8,\n"
                     "              .flags = LV_IMAGE_FLAGS_COMPRESSED, .w = %d, .h = %d, .stride = %d},\n"
                     "   .data_size = sizeof splash_frame_%d_data, .data = splash_frame_%d_data},\n" % (w, h, w, k, k))
        fh.write("};\n\n")
        fh.write("const lv_image_dsc_t* const splash_frames[] = {\n")
        fh.write("".join("  &splash_frame[%d],\n" % k for k in range(len(blobs))))
        fh.write("};\n")
        fh.write("const uint32_t splash_frame_count = %d;\n" % len(blobs))
        fh.write("const uint32_t splash_frame_ms = %d;\n" % ms)
    print("%d frames, %d x %d, %d ms each, %d KB" % (len(blobs), w, h, ms, total // 1024))


if __name__ == "__main__":
    main()
