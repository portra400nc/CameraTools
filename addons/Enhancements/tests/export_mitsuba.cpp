// Writes a saved traced shot for tests/mitsuba_reference.py, which renders what the gather estimates with Mitsuba 3's own
// path tracer: an independent reference for the gather's light.
//
//   export_mitsuba <trace folder> <out folder> [scene folder] [--every <n>] [--drop-class <class,...>]
//
// The scene is loaded as trace_reference loads it: trace-scene.bin with trace-light.bin's light words, the BVH, and the
// game's lights baked into its triangles. Out folder gets plain little-endian arrays, every triangle in the BVH's order:
//   triangles.f32   9 floats a triangle, its corners in the scene's frame (Unity's axes, meters from the reference)
//   albedo.f32      3 floats a triangle, the albedo of its light word
//   lamps.f32       3 floats a triangle, the game's lights baked on its front, the light it sends as the gather adds it
//   sky.f32         the sky map's texels, 4 floats each, kSkySide x kSkySide, octahedral as shaders/gather.hlsli reads it
//   points.f32      per traced pixel x, y, then the gather's start (shaders/gather.hlsli's gather_start_of): origin, normal,
//                   geometric normal, 11 floats; every nth pixel of every nth row with --every
//   scene.json      the sizes, the sun (gather_sun's color, the shade direction, the shadow cone's axis and cosine) and what
//                   was left out
// --drop-class leaves those classes out (trace_reference takes the same list): the alpha-tested cards and the characters,
// which the reference has no way to trace as the add-on does.
#include "../include/enhancements.h"
#include "../core/alpha_bake.h"
#include "../core/trace_files.h"
#include "scene_light.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <sstream>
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
}

int main(int argc, char **argv)
{
    std::vector<std::string> args(argv + 1, argv + argc), drops;
    uint32_t every = 1;
    for (size_t i = 0; i < args.size();)
        if (i + 1 < args.size() && (args[i] == "--every" || args[i] == "--drop-class"))
        {
            if (args[i] == "--every")
                every = uint32_t(std::strtoul(args[i + 1].c_str(), nullptr, 10));
            else
            {
                std::stringstream list(args[i + 1]);
                for (std::string name; std::getline(list, name, ',');)
                    drops.push_back(name);
            }
            args.erase(args.begin() + static_cast<std::ptrdiff_t>(i), args.begin() + static_cast<std::ptrdiff_t>(i) + 2);
        }
        else
            i++;
    if (args.size() < 2 || every == 0)
    {
        std::fprintf(stderr, "usage: export_mitsuba <trace folder> <out folder> [scene folder] [--every <n>] [--drop-class <class,...>]\n");
        return 2;
    }
    std::string why;
    const std::optional<TraceSave> save = read_trace_folder(args[0], why);
    if (!save || !save->gathering)
    {
        std::printf("FAIL %s: %s\n", args[0].c_str(), save ? "it did not gather" : why.c_str());
        return 1;
    }
    const fs::path out = args[1], scene_folder = args.size() > 2 ? fs::path(args[2]) : fs::path(args[0]).parent_path() / save->scene;
    std::optional<TraceSceneFile> scene = parse_trace_scene(scene_light::slurp(scene_folder / "trace-scene.bin"));
    std::optional<LightFile> light = parse_light(scene_light::slurp(scene_folder / "trace-light.bin"));
    if (!scene || !light || light->words.size() != scene->triangles.size())
    {
        std::printf("FAIL %s holds no trace-scene.bin with its trace-light.bin\n", scene_folder.u8string().c_str());
        return 1;
    }
    for (size_t i = 0; i < scene->triangles.size(); i++)
        scene->triangles[i].light = light->words[i];
    std::string dropped;
    for (const std::string &name : drops)
    {
        const auto named = std::find(kTraceClassNames.begin(), kTraceClassNames.end(), name);
        if (named == kTraceClassNames.end())
        {
            std::printf("FAIL --drop-class %s names no class\n", name.c_str());
            return 1;
        }
        const TraceClass c = static_cast<TraceClass>(named - kTraceClassNames.begin());
        const size_t before = scene->triangles.size();
        scene->triangles.erase(std::remove_if(scene->triangles.begin(), scene->triangles.end(),
            [c](const TraceTriangle &t) { return info_class(t.info) == c; }), scene->triangles.end());
        dropped += (dropped.empty() ? "" : ", ") + std::string("\"") + name + "\": " + std::to_string(before - scene->triangles.size());
    }
    BvhOptions options;
    options.tasks = std::max(1u, std::thread::hardware_concurrency());
    const AlphaMasks masks = scene->alpha.empty() ? AlphaMasks {} : bake_alpha(scene->alpha, scene->triangles, options.tasks);
    Bvh bvh = build_bvh(scene->triangles, options);
    const std::string raw = scene_light::slurp(scene_folder / "game-lights.bin");
    size_t lamps_count = 0;
    if (!raw.empty())
    {
        const std::vector<TraceLight> lights = parse_trace_lights(reinterpret_cast<const EnhancementsShotLight *>(raw.data()),
            static_cast<uint32_t>(raw.size() / sizeof(EnhancementsShotLight)), ENHANCEMENTS_MAX_GAME_LIGHTS);
        bake_game_lights(bvh, lights, scene->reference, masks.words.empty() ? nullptr : &masks.words, options.tasks);
        lamps_count = lights.size();
    }

    std::vector<float> triangles, albedo, lamps;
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
    }

    TraceImage image;
    image.size = save->size;
    image.depth = save->depth;
    image.normals = save->normals;
    image.stencil = save->stencil;
    std::vector<float> points;
    for (uint32_t y = 0; y < save->size.height; y += every)
        for (uint32_t x = 0; x < save->size.width; x += every)
            if (const std::optional<GatherStart> g = kernel_gather_start(image, save->constants, x, y))
            {
                points.insert(points.end(), { float(x), float(y) });
                for (const Vec3 *v : { &g->origin, &g->normal, &g->geometric })
                    points.insert(points.end(), v->begin(), v->end());
            }

    fs::create_directories(out);
    bool ok = write(out / "triangles.f32", triangles) && write(out / "albedo.f32", albedo) && write(out / "lamps.f32", lamps)
        && write(out / "sky.f32", light->light.sky.texels) && write(out / "points.f32", points);
    const GatherConstants &g = save->gather_constants;
    const float *cone = save->constants.sun_cone;
    std::ofstream json(out / "scene.json", std::ios::trunc);
    json << "{\n  \"width\": " << save->size.width << ", \"height\": " << save->size.height << ", \"every\": " << every
         << ",\n  \"triangles\": " << bvh.triangles.size() << ", \"points\": " << points.size() / 11 << ", \"game_lights\": " << lamps_count
         << ",\n  \"sky_side\": " << kSkyMapSide << ",\n  \"sun_color\": [" << g.sun[0] << ", " << g.sun[1] << ", " << g.sun[2]
         << "],\n  \"sun_shade\": [" << g.shade[0] << ", " << g.shade[1] << ", " << g.shade[2] << "],\n  \"sun_cone\": [" << cone[0] << ", "
         << cone[1] << ", " << cone[2] << ", " << cone[3] << "],\n  \"bounces\": " << g.counts[1] << ", \"method\": " << g.counts[2]
         << ",\n  \"dropped\": {" << dropped << "}\n}\n";
    ok = ok && bool(json);
    std::printf("%s %zu triangles (%s left out), %zu of the game's lights, %zu pixels of %ux%u every %u, to %s\n", ok ? "PASS" : "FAIL",
        bvh.triangles.size(), dropped.empty() ? "none" : dropped.c_str(), lamps_count, points.size() / 11, save->size.width, save->size.height, every,
        out.u8string().c_str());
    return ok ? 0 : 1;
}
