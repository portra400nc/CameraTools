"""The gather's light against Mitsuba's (tests/mitsuba_reference.py), pixel by pixel.

    compare_mitsuba.py <export folder> <trace folder> [--deck] [--out <png>]

The trace folder is the save the export came from. By default its gather is trace_reference's (reference-gather-*.f32 and
reference.f32's counts, run with the same --drop-class and the method and samples to judge); --deck takes the Deck's own
sums (gather-hit.f32, gather-sky.f32 and history.f32). A pixel's light is (hit + sky) / samples, the quantity Mitsuba's
mean estimates. Prints the luminance ratio and the tint against the reference over all pixels and over three groups by the
reference's sky visibility (open: over 0.5, shade: 0.2 to 0.5, recess: under 0.2), the share of pixels within 10%, and
writes a picture: the gather, the reference, and their luminance ratio (blue darker, red brighter, white equal, full
color at a factor of 2).
"""
import argparse
import json
import os

import numpy as np

LUMA = np.array([0.2126, 0.7152, 0.0722])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("export")
    parser.add_argument("trace")
    parser.add_argument("--deck", action="store_true")
    parser.add_argument("--out")
    args = parser.parse_args()
    info = json.load(open(os.path.join(args.export, "scene.json")))
    w, h, every = info["width"], info["height"], info["every"]
    points = np.fromfile(os.path.join(args.export, "points.f32"), np.float32).reshape(-1, 11)
    ref = np.fromfile(os.path.join(args.export, "mitsuba.f32"), np.float32).reshape(-1, 5)
    x, y = points[:, 0].astype(int), points[:, 1].astype(int)
    prefix = "" if args.deck else "reference-"
    hit = np.fromfile(os.path.join(args.trace, prefix + "gather-hit.f32"), np.float32).reshape(h, w, 4)[y, x]
    sky = np.fromfile(os.path.join(args.trace, prefix + "gather-sky.f32"), np.float32).reshape(h, w, 4)[y, x]
    counts = np.fromfile(os.path.join(args.trace, "history.f32" if args.deck else "reference.f32"), np.float32).reshape(h, w, 4)[y, x, 2]
    ok = counts > 0
    ours = (hit[:, :3] + sky[:, :3]) / np.maximum(counts, 1)[:, None]
    truth, error, visibility = ref[:, :3], ref[:, 3], ref[:, 4]
    lo, lr = ours @ LUMA, truth @ LUMA
    print(f"INFO {ok.sum()} of {len(points)} pixels gathered; the reference's standard error {np.median(error[ok] / np.maximum(lr[ok], 1e-9)):.2%} "
          f"of a pixel's light (median)")
    groups = {"all": ok, "open sky (visibility > 0.5)": ok & (visibility > 0.5), "shade (0.2 to 0.5)": ok & (visibility >= 0.2) & (visibility <= 0.5),
              "recess (< 0.2)": ok & (visibility < 0.2)}
    print(f"{'group':30s} {'pixels':>7s} {'ours/ref':>9s} {'within 10%':>11s} {'ours r/g b/g':>14s} {'ref r/g b/g':>14s}")
    for name, m in groups.items():
        if m.sum() == 0:
            continue
        so, sr = ours[m].sum(0), truth[m].sum(0)
        ratio = lo[m].sum() / max(lr[m].sum(), 1e-12)
        within = (np.abs(lo[m] - lr[m]) <= 0.1 * np.maximum(lr[m], 1e-6)).mean()
        print(f"{name:30s} {m.sum():7d} {ratio:9.3f} {within:11.1%} {so[0] / so[1]:6.3f} {so[2] / so[1]:6.3f} {sr[0] / sr[1]:6.3f} {sr[2] / sr[1]:6.3f}")
    if args.out:
        from PIL import Image
        gw, gh = (w + every - 1) // every, (h + every - 1) // every
        grid = lambda values, fill: _grid(values, x // every, y // every, gw, gh, fill)
        scale = np.percentile(lr[ok], 99)
        show = lambda c: (np.clip(c / scale, 0, 1) ** (1 / 2.2) * 255).astype(np.uint8)
        ratio = np.log2(np.maximum(lo, 1e-9) / np.maximum(lr, 1e-9))
        t = np.clip(np.abs(ratio), 0, 1)[:, None]
        heat = np.where(ratio[:, None] < 0, (1 - t) * [1, 1, 1] + t * [0.1, 0.3, 1], (1 - t) * [1, 1, 1] + t * [1, 0.2, 0.1])
        heat[~ok] = 0
        images = [grid(show(ours), 0), grid(show(truth), 0), grid((heat * 255).astype(np.uint8), 0)]
        Image.fromarray(np.concatenate(images, 1)).save(args.out)
        print(f"INFO {args.out}: the gather, Mitsuba, and their ratio")


def _grid(values, gx, gy, gw, gh, fill):
    out = np.full((gh, gw, 3), fill, np.uint8)
    out[gy, gx] = values
    return out


if __name__ == "__main__":
    main()
