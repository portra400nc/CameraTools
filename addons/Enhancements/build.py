#!/usr/bin/env python3
"""Build CameraToolsEnhancements.addon64, the ReShade add-on that relights Genshin's world inside its own frame.

The add-on is two files: CameraToolsEnhancements.addon64, a stub that ReShade loads and that stays loaded (stub.cpp), and
CameraToolsEnhancementsImpl.dll beside it, the add-on proper, which the stub loads and can load again while the game runs.

The shaders compile offline to DXBC with vkd3d-compiler and are embedded in the add-on. The C++ compiles with LLVM's
clang-cl and lld-link against ReShade's API headers, which this script downloads at the ReShade version the add-on is
written for, as ReShadeBridge/build.py does. The Windows SDK and C runtime come from --sdk, a folder made by xwin. On
Windows, leave out --sdk and run from a Visual Studio developer prompt.

vkd3d-compiler comes from --vkd3d-compiler, else the ENHANCEMENTS_VKD3D_COMPILER environment variable, else the one the
melonloader workspace builds at .work/build/reshade/vkd3d/vkd3d-compiler when this folder is inside that workspace.
"""

import argparse
import hashlib
from concurrent.futures import ThreadPoolExecutor
import os
import shutil
import subprocess
import sys
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
NAME = "CameraToolsEnhancements.addon64"
IMPL = "CameraToolsEnhancementsImpl.dll"
# ReShade 6.8.0, whose add-on API version 20 the add-on is built and tested against.
RESHADE_COMMIT = "18deaa52de0c425a78b329e9cb3c497281cd00ec"
RESHADE_HEADERS = [
    "reshade.hpp", "reshade_api.hpp", "reshade_api_device.hpp", "reshade_api_format.hpp", "reshade_api_pipeline.hpp",
    "reshade_api_resource.hpp", "reshade_events.hpp", "reshade_overlay.hpp",
]
SOURCES = [
    "src/addon.cpp", "src/plugins.cpp", "src/gpu.cpp", "src/scene_gpu.cpp", "src/trace_gpu.cpp", "core/recipe.cpp", "core/plan.cpp", "core/sky.cpp", "core/sun.cpp", "core/png.cpp", "core/compare.cpp",
    "core/accumulate.cpp", "core/dxbc.cpp", "core/shaders.cpp", "core/scene.cpp", "core/scene_files.cpp", "core/trace_scene.cpp",
    "core/bvh.cpp", "core/kernel.cpp", "core/trace.cpp", "core/trace_files.cpp", "core/shex.cpp", "core/grade.cpp", "core/alpha.cpp",
    "core/alpha_bake.cpp", "core/light.cpp", "core/dof.cpp", "core/flare.cpp", "core/character_light.cpp", "core/night_lamps.cpp", "core/dng.cpp", "core/jpeg.cpp", "core/caustics.cpp", "core/waves.cpp",
]
# The stub keeps the game's shaders in core/shaders.cpp's registry.
STUB_SOURCES = ["src/stub.cpp", "core/shaders.cpp"]
# (symbol in enhancements_shaders.h, source in shaders/, profile)
SHADERS = [
    ("kFullscreenVs", "fullscreen_vs.hlsl", "vs_5_0"), ("kAoPs", "ao_ps.hlsl", "ps_5_0"), ("kAmbientPs", "ambient_ps.hlsl", "ps_5_0"), ("kAmbientSpecularPs", "ambient_specular_ps.hlsl", "ps_5_0"), ("kAerialLitPs", "aerial_lit_ps.hlsl", "ps_5_0"), ("kWaterPs", "water_ps.hlsl", "ps_5_0"), ("kCausticRunsPs", "caustic_runs_ps.hlsl", "ps_5_0"), ("kCausticsVs", "caustics_vs.hlsl", "vs_5_0"), ("kCausticsPs", "caustics_ps.hlsl", "ps_5_0"), ("kCausticNeedVs", "caustic_need_vs.hlsl", "vs_5_0"), ("kCausticNeedPs", "caustic_need_ps.hlsl", "ps_5_0"), ("kCausticResolvePs", "caustic_resolve_ps.hlsl", "ps_5_0"), ("kSkyDomePs", "sky_dome_ps.hlsl", "ps_5_0"), ("kRainPs", "rain_ps.hlsl", "ps_5_0"), ("kRainDropsVs", "rain_drops_vs.hlsl", "vs_5_0"), ("kRainDropsPs", "rain_drops_ps.hlsl", "ps_5_0"), ("kSceneLightPs", "scene_light_ps.hlsl", "ps_5_0"), ("kTracedFoliagePs", "traced_foliage_ps.hlsl", "ps_5_0"), ("kLeafCapturePs", "leaf_capture_ps.hlsl", "ps_5_0"), ("kTransmissionPs", "transmission_ps.hlsl", "ps_5_0"),
    ("kContactPs", "contact_ps.hlsl", "ps_5_0"), ("kContactShadowsPs", "contact_shadows_ps.hlsl", "ps_5_0"),
    ("kSunPs", "sun_ps.hlsl", "ps_5_0"), ("kSunShadowsPs", "sun_shadows_ps.hlsl", "ps_5_0"),
    ("kAtmospherePs", "atmosphere_ps.hlsl", "ps_5_0"),
    ("kCloudMapPs", "cloud_map_ps.hlsl", "ps_5_0"), ("kCloudsPs", "clouds_ps.hlsl", "ps_5_0"), ("kCloudSkyPs", "cloud_sky_ps.hlsl", "ps_5_0"), ("kCloudSkyCs", "cloud_sky_cs.hlsl", "cs_5_0"), ("kCloudShadowsPs", "cloud_shadows_ps.hlsl", "ps_5_0"), ("kCloudsApplyPs", "clouds_apply_ps.hlsl", "ps_5_0"), ("kCloudsResolvePs", "clouds_resolve_ps.hlsl", "ps_5_0"), ("kCloudsPaintedPs", "clouds_painted_ps.hlsl", "ps_5_0"), ("kCloudShapeCs", "cloud_shape_cs.hlsl", "cs_5_0"), ("kWavesRowsCs", "waves_rows_cs.hlsl", "cs_5_0"), ("kWavesColumnsCs", "waves_columns_cs.hlsl", "cs_5_0"), ("kTonemapPs", "tonemap_ps.hlsl", "ps_5_0"), ("kExposureMeterPs", "exposure_meter_ps.hlsl", "ps_5_0"),
    ("kExposureAdaptPs", "exposure_adapt_ps.hlsl", "ps_5_0"), ("kViewPs", "view_ps.hlsl", "ps_5_0"),
    ("kAccumulatePs", "accumulate_ps.hlsl", "ps_5_0"), ("kPresentPs", "present_ps.hlsl", "ps_5_0"), ("kTrailsDeltaPs", "trails_delta_ps.hlsl", "ps_5_0"), ("kTrailsPs", "trails_ps.hlsl", "ps_5_0"), ("kLiftPs", "lift_ps.hlsl", "ps_5_0"), ("kWetnessPs", "wetness_ps.hlsl", "ps_5_0"),
    ("kShaftsPs", "shafts_ps.hlsl", "ps_5_0"), ("kLightShaftsPs", "light_shafts_ps.hlsl", "ps_5_0"),
    ("kTracedLightsPs", "traced_lights_ps.hlsl", "ps_5_0"), ("kCharacterLightPs", "character_light_ps.hlsl", "ps_5_0"), ("kCharacterPoolPs", "character_pool_ps.hlsl", "ps_5_0"), ("kCharacterPoolCoarsePs", "character_pool_coarse_ps.hlsl", "ps_5_0"), ("kCharacterShadowPs", "character_shadow_ps.hlsl", "ps_5_0"), ("kCharacterSunPs", "character_sun_ps.hlsl", "ps_5_0"), ("kGrassCapturePs", "grass_capture_ps.hlsl", "ps_5_0"), ("kGrassPs", "grass_ps.hlsl", "ps_5_0"), ("kGrassApplyPs", "grass_apply_ps.hlsl", "ps_5_0"), ("kGrassLayerCs", "grass_layer_cs.hlsl", "cs_5_0"), ("kGrassPortVs", "grass_port_vs.hlsl", "vs_5_0"), ("kGrassArgsCs", "grass_args_cs.hlsl", "cs_5_0"), ("kGrassCopyVerticesCs", "grass_copy_vertices_cs.hlsl", "cs_5_0"), ("kGrassCopyIndicesCs", "grass_copy_indices_cs.hlsl", "cs_5_0"), ("kGrassPortPs", "grass_port_ps.hlsl", "ps_5_0"), ("kCharacterBalancePs", "character_balance_ps.hlsl", "ps_5_0"), ("kSkyDomeViewPs", "sky_dome_view_ps.hlsl", "ps_5_0"), ("kGameCloudsPs", "game_clouds_ps.hlsl", "ps_5_0"), ("kGameCloudLayerPs", "game_cloud_layer_ps.hlsl", "ps_5_0"), ("kSkyDirectionPs", "sky_direction_ps.hlsl", "ps_5_0"), ("kSkyCameraCs", "sky_camera_cs.hlsl", "cs_5_0"), ("kCharacterBalanceAdaptPs", "character_balance_adapt_ps.hlsl", "ps_5_0"), ("kApplyTracePs", "apply_trace_ps.hlsl", "ps_5_0"), ("kTraceCs", "trace_cs.hlsl", "cs_5_0"), ("kTraceReprojectCs", "trace_reproject_cs.hlsl", "cs_5_0"), ("kTraceReprojectViewCs", "trace_reproject_view_cs.hlsl", "cs_5_0"), ("kTraceCarryCs", "trace_carry_cs.hlsl", "cs_5_0"), ("kTraceCarryAnchorCs", "trace_carry_anchor_cs.hlsl", "cs_5_0"),
    ("kStreamTrianglesGs", "stream_triangles_gs.hlsl", "gs_5_0"), ("kStreamAttributesGs", "stream_attributes_gs.hlsl", "gs_5_0"), ("kAlphaBakeCs", "alpha_bake_cs.hlsl", "cs_5_0"),
    ("kGatherCs", "gather_cs.hlsl", "cs_5_0"), ("kReflectCs", "reflect_cs.hlsl", "cs_5_0"), ("kRefractCs", "refract_cs.hlsl", "cs_5_0"), ("kBandCs", "band_cs.hlsl", "cs_5_0"), ("kReflectApplyPs", "reflect_apply_ps.hlsl", "ps_5_0"), ("kGatherAveragePs", "gather_average_ps.hlsl", "ps_5_0"),
    ("kGatherFilterPs", "gather_filter_ps.hlsl", "ps_5_0"), ("kGatherNoisePs", "gather_noise_ps.hlsl", "ps_5_0"), ("kGatherFitPs", "gather_fit_ps.hlsl", "ps_5_0"),
    ("kGatherRefinePs", "gather_refine_ps.hlsl", "ps_5_0"), ("kApplyGatherPs", "apply_gather_ps.hlsl", "ps_5_0"),
    ("kDofFocusPs", "dof_focus_ps.hlsl", "ps_5_0"), ("kDofPrefilterPs", "dof_prefilter_ps.hlsl", "ps_5_0"),
    ("kDofTilesPs", "dof_tiles_ps.hlsl", "ps_5_0"), ("kDofDilatePs", "dof_dilate_ps.hlsl", "ps_5_0"),
    ("kDofGatherPs", "dof_gather_ps.hlsl", "ps_5_0"), ("kDofPostPs", "dof_post_ps.hlsl", "ps_5_0"),
    ("kDofCompositePs", "dof_composite_ps.hlsl", "ps_5_0"), ("kDofSoftenPs", "dof_soften_ps.hlsl", "ps_5_0"), ("kDofGlareDownPs", "dof_glare_down_ps.hlsl", "ps_5_0"), ("kDofGlareMipPs", "dof_glare_mip_ps.hlsl", "ps_5_0"), ("kDofGlarePs", "dof_glare_ps.hlsl", "ps_5_0"), ("kDofNearPs", "dof_near_ps.hlsl", "ps_5_0"), ("kDofNearMaskPs", "dof_near_mask_ps.hlsl", "ps_5_0"), ("kDofNearFillPs", "dof_near_fill_ps.hlsl", "ps_5_0"), ("kDofScatterCs", "dof_scatter_cs.hlsl", "cs_5_0"),
    ("kDofLiftPs", "dof_lift_ps.hlsl", "ps_5_0"), ("kDofBehindPs", "dof_behind_ps.hlsl", "ps_5_0"), ("kDofDisplayInPs", "dof_display_in_ps.hlsl", "ps_5_0"),
    ("kDofDisplayOutPs", "dof_display_out_ps.hlsl", "ps_5_0"),
    ("kFlareVisibilityPs", "flare_visibility_ps.hlsl", "ps_5_0"), ("kFlarePs", "flare_ps.hlsl", "ps_5_0"),
    ("kDofSpriteVs", "dof_sprite_vs.hlsl", "vs_5_0"), ("kDofSpritePs", "dof_sprite_ps.hlsl", "ps_5_0"),
    ("kDngPs", "dng_ps.hlsl", "ps_5_0"), ("kDngFlarePs", "dng_flare_ps.hlsl", "ps_5_0"),
    ("kSkyViewPs", "sky_view_ps.hlsl", "ps_5_0"), ("kSkyPs", "sky_ps.hlsl", "ps_5_0"), ("kStarsVs", "stars_vs.hlsl", "vs_5_0"),
    ("kStarsPs", "stars_ps.hlsl", "ps_5_0"),
]
# The night sky's tables (data/SOURCES.txt), embedded as they are.
DATA = [("kStarData", "data/stars.bin"), ("kMoonData", "data/moon.bin")]
# The clouds' pattern textures (data/SOURCES.txt), in ENHANCEMENTS_CLOUD_PATTERN_* order from HEAPS. #embed reads their
# 21 MB whole, where a list of bytes would have the compiler parse each one.
CLOUD_PATTERNS = ["skyrimcloudslower01", "skyrimcloudslower02", "skyrimclouds01", "skyrimcloudsupper04", "skyrimcloudsupper02",
                  "skyrimcloudsupper01"]
WORKSPACE_VKD3D = Path(".work/build/reshade/vkd3d/vkd3d-compiler")
DEPS = HERE / ".deps"
# Where Homebrew's llvm and lld formulas put the tools, for a PATH that does not have them.
HOMEBREW = {"clang-cl": Path("/opt/homebrew/opt/llvm/bin/clang-cl"), "lld-link": Path("/opt/homebrew/bin/lld-link")}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--sdk", type=Path, help="a Windows SDK and CRT made by 'xwin splat' (not needed on Windows)")
    parser.add_argument("--out-dir", type=Path, default=HERE / "bin", help=f"the folder to write {NAME} and {IMPL} to")
    parser.add_argument("--reshade-include", type=Path, help="ReShade's include folder, instead of downloading it")
    parser.add_argument("--vkd3d-compiler", type=Path, help="vkd3d-compiler, if not in ENHANCEMENTS_VKD3D_COMPILER or the workspace")
    parser.add_argument("--clang-cl", type=Path, help="clang-cl, if it is not on PATH")
    parser.add_argument("--lld-link", type=Path, help="lld-link, if it is not on PATH")
    parser.add_argument("--work", type=Path, default=HERE / "obj", help="where the shaders and object files go")
    args = parser.parse_args()

    vkd3d = vkd3d_compiler(args.vkd3d_compiler)
    clang_cl = tool("clang-cl", args.clang_cl)
    lld_link = tool("lld-link", args.lld_link)
    reshade = args.reshade_include or download_headers()
    includes, libpaths = sdk_paths(args.sdk)

    args.work.mkdir(parents=True, exist_ok=True)
    embed_shaders(vkd3d, args.work)
    embed_data(args.work)
    # Each object compiles again only when its source, a header it may include, the generated files or the flags changed,
    # all at once: building everything one after another, with the shaders as 24 MB of hex parsed by three sources, took
    # minutes for any change.
    flags = ["--target=x86_64-pc-windows-msvc", "/c", "/std:c++17", "/MT", "/O2", "/EHsc", "/W4", "/WX", "/DNOMINMAX", "/DWIN32_LEAN_AND_MEAN",
             *[f"/imsvc{path}" for path in includes], f"/imsvc{reshade}", f"/I{args.work}"]
    options = " ".join(flags)
    generated = {"enhancements_shaders.cpp": args.work / "enhancements_shaders.cpp", "enhancements_data.cpp": args.work / "enhancements_data.cpp"}
    objects = {}
    jobs = []
    for source in [*dict.fromkeys(SOURCES + STUB_SOURCES), *generated]:
        path = generated.get(source, HERE / source)
        obj = args.work / (Path(source).stem + ".obj")
        stamp = obj.with_suffix(".key")
        key = digest(*included(path, search=(HERE, args.work)), *embedded(path), text=options)
        objects[source] = obj
        if not (obj.exists() and stamp.exists() and stamp.read_text() == key):
            jobs.append((path, obj, stamp, key))
    def compile_one(job):
        path, obj, stamp, key = job
        run(clang_cl, *flags, f"/Fo{obj}", "--", path)
        stamp.write_text(key)
    with ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        list(pool.map(compile_one, jobs))
    print(f"compiled {len(jobs)} of {len(objects)} sources")
    args.out_dir.mkdir(parents=True, exist_ok=True)
    # /Brepro leaves the time out of the files, so an unchanged stub keeps its hash, and an install can tell that only the
    # add-on proper changed, which loads again in a running game.
    for name, sources in ((IMPL, SOURCES + list(generated)), (NAME, STUB_SOURCES)):
        out = args.out_dir / name
        run(lld_link, "/dll", "/nologo", "/MANIFEST:NO", "/OPT:REF", "/OPT:ICF", "/Brepro", f"/out:{out}",
            f"/implib:{args.work / (Path(name).stem + '.lib')}", *[f"/libpath:{path}" for path in libpaths], *[objects[source] for source in sources])
    impl = args.out_dir / IMPL
    print(f"{impl}: the add-on proper, {impl.stat().st_size} bytes")
    out = args.out_dir / NAME
    print(f"{out}: ReShade add-on for API version {api_version(reshade)}, {out.stat().st_size} bytes")


def vkd3d_compiler(given):
    named = given or os.environ.get("ENHANCEMENTS_VKD3D_COMPILER")
    if named:
        if not Path(named).is_file():
            sys.exit(f"vkd3d-compiler not found at {named}.")
        return Path(named)
    for parent in HERE.parents:
        if (parent / WORKSPACE_VKD3D).exists():
            return parent / WORKSPACE_VKD3D
    sys.exit("vkd3d-compiler not found. Pass --vkd3d-compiler or set ENHANCEMENTS_VKD3D_COMPILER. In the melonloader "
             "workspace, tools/deck/ReShadeBuild/build_reshade.py builds it.")


# vkd3d-compiler has no include path option and resolves #include against its working directory, so it runs in shaders/.
# A shader compiles again only when it, a file it includes, its profile or the compiler changed, and they compile all at
# once. enhancements_shaders.h declares each one's bytes, and enhancements_shaders.cpp alone #embeds them.
def embed_shaders(vkd3d, work):
    folder = work / "shaders"
    folder.mkdir(exist_ok=True)
    shared = digest(vkd3d.resolve())

    def compile_one(entry):
        symbol, source, profile = entry
        dxbc = folder / (Path(source).stem + ".dxbc")
        stamp = dxbc.with_suffix(".key")
        key = digest(*included(HERE / "shaders" / source), text=shared + profile)
        if not (dxbc.exists() and stamp.exists() and stamp.read_text() == key):
            run(vkd3d.resolve(), "-x", "hlsl", "-b", "dxbc-tpf", "--profile", profile, source, "-o", dxbc.resolve(), cwd=HERE / "shaders")
            stamp.write_text(key)
        return symbol, dxbc

    with ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        built = list(pool.map(compile_one, SHADERS))
    declare = ["// Generated by build.py from shaders/. Do not edit.", "#pragma once", ""]
    define = ["// Generated by build.py from shaders/. Do not edit.", '#include "enhancements_shaders.h"',
              "#pragma clang diagnostic push", '#pragma clang diagnostic ignored "-Wc23-extensions"']
    for symbol, dxbc in built:
        declare.append(f"extern const unsigned char {symbol}[{dxbc.stat().st_size}];")
        define += [f"extern const unsigned char {symbol}[{dxbc.stat().st_size}] = {{", f'#embed "{dxbc.resolve().as_posix()}"', "};"]
    define.append("#pragma clang diagnostic pop")
    write_if_changed(work / "enhancements_shaders.h", "\n".join(declare) + "\n")
    write_if_changed(work / "enhancements_shaders.cpp", "\n".join(define) + "\n")


# The data, declared in enhancements_data.h and #embedded by enhancements_data.cpp alone, which compiles again only when a
# data file changes.
def embed_data(work):
    files = [(symbol, HERE / source) for symbol, source in DATA]
    files += [(f"kCloudPattern{k}", HERE / "data" / "azurite" / f"{name}.dds") for k, name in enumerate(CLOUD_PATTERNS)]
    declare = ["// Generated by build.py from data/. Do not edit.", "#pragma once", "",
               "struct CloudPatternData { const unsigned char *bytes; unsigned long long size; };",
               f"extern const CloudPatternData kCloudPatterns[{len(CLOUD_PATTERNS)}];"]
    define = ["// Generated by build.py from data/. Do not edit.", '#include "enhancements_data.h"',
              "#pragma clang diagnostic push", '#pragma clang diagnostic ignored "-Wc23-extensions"']
    for symbol, path in files:
        declare.append(f"extern const unsigned char {symbol}[{path.stat().st_size}];")
        define += [f"extern const unsigned char {symbol}[{path.stat().st_size}] = {{", f'#embed "{path.resolve().as_posix()}"', "};"]
    define += ["#pragma clang diagnostic pop", f"extern const CloudPatternData kCloudPatterns[{len(CLOUD_PATTERNS)}] = {{",
               *[f"    {{ kCloudPattern{k}, sizeof kCloudPattern{k} }}," for k in range(len(CLOUD_PATTERNS))], "};"]
    write_if_changed(work / "enhancements_data.h", "\n".join(declare) + "\n")
    write_if_changed(work / "enhancements_data.cpp", "\n".join(define) + "\n")


def write_if_changed(path, text):
    if not path.exists() or path.read_text() != text:
        path.write_text(text)


# A hash of the files' contents and the text.
def digest(*paths, text=""):
    h = hashlib.sha256(text.encode())
    for path in paths:
        h.update(str(path).encode())
        h.update(Path(path).read_bytes())
    return h.hexdigest()


# A source and every file of ours it includes, at any depth: an include is looked for beside its file, then in search.
def included(path, search=(), seen=None):
    seen = seen if seen is not None else {}
    if path in seen or not path.exists():
        return list(seen)
    seen[path] = True
    for line in path.read_text(errors="replace").splitlines():
        if line.startswith('#include "'):
            name = line.split('"')[1]
            found = next((folder / name for folder in (path.parent, *search) if (folder / name).exists()), None)
            if found:
                included(found, search, seen)
    return list(seen)


# The files a generated source #embeds, so its object compiles again when one of them changes.
def embedded(path):
    if path.parent == HERE or HERE in path.parents:
        return []
    return [Path(line.split('"')[1]) for line in path.read_text().splitlines() if line.startswith("#embed ")]


def tool(name, given):
    found = given or shutil.which(name) or (HOMEBREW[name] if HOMEBREW[name].exists() else None)
    if not found:
        sys.exit(f"{name} not found. Install LLVM (on macOS: brew install llvm lld), put it on PATH, or pass --{name}.")
    return Path(found)


# Only the headers the add-on includes, from the pinned commit, so no ReShade checkout is needed.
def download_headers():
    include = DEPS / f"reshade-{RESHADE_COMMIT[:12]}/include"
    include.mkdir(parents=True, exist_ok=True)
    for name in RESHADE_HEADERS:
        path = include / name
        if path.exists():
            continue
        url = f"https://raw.githubusercontent.com/crosire/reshade/{RESHADE_COMMIT}/include/{name}"
        print(f"Downloading {url}")
        with urllib.request.urlopen(url) as response:
            data = response.read()
        path.with_suffix(".part").write_bytes(data)
        path.with_suffix(".part").replace(path)
    return include


def sdk_paths(sdk):
    if sdk is None:
        if "INCLUDE" not in os.environ or "LIB" not in os.environ:
            sys.exit("No Windows SDK. Pass --sdk with a folder made by 'xwin --accept-license splat --output <folder>', "
                     "or on Windows run from a Visual Studio developer prompt.")
        return [], []
    if not (sdk / "sdk/include/um/Windows.h").exists():
        sys.exit(f"{sdk} is not an xwin SDK folder: it has no sdk/include/um/Windows.h.")
    # winrt holds wrl/client.h, for ComPtr.
    includes = [sdk / "crt/include", sdk / "sdk/include/ucrt", sdk / "sdk/include/um", sdk / "sdk/include/shared", sdk / "sdk/include/winrt"]
    # xwin names the folders x86_64, or x64 with --preserve-ms-arch-notation.
    arch = "x64" if (sdk / "crt/lib/x64").exists() else "x86_64"
    libpaths = [sdk / f"crt/lib/{arch}", sdk / f"sdk/lib/um/{arch}", sdk / f"sdk/lib/ucrt/{arch}"]
    return includes, libpaths


def api_version(include):
    for line in (include / "reshade.hpp").read_text().splitlines():
        if line.startswith("#define RESHADE_API_VERSION "):
            return line.split()[2]
    sys.exit(f"{include / 'reshade.hpp'} does not define RESHADE_API_VERSION.")


def run(*command, cwd=None):
    result = subprocess.run([str(part) for part in command], capture_output=True, text=True, cwd=cwd)
    if result.returncode != 0:
        sys.exit(f"{Path(str(command[0])).name} failed:\n{result.stdout}{result.stderr}")


if __name__ == "__main__":
    main()
