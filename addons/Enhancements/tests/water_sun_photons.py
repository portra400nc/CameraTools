"""The sun's light under the water, caustics and shadows included, for tests/blender_water_reference.py:

    python3 water_sun_photons.py <export folder> [--cell M] [--spacing M] [--clarity C] [--scatter B]

Cycles cannot light anything under glass with a sun of half a degree: its shadow rays stop at the surface, and a path
that refracts toward the sun hits it by chance almost never. So this traces the light forward instead, as a photon map's
caustic pass does. Photons leave the sun on a jittered grid over the water the camera sees, meet the shot's own waves
(core/waves.h's spectrum, as tests/water_optics_reference.py rebuilds it), are stopped by whatever stands above the
water, pass the surface at the exact Fresnel transmittance and refract at the wave's normal, and lose light to the water
on their way down until they meet a triangle.

Each photon's light is summed in a map over the water's level, at the point the flat surface's refracted sun direction t
carries its hit back up to the level. A map cell holds that light per square meter of the level (Unity units, the light
a horizontal surface under flat water would get) and the shortest distance along t from the level to a hit in it. A
point under the water at distance d along t from its cell is in that light when d is no deeper than the cell's, and in
shadow otherwise; its irradiance is the cell's light times max(n . -t, 0) / |t.y|.

Writes underwater-sun.f32 (height x width x 4: red, green, blue, distance; rows along +z, distance 1e9 where nothing was
hit) and underwater-sun.json (the map's place and the light and water it was made with) into the export folder. Runs
with the venv tests/mitsuba_reference.py uses.
"""
import argparse
import json
import os
import time

import mitsuba as mi
import numpy as np

from water_optics_reference import IOR, Waves, fresnel, scene_of

NO_HIT = 1e9


def water_absorption(clarity):
    """The add-on's absorption per meter for a WaterClarity, as shaders/water_ps.hlsl has it."""
    return np.array([0.45, 0.07, 0.035]) * 6 / clarity + 0.01


def sun_irradiance(info):
    """The irradiance the sun gives a surface facing it: the game's color is that surface's radiance, as
    tests/blender_water_reference.py lights its sun lamp."""
    return np.pi * np.array(info["sun_color"], np.float64)


def refract(d, n):
    """d (unit, toward the surface) through normal n (unit, against d) from air into water."""
    eta = 1 / IOR
    c1 = -(n * d).sum(-1, keepdims=True)
    c2 = np.sqrt(np.maximum(1 - eta * eta * (1 - c1 * c1), 0))
    t = eta * d + (eta * c1 - c2) * n
    return t / np.linalg.norm(t, axis=-1, keepdims=True)


def first_hit(scene, o, d, reach):
    """Distance along each ray to the first triangle within reach, or inf."""
    ray = mi.Ray3f(mi.Point3f(*[mi.Float(np.ascontiguousarray(o[:, i], np.float32)) for i in range(3)]),
                   mi.Vector3f(*[mi.Float(np.ascontiguousarray(d[:, i], np.float32)) for i in range(3)]))
    ray.maxt = mi.Float(np.full(len(o), reach, np.float32))
    si = scene.ray_intersect(ray)
    t = np.array(si.t, np.float64)
    return np.where(np.array(si.is_valid(), bool), t, np.inf)


def camera_rays(info, step):
    """Unit directions of every step-th pixel of the view face's camera, in Unity's axes."""
    w, h = info["view_width"], info["view_height"]
    forward = np.array(info["camera_forward"], np.float64)
    up = np.array(info["camera_up"], np.float64)
    right = np.cross(up, forward)
    right /= np.linalg.norm(right)
    up = np.cross(forward, right)
    proj = info["view_to_clip"]
    ys, xs = np.mgrid[step // 2:h:step, step // 2:w:step]
    sx = (2 * (xs.ravel() + 0.5) / w - 1) / proj[0]
    sy = (1 - 2 * (ys.ravel() + 0.5) / h) / proj[5]
    d = sx[:, None] * right + sy[:, None] * up + forward
    return d / np.linalg.norm(d, axis=-1, keepdims=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("export")
    parser.add_argument("--cell", type=float, default=0.03, help="the map's cell in meters (0.03)")
    parser.add_argument("--spacing", type=float, default=0.006, help="meters between photons on the level (0.006)")
    parser.add_argument("--clarity", type=float, help="the add-on's WaterClarity (the shot's, else 4)")
    parser.add_argument("--scatter", type=float, help="the particles' scattering per meter, which the direct light loses (0.12 / clarity)")
    parser.add_argument("--margin", type=float, default=2.0, help="meters of map around what the camera sees (2)")
    args = parser.parse_args()
    start = time.time()

    info = json.load(open(os.path.join(args.export, "scene.json")))
    clarity = args.clarity or info.get("water_clarity", 0) or 4
    absorb = water_absorption(clarity)
    if args.scatter is None:
        args.scatter = 0.12 / clarity
    extinction = absorb + args.scatter
    sun = sun_irradiance(info)
    l = np.array(info["sun_toward"], np.float64)
    l /= np.linalg.norm(l)
    if l[1] <= 0.02:
        raise SystemExit("FAIL the sun is down")
    ref = np.array(info["reference"], np.float64)
    eye = np.array(info["camera_position"], np.float64) - ref
    waves = Waves(info["waves"], np.fromfile(os.path.join(args.export, "waves-noise.f32"), np.float32))
    tri = np.fromfile(os.path.join(args.export, "triangles.f32"), np.float32).reshape(-1, 3, 3)
    cls = np.fromfile(os.path.join(args.export, "class.u8"), np.uint8)
    scene = scene_of(tri[cls != 5])
    levels = np.unique(np.round(tri[cls == 5][..., 1].mean(1), 2))
    level = float(levels[levels < eye[1]].max())
    t_flat = refract(-l[None], np.array([[0.0, 1.0, 0.0]]))[0]
    print(f"INFO level {level:+.2f} m, sun {sun.round(2).tolist()} toward {l.round(3).tolist()}, refracted "
          f"{t_flat.round(3).tolist()}, {time.time() - start:.0f} s")

    def to_level(p):
        """A point under the water carried back up along t_flat to the level: its x, z there and its distance along t."""
        along = (level - p[:, 1]) / -t_flat[1]
        q = p + t_flat * -along[:, None]
        return q[:, 0], q[:, 2], along

    # The map covers what the camera sees under the water through a flat surface, carried up to the level.
    d = camera_rays(info, 4)
    down = d[:, 1] < 0
    d = d[down]
    t_level = (level - eye[1]) / d[:, 1]
    entry = eye + d * t_level[:, None]
    near = t_level < 400
    entry, d, t_level = entry[near], d[near], t_level[near]
    above = first_hit(scene, np.repeat(eye[None], len(d), 0), d, 1e4)
    open_water = above >= t_level
    entry = entry[open_water]
    bent = refract(d[open_water], np.array([[0.0, 1.0, 0.0]]))
    under = first_hit(scene, entry + bent * 1e-3, bent, 300)
    seen = np.isfinite(under)
    hits = entry[seen] + bent[seen] * under[seen, None]
    hx, hz, _ = to_level(hits)
    x0, x1 = np.percentile(hx, 0.5) - args.margin, np.percentile(hx, 99.5) + args.margin
    z0, z1 = np.percentile(hz, 0.5) - args.margin, np.percentile(hz, 99.5) + args.margin
    width, height = int(np.ceil((x1 - x0) / args.cell)), int(np.ceil((z1 - z0) / args.cell))
    print(f"INFO {seen.sum()} camera rays reach a bed; map {x1 - x0:.1f} x {z1 - z0:.1f} m, {width} x {height} cells")

    # Photons leave the level over the map and the light's run across it, on a jittered grid.
    reach = (float(np.percentile(under[seen], 99.5)) if seen.any() else 20) * np.abs(t_flat[[0, 2]]).max() + args.margin
    ex0, ex1, ez0, ez1 = x0 - reach, x1 + reach, z0 - reach, z1 + reach
    nx, nz = int((ex1 - ex0) / args.spacing), int((ez1 - ez0) / args.spacing)
    print(f"INFO {nx * nz / 1e6:.0f} M photons over {ex1 - ex0:.1f} x {ez1 - ez0:.1f} m")
    light = np.zeros((3, height * width))
    depth = np.full(height * width, NO_HIT)
    rng = np.random.default_rng(1)
    area = args.spacing ** 2
    stats = np.zeros(4)
    rows = max(1, 3_000_000 // nx)
    for j0 in range(0, nz, rows):
        j = np.arange(j0, min(j0 + rows, nz))
        jj, ii = np.meshgrid(j, np.arange(nx), indexing="ij")
        jitter = rng.random(jj.shape + (2,))
        px = ex0 + (ii + jitter[..., 0]) * args.spacing
        pz = ez0 + (jj + jitter[..., 1]) * args.spacing
        px, pz = px.ravel(), pz.ravel()
        # Where the sun's ray through the level at (px, pz) meets the waves: s above the level along l, where the
        # surface's height is s l.y.
        s = np.zeros(len(px))
        for _ in range(5):
            s = waves.at(px + ref[0] + l[0] * s, pz + ref[2] + l[2] * s)[:, 0] / l[1]
        p = np.stack([px + l[0] * s, level + l[1] * s, pz + l[2] * s], -1)
        slope = waves.at(p[:, 0] + ref[0], p[:, 2] + ref[2])
        n = np.stack([-slope[:, 1], np.ones(len(p)), -slope[:, 2]], -1)
        n /= np.linalg.norm(n, axis=-1, keepdims=True)
        cos_in = n @ l
        lit = cos_in > 0
        # The light through this photon's patch of the surface: the sun on the wave's facet over spacing squared of the
        # level, times what the surface lets through.
        power = np.where(lit, (1 - fresnel(cos_in)) * cos_in / n[:, 1], 0) * area
        shaded = np.isfinite(first_hit(scene, p + l * 1e-3, np.repeat(l[None], len(p), 0), 1e4))
        power[shaded] = 0
        go = power > 0
        p, n, power = p[go], n[go], power[go]
        t = refract(np.repeat(-l[None], len(p), 0), n)
        run = first_hit(scene, p + t * 1e-3, t, 300)
        hit = np.isfinite(run)
        stats += [len(px), shaded.sum(), go.sum(), hit.sum()]
        p, t, run, power = p[hit], t[hit], run[hit], power[hit]
        q = p + t * run[:, None]
        qx, qz, along = to_level(q)
        ci = np.floor((qx - x0) / args.cell).astype(np.int64)
        cj = np.floor((qz - z0) / args.cell).astype(np.int64)
        inside = (ci >= 0) & (ci < width) & (cj >= 0) & (cj < height)
        cell = cj[inside] * width + ci[inside]
        through = np.exp(-extinction[None] * run[inside, None]) * power[inside, None] * sun[None]
        for c in range(3):
            light[c] += np.bincount(cell, through[:, c], height * width)
        np.minimum.at(depth, cell, along[inside])
        if j0 // rows % 20 == 0:
            print(f"INFO rows {j0 + len(j)} of {nz}, {time.time() - start:.0f} s")
    light /= args.cell ** 2
    out = np.concatenate([light.reshape(3, height, width), depth.reshape(1, height, width)]).transpose(1, 2, 0)
    out.astype(np.float32).tofile(os.path.join(args.export, "underwater-sun.f32"))
    flat = sun * l[1] * (1 - fresnel(np.array([l[1]])))[0]
    json.dump({"level": level, "x0": x0, "z0": z0, "cell": args.cell, "width": width, "height": height,
               "toward": t_flat.tolist(), "sun": sun.tolist(), "absorb": absorb.tolist(), "scatter": args.scatter,
               "photons": int(stats[0]), "spacing": args.spacing},
              open(os.path.join(args.export, "underwater-sun.json"), "w"), indent=1)
    lit_cells = depth < NO_HIT
    print(f"INFO {stats[0]:.0f} photons: {stats[1] / stats[0]:.1%} shaded above the water, {stats[3] / stats[0]:.1%} met "
          f"a bed; flat water would pass {flat.round(3).tolist()} per square meter of level")
    print(f"INFO cells hit {lit_cells.mean():.1%}; their light's median {np.median(light[:, lit_cells], 1).round(3).tolist()}, "
          f"median distance {np.median(depth[lit_cells]):.2f} m; {time.time() - start:.0f} s")


if __name__ == "__main__":
    main()
