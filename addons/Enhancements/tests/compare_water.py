"""A traced shot's physical water against tests/blender_water_reference.py's Cycles render of the same scene and waves.

    python compare_water.py <trace folder> <cycles folder> <out folder>

The trace folder is the shot's save (CameraToolsEnhancements.TracedShotSaveScene): its hdr.r11g11b10 is the HDR scene at
the bloom step, our water drawn and nothing graded, in the units the render's are, rows from the bottom. The Cycles
folder's mask.png (the script's --mask) says which pixels are water. Take the shot with bloom, lens softness and the
diffusion filter off; the exposure does not matter. Writes, in the out folder:
  compare.png   the shot (top) and the render (bottom) through the same tone curve
  ratio.png     log2 of the shot over the render on the water, blurred over 8 pixels: blue darker, red brighter, gray even
  regions.tsv   the water in a 6 x 4 grid of the frame: water pixels, mean luminance of each, their log2 ratio
and prints how far the sky, which both share, differs, and the water's mean and spread of log2 ratio. Needs numpy and
mitsuba (for EXR).
"""
import os
import struct
import sys
import zlib

import numpy as np
import mitsuba as mi

mi.set_variant("scalar_rgb")
LUMA = np.array([0.2126, 0.7152, 0.0722])


def save_png(path, rgb):
    h, w, _ = rgb.shape
    rows = np.zeros((h, 1 + 3 * w), np.uint8)
    rows[:, 1:] = np.clip(np.round(rgb * 255), 0, 255).astype(np.uint8).reshape(h, -1)
    chunk = lambda kind, data: struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(rows.tobytes(), 6)) + chunk(b"IEND", b""))


def load_png(path):
    data = open(path, "rb").read()
    w, h = struct.unpack(">II", data[16:24])
    idat, at = b"", 8
    while at < len(data):
        n = struct.unpack(">I", data[at:at + 4])[0]
        if data[at + 4:at + 8] == b"IDAT":
            idat += data[at + 8:at + 8 + n]
        at += 12 + n
    rows = np.frombuffer(zlib.decompress(idat), np.uint8).reshape(h, 1 + 3 * w)
    assert (rows[:, 0] == 0).all(), "only unfiltered rows, as save_png writes them"
    return rows[:, 1:].reshape(h, w, 3) / 255.0


def game_curve(hdr):
    x = np.maximum(hdr, 0) * 0.985
    y = np.clip(x * (1.36 * x + 0.047) / (x * (0.93 * x + 0.56) + 0.14), 0, 1)
    return np.where(y <= 0.0031308, 12.92 * y, 1.055 * np.power(y, 1 / 2.4) - 0.055)


def shrink(image, factor):
    if factor == 1:
        return image
    h, w = image.shape[0] // factor, image.shape[1] // factor
    return image[:h * factor, :w * factor].reshape(h, factor, w, factor, *image.shape[2:]).mean((1, 3))


def blur(image, radius):
    kernel = np.ones(2 * radius + 1) / (2 * radius + 1)
    for axis in (0, 1):
        image = np.apply_along_axis(lambda v: np.convolve(v, kernel, "same"), axis, image)
    return image


def small_float(bits, mantissa):
    e = (bits >> mantissa) & 31
    m = (bits & ((1 << mantissa) - 1)) / float(1 << mantissa)
    return np.where(e == 0, m * 2.0 ** -14, (1 + m) * np.exp2(e.astype(np.float64) - 15))


def main(trace, cycles, out):
    os.makedirs(out, exist_ok=True)
    render = np.array(mi.Bitmap(os.path.join(cycles, "render.exr")), np.float64)[..., :3]
    mask = load_png(os.path.join(cycles, "mask.png"))[..., 0]
    tsv = dict(line.rstrip("\n").split("\t", 1) for line in open(os.path.join(trace, "trace.tsv")) if "\t" in line)
    w, h = int(tsv["width"]), int(tsv["height"])
    bits = np.fromfile(os.path.join(trace, "hdr.r11g11b10"), np.uint32).reshape(h, w)[::-1]
    shot = np.stack([small_float(bits, 6), small_float(bits >> 11, 6), small_float(bits >> 22, 5)], -1)
    factor = w // render.shape[1]
    shot = shrink(shot, factor)
    if shot.shape[:2] != render.shape[:2]:
        sys.exit(f"FAIL the shot shrinks to {shot.shape[1]}x{shot.shape[0]}, the render is {render.shape[1]}x{render.shape[0]}")
    depth = np.fromfile(os.path.join(trace, "depth.r32"), np.float32).reshape(h, w)
    sky = shrink((depth == 0).astype(np.float64), factor) == 1
    if (sky[: sky.shape[0] // 2].mean() < sky[sky.shape[0] // 2:].mean()):
        sky = sky[::-1]
    sky &= mask < 0.01
    residual = np.log2(np.maximum(shot[sky] @ LUMA, 1e-12) / np.maximum(render[sky] @ LUMA, 1e-12))
    channels = np.median(np.log2(np.maximum(shot[sky], 1e-12) / np.maximum(render[sky], 1e-12)), 0)
    print(f"INFO sky, {sky.sum()} pixels: log2(ours / Cycles) {residual.mean():+.3f} mean, {np.abs(residual).mean():.3f} mean absolute, "
          f"median by channel {channels[0]:+.3f} {channels[1]:+.3f} {channels[2]:+.3f}")

    water = mask > 0.99
    ours, theirs = shot @ LUMA, render @ LUMA
    log_ratio = np.log2(np.maximum(blur(ours * water, 4), 1e-12) / np.maximum(blur(theirs * water, 4), 1e-12))
    print(f"INFO water: {water.sum()} pixels, log2(ours / Cycles) {log_ratio[water].mean():+.3f} mean, "
          f"{np.abs(log_ratio[water]).mean():.3f} mean absolute; mean luminance {ours[water].mean():.5g} vs {theirs[water].mean():.5g}")
    for c, name in enumerate("rgb"):
        print(f"INFO water {name}: {shot[water][:, c].mean():.5g} vs {render[water][:, c].mean():.5g}")
    rows, cols = 4, 6
    with open(os.path.join(out, "regions.tsv"), "w") as f:
        f.write("row\tcolumn\tpixels\tours\tcycles\tlog2\n")
        H, W = water.shape
        for r in range(rows):
            line = []
            for c in range(cols):
                box = (slice(r * H // rows, (r + 1) * H // rows), slice(c * W // cols, (c + 1) * W // cols))
                m = water[box]
                if m.sum() < 500:
                    line.append("    .   ")
                    continue
                a, b = ours[box][m].mean(), theirs[box][m].mean()
                f.write(f"{r}\t{c}\t{m.sum()}\t{a:.5g}\t{b:.5g}\t{np.log2(a / b):+.3f}\n")
                line.append(f"{np.log2(a / b):+7.2f} ")
            print("INFO " + "".join(line))
    shown = np.concatenate([game_curve(shot), game_curve(render)], 0)
    save_png(os.path.join(out, "compare.png"), shown)
    t = np.clip(log_ratio / 2, -1, 1)
    color = np.stack([0.5 + 0.5 * np.maximum(t, 0) - 0.3 * np.maximum(-t, 0), 0.5 - 0.3 * np.abs(t), 0.5 + 0.5 * np.maximum(-t, 0) - 0.3 * np.maximum(t, 0)], -1)
    base = game_curve(render) @ LUMA
    save_png(os.path.join(out, "ratio.png"), np.where(water[..., None], color, base[..., None] * 0.5))
    print(f"PASS {out}: compare.png, ratio.png, regions.tsv")


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*sys.argv[1:])
