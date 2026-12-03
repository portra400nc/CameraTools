"""The gather's light rendered by Mitsuba 3's path tracer, an independent reference for what the gather estimates.

    mitsuba_reference.py <export folder> [--spp N] [--variant llvm_ad_rgb] [--batch RAYS]

The export folder is tests/export_mitsuba.cpp's. From every exported pixel's start, exactly where the gather starts its own
rays (shaders/gather.hlsli's gather_start_of), rays go out cosine-weighted around its normal, mirrored above the surface as
the gather mirrors them, and Mitsuba's "path" integrator returns the light along each: unlimited bounces with Russian
roulette, next event estimation with multiple importance sampling, the triangles diffuse at their own albedo on both sides,
the sun a directional light, the sky map an environment map and the game's lights baked on triangles' fronts area lights.
The mean of a pixel's rays is what the gather's (hit + sky) / samples estimates, with the physical method at strength 1.

Writes mitsuba.f32 into the export folder: per exported pixel, in points.f32's order, the mean light (3 floats), its
standard error in luminance and the share of rays that met no triangle. Run this with Mitsuba's own Python: .work/mitsuba
holds a venv with it (pip install mitsuba).
"""
import argparse
import json
import math
import os
import time

import drjit as dr
import mitsuba as mi
import numpy as np


def sky_equirect(texels, side, width=1024):
    """The octahedral sky map as an equirectangular map in Mitsuba's envmap convention: rows from +Y down, columns from
    -Z through +X, +Z and -X, each texel the map's nearest as the gather reads it (shaders/gather.hlsli's sky_texel_of)."""
    height = width // 2
    u = (np.arange(width) + 0.5) / width
    v = (np.arange(height) + 0.5) / height
    phi, theta = np.meshgrid(2 * np.pi * u, np.pi * v)
    d = np.stack([np.sin(theta) * np.sin(phi), np.cos(theta), -np.sin(theta) * np.cos(phi)], -1)
    scale = 1 / np.abs(d).sum(-1)
    pu, pv = d[..., 0] * scale, d[..., 2] * scale
    below = d[..., 1] < 0
    fu = (1 - np.abs(pv)) * np.where(pu >= 0, 1, -1)
    fv = (1 - np.abs(pu)) * np.where(pv >= 0, 1, -1)
    pu, pv = np.where(below, fu, pu), np.where(below, fv, pv)
    x = np.minimum((np.maximum(pu * 0.5 + 0.5, 0) * side).astype(int), side - 1)
    y = np.minimum((np.maximum(pv * 0.5 + 0.5, 0) * side).astype(int), side - 1)
    return texels.reshape(side * side, 4)[y * side + x, :3].astype(np.float32)


def mesh(name, corners, albedo, emission=None):
    """Triangles as a Mitsuba mesh, each its own three vertices, diffuse on both sides at its face's albedo; with
    emission, an area light of that radiance per face on its front, the side its corners wind toward. The radiance is a
    texture of one texel a face, which each face's corners all point at: Mitsuba 3.9's area light reads a face attribute
    wrongly when it samples the light, which cost a glowing box 16% of its light against 0.2 / (1 - 0.5)."""
    count = len(corners)
    props = mi.Properties()
    props["bsdf"] = mi.load_dict({"type": "twosided", "bsdf": {"type": "diffuse", "reflectance": {"type": "mesh_attribute", "name": "face_albedo"}}})
    if emission is not None:
        side = int(math.ceil(math.sqrt(count)))
        atlas = np.zeros((side * side, 3), np.float32)
        atlas[:count] = emission
        props["emitter"] = mi.load_dict({"type": "area", "radiance": {"type": "bitmap", "bitmap": mi.Bitmap(atlas.reshape(side, side, 3)),
                                                                      "filter_type": "nearest", "raw": True}})
    m = mi.Mesh(name, 3 * count, count, props, has_vertex_texcoords=emission is not None)
    params = mi.traverse(m)
    params["vertex_positions"] = mi.Float(corners.reshape(-1).astype(np.float32))
    params["faces"] = mi.UInt32(np.arange(3 * count, dtype=np.uint32))
    if emission is not None:
        face = np.arange(count)
        uv = np.stack([(face % side + 0.5) / side, (face // side + 0.5) / side], 1).astype(np.float32)
        params["vertex_texcoords"] = mi.Float(np.repeat(uv, 3, 0).reshape(-1))
    params.update()
    m.add_attribute("face_albedo", 3, mi.Float(albedo.reshape(-1).astype(np.float32)))
    return m


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folder")
    parser.add_argument("--spp", type=int, default=1024)
    parser.add_argument("--variant", default="llvm_ad_rgb")
    parser.add_argument("--batch", type=int, default=1 << 22, help="rays a wavefront")
    args = parser.parse_args()
    mi.set_variant(args.variant)
    info = json.load(open(os.path.join(args.folder, "scene.json")))
    load = lambda name, n: np.fromfile(os.path.join(args.folder, name), np.float32).reshape(-1, n)
    corners, albedo, lamps = load("triangles.f32", 9).reshape(-1, 3, 3), load("albedo.f32", 3), load("lamps.f32", 3)
    points = load("points.f32", 11)
    lit = lamps.max(1) > 0
    shapes = {}
    if (~lit).any():
        shapes["world"] = mesh("world", corners[~lit], albedo[~lit])
    if lit.any():
        shapes["lamps"] = mesh("lamps", corners[lit], albedo[lit], lamps[lit])
    sky = sky_equirect(np.fromfile(os.path.join(args.folder, "sky.f32"), np.float32), info["sky_side"])
    toward = np.array(info["sun_cone"][:3], np.float64)
    sun_color = np.array(info["sun_color"], np.float64)
    scene_dict = {"type": "scene", **shapes, "sky": {"type": "envmap", "bitmap": mi.Bitmap(sky)}}
    if toward.any() and sun_color.any():
        # The gather's sun is what a white surface facing it shows, the irradiance over pi.
        scene_dict["sun"] = {"type": "directional", "direction": (-toward).tolist(), "irradiance": {"type": "rgb", "value": (math.pi * sun_color).tolist()}}
    scene = mi.load_dict(scene_dict)
    integrator = mi.load_dict({"type": "path", "max_depth": -1, "rr_depth": 5})
    print(f"INFO {len(corners)} triangles ({lit.sum()} lit by the game's lights), {len(points)} pixels, {args.spp} rays each, {args.variant}")

    origin, normal, geometric = points[:, 2:5], points[:, 5:8], points[:, 8:11]
    total = np.zeros((len(points), 3))
    squares = np.zeros(len(points))
    misses = np.zeros(len(points))
    per_batch = max(1, args.batch // args.spp)
    start = time.time()
    rng = np.random.default_rng(1)
    for first in range(0, len(points), per_batch):
        idx = np.arange(first, min(first + per_batch, len(points)))
        n, ng, o = (np.repeat(a[idx], args.spp, 0).astype(np.float64) for a in (normal, geometric, origin))
        # Cosine-weighted around n, then mirrored above the geometric surface: the gather's own distribution.
        u1, u2 = rng.random(len(n)), rng.random(len(n))
        r, phi = np.sqrt(u1), 2 * np.pi * u2
        helper = np.where(np.abs(n[:, :1]) > 0.9, [[0.0, 1.0, 0.0]], [[1.0, 0.0, 0.0]])
        t = np.cross(helper, n)
        t /= np.linalg.norm(t, axis=1, keepdims=True)
        b = np.cross(n, t)
        d = t * (r * np.cos(phi))[:, None] + b * (r * np.sin(phi))[:, None] + n * np.sqrt(np.maximum(1 - u1, 0))[:, None]
        below = (d * ng).sum(1)
        d = d - ng * (2 * np.minimum(below, 0))[:, None]
        d /= np.linalg.norm(d, axis=1, keepdims=True)
        ray = mi.Ray3f(mi.Point3f(*(mi.Float(o[:, k].astype(np.float32)) for k in range(3))),
                       mi.Vector3f(*(mi.Float(d[:, k].astype(np.float32)) for k in range(3))))
        sampler = mi.load_dict({"type": "independent"})
        sampler.seed(first, len(n))
        L, _, _ = integrator.sample(scene, sampler, ray)
        light = np.stack([np.array(L[k]) for k in range(3)], 1).reshape(len(idx), args.spp, 3)
        missed = np.array(~scene.ray_test(ray)).reshape(len(idx), args.spp)
        lum = light @ np.array([0.2126, 0.7152, 0.0722])
        total[idx] = light.mean(1)
        squares[idx] = lum.var(1, ddof=1) / args.spp
        misses[idx] = missed.mean(1)
        done = idx[-1] + 1
        print(f"\r{done}/{len(points)} pixels, {time.time() - start:.0f} s", end="", flush=True)
    print()
    out = np.concatenate([total, np.sqrt(squares)[:, None], misses[:, None]], 1).astype(np.float32)
    out.tofile(os.path.join(args.folder, "mitsuba.f32"))
    print(f"PASS mitsuba.f32: {len(points)} pixels in {time.time() - start:.0f} s, mean luminance {(total @ [0.2126, 0.7152, 0.0722]).mean():.5f}, "
          f"sky visibility {misses.mean():.4f}")


if __name__ == "__main__":
    main()
