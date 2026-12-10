// Writes a saved scene folder for tests/blender_water_reference.py, which builds the scene in Blender and renders it with
// Cycles, the game's water a real medium: refraction, Fresnel, absorption and scattering, waves, caustics.
//
//   export_blender <scene folder> <out folder> [trace folder]
//
// With the trace folder a traced shot saved beside the scene (trace-*), the sky and the sun are the ones the shot's gather
// traced with: sky-map.f32, our physical sky with its clouds while it was up, and gather.bin's sun; and scene.json names
// the shot's physical water, its mean square slope and its clarity, and its waves: the spectrum's numbers for the shot's
// clock (core/waves.h) in scene.json's "waves" and its noise in waves-noise.f32, so Cycles draws the very waves the shot
// drew. Without it, the scene's own sky map and sun, the game's.
//
// The scene is loaded as export_mitsuba loads it, from the scene folder alone, the game's lights baked into its triangles.
// Out folder gets plain little-endian arrays, every triangle in the BVH's order:
//   triangles.f32   9 floats a triangle, its corners in the scene's frame (Unity's axes, meters from the reference)
//   albedo.f32      3 floats a triangle, the albedo of its light word
//   lamps.f32       3 floats a triangle, the game's lights baked on its front
//   class.u8        1 byte a triangle, its core/trace_scene.h TraceClass
//   sky.f32         the sky map's texels, 4 floats each, kSkyMapSide x kSkyMapSide, octahedral as shaders/gather.hlsli reads it
//   view.f32        the view face's HDR at the bloom step, before any pass of ours, 3 floats a pixel, rows as stored (from the bottom)
//   scene.json      the sizes, the reference, the sun (color: a white surface facing it; toward: unit length, toward it), and the
//                   view face's camera from scene.tsv and camera.tsv: its world position, forward and up, and view_to_clip
#include "../include/enhancements.h"
#include "../core/alpha_bake.h"
#include "../core/trace_files.h"
#include "../core/waves.h"
#include "scene_light.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

using namespace enhancements;
namespace fs = std::filesystem;

namespace
{
    template <typename T> bool write(const fs::path &path, const std::vector<T> &values)
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char *>(values.data()), static_cast<std::streamsize>(values.size() * sizeof(T)));
        return bool(out);
    }

    float unpack_float(uint32_t bits, int mantissa)
    {
        const uint32_t e = bits >> mantissa, m = bits & ((1u << mantissa) - 1);
        if (e == 0)
            return std::ldexp(float(m), -14 - mantissa);
        if (e == 31)
            return m ? 0.0f : 65504.0f;
        return std::ldexp(1.0f + float(m) / float(1u << mantissa), int(e) - 15);
    }
}

int main(int argc, char **argv)
{
    if (argc != 3 && argc != 4)
    {
        std::fprintf(stderr, "usage: export_blender <scene folder> <out folder> [trace folder]\n");
        return 2;
    }
    const fs::path folder = argv[1], out = argv[2];
    // The shot's sky, sun and water when a trace folder is given.
    std::vector<float> sky = {};
    std::optional<GatherConstants> gather;
    std::array<float, 4> water {};
    if (argc == 4)
    {
        std::string why;
        if (const std::optional<TraceSave> save = read_trace_folder(argv[3], why))
            water = save->water;
        std::vector<float> traced;
        const fs::path trace = argv[3];
        if (!scene_light::read_raw(trace / "sky-map.f32", size_t(kSkyMapSide) * kSkyMapSide * 4, traced))
        {
            std::printf("FAIL %s holds no sky-map.f32 (a trace saved before 2026-12-09, or one that did not gather)\n", trace.u8string().c_str());
            return 1;
        }
        std::vector<GatherConstants> constants;
        if (!scene_light::read_raw(trace / "gather.bin", 1, constants))
        {
            std::printf("FAIL %s holds no gather.bin\n", trace.u8string().c_str());
            return 1;
        }
        sky = std::move(traced);
        gather = constants[0];
    }
    std::optional<TraceSceneFile> scene = parse_trace_scene(scene_light::slurp(folder / "trace-scene.bin"));
    std::optional<LightFile> light = parse_light(scene_light::slurp(folder / "trace-light.bin"));
    if (!scene || !light || light->words.size() != scene->triangles.size())
    {
        std::printf("FAIL %s holds no trace-scene.bin with its trace-light.bin\n", folder.u8string().c_str());
        return 1;
    }
    for (size_t i = 0; i < scene->triangles.size(); i++)
        scene->triangles[i].light = light->words[i];
    BvhOptions options;
    options.tasks = std::max(1u, std::thread::hardware_concurrency());
    const AlphaMasks masks = scene->alpha.empty() ? AlphaMasks {} : bake_alpha(scene->alpha, scene->triangles, options.tasks);
    Bvh bvh = build_bvh(scene->triangles, options);
    const std::string raw = scene_light::slurp(folder / "game-lights.bin");
    size_t lamps_count = 0;
    if (!raw.empty())
    {
        const std::vector<TraceLight> lights = parse_trace_lights(reinterpret_cast<const EnhancementsShotLight *>(raw.data()),
            static_cast<uint32_t>(raw.size() / sizeof(EnhancementsShotLight)), ENHANCEMENTS_MAX_GAME_LIGHTS);
        bake_game_lights(bvh, lights, scene->reference, masks.words.empty() ? nullptr : &masks.words, options.tasks);
        lamps_count = lights.size();
    }

    std::vector<float> triangles, albedo, lamps;
    std::vector<uint8_t> classes;
    std::array<size_t, static_cast<size_t>(TraceClass::count)> per_class {};
    triangles.reserve(bvh.triangles.size() * 9);
    for (const BvhTriangle &t : bvh.triangles)
    {
        for (int k = 0; k < 3; k++)
            triangles.push_back(t.v0[k]);
        for (int k = 0; k < 3; k++)
            triangles.push_back(t.v0[k] + t.e1[k]);
        for (int k = 0; k < 3; k++)
            triangles.push_back(t.v0[k] + t.e2[k]);
        const Vec3 a = kernel_albedo(t.light), l = kernel_albedo(t.pad1);
        for (int k = 0; k < 3; k++)
        {
            albedo.push_back(a[k]);
            lamps.push_back(l[k] * kBakedLightRange);
        }
        const uint8_t c = static_cast<uint8_t>(info_class(t.info));
        classes.push_back(c);
        if (c < per_class.size())
            per_class[c]++;
    }

    // The view face's HDR, R11G11B10_FLOAT, at the size camera.tsv's view face had.
    std::vector<float> view;
    uint32_t view_width = 0, view_height = 0;
    for (const FaceImages &face : light->faces)
        if (face.face == kFaceView)
            view_width = face.size.width, view_height = face.size.height;
    std::vector<uint32_t> packed;
    if (view_width && scene_light::read_raw(folder / "face-6-hdr.r11g11b10", size_t(view_width) * view_height, packed))
        for (uint32_t bits : packed)
            view.insert(view.end(), { unpack_float(bits & 0x7FFu, 6), unpack_float(bits >> 11 & 0x7FFu, 6), unpack_float(bits >> 22, 5) });

    fs::create_directories(out);
    bool ok = write(out / "triangles.f32", triangles) && write(out / "albedo.f32", albedo) && write(out / "lamps.f32", lamps)
        && write(out / "class.u8", classes) && write(out / "sky.f32", sky.empty() ? light->light.sky.texels : sky) && (view.empty() || write(out / "view.f32", view));
    std::map<std::string, std::string> camera;
    for (const auto &row : scene_light::tsv_rows(folder / "scene.tsv"))
        if (row.count("face") && row.at("face") == "6")
            for (const char *key : { "position", "forward", "up" })
                camera[key] = row.count(key) ? row.at(key) : "";
    for (const auto &row : scene_light::tsv_rows(folder / "camera.tsv"))
        if (row.count("face") && row.at("face") == "6")
            camera["view_to_clip"] = row.count("view_to_clip") ? row.at("view_to_clip") : "";
    for (const char *key : { "position", "forward", "up", "view_to_clip" })
        if (camera[key].empty())
        {
            std::printf("FAIL %s has no view face's %s\n", folder.u8string().c_str(), key);
            return 1;
        }
    Vec3 sun_color = light->light.sun.color, sun_toward = light->light.sun.shade;
    if (gather)
        for (int k = 0; k < 3; k++)
            sun_color[size_t(k)] = gather->sun[k], sun_toward[size_t(k)] = gather->shade[k];
    float clarity = 0;
    if (gather)
        std::memcpy(&clarity, &gather->counts[3], sizeof clarity);
    std::ofstream json(out / "scene.json", std::ios::trunc);
    json.precision(9);
    json << "{\n  \"triangles\": " << bvh.triangles.size() << ", \"game_lights\": " << lamps_count << ",\n  \"classes\": {";
    for (size_t c = 0; c < per_class.size(); c++)
        json << (c ? ", " : "") << "\"" << kTraceClassNames[c] << "\": " << per_class[c];
    json << "},\n  \"reference\": [" << scene->reference[0] << ", " << scene->reference[1] << ", " << scene->reference[2]
         << "],\n  \"light\": \"" << (gather ? "shot" : "game") << "\", \"sky_side\": " << kSkyMapSide
         << ",\n  \"sun_color\": [" << sun_color[0] << ", " << sun_color[1] << ", " << sun_color[2] << "],\n  \"sun_toward\": [" << sun_toward[0]
         << ", " << sun_toward[1] << ", " << sun_toward[2] << "],\n  \"water_mss\": " << (gather ? gather->shade[3] : 0.0f)
         << ", \"water_clarity\": " << clarity << ",\n  \"view_width\": " << (view.empty() ? 0 : view_width)
         << ", \"view_height\": " << (view.empty() ? 0 : view_height) << ",\n  \"camera_position\": [" << camera["position"]
         << "], \"camera_forward\": [" << camera["forward"] << "], \"camera_up\": [" << camera["up"] << "],\n  \"view_to_clip\": ["
         << camera["view_to_clip"] << "]";
    // The shot's waves, where its physical water was on: the spectrum's constants as waves_cs.hlsli takes them.
    if (water[0] > 0)
    {
        const WaveSpectrum spectrum = wave_spectrum(water[0], water[1], water[2], water[3]);
        const WaveConstants &w = spectrum.constants;
        json << ",\n  \"waves\": {\"height\": " << water[0] << ", \"size\": " << water[1] << ", \"wind\": " << water[2] << ", \"seconds\": " << water[3]
             << ",\n    \"tile\": [" << w.tile[0] << ", " << w.tile[1] << ", " << w.tile[2] << "], \"band\": [" << w.band[0] << ", " << w.band[1] << ", "
             << w.band[2] << "], \"wind_xz\": [" << w.wind[0] << ", " << w.wind[1] << "], \"amplitude\": " << w.amplitude << ", \"peak\": " << w.peak
             << ", \"damping\": " << w.damping << ", \"spread\": " << w.spread << ", \"time\": " << w.time << ", \"omega_step\": " << w.omega_step << ", \"texels\": " << kWaveTexels
             << ", \"hidden\": " << spectrum.hidden << "}";
        ok = ok && write(out / "waves-noise.f32", wave_noise());
    }
    json << "\n}\n";
    ok = ok && bool(json);
    std::printf("%s %zu triangles (%zu water), %zu of the game's lights, view %ux%u, to %s\n", ok ? "PASS" : "FAIL", bvh.triangles.size(),
        per_class[static_cast<size_t>(TraceClass::water)], lamps_count, view.empty() ? 0 : view_width, view.empty() ? 0 : view_height,
        out.u8string().c_str());
    return ok ? 0 : 1;
}
