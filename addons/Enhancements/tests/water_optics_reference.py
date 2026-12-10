"""The water's mirror term, Fresnel times the sky it reflects, by three models over the shot's own waves, for the pixels of a
traced shot's view where the camera sees water:

    python3 water_optics_reference.py <export folder> <trace folder> [--rays N] [--step P]

  shader  what shaders/water_ps.hlsl does: the camera ray meets the level surface, takes the waves' normal there, Schlick's
          Fresnel, and a mirrored ray tipped under the next wave rises at least half as steeply as the view
  bump    what Cycles does with the waves as a bump: the same normal, the exact Fresnel, and a ray mirrored into the water
          is lost in it
  true    real waves: the camera ray marched to the height field, the exact Fresnel at the normal it meets, the mirrored ray
          marched on to the next wave, where it is mirrored again with its Fresnel, up to four times

The export folder is tests/export_blender.cpp's (scene.json with the shot's waves, waves-noise.f32, sky.f32); the trace
folder gives the camera. Only the sky lights the mirrored rays, so the models differ by the waves' optics alone: Mitsuba
casts the camera's and the mirrored rays against the scene's triangles, and only pixels whose rays meet none of them count.
Prints the mean of each model over those pixels by the view's elevation, and writes optics.tsv (every pixel, with the
share of its rays the scene covers or blocks). Runs with the venv tests/mitsuba_reference.py uses.
"""
import argparse
import json
import os

import mitsuba as mi
import numpy as np

IOR = 1.333


def fresnel(c):
    """Unpolarized Fresnel reflectance of water from air at incidence cosine c."""
    c = np.clip(c, 1e-6, 1)
    s = np.sqrt(np.maximum(1 - (1 - c * c) / IOR ** 2, 0))
    rs = ((c - IOR * s) / (c + IOR * s)) ** 2
    rp = ((IOR * c - s) / (IOR * c + s)) ** 2
    return (rs + rp) / 2


def schlick(c):
    return 0.02 + 0.98 * (1 - np.clip(c, 0, 1)) ** 5


class Waves:
    """The shot's three tiles as shaders/waves_cs.hlsli makes them: heights and slopes on each tile's texels, read bilinear
    and summed, at Unity world x and z."""

    def __init__(self, waves, noise):
        n = waves["texels"]
        noise = noise.reshape(len(waves["tile"]), n, n, 2)
        band = list(waves["band"]) + [1e30]
        wx, wz = waves["wind_xz"]
        step = waves["omega_step"]
        index = np.where(np.arange(n) < n // 2, np.arange(n), np.arange(n) - n)
        mx, my = np.meshgrid(index, index)
        flip = (-np.arange(n)) % n
        self.tiles = []
        for t, side in enumerate(waves["tile"]):
            cell = 2 * np.pi / side
            kx, kz = mx * cell, my * cell
            k = np.hypot(kx, kz)
            k1 = np.where(k > 0, k, 1)
            cosine = (kx * wx + kz * wz) / k1
            lean = (1 + waves.get("spread", 1.0) * (2 * cosine ** 2 - 1)) / 2  # exports before "spread" had cos^2
            phillips = np.exp(-1 / (k1 * waves["peak"]) ** 2) / k1 ** 4 * lean * np.exp(-(k1 * waves["damping"]) ** 2)
            amplitude = np.sqrt(waves["amplitude"] * phillips * 0.5) * cell
            amplitude[(k < band[t]) | (k >= band[t + 1]) | (k <= 0) | (mx == -n // 2) | (my == -n // 2)] = 0
            h0 = (noise[t, ..., 0] + 1j * noise[t, ..., 1]) * amplitude
            mirror = h0[flip][:, flip]
            omega = np.sqrt(9.81 * k + 7.28e-5 * k ** 3)
            omega = np.maximum(np.round(omega / step), 1) * step
            turn = np.exp(1j * omega * waves["time"])
            h = h0 * turn + np.conj(mirror) * np.conj(turn)
            fields = [np.real(np.fft.ifft2(f)) * n * n for f in (h, 1j * kx * h, 1j * kz * h)]
            self.tiles.append((side, n, np.stack(fields, -1)))
        self.top = sum(np.abs(f[..., 0]).max() for _, _, f in self.tiles)

    def at(self, x, z):
        """Height, x slope and z slope at world x, z."""
        out = 0
        for side, n, f in self.tiles:
            u, v = x / side * n - 0.5, z / side * n - 0.5
            i0, j0 = np.floor(u).astype(np.int64), np.floor(v).astype(np.int64)
            a, b = (u - i0)[..., None], (v - j0)[..., None]
            i0, j0, i1, j1 = i0 % n, j0 % n, (i0 + 1) % n, (j0 + 1) % n
            out = out + (f[j0, i0] * (1 - a) + f[j0, i1] * a) * (1 - b) + (f[j1, i0] * (1 - a) + f[j1, i1] * a) * b
        return out


def sky_lookup(texels, side, d):
    """The octahedral sky map, bilinear, as shaders/sky_octahedron.hlsli reads it, in Unity's axes."""
    scale = 1 / np.abs(d).sum(-1)
    pu, pv = d[..., 0] * scale, d[..., 2] * scale
    below = d[..., 1] < 0
    fu = (1 - np.abs(pv)) * np.where(pu >= 0, 1, -1)
    fv = (1 - np.abs(pu)) * np.where(pv >= 0, 1, -1)
    pu, pv = np.where(below, fu, pu), np.where(below, fv, pv)
    fx = np.clip((pu * 0.5 + 0.5) * side - 0.5, 0, side - 1)
    fy = np.clip((pv * 0.5 + 0.5) * side - 0.5, 0, side - 1)
    x0, y0 = np.minimum(fx.astype(int), side - 2), np.minimum(fy.astype(int), side - 2)
    ax, ay = (fx - x0)[..., None], (fy - y0)[..., None]
    t = texels.reshape(side * side, 4)[:, :3]
    at = lambda x, y: t[y * side + x]
    rgb = (at(x0, y0) * (1 - ax) + at(x0 + 1, y0) * ax) * (1 - ay) + (at(x0, y0 + 1) * (1 - ax) + at(x0 + 1, y0 + 1) * ax) * ay
    return rgb @ np.array([0.2126, 0.7152, 0.0722])


def normal_of(s):
    n = np.stack([-s[..., 1], np.ones_like(s[..., 1]), -s[..., 2]], -1)
    return n / np.linalg.norm(n, axis=-1, keepdims=True)


def march(waves, o, d, level, step, reach):
    """Each ray o + t d to where it first goes under the waves (level plus the height there), within reach meters along
    it: the hit's t, or inf. Steps of step meters, then bisection."""
    t_hit = np.full(len(o), np.inf)
    alive = np.ones(len(o), bool)
    t0 = np.zeros(len(o))
    t = 0.0
    while t < reach and alive.any():
        t1 = t + step
        idx = np.nonzero(alive)[0]
        p = o[idx] + d[idx] * t1
        under = p[:, 1] < level + waves.at(p[:, 0], p[:, 2])[:, 0]
        if under.any():
            hit = idx[under]
            lo, hi = np.full(len(hit), t), np.full(len(hit), t1)
            for _ in range(12):
                mid = (lo + hi) / 2
                q = o[hit] + d[hit] * mid[:, None]
                below = q[:, 1] < level + waves.at(q[:, 0], q[:, 2])[:, 0]
                hi, lo = np.where(below, mid, hi), np.where(below, lo, mid)
            t_hit[hit] = hi
            alive[hit] = False
        # Gone above the highest crest while rising: it meets no wave.
        risen = (p[:, 1] > level + waves.top) & (d[idx, 1] > 0)
        alive[idx[risen]] = False
        t = t1
    return t_hit


def scene_of(tri):
    mi.set_variant("llvm_ad_rgb")
    mesh = mi.Mesh("scene", 3 * len(tri), len(tri))
    params = mi.traverse(mesh)
    params["vertex_positions"] = mi.Float(np.ascontiguousarray(tri.reshape(-1), np.float32))
    params["faces"] = mi.UInt32(np.arange(3 * len(tri), dtype=np.uint32))
    params.update()
    return mi.load_dict({"type": "scene", "mesh": mesh})


def blocked(scene, o, d, reach):
    """Whether each ray o + t d meets a triangle before reach."""
    ray = mi.Ray3f(mi.Point3f(*[mi.Float(np.ascontiguousarray(o[:, i], np.float32)) for i in range(3)]),
                   mi.Vector3f(*[mi.Float(np.ascontiguousarray(d[:, i], np.float32)) for i in range(3)]))
    ray.maxt = mi.Float(np.ascontiguousarray(reach, np.float32))
    return np.array(scene.ray_test(ray))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("export")
    parser.add_argument("trace")
    parser.add_argument("--rays", type=int, default=16, help="rays a pixel")
    parser.add_argument("--step", type=int, default=12, help="every step-th pixel each way")
    parser.add_argument("--level", type=float, help="the water's level in meters from the reference (default: the "
                        "export's water triangles' level nearest under the camera)")
    args = parser.parse_args()

    info = json.load(open(os.path.join(args.export, "scene.json")))
    waves = Waves(info["waves"], np.fromfile(os.path.join(args.export, "waves-noise.f32"), np.float32))
    sky = np.fromfile(os.path.join(args.export, "sky.f32"), np.float32)
    side = info["sky_side"]
    ref = np.array(info["reference"])
    eye = np.array(info["camera_position"]) - ref
    tri = np.fromfile(os.path.join(args.export, "triangles.f32"), np.float32).reshape(-1, 3, 3)
    cls = np.fromfile(os.path.join(args.export, "class.u8"), np.uint8)
    scene = scene_of(tri[cls != 5])
    if args.level is None:
        levels = np.unique(np.round(tri[cls == 5][..., 1].mean(1), 2))
        level = levels[levels < eye[1]].max()
    else:
        level = args.level
    print(f"INFO waves to {100 * waves.top:.1f} cm, level {level:+.2f} m, eye {eye[1] - level:.2f} m above it")

    tsv = dict(l.rstrip("\n").split("\t", 1) for l in open(os.path.join(args.trace, "trace.tsv")) if "\t" in l)
    w, h = int(tsv["width"]), int(tsv["height"])
    m = np.array([float(x) for x in tsv["world_to_view"].split(",")]).reshape(4, 4).T[:3, :3]
    proj = np.array([float(x) for x in tsv["view_to_clip"].split(",")])
    rng = np.random.default_rng(1)
    ys, xs = np.mgrid[args.step // 2:h:args.step, args.step // 2:w:args.step]
    xs, ys = xs.ravel(), ys.ravel()
    jitter = rng.random((len(xs), args.rays, 2))
    sx = (2 * (xs[:, None] + jitter[..., 0]) / w - 1) / proj[0]
    sy = (1 - 2 * (ys[:, None] + jitter[..., 1]) / h) / proj[5]
    d = np.stack([sx, sy, -np.ones_like(sx)], -1) @ m
    d /= np.linalg.norm(d, axis=-1, keepdims=True)
    # Water only where the level is in front: the rays down to it within 2 km. What stands on it is not known here.
    t_level = (level - eye[1]) / np.minimum(d[..., 1], -1e-9)
    keep = (d[..., 1] < 0).all(1) & (t_level < 2000).all(1)
    d, t_level, xs, ys = d[keep], t_level[keep], xs[keep], ys[keep]
    p_count = len(xs)
    d = d.reshape(-1, 3)
    t_level = t_level.reshape(-1)
    v = -d
    world = eye + d * t_level[:, None]

    def sky_of(r):
        return sky_lookup(sky, side, r)

    # shader and bump: the normal at the level surface.
    s = waves.at(world[:, 0] + ref[0], world[:, 2] + ref[2])
    n = normal_of(s)
    nv = np.clip((n * v).sum(-1), 0, 1)
    r = d + 2 * nv[:, None] * n
    clamped = r.copy()
    clamped[:, 1] = np.maximum(clamped[:, 1], 0.5 * np.maximum(v[:, 1], 0))
    clamped /= np.linalg.norm(clamped, axis=-1, keepdims=True)
    covered = blocked(scene, np.repeat(eye[None], len(d), 0), d, t_level * 0.999)
    hidden = blocked(scene, world + np.array([0, 0.02, 0]), clamped, np.full(len(d), 1e5))
    shader = schlick(nv) * sky_of(clamped)
    bump = np.where(r[:, 1] > 0, fresnel(nv) * sky_of(r / np.linalg.norm(r, axis=-1, keepdims=True)), 0)
    bump_f = fresnel(nv)

    # true: march the camera ray from where it is above every crest.
    t_start = (level + waves.top - eye[1]) / d[:, 1]
    o = eye + d * np.maximum(t_start, 0)[:, None]
    pos = o.copy()
    pos[:, 0] += ref[0]
    pos[:, 2] += ref[2]
    # Steps of a twentieth of the finest tile's texel's height change at the ray's slope, at most 2 cm.
    reach = 2 * waves.top / np.maximum(-d[:, 1], 1e-3)
    step = 0.01
    t_hit = march(waves, pos, d, level, step, float(np.percentile(reach, 99)) + 0.1)
    missed = ~np.isfinite(t_hit)
    t_hit = np.where(missed, (level - o[:, 1]) / d[:, 1], t_hit)
    q = pos + d * t_hit[:, None]
    weight = np.ones(len(d))
    true = np.zeros(len(d))
    bounces = np.zeros(len(d))
    dir_ = d.copy()
    active = np.ones(len(d), bool)
    for bounce in range(4):
        idx = np.nonzero(active)[0]
        if not len(idx):
            break
        s = waves.at(q[idx, 0], q[idx, 2])
        n = normal_of(s)
        c = np.clip(-(n * dir_[idx]).sum(-1), 1e-6, 1)
        f = fresnel(c)
        out = dir_[idx] + 2 * c[:, None] * n
        out /= np.linalg.norm(out, axis=-1, keepdims=True)
        weight[idx] *= f
        start = q[idx] + n * 1e-4
        reach_up = 2 * waves.top / np.maximum(np.abs(out[:, 1]), 2e-2) + 0.05
        t_next = march(waves, start, out, level, step, float(np.percentile(reach_up, 99)))
        hit = np.isfinite(t_next) | (out[:, 1] <= 0)
        escaped = ~hit
        true[idx[escaped]] += weight[idx[escaped]] * sky_of(out[escaped])
        bounces[idx[escaped]] = bounce + 1
        nxt = idx[hit]
        t_fix = np.where(np.isfinite(t_next[hit]), t_next[hit], 0.0)
        q[nxt] = start[hit] + out[hit] * t_fix[:, None]
        dir_[nxt] = out[hit]
        active[:] = False
        active[nxt] = True
    # Beyond four mirrors the rest is lost in the water.

    per = lambda a: a.reshape(p_count, args.rays).mean(1)
    shader, bump, true, bump_f = per(shader), per(bump), per(true), per(bump_f)
    elev = per(np.maximum(-d[:, 1], 0))
    down = per((r[:, 1] < 0.5 * np.maximum(v[:, 1], 0)).astype(float))
    multi = per((bounces > 1).astype(float))
    covered, hidden = per(covered.astype(float)), per(hidden.astype(float))
    with open("optics.tsv", "w") as out:
        out.write("x\ty\tview_elevation\tshader\tbump\ttrue\tdown\tmulti\tbump_fresnel\tcovered\tblocked\n")
        for row in zip(xs, ys, elev, shader, bump, true, down, multi, bump_f, covered, hidden):
            out.write("\t".join(f"{v:.6g}" for v in row) + "\n")
    print("elevation of the view    pixels  shader   bump     true     shader/true  bump/true  down  mirrored again")
    for lo, hi in ((0, 0.04), (0.04, 0.08), (0.08, 0.15), (0.15, 0.25), (0.25, 0.4), (0.4, 1)):
        sel = (elev >= lo) & (elev < hi) & (covered == 0) & (hidden == 0)
        if sel.sum() < 5:
            continue
        a, b, c = shader[sel].mean(), bump[sel].mean(), true[sel].mean()
        print(f"{lo:.2f}-{hi:.2f}              {sel.sum():6d}  {a:.4f}   {b:.4f}   {c:.4f}   {np.log2(a / c):+.2f}        "
              f"{np.log2(max(b, 1e-9) / c):+.2f}      {down[sel].mean():.2f}  {multi[sel].mean():.2f}")


if __name__ == "__main__":
    main()
