"""A saved scene rendered by Blender's Cycles with the game's water as real water: a reference for Physical water.

    Blender -b --python blender_water_reference.py -- <export folder> <out folder> [options]

The export folder is tests/export_blender.cpp's, from the scene folder a traced shot saves with the preference
CameraToolsEnhancements.TracedShotSaveScene on (ReShade/Enhancements/scene-*). The script builds the scene in Blender and saves it as scene.blend, then
renders the view face's camera:
  render.exr       linear radiance, the units of the game's HDR at the bloom step (no exposure, no tone curve)
  render.png       render.exr through the game's tone curve at the census's exposure, as scene_light.h inverts it
  game.png         the view face's HDR (the game's own water, before any pass of ours) through the same curve, at its size
Triangles are diffuse on both sides at their albedo, the game's lights baked on their fronts emit, the sky map is the world
and the sun a sun lamp. Cycles cannot carry that sun through the water's surface (its shadow rays stop at the glass, and
a path finds the half-degree sun through it by chance almost never), so with tests/water_sun_photons.py's map in the
export folder the sun lamp leaves out what lies under the water, and those triangles emit the light the map holds for
them instead: the sun through the waves, caustics and shadows included. Each level of the game's water triangles becomes a box of water over their extent, `--depth`
meters deep. The box is glass of IOR 1.333 around a homogeneous medium 1 mm inside it, so Cycles
traces refraction, Fresnel, total internal reflection, absorption, scattering and the caustics that come of them. The
medium scatters by its particles (Henyey-Greenstein) and by water's own molecules (Rayleigh's phase, Morel's
0.00288 (wavelength / 500 nm)^-4.32 per meter at 610, 550 and 465 nm), as shaders/water_ps.hlsl's glow does. The sun
reaches the medium through the glass only by chance, so a second sun lamp under the surface shines along the sun's way
bent into the water, its irradiance what Fresnel lets through, narrowed with the beam: it lights the medium alone, and
the glass does not stop its shadow rays, which the medium, the boats and the bed still do. The sun outside then lights
only paths that have not passed the glass. Waves
are a height map on the top: the shot's own (core/waves.h), or a wind-driven spectrum scaled to Cox and Munk's mean
square slope for the wind.

Options:
  --spp N            samples a pixel (256)
  --size WxH         render size (1920x1080; the camera keeps the view's vertical field of view)
  --wind U           wind speed in m/s for the waves; 0 for a flat mirror. Without it, the wind whose Cox and Munk slope is
                     the shot's physical water's (an export with a trace folder), else 2
  --wind-dir DEG     the wind's heading from +x toward +z in Unity's axes (30)
  --clarity C        the add-on's WaterClarity (the shot's, else 4): absorption (0.45, 0.07, 0.035) * 6 / C + 0.01 per meter
  --absorb R,G,B     absorption per meter instead of the clarity's
  --scatter B        the particles' scattering per meter (0.12 / clarity, clear water's 0.03 at 4), Henyey-Greenstein
  --g G              its anisotropy (0.9)
  --depth M          how far below its surface a water body ends (60)
  --own-waves        a spectrum of the script's own for --wind instead of the shot's waves (an export with a trace
                     folder from 2026-12-09 on carries them)
  --resolve M        leave waves shorter than M meters out of the height map and give their slope variance to the glass
                     as GGX roughness, as a renderer that cannot draw them does
  --keep-cards       keep the alpha-tested cards (vegetation, foliage), drawn as full quads
  --no-bed          what lies under the water black, so the transmission pass holds the water's own glow alone
  --volume-bounces N scattering events a path may take in the water (8); 0 is single scattering
  --no-bent-sun      leave out the sun under the water, so the medium takes only the light paths find through the glass
  --no-sky           the sky lights nothing, though the camera still sees it
  --no-denoise       the raw samples
  --cpu              render on the CPU (with --guide, path guiding)
  --guide            path guiding, CPU only
  --no-render        build and save scene.blend only
  --mask             render mask.png instead, white where the camera sees water
  --slope-normals    with the shot's waves, the glass's normal from their slopes at each point instead of a bump of
                     their heights, which smooths away the slopes finer than a pixel and mirrors far water too sharply
  --passes           also write Cycles' glossy, transmission and volume passes to passes/<name>0001.exr (not denoised)
  --normals          render normals.exr instead: the water's normal in Unity's axes as n * 0.5 + 0.5, the rest black, as
                     the game draws its water with shaders/water_ps.hlsl's normal debug, for tests/compare_water.py
"""
import argparse
import json
import math
import os
import struct
import sys
import time
import zlib

import bmesh
import bpy
import numpy as np
from mathutils import Matrix, Vector

CLASSES = ["world", "vegetation", "foliage", "other", "character", "water"]
WATER = CLASSES.index("water")


def blender(v):
    """Unity's axes (left-handed, y up) to Blender's (right-handed, z up)."""
    v = np.asarray(v)
    return v[..., [0, 2, 1]]


def game_curve(hdr):
    """The game's tone curve at the census's exposure of 0.985, sRGB encoded: tests/scene_light.h's picture_hdr inverted."""
    x = np.maximum(hdr, 0) * 0.985
    v = x * (1.36 * x + 0.047) / (x * (0.93 * x + 0.56) + 0.14)
    v = np.clip(v, 0, 1)
    return np.where(v <= 0.0031308, 12.92 * v, 1.055 * np.power(v, 1 / 2.4) - 0.055)


def save_png(path, rgb):
    """rgb: rows from the top, display values 0-1 already encoded; written as an 8-bit PNG."""
    h, w, _ = rgb.shape
    rows = np.zeros((h, 1 + 3 * w), np.uint8)
    rows[:, 1:] = np.clip(np.round(rgb * 255), 0, 255).astype(np.uint8).reshape(h, -1)
    chunk = lambda kind, data: struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(rows.tobytes(), 6)) + chunk(b"IEND", b""))


def float_image(path, rgb_bottom_up):
    """A float image from rows from the bottom, written to path as OpenEXR and packed into the .blend."""
    h, w, _ = rgb_bottom_up.shape
    staging = bpy.data.images.new("staging", w, h, alpha=True, float_buffer=True)
    staging.colorspace_settings.name = "Non-Color"  # else the save encodes it as sRGB
    rgba = np.ones((h, w, 4), np.float32)
    rgba[..., :3] = rgb_bottom_up
    staging.pixels.foreach_set(rgba.reshape(-1))
    staging.filepath_raw = path
    staging.file_format = "OPEN_EXR"
    staging.save()
    bpy.data.images.remove(staging)
    image = bpy.data.images.load(path)
    image.colorspace_settings.name = "Non-Color"
    image.pack()
    return image


def sky_image(texels, side, width=2048):
    """The octahedral sky map as an equirectangular image in Cycles' convention: u = (pi - atan2(y, x)) / 2 pi, v the
    elevation from -90 at the bottom row to +90 at the top; the map bilinear."""
    height = width // 2
    u = (np.arange(width) + 0.5) / width
    v = (np.arange(height) + 0.5) / height
    azimuth = np.pi - 2 * np.pi * u
    elevation = (v - 0.5) * np.pi
    az, el = np.meshgrid(azimuth, elevation)
    b = np.stack([np.cos(el) * np.cos(az), np.cos(el) * np.sin(az), np.sin(el)], -1)
    d = blender(b)  # the swap is its own inverse
    scale = 1 / np.abs(d).sum(-1)
    pu, pv = d[..., 0] * scale, d[..., 2] * scale
    below = d[..., 1] < 0
    fu = (1 - np.abs(pv)) * np.where(pu >= 0, 1, -1)
    fv = (1 - np.abs(pu)) * np.where(pv >= 0, 1, -1)
    pu, pv = np.where(below, fu, pu), np.where(below, fv, pv)
    # Bilinear between the map's texels, so the reference's sky shows no facets of the map's nearest texels.
    fx = np.clip((pu * 0.5 + 0.5) * side - 0.5, 0, side - 1)
    fy = np.clip((pv * 0.5 + 0.5) * side - 0.5, 0, side - 1)
    x0, y0 = np.minimum(fx.astype(int), side - 2), np.minimum(fy.astype(int), side - 2)
    ax, ay = (fx - x0)[..., None], (fy - y0)[..., None]
    t = texels.reshape(side * side, 4)[:, :3]
    at = lambda x, y: t[y * side + x]
    return ((at(x0, y0) * (1 - ax) + at(x0 + 1, y0) * ax) * (1 - ay) + (at(x0, y0 + 1) * (1 - ax) + at(x0 + 1, y0 + 1) * ax) * ay).astype(np.float32)


def wave_heights(wind, heading, tile, n, seed=1, shortest=0):
    """A tileable height field in meters, tile meters across in n x n texels: Phillips' spectrum for the wind with
    cos^2 spreading, waves shorter than 2 texels cut, scaled so its mean square slope is Cox and Munk's for a clean
    surface, 0.003 + 0.00512 U. Waves shorter than shortest meters are left out of the heights, and the slope variance
    they carried is returned. Returns the heights and (mean square slope, significant wave height, that variance)."""
    g = 9.81
    k = 2 * np.pi * np.fft.fftfreq(n, tile / n)
    kx, ky = np.meshgrid(k, k)
    kk = np.hypot(kx, ky)
    kk[0, 0] = 1
    L = wind * wind / g
    w = np.array([math.cos(heading), math.sin(heading)])
    cosine = (kx * w[0] + ky * w[1]) / kk
    p = np.exp(-1 / (kk * L) ** 2) / kk ** 4 * cosine ** 2 * np.exp(-(kk * 0.002) ** 2)
    p[0, 0] = 0
    rng = np.random.default_rng(seed)
    h0 = (rng.standard_normal((n, n)) + 1j * rng.standard_normal((n, n))) * np.sqrt(p / 2)
    mss = lambda f: float((((np.roll(f, -1, 1) - np.roll(f, 1, 1)) ** 2 + (np.roll(f, -1, 0) - np.roll(f, 1, 0)) ** 2)
                           / (2 * tile / n) ** 2).mean())
    h = np.real(np.fft.ifft2(h0))
    target = 0.003 + 0.00512 * wind
    scale = math.sqrt(target / max(mss(h), 1e-30))
    h *= scale
    hidden = 0.0
    if shortest > 0:
        h = np.real(np.fft.ifft2(np.where(kk < 2 * np.pi / shortest, h0, 0))) * scale
        hidden = max(target - mss(h), 0.0)
    return h.astype(np.float32), (target, 4 * float(h.std()), hidden)


def shot_waves(waves, noise):
    """The shot's own waves, as shaders/waves_cs.hlsli makes them from scene.json's "waves" and waves-noise.f32: each tile's
    heights in meters, n x n texels a side, rows along world z. Tessendorf's h(k, t) over the tile's band, the same noise,
    spectrum and clock, transformed to heights instead of slopes."""
    n = waves["texels"]
    noise = noise.reshape(len(waves["tile"]), n, n, 2)
    band = list(waves["band"]) + [1e30]
    wx, wz = waves["wind_xz"]
    step = waves["omega_step"]
    index = np.where(np.arange(n) < n // 2, np.arange(n), np.arange(n) - n)
    mx, my = np.meshgrid(index, index)
    flip = (-np.arange(n)) % n
    tiles = []
    for t, side in enumerate(waves["tile"]):
        cell = 2 * np.pi / side
        kx, kz = mx * cell, my * cell
        k = np.hypot(kx, kz)
        k1 = np.where(k > 0, k, 1)
        cosine = (kx * wx + kz * wz) / k1
        # The lean to the wind core/waves.cpp gives the game's waves; exports before "spread" had cos^2. Left at cos^2, the
        # waves leaned three times as steeply along the wind as across it where the game's leaned neither way, and a view
        # across the wind saw a fifth of the game's far glitter.
        lean = (1 + waves.get("spread", 1.0) * (2 * cosine ** 2 - 1)) / 2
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
        tiles.append((side, np.stack(fields, -1).astype(np.float32)))
    return tiles


def make_mesh(name, corners, attributes):
    """Triangles as a Blender mesh with shared vertices (equal corners merged) and per-face FLOAT_COLOR attributes."""
    flat = np.ascontiguousarray(corners.reshape(-1, 3).astype(np.float32))
    keys = flat.view(np.dtype((np.void, 12))).reshape(-1)
    _, first, inverse = np.unique(keys, return_index=True, return_inverse=True)
    verts = flat[first]
    me = bpy.data.meshes.new(name)
    me.vertices.add(len(verts))
    me.vertices.foreach_set("co", verts.reshape(-1))
    count = len(corners)
    me.loops.add(3 * count)
    me.loops.foreach_set("vertex_index", inverse.astype(np.int32).reshape(-1))
    me.polygons.add(count)
    me.polygons.foreach_set("loop_start", np.arange(0, 3 * count, 3, dtype=np.int32))
    me.polygons.foreach_set("loop_total", np.full(count, 3, np.int32))
    for attr_name, values in attributes.items():
        a = me.attributes.new(attr_name, "FLOAT_COLOR", "FACE")
        rgba = np.ones((count, 4), np.float32)
        rgba[:, :3] = values
        a.data.foreach_set("color", rgba.reshape(-1))
    me.update(calc_edges=True)
    me.validate(clean_customdata=False)
    return me


def node_material(name):
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    nodes = mat.node_tree.nodes
    nodes.clear()
    out = nodes.new("ShaderNodeOutputMaterial")
    return mat, nodes, mat.node_tree.links, out


def load_underwater_sun(folder, out, absorb, scatter, sun):
    """tests/water_sun_photons.py's map when the export folder has one, made for this render's water and sun: its
    json, and its light and distance as images. None without one."""
    path = os.path.join(folder, "underwater-sun.json")
    if not os.path.exists(path):
        return None
    m = json.load(open(path))
    if not (np.allclose(m["absorb"], absorb, rtol=1e-4) and abs(m["scatter"] - scatter) < 1e-9 and np.allclose(m["sun"], sun, rtol=1e-4)):
        sys.exit(f"FAIL {path} was made for other water or another sun: run water_sun_photons.py with this render's --clarity and --scatter")
    a = np.fromfile(os.path.join(folder, "underwater-sun.f32"), np.float32).reshape(m["height"], m["width"], 4)
    light = float_image(os.path.join(out, "underwater-light.exr"), a[..., :3])
    distance = float_image(os.path.join(out, "underwater-distance.exr"), np.repeat(a[..., 3:], 3, -1))
    return m, light, distance


def underwater_sun_emission(nodes, links, albedo, under):
    """The light of the sun through the water that tests/water_sun_photons.py's map gives the point being shaded,
    as a diffuse surface of albedo sends it back: albedo / pi times the map's light times max(n . -t, 0) / |t.y|, where the
    point is under the level and no deeper along t than the first hit in its cell."""
    m, light, distance = under
    t = blender(np.array(m["toward"]))
    level, w, h = m["level"], m["width"] * m["cell"], m["height"] * m["cell"]
    geometry = nodes.new("ShaderNodeNewGeometry")

    def linear(vector, offset):
        dot = nodes.new("ShaderNodeVectorMath")
        dot.operation = "DOT_PRODUCT"
        dot.inputs[1].default_value = vector
        links.new(geometry.outputs["Position"], dot.inputs[0])
        add = nodes.new("ShaderNodeMath")
        add.inputs[1].default_value = offset
        links.new(dot.outputs["Value"], add.inputs[0])
        return add.outputs[0]

    def op(operation, a, b):
        node = nodes.new("ShaderNodeMath")
        node.operation = operation
        for i, v in enumerate((a, b)):
            if isinstance(v, float):
                node.inputs[i].default_value = v
            else:
                links.new(v, node.inputs[i])
        return node.outputs[0]

    # Carried up along t to the level: x - (t.x / t.z) (z - level), and the same for y; the distance (z - level) / t.z.
    u = linear((1 / w, 0, -t[0] / t[2] / w), (t[0] / t[2] * level - m["x0"]) / w)
    v = linear((0, 1 / h, -t[1] / t[2] / h), (t[1] / t[2] * level - m["z0"]) / h)
    along = linear((0, 0, 1 / t[2]), -level / t[2])
    uv = nodes.new("ShaderNodeCombineXYZ")
    links.new(u, uv.inputs["X"])
    links.new(v, uv.inputs["Y"])
    taps = []
    for image in (light, distance):
        tap = nodes.new("ShaderNodeTexImage")
        tap.image = image
        tap.interpolation = "Closest" if image is distance else "Linear"
        tap.extension = "CLIP"
        links.new(uv.outputs[0], tap.inputs["Vector"])
        taps.append(tap)
    split = nodes.new("ShaderNodeSeparateColor")
    links.new(taps[1].outputs["Color"], split.inputs["Color"])
    tolerance = 0.05 + 2 * m["cell"]
    lit = op("MULTIPLY", op("GREATER_THAN", along, 0.0), op("LESS_THAN", op("SUBTRACT", along, split.outputs["Red"]), tolerance))
    facing = nodes.new("ShaderNodeVectorMath")
    facing.operation = "DOT_PRODUCT"
    facing.inputs[1].default_value = tuple(-t / abs(t[2]))
    links.new(geometry.outputs["Normal"], facing.inputs[0])
    gain = op("MULTIPLY", op("MAXIMUM", facing.outputs["Value"], 0.0), op("MULTIPLY", lit, 1 / math.pi))
    color = nodes.new("ShaderNodeVectorMath")
    color.operation = "MULTIPLY"
    links.new(taps[0].outputs["Color"], color.inputs[0])
    links.new(albedo, color.inputs[1])
    scaled = nodes.new("ShaderNodeVectorMath")
    scaled.operation = "SCALE"
    links.new(color.outputs[0], scaled.inputs[0])
    links.new(gain, scaled.inputs["Scale"])
    emission = nodes.new("ShaderNodeEmission")
    emission.inputs["Strength"].default_value = 1
    links.new(scaled.outputs[0], emission.inputs["Color"])
    return emission.outputs[0]


def surface_material(name, emit, under=None):
    mat, nodes, links, out = node_material(name)
    albedo = nodes.new("ShaderNodeAttribute")
    albedo.attribute_name = "albedo"
    albedo.attribute_type = "GEOMETRY"
    diffuse = nodes.new("ShaderNodeBsdfDiffuse")
    links.new(albedo.outputs["Color"], diffuse.inputs["Color"])
    shader = diffuse.outputs[0]
    if under:
        add = nodes.new("ShaderNodeAddShader")
        links.new(shader, add.inputs[0])
        links.new(underwater_sun_emission(nodes, links, albedo.outputs["Color"], under), add.inputs[1])
        shader = add.outputs[0]
    if emit:
        lamp = nodes.new("ShaderNodeAttribute")
        lamp.attribute_name = "emit"
        emission = nodes.new("ShaderNodeEmission")
        emission.inputs["Strength"].default_value = 1
        links.new(lamp.outputs["Color"], emission.inputs["Color"])
        add = nodes.new("ShaderNodeAddShader")
        links.new(shader, add.inputs[0])
        links.new(emission.outputs[0], add.inputs[1])
        shader = add.outputs[0]
    links.new(shader, out.inputs["Surface"])
    return mat


# Water's molecules' scattering per meter in red, green and blue (water_ps.hlsl's kWaterMolecules).
MOLECULES = (0.0012, 0.0019, 0.0039)


def fresnel(c, ior=1.333):
    """Unpolarized Fresnel reflection of light meeting water at the cosine c in the air."""
    s = math.sqrt(max(1 - (1 - c * c) / ior ** 2, 0))
    rs, rp = (c - ior * s) / (c + ior * s), (ior * c - s) / (ior * c + s)
    return 0.5 * (rs * rs + rp * rp)


def water_medium(absorb, scatter, g):
    """The water's medium alone, absorb per meter, its particles' scatter per meter at anisotropy g and its molecules'.
    Its surface is left empty, so rays pass into it unbent."""
    mat, nodes, links, out = node_material("Water medium")
    density = max(max(absorb), 1e-6)
    absorption = nodes.new("ShaderNodeVolumeAbsorption")
    absorption.inputs["Density"].default_value = density
    absorption.inputs["Color"].default_value = (*[1 - a / density for a in absorb], 1)
    volume = absorption.outputs[0]
    molecules = nodes.new("ShaderNodeVolumeScatter")
    molecules.phase = "RAYLEIGH"
    molecules.inputs["Density"].default_value = max(MOLECULES)
    molecules.inputs["Color"].default_value = (*[m / max(MOLECULES) for m in MOLECULES], 1)
    parts = [molecules]
    if scatter > 0:
        particles = nodes.new("ShaderNodeVolumeScatter")
        particles.inputs["Density"].default_value = scatter
        particles.inputs["Color"].default_value = (1, 1, 1, 1)
        particles.inputs["Anisotropy"].default_value = g
        parts.append(particles)
    for part in parts:
        add = nodes.new("ShaderNodeAddShader")
        links.new(volume, add.inputs[0])
        links.new(part.outputs[0], add.inputs[1])
        volume = add.outputs[0]
    links.new(volume, out.inputs["Volume"])
    mat.cycles.homogeneous_volume = True
    mat.cycles.volume_sampling = "MULTIPLE_IMPORTANCE"
    return mat


def water_material(name, heights, tile, hidden=0.0, offset=(0.0, 0.0), slope_normals=False):
    """Glass of IOR 1.333, the water's medium a box of its own inside it; with heights, the waves bump its normal. heights is one
    image tile meters a side, or a list of (image, tile) summed, each placed so Blender's (x, y) reads it at (x, y) plus
    offset. hidden is the slope variance of waves the heights leave out, GGX's alpha squared, whose roughness is its
    fourth root. A bump has no waves to hide each other: a ray it mirrors down goes into the water, and its height
    differences over a pixel drop the slopes finer than one. tests/water_optics_reference.py marches real waves.
    An image's red is the height; the shot's waves carry the x and z slopes in green and blue, and slope_normals takes the
    normal from them at the point itself, every slope kept."""
    mat, nodes, links, out = node_material(name)
    glass = dielectric(nodes, links, hidden ** 0.25)
    height = None
    if heights is not None:
        geometry = nodes.new("ShaderNodeNewGeometry")
        for image, side in (heights if isinstance(heights, list) else [(heights, tile)]):
            mapping = nodes.new("ShaderNodeMapping")
            mapping.inputs["Scale"].default_value = (1 / side, 1 / side, 1)
            mapping.inputs["Location"].default_value = (offset[0] / side, offset[1] / side, 0)
            links.new(geometry.outputs["Position"], mapping.inputs["Vector"])
            texture = nodes.new("ShaderNodeTexImage")
            texture.image = image
            # Slopes read bilinear, as the game reads its tiles; Blender's cubic is a smoothing B-spline that took 11% of the
            # slope variance and dimmed the glitter far from the sun's mirror point. A bump needs the smooth heights.
            texture.interpolation = "Linear" if slope_normals else "Cubic"
            texture.extension = "REPEAT"
            links.new(mapping.outputs["Vector"], texture.inputs["Vector"])
            split = nodes.new("ShaderNodeSeparateColor")
            links.new(texture.outputs["Color"], split.inputs["Color"])
            value = split.outputs["Red"], split.outputs["Green"], split.outputs["Blue"]
            if height is not None:
                summed = []
                for a, b in zip(height, value):
                    add = nodes.new("ShaderNodeMath")
                    add.operation = "ADD"
                    links.new(a, add.inputs[0])
                    links.new(b, add.inputs[1])
                    summed.append(add.outputs[0])
                value = tuple(summed)
            height = value
        if slope_normals:
            # Blender's (x, y, z) is Unity's (x, z, y): the normal (-dh/dx, -dh/dz, 1), normalized.
            negate = []
            for slope in height[1:]:
                minus = nodes.new("ShaderNodeMath")
                minus.operation = "MULTIPLY"
                minus.inputs[1].default_value = -1
                links.new(slope, minus.inputs[0])
                negate.append(minus.outputs[0])
            join = nodes.new("ShaderNodeCombineXYZ")
            links.new(negate[0], join.inputs["X"])
            links.new(negate[1], join.inputs["Y"])
            join.inputs["Z"].default_value = 1
            unit = nodes.new("ShaderNodeVectorMath")
            unit.operation = "NORMALIZE"
            unit.name = "Slope normal"
            links.new(join.outputs[0], unit.inputs[0])
            glass.link(unit.outputs[0])
            height = None
    if height is not None:
        bump = nodes.new("ShaderNodeBump")
        bump.inputs["Strength"].default_value = 1
        bump.inputs["Distance"].default_value = 1
        links.new(height[0], bump.inputs["Height"])
        glass.link(bump.outputs["Normal"])
    links.new(glass.outputs[0], out.inputs["Surface"])
    return mat


class Dielectric:
    """dielectric's nodes as one: its shader output, and a Normal input that feeds all three normals."""

    def __init__(self, nodes, links, normals, shader):
        self.links, self.normals, self.outputs = links, normals, shader.outputs

    def link(self, socket):
        for n in self.normals:
            self.links.new(socket, n)


def dielectric(nodes, links, roughness, ior=1.333):
    """Water's surface as Glass would draw it, but with radiance's n^2 law: Cycles' Glass passes radiance through unchanged,
    where light leaving the water for the air keeps 1/n^2 of it and light coming in gains n^2 (its solid angle narrows
    by as much). A Fresnel mix of a GGX glossy and a GGX refraction whose color is 1/n^2 on the air's side and n^2 from
    under the water. Glass drew a bed and the water's glow 1.78 times (0.83 stops) as bright as they are, and a bed lit
    through the water by the sky 1/n^2 as bright, which the first undid (2026-12-10, tests of a lamp under water)."""
    fresnel = nodes.new("ShaderNodeFresnel")
    fresnel.inputs["IOR"].default_value = ior
    glossy = nodes.new("ShaderNodeBsdfGlossy")
    glossy.distribution = "GGX"
    glossy.inputs["Roughness"].default_value = roughness
    refraction = nodes.new("ShaderNodeBsdfRefraction")
    refraction.distribution = "GGX"
    refraction.inputs["IOR"].default_value = ior
    refraction.inputs["Roughness"].default_value = roughness
    geometry = nodes.new("ShaderNodeNewGeometry")
    law = nodes.new("ShaderNodeMath")
    law.operation = "MULTIPLY_ADD"
    links.new(geometry.outputs["Backfacing"], law.inputs[0])
    law.inputs[1].default_value = ior * ior - 1 / (ior * ior)
    law.inputs[2].default_value = 1 / (ior * ior)
    color = nodes.new("ShaderNodeCombineColor")
    for c in ("Red", "Green", "Blue"):
        links.new(law.outputs[0], color.inputs[c])
    links.new(color.outputs[0], refraction.inputs["Color"])
    mix = nodes.new("ShaderNodeMixShader")
    links.new(fresnel.outputs[0], mix.inputs[0])
    links.new(refraction.outputs[0], mix.inputs[1])
    links.new(glossy.outputs[0], mix.inputs[2])
    return Dielectric(nodes, links, [fresnel.inputs["Normal"], glossy.inputs["Normal"], refraction.inputs["Normal"]], mix)


def water_box(name, low, high, level, depth, surface, wall, inset=0.0):
    """A closed box of water (Blender axes): x and y from low to high, its top at level facing up, its bottom depth lower,
    each face inset meters inward."""
    low, high, level, depth = np.asarray(low) + inset, np.asarray(high) - inset, level - inset, depth - 2 * inset
    bm = bmesh.new()
    corners = [(low[0], low[1]), (high[0], low[1]), (high[0], high[1]), (low[0], high[1])]
    top = [bm.verts.new((x, y, level)) for x, y in corners]
    bottom = [bm.verts.new((x, y, level - depth)) for x, y in corners]
    bm.faces.new(top).material_index = 0
    bm.faces.new(list(reversed(bottom))).material_index = 1
    for i in range(4):
        j = (i + 1) % 4
        bm.faces.new([top[i], top[j], bottom[j], bottom[i]][::-1]).material_index = 1
    bm.normal_update()
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    me.materials.append(surface)
    me.materials.append(wall)
    return bpy.data.objects.new(name, me)


def main():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folder")
    parser.add_argument("out")
    parser.add_argument("--spp", type=int, default=256)
    parser.add_argument("--size", default="1920x1080")
    parser.add_argument("--wind", type=float)
    parser.add_argument("--wind-dir", type=float, default=30)
    parser.add_argument("--clarity", type=float)
    parser.add_argument("--absorb")
    parser.add_argument("--scatter", type=float)
    parser.add_argument("--g", type=float, default=0.9)
    parser.add_argument("--depth", type=float, default=60)
    parser.add_argument("--resolve", type=float, default=0)
    parser.add_argument("--own-waves", action="store_true")
    parser.add_argument("--mask", action="store_true")
    parser.add_argument("--normals", action="store_true")
    parser.add_argument("--passes", action="store_true")
    parser.add_argument("--slope-normals", action="store_true")
    parser.add_argument("--keep-cards", action="store_true")
    parser.add_argument("--no-denoise", action="store_true")
    parser.add_argument("--no-bed", action="store_true")
    parser.add_argument("--volume-bounces", type=int, default=8)
    parser.add_argument("--no-bent-sun", action="store_true")
    parser.add_argument("--no-sky", action="store_true")
    parser.add_argument("--cpu", action="store_true")
    parser.add_argument("--guide", action="store_true")
    parser.add_argument("--no-render", action="store_true")
    args = parser.parse_args(argv)
    start = time.time()
    os.makedirs(args.out, exist_ok=True)
    info = json.load(open(os.path.join(args.folder, "scene.json")))
    # The shot's physical water, when the export came with its trace: the wind whose clean-surface slope is its slope.
    if args.wind is None:
        mss = info.get("water_mss", 0)
        args.wind = max((mss - 0.003) / 0.00512, 0.5) if mss > 0 else 2
    if args.clarity is None:
        args.clarity = info.get("water_clarity", 0) or 4
    if args.scatter is None:
        args.scatter = 0.12 / args.clarity
    load = lambda name, dtype=np.float32: np.fromfile(os.path.join(args.folder, name), dtype)
    corners = blender(load("triangles.f32").reshape(-1, 3, 3))
    albedo, lamps = load("albedo.f32").reshape(-1, 3), load("lamps.f32").reshape(-1, 3)
    classes = load("class.u8", np.uint8)

    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    collection = scene.collection

    if args.absorb:
        absorb = [float(a) for a in args.absorb.split(",")]
    else:
        absorb = [a * 6 / args.clarity + 0.01 for a in (0.45, 0.07, 0.035)]
    under = load_underwater_sun(args.folder, args.out, absorb, args.scatter, math.pi * np.array(info["sun_color"], np.float64))
    # What lies wholly under the map's water, inside its triangles' extent: the sun lamp leaves it to the map.
    below = np.zeros(len(classes), bool)
    if under:
        level = under[0]["level"]
        surface = corners[(classes == WATER) & (np.abs(corners[..., 2].mean(1) - level) < 0.01)]
        low, high = surface[..., :2].min((0, 1)), surface[..., :2].max((0, 1))
        middle = corners[..., :2].mean(1)
        below = (corners[..., 2].max(1) < level - 0.01) & (middle >= low).all(1) & (middle <= high).all(1)

    # The world's triangles: lit by the game's lights or not, the cards left out unless asked for.
    keep = classes != WATER
    if not args.keep_cards:
        keep &= (classes != CLASSES.index("vegetation")) & (classes != CLASSES.index("foliage"))
    lit = lamps.max(1) > 0
    underwater = []
    for name, mask, emit in (("World", keep & ~lit, False), ("Lit by the game's lights", keep & lit, True)):
        material = surface_material(name, emit, under)
        for part, inside, sunk in ((name, mask & ~below, False), (name + " under the water", mask & below, True)):
            if not inside.any():
                continue
            attributes = {"albedo": albedo[inside]}
            if emit:
                attributes["emit"] = lamps[inside]
            me = make_mesh(part, corners[inside], attributes)
            if sunk and args.no_bed:
                black, nodes_, links_, out_ = node_material("Black")
                diffuse = nodes_.new("ShaderNodeBsdfDiffuse")
                diffuse.inputs["Color"].default_value = (0, 0, 0, 1)
                links_.new(diffuse.outputs[0], out_.inputs["Surface"])
                me.materials.append(black)
            else:
                me.materials.append(material)
            obj = bpy.data.objects.new(part, me)
            collection.objects.link(obj)
            if sunk:
                underwater.append(obj)
    print(f"INFO {keep.sum()} of {len(classes)} triangles, {(keep & lit).sum()} lit by the game's lights, "
          f"{(keep & below).sum()} under the water the sun reaches through the map, {time.time() - start:.0f} s")

    # The water: a body for each level of the game's water triangles.
    tile, n = 32.0, 2048
    heights, stats, offset = None, None, (0.0, 0.0)
    if "waves" in info and not args.own_waves:
        # The shot's own waves, placed in the world as the shot placed them: Blender's (x, y) is Unity's (x, z) from the
        # reference.
        waves = info["waves"]
        heights = [(float_image(os.path.join(args.out, f"waves-{i}.exr"), fields), side)
                   for i, (side, fields) in enumerate(shot_waves(waves, load("waves-noise.f32")))]
        offset = (info["reference"][0], info["reference"][2])
        stats = (0.003 * min(waves["height"], 1) + 0.00512 * 2 * waves["height"], 0.0, waves["hidden"])
        print(f"INFO the shot's waves: Wave height {waves['height']:.2f}, size {waves['size']:.2f}, clock {waves['seconds']:.3f} s")
    elif args.wind > 0:
        # Unity's heading from +x toward +z is Blender's from +x toward +y.
        h, stats = wave_heights(args.wind, math.radians(args.wind_dir), tile, n, shortest=args.resolve)
        heights = float_image(os.path.join(args.out, "waves.exr"), np.repeat(h[..., None], 3, -1))
    surface = water_material("Water surface", heights, tile, stats[2] if stats else 0.0, offset,
                             slope_normals=args.slope_normals and "waves" in info and not args.own_waves)
    wall = water_material("Water wall", None, tile)
    medium = water_medium(absorb, args.scatter, args.g)
    glasses, media = [], []
    # The game draws each level's water as overlapping tiles of several sizes with gaps between, so a body made of its
    # triangles would stack glass on glass. Each level becomes one box over its triangles' extent instead, the levels
    # with the most area first; a box that would overlap one already built is left out.
    water = corners[classes == WATER]
    levels = np.round(water[..., 2].mean(1), 2)
    area = np.linalg.norm(np.cross(water[:, 1] - water[:, 0], water[:, 2] - water[:, 0]), axis=1) / 2
    boxes = []
    for level in sorted(np.unique(levels), key=lambda v: -area[levels == v].sum()):
        tris = water[levels == level]
        low, high = tris[..., :2].min((0, 1)), tris[..., :2].max((0, 1))
        if any((low < h_[:2]).all() and (high > l_[:2]).all() and level > l_[2] and level - args.depth < h_[2] for l_, h_ in boxes):
            print(f"INFO the water at {level:+.2f} m overlaps a larger body and is left out")
            continue
        boxes.append((np.array([*low, level - args.depth]), np.array([*high, level])))
        glasses.append(water_box(f"Water at {level:+.2f} m", low, high, level, args.depth, surface, wall))
        media.append(water_box(f"Water medium at {level:+.2f} m", low, high, level, args.depth, medium, medium, 0.001))
        collection.objects.link(glasses[-1])
        collection.objects.link(media[-1])
    print(f"INFO {len(boxes)} water bodies, absorption {', '.join(f'{a:.3f}' for a in absorb)} per meter, scattering "
          f"{args.scatter} (g {args.g})" + (f", waves for {args.wind:.2f} m/s: mean square slope {stats[0]:.4f}, significant height {100 * stats[1]:.1f} cm"
                                             + (f", {stats[2]:.4f} of it under {args.resolve} m as roughness" if stats[2] else "")
                                             if stats else ", flat"))

    # The sky and the sun.
    world = bpy.data.worlds.new("Sky")
    scene.world = world
    world.use_nodes = True
    nodes, links = world.node_tree.nodes, world.node_tree.links
    nodes.clear()
    sky = nodes.new("ShaderNodeTexEnvironment")
    sky.image = float_image(os.path.join(args.out, "sky.exr"), sky_image(load("sky.f32"), info["sky_side"]))
    sky.interpolation = "Linear"
    background = nodes.new("ShaderNodeBackground")
    output = nodes.new("ShaderNodeOutputWorld")
    links.new(sky.outputs["Color"], background.inputs["Color"])
    links.new(background.outputs[0], output.inputs["Surface"])
    if args.no_sky:
        # Camera rays see the sky; every other ray finds black.
        path = nodes.new("ShaderNodeLightPath")
        black = nodes.new("ShaderNodeBackground")
        black.inputs["Strength"].default_value = 0
        mix = nodes.new("ShaderNodeMixShader")
        links.new(path.outputs["Is Camera Ray"], mix.inputs[0])
        links.new(black.outputs[0], mix.inputs[1])
        links.new(background.outputs[0], mix.inputs[2])
        links.new(mix.outputs[0], output.inputs["Surface"])
    toward = Vector(blender(info["sun_toward"]).tolist())
    color = np.array(info["sun_color"], np.float64)
    if toward.length > 0 and color.max() > 0:
        sun = bpy.data.lights.new("Sun", "SUN")
        # A sun lamp's strength is the irradiance it gives a surface facing it; the game's color is that surface's radiance.
        sun.energy = math.pi * color.max()
        sun.color = (color / color.max()).tolist()
        sun.angle = math.radians(0.53)
        lamp = bpy.data.objects.new("Sun", sun)
        lamp.rotation_euler = (-toward).to_track_quat("-Z", "Y").to_euler()
        collection.objects.link(lamp)
        if underwater:
            # A receiver collection of excluded objects only: the lamp lights every other object.
            receivers = bpy.data.collections.new("Lit through the water by the map")
            for obj in underwater:
                receivers.objects.link(obj)
            lamp.light_linking.receiver_collection = receivers
            for link in receivers.collection_objects:
                link.light_linking.link_state = "EXCLUDE"
        # The sun bent into the water, for the medium alone: what Fresnel lets through, its beam narrowed by cos(air) /
        # cos(water). The glass would stop its shadow rays as it stops the sun's.
        if media and toward.z > 0 and not args.no_bent_sun:
            cos_air = toward.z
            cos_water = math.sqrt(1 - (1 - cos_air ** 2) / 1.333 ** 2)
            bent = -toward / 1.333 + Vector((0, 0, cos_air / 1.333 - cos_water))
            bent_sun = bpy.data.lights.new("Sun in the water", "SUN")
            bent_sun.energy = sun.energy * (1 - fresnel(cos_air)) * cos_air / cos_water
            bent_sun.color = sun.color
            bent_sun.angle = math.radians(0.53 / 1.333)
            lamp = bpy.data.objects.new("Sun in the water", bent_sun)
            lamp.rotation_euler = bent.to_track_quat("-Z", "Y").to_euler()
            collection.objects.link(lamp)
            receivers = bpy.data.collections.new("The water's medium")
            for obj in media:
                receivers.objects.link(obj)
            lamp.light_linking.receiver_collection = receivers
            blockers = bpy.data.collections.new("All but the water's glass")
            for obj in glasses:
                blockers.objects.link(obj)
            lamp.light_linking.blocker_collection = blockers
            for link in blockers.collection_objects:
                link.light_linking.link_state = "EXCLUDE"
            print(f"INFO the sun in the water: {bent_sun.energy:.2f} W/m2 along {tuple(round(v, 3) for v in bent)}")
            # A path that passed the glass finds the sun through it by chance, rarely and noisily, and that light is the
            # lamp's under the water again: counted twice, the water's glow came out twice as bright. The sun outside
            # lights only paths that have not passed the glass.
            sun.use_nodes = True
            nodes_, links_ = sun.node_tree.nodes, sun.node_tree.links
            emission = next(n for n in nodes_ if n.type == "EMISSION")
            path = nodes_.new("ShaderNodeLightPath")
            dry = nodes_.new("ShaderNodeMath")
            dry.operation = "LESS_THAN"
            dry.inputs[1].default_value = 0.5
            links_.new(path.outputs["Transmission Depth"], dry.inputs[0])
            links_.new(dry.outputs[0], emission.inputs["Strength"])

    # The view face's camera, the reference at the scene's origin.
    width, height = (int(v) for v in args.size.split("x"))
    camera = bpy.data.cameras.new("View")
    camera.sensor_fit = "VERTICAL"
    camera.angle_y = 2 * math.atan(1 / info["view_to_clip"][5])
    camera.clip_start, camera.clip_end = 0.05, 10000
    forward = Vector(blender(info["camera_forward"]).tolist()).normalized()
    up = Vector(blender(info["camera_up"]).tolist()).normalized()
    right = forward.cross(up).normalized()
    up = right.cross(forward)
    position = blender(np.array(info["camera_position"]) - np.array(info["reference"]))
    view = bpy.data.objects.new("View", camera)
    view.matrix_world = Matrix((
        (right.x, up.x, -forward.x, position[0]),
        (right.y, up.y, -forward.y, position[1]),
        (right.z, up.z, -forward.z, position[2]),
        (0, 0, 0, 1)))
    collection.objects.link(view)
    scene.camera = view

    scene.render.engine = "CYCLES"
    prefs = bpy.context.preferences.addons["cycles"].preferences
    prefs.compute_device_type = "METAL"
    prefs.get_devices()
    for d in prefs.devices:
        d.use = True
    cycles = scene.cycles
    cycles.device = "CPU" if args.cpu or args.guide else "GPU"
    if args.guide:
        cycles.use_guiding = True
        cycles.use_surface_guiding = True
        cycles.use_volume_guiding = True
    cycles.samples = args.spp
    cycles.use_adaptive_sampling = False
    cycles.use_denoising = not args.no_denoise
    cycles.max_bounces = 32
    cycles.diffuse_bounces = 6
    cycles.glossy_bounces = 16
    cycles.transmission_bounces = 32
    cycles.volume_bounces = args.volume_bounces
    cycles.transparent_max_bounces = 8
    cycles.caustics_reflective = cycles.caustics_refractive = True
    cycles.blur_glossy = 0
    cycles.sample_clamp_direct = cycles.sample_clamp_indirect = 0
    scene.render.resolution_x, scene.render.resolution_y = width, height
    scene.render.resolution_percentage = 100
    scene.view_settings.view_transform = "Standard"
    scene.view_settings.look = "None"
    scene.view_settings.exposure = 0
    scene.render.image_settings.file_format = "OPEN_EXR"
    scene.render.image_settings.color_depth = "32"
    scene.render.filepath = os.path.join(args.out, "render.exr")
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(args.out, "scene.blend"), compress=True)
    print(f"INFO scene.blend saved, {time.time() - start:.0f} s")

    if info.get("view_width"):
        w, h = info["view_width"], info["view_height"]
        save_png(os.path.join(args.out, "game.png"), game_curve(load("view.f32").reshape(h, w, 3)[::-1]))
    if args.no_render:
        return
    if args.mask or args.normals:
        # Every surface flat emission, the water's white and the rest black, and no sky: the share of each pixel that is
        # water, for tests/compare_water.py.
        for mat in bpy.data.materials:
            nodes, links = mat.node_tree.nodes, mat.node_tree.links
            out = next(n for n in nodes if n.type == "OUTPUT_MATERIAL")
            emission = nodes.new("ShaderNodeEmission")
            emission.inputs["Color"].default_value = (1, 1, 1, 1) if mat.name.startswith("Water") else (0, 0, 0, 1)
            bump = next((n for n in nodes if n.type == "BUMP" or n.name == "Slope normal"), None)
            if args.normals and bump is not None:
                # Blender's (x, y, z) is Unity's (x, z, y).
                split = nodes.new("ShaderNodeSeparateXYZ")
                join = nodes.new("ShaderNodeCombineXYZ")
                scale = nodes.new("ShaderNodeVectorMath")
                scale.operation = "MULTIPLY_ADD"
                scale.inputs[1].default_value = (0.5, 0.5, 0.5)
                scale.inputs[2].default_value = (0.5, 0.5, 0.5)
                links.new(bump.outputs[0], split.inputs[0])
                for a, b in ((0, 0), (2, 1), (1, 2)):
                    links.new(split.outputs[a], join.inputs[b])
                links.new(join.outputs[0], scale.inputs[0])
                links.new(scale.outputs[0], emission.inputs["Color"])
            for link in list(out.inputs["Surface"].links) + list(out.inputs["Volume"].links):
                links.remove(link)
            links.new(emission.outputs[0], out.inputs["Surface"])
        world.node_tree.nodes["Background"].inputs["Strength"].default_value = 0
        for o in list(collection.objects):
            if o.type == "LIGHT":
                bpy.data.objects.remove(o)
        cycles.samples = 16
        cycles.use_denoising = False
        if args.normals:
            scene.render.filepath = os.path.join(args.out, "normals.exr")
            bpy.ops.render.render(write_still=True)
            print(f"PASS {args.out}: normals.exr")
            return
        scene.render.filepath = os.path.join(args.out, "mask.exr")
        bpy.ops.render.render(write_still=True)
        image = bpy.data.images.load(os.path.join(args.out, "mask.exr"))
        pixels = np.empty(width * height * 4, np.float32)
        image.pixels.foreach_get(pixels)
        mask = pixels.reshape(height, width, 4)[::-1, :, 0]
        save_png(os.path.join(args.out, "mask.png"), np.repeat(np.clip(mask, 0, 1)[..., None], 3, -1))
        print(f"PASS {args.out}: mask.png, {100 * mask.mean():.1f}% water")
        return
    if args.passes:
        # The light by the kind of the camera ray's first bounce: glossy (the water's reflection, glints included) and
        # transmission (what comes back through its surface), each direct plus indirect times its color.
        layer = scene.view_layers[0]
        names = ["GlossDir", "GlossInd", "GlossCol", "TransDir", "TransInd", "TransCol", "VolumeDir", "VolumeInd"]
        for p in ("glossy_direct", "glossy_indirect", "glossy_color", "transmission_direct", "transmission_indirect",
                  "transmission_color"):
            setattr(layer, "use_pass_" + p, True)
        layer.cycles.use_pass_volume_direct = layer.cycles.use_pass_volume_indirect = True
        scene.use_nodes = True
        tree = scene.node_tree
        layers = tree.nodes.new("CompositorNodeRLayers")
        composite = next((n for n in tree.nodes if n.type == "COMPOSITE"), None) or tree.nodes.new("CompositorNodeComposite")
        tree.links.new(layers.outputs["Image"], composite.inputs["Image"])
        files = tree.nodes.new("CompositorNodeOutputFile")
        files.base_path = os.path.join(args.out, "passes")
        files.format.file_format = "OPEN_EXR"
        files.format.color_depth = "32"
        files.file_slots.clear()
        for name in names:
            files.file_slots.new(name)
            tree.links.new(layers.outputs[name], files.inputs[name])
    began = time.time()
    bpy.ops.render.render(write_still=True)
    print(f"INFO rendered {width}x{height} at {args.spp} samples in {time.time() - began:.0f} s")
    image = bpy.data.images.load(os.path.join(args.out, "render.exr"))
    pixels = np.empty(width * height * 4, np.float32)
    image.pixels.foreach_get(pixels)
    hdr = pixels.reshape(height, width, 4)[::-1, :, :3]
    save_png(os.path.join(args.out, "render.png"), game_curve(hdr))
    print(f"PASS {args.out}: render.exr, render.png, mean luminance {(hdr @ [0.2126, 0.7152, 0.0722]).mean():.5f}, {time.time() - start:.0f} s")


main()
