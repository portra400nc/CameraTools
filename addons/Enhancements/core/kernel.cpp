// The trace kernels' shared HLSL compiled as C++ through hlsl.h: shaders/bvh.hlsli's traversal behind core/bvh.h's
// trace functions, shaders/alpha_mask.hlsli's alpha test behind core/alpha_bake.h's alpha_mask_keeps, and
// shaders/trace.hlsli's and shaders/gather.hlsli's pixels behind core/trace.h's. The buffers and textures the shaders load
// from are a Bvh's, a TraceImage's and a sky map's vectors here, their constants a thread's copy of TraceConstants and
// GatherConstants, and their groupshared stack a thread's own.
#include "alpha_bake.h"
#include "bvh.h"
#include "hlsl.h"
#include "trace.h"

namespace enhancements::shader
{
    namespace
    {
        // The scene the current thread's rays traverse, its stack and its mask buffer (none: every triangle opaque).
        thread_local const Bvh *scene = nullptr;
        thread_local uint stack[24];
        thread_local const std::vector<uint32_t> *alpha = nullptr;

        uint alpha_word(uint index) { return alpha && index < alpha->size() ? (*alpha)[index] : 0u; }
        uint4 alpha_row(uint index) { return { alpha_word(index), alpha_word(index + 1), alpha_word(index + 2), alpha_word(index + 3) }; }

        uint4 node_row(uint node, uint row)
        {
            uint4 r;
            std::memcpy(&r, reinterpret_cast<const uint8_t *>(&scene->nodes[node]) + row * 16, sizeof r);
            return r;
        }

        uint4 triangle_row(uint index, uint row)
        {
            uint4 r;
            std::memcpy(&r, reinterpret_cast<const uint8_t *>(&scene->triangles[index]) + row * 16, sizeof r);
            return r;
        }

        // The frame and the constants the current thread's pixel is traced with, as the shader's cbuffer names them.
        thread_local const TraceImage *image = nullptr;
        thread_local float4 clip_rows[4];
        thread_local float4 eye_position, sun_cone, trace_params;
        thread_local uint4 trace_counts, trace_tiles, trace_render;
        thread_local float4 trace_water;
        thread_local float4 gather_sun, gather_shade, gather_ambient[4];
        thread_local uint4 gather_counts;
        thread_local const std::vector<float> *sky_texels = nullptr;
        thread_local float4 face_rows[kFaceCount][4], face_w[kFaceCount];
        thread_local uint4 face_info;
        thread_local const std::vector<FaceLight> *face_lights = nullptr;
        thread_local const FaceMaterials *face_materials = nullptr;
        thread_local MaterialHits material_hits;
        thread_local float4 light_rows[16];
        thread_local uint4 light_info;
        thread_local float4 reflect_params;

        uint2 face_texel(uint face, uint2 pixel)
        {
            const std::vector<uint32_t> &p = (*face_lights)[face].pixels;
            const size_t at = (size_t(pixel.y) * face_info.y + pixel.x) * 2;
            return { p[at], p[at + 1] };
        }

        uint4 face_material_texel(uint face, uint2 pixel)
        {
            const size_t at = ((size_t(face) * face_materials->size.height + pixel.y) * face_materials->size.width + pixel.x) * 4;
            const uint32_t *w = &face_materials->words[at];
            return { w[0], w[1], w[2], w[3] };
        }

        // FACE_MATERIAL_HIT: a hit's triangle albedo and the albedo the face that shows it saw, linear.
        void count_material_hit(float3 triangle, float3 face, uint shown)
        {
            MaterialHits &m = material_hits;
            m.hits++;
            if (shown == 0u)
                return;
            m.shown++;
            const float t[3] = { triangle.x, triangle.y, triangle.z }, f[3] = { face.x, face.y, face.z };
            for (int k = 0; k < 3; k++)
            {
                m.triangle[k] += t[k];
                m.face[k] += f[k];
                m.error[k] += std::fabs(double(t[k]) - f[k]);
            }
            const double luminance = 0.2126 * (double(t[0]) - f[0]) + 0.7152 * (double(t[1]) - f[1]) + 0.0722 * (double(t[2]) - f[2]);
            m.luminance_error += std::fabs(luminance);
        }

        uint4 sky_row(uint index)
        {
            uint4 r;
            if (sky_texels && size_t(index) * 4 + 4 <= sky_texels->size())
                std::memcpy(&r, &(*sky_texels)[size_t(index) * 4], sizeof r);
            return r;
        }

        size_t texel(int2 pixel) { return size_t(pixel.y) * image->size.width + size_t(pixel.x); }
        float load_depth(int2 pixel) { return image->depth[texel(pixel)]; }
        uint load_stencil(int2 pixel) { return image->stencil[texel(pixel)]; }
        uint load_water_mark(int2 pixel) { return image->water.empty() ? 0u : image->water[texel(pixel)]; }
        uint load_water_mirror(int2 pixel) { return image->mirror.empty() ? 0u : image->mirror[texel(pixel)]; }
        float load_smoothness(int2 pixel) { return float(image->smoothness[texel(pixel)]) / 255.0f; }
        uint load_material(int2 pixel) { return uint(image->material[texel(pixel)]) & 0x3Fu; }
        // R10G10B10A2_UNORM as the SRV reads it, then * 2 - 1.
        float3 load_normal(int2 pixel)
        {
            const uint v = image->normals[texel(pixel)];
            const auto unorm = [](uint bits) { return float(bits & 1023u) / 1023.0f * 2.0f - 1.0f; };
            return { unorm(v), unorm(v >> 10), unorm(v >> 20) };
        }
    }

#define LOOP
#define STACK_STORE(lane, slot, value) ((void)(lane), stack[(slot)] = (value))
#define STACK_LOAD(lane, slot) ((void)(lane), stack[(slot)])
#include "../shaders/trace.hlsli"
#define XYZ(v) float3((v).x, (v).y, (v).z)
// The Mac's kernel is the materials variant: with none set (face_info.w 0) every hit keeps its triangle's, as gather_cs's do.
#define ENHANCEMENTS_FACE_MATERIALS 1
#define FACE_MATERIAL_HIT(triangle_albedo, face_albedo, shown) count_material_hit(triangle_albedo, face_albedo, shown)
#include "../shaders/gather.hlsli"
#undef FACE_MATERIAL_HIT
static_assert(kGatherHybrid == uint(enhancements::GatherMethod::hybrid) && kGatherPhysical == uint(enhancements::GatherMethod::physical));
#include "../shaders/reflect.hlsli"
#undef XYZ
#undef STACK_LOAD
#undef STACK_STORE
#undef LOOP

    static_assert(kStackSize == sizeof stack / sizeof stack[0] && kLeafLink == kLeafBit && kNoLink == kEmptyLink);
    static_assert(kCharacterClass == 1u << uint32_t(TraceClass::character) && kWaterClassIndex == uint32_t(TraceClass::water) && kWaterClass == 1u << kWaterClassIndex);
    static_assert(kOpaqueRecord == kOpaque && kAlphaTests == enhancements::kAlphaTests && kMaskHeaderWords == enhancements::kMaskHeaderWords
        && kMaskRecordWords == enhancements::kMaskRecordWords && kMaskSide == kAtlasTile);
    static_assert(kTraceCounterCount == kTraceCounters && kGridCounters == static_cast<uint32_t>(TraceCounter::grid) && kGridSlots == enhancements::kGridSlots
        && kGridNoHit == static_cast<uint32_t>(GridSlot::no_hit) && kGridNearer == static_cast<uint32_t>(GridSlot::nearer)
        && kGridFarther == static_cast<uint32_t>(GridSlot::farther));
    static_assert(kGatherCounterCount == kGatherCounters && kGatherSourceCounters == static_cast<uint32_t>(GatherCounter::direct)
        && kGatherDeviationCounter == static_cast<uint32_t>(GatherCounter::deviation) && kGatherMeanCounter == static_cast<uint32_t>(GatherCounter::mean)
        && kSkySide == kSkyMapSide && (4096u >> kNoiseShift) == kNoiseUnits
        && kFaceSource == static_cast<uint32_t>(GatherCounter::face) - static_cast<uint32_t>(GatherCounter::direct));

    namespace
    {
        float3 vec(const Vec3f &v) { return { v[0], v[1], v[2] }; }
        Vec3 vec(float3 v) { return { v.x, v.y, v.z }; }
        float4 row(const float v[4]) { return { v[0], v[1], v[2], v[3] }; }
        uint4 row(const uint32_t v[4]) { return { v[0], v[1], v[2], v[3] }; }

        // The faces the current thread's hits take their light from, and their cameras as GatherFaces holds them.
        // With materials, every one of the faces' surfaces too, which the hits then take.
        void set_faces(const std::vector<FaceLight> *faces, const FaceMaterials *materials = nullptr)
        {
            const GatherFaces cameras = faces ? gather_faces(*faces, materials) : GatherFaces {};
            for (uint32_t i = 0; i < kFaceCount; i++)
            {
                for (int r = 0; r < 4; r++)
                    face_rows[i][r] = row(cameras.rows[i][r]);
                face_w[i] = row(cameras.w[i]);
            }
            face_info = row(cameras.info);
            face_lights = faces;
            face_materials = cameras.info[3] != 0 ? materials : nullptr;
        }

        // The traced lights the current thread's hits take, as GatherLights holds them; none for null.
        void set_lights(const GatherLights *lights)
        {
            const GatherLights g = lights ? *lights : GatherLights {};
            for (int i = 0; i < 4; i++)
                for (int r = 0; r < 4; r++)
                    light_rows[i * 4 + r] = row(g.rows[i][r]);
            light_info = row(g.info);
        }

        BvhHit trace(const Bvh &bvh, const Vec3f &origin, const Vec3f &direction, float t_max, bool any_hit, uint32_t classes, TraversalStats *stats,
            const std::vector<uint32_t> *alpha_buffer)
        {
            BvhHit hit {};
            hit.prim = kNoHit;
            if (bvh.nodes.empty())
                return hit;
            scene = &bvh;
            alpha = alpha_buffer;
            hit = trace_bvh(vec(origin), vec(direction), t_max, any_hit, alpha_buffer ? classes : classes & ~kAlphaTests, 0);
            alpha = nullptr;
            scene = nullptr;
            if (stats)
                *stats = { hit.steps, hit.overflow != 0, hit.guard != 0, hit.work, hit.alpha_tests };
            return hit;
        }
    }
}

namespace enhancements
{
    std::optional<Hit> trace_nearest(const Bvh &bvh, const Vec3f &origin, const Vec3f &direction, float t_max, uint32_t classes, TraversalStats *stats,
        const std::vector<uint32_t> *alpha)
    {
        const shader::BvhHit hit = shader::trace(bvh, origin, direction, t_max, false, classes, stats, alpha);
        if (hit.prim == shader::kNoHit)
            return std::nullopt;
        return Hit { hit.t, hit.prim, hit.u, hit.v };
    }

    bool trace_any(const Bvh &bvh, const Vec3f &origin, const Vec3f &direction, float t_max, uint32_t classes, TraversalStats *stats,
        const std::vector<uint32_t> *alpha)
    {
        return shader::trace(bvh, origin, direction, t_max, true, classes, stats, alpha).prim != shader::kNoHit;
    }

    std::optional<Hit> brute_nearest(const Bvh &bvh, const Vec3f &origin, const Vec3f &direction, float t_max, uint32_t classes,
        const std::function<bool(uint32_t, float, float)> &keeps)
    {
        std::optional<Hit> best;
        float limit = t_max;
        for (uint32_t i = 0; i < bvh.triangles.size(); i++)
        {
            shader::scene = &bvh;
            const shader::BvhTriangleData tri = shader::load_bvh_triangle(i);
            shader::scene = nullptr;
            if ((classes >> (tri.info >> 24 & 15u) & 1u) == 0)
                continue;
            const shader::float4 h = shader::intersect_triangle(tri, shader::vec(origin), shader::vec(direction), limit);
            if (h.x < limit && keeps && (classes & kAlphaTests) != 0 && (tri.info & kOpaque) != kOpaque && !keeps(tri.info & kOpaque, h.y, h.z))
                continue;
            if (h.x < limit)
            {
                limit = h.x;
                best = Hit { h.x, i, h.y, h.z };
            }
        }
        return best;
    }

    std::optional<Hit> brute_nearest(const Bvh &bvh, const Vec3f &origin, const Vec3f &direction, float t_max, uint32_t classes,
        const std::vector<uint32_t> *alpha)
    {
        if (!alpha)
            return brute_nearest(bvh, origin, direction, t_max, classes, std::function<bool(uint32_t, float, float)> {});
        return brute_nearest(bvh, origin, direction, t_max, classes,
            [alpha](uint32_t record, float u, float v) { return alpha_mask_keeps(*alpha, record, u, v); });
    }

    bool alpha_mask_keeps(const std::vector<uint32_t> &masks, uint32_t record, float u, float v)
    {
        shader::alpha = &masks;
        const bool keeps = shader::alpha_mask_keeps(record, u, v);
        shader::alpha = nullptr;
        return keeps;
    }


    PixelTrace trace_pixel(const Bvh &bvh, const TraceImage &frame, const TraceConstants &constants, uint32_t x, uint32_t y,
        const std::array<float, 4> &history, const std::vector<uint32_t> *alpha, const GatherLights *lights, const std::array<float, 4> &light_sums)
    {
        using namespace shader;
        set_lights(lights);
        for (int i = 0; i < 4; i++)
            shader::clip_rows[i] = row(constants.clip_rows[i]);
        shader::eye_position = row(constants.eye_position);
        shader::sun_cone = row(constants.sun_cone);
        shader::trace_params = row(constants.trace_params);
        shader::trace_counts = row(constants.trace_counts);
        if (!alpha)
            shader::trace_counts.z &= ~enhancements::kAlphaTests;
        shader::trace_tiles = row(constants.trace_tiles);
        shader::trace_render = row(constants.trace_render);
        shader::trace_water = row(constants.trace_water);
        shader::image = &frame;
        shader::scene = &bvh;
        shader::alpha = alpha;
        const PixelTraceData r = trace_pixel_of(int2(int(x), int(y)), float4(history[0], history[1], history[2], history[3]),
            float4(light_sums[0], light_sums[1], light_sums[2], light_sums[3]), 0);
        shader::alpha = nullptr;
        shader::scene = nullptr;
        shader::image = nullptr;
        PixelTrace out;
        out.history = { r.history.x, r.history.y, r.history.z, r.history.w };
        out.lights = { r.lights.x, r.lights.y, r.lights.z, r.lights.w };
        out.world = r.world != 0;
        out.counters = { r.rays, r.guard, r.overflow, r.tested, r.off };
        if (r.tested != 0)
        {
            const auto cls = static_cast<GridClass>(r.grid_class);
            out.counters[grid_counter(cls, GridSlot::tested)] = 1;
            if (r.off != 0)
                out.counters[grid_counter(cls, static_cast<GridSlot>(r.grid_reason))] = 1;
        }
        return out;
    }

    GatherPixel gather_pixel(const Bvh &bvh, const TraceImage &frame, const TraceConstants &constants, const GatherConstants &gather,
        const std::vector<float> &sky, uint32_t x, uint32_t y, const std::array<float, 4> &history, const std::array<float, 4> &hit,
        const std::array<float, 4> &sky_sums, const std::vector<uint32_t> *alpha, const std::vector<FaceLight> *faces, const GatherLights *lights,
        const FaceMaterials *materials)
    {
        using namespace shader;
        set_faces(faces, materials);
        set_lights(lights);
        for (int i = 0; i < 4; i++)
        {
            shader::clip_rows[i] = row(constants.clip_rows[i]);
            shader::gather_ambient[i] = row(gather.ambient[i]);
        }
        shader::eye_position = row(constants.eye_position);
        shader::sun_cone = row(constants.sun_cone);
        shader::trace_params = row(constants.trace_params);
        shader::trace_counts = row(constants.trace_counts);
        if (!alpha)
            shader::trace_counts.z &= ~enhancements::kAlphaTests;
        shader::trace_tiles = row(constants.trace_tiles);
        shader::trace_render = row(constants.trace_render);
        shader::trace_water = row(constants.trace_water);
        shader::gather_sun = row(gather.sun);
        shader::gather_shade = row(gather.shade);
        shader::gather_counts = row(gather.counts);
        shader::image = &frame;
        shader::scene = &bvh;
        shader::alpha = alpha;
        shader::sky_texels = &sky;
        const float4 h(history[0], history[1], history[2], history[3]);
        const GatherData r = gather_next_of(int2(int(x), int(y)), h, 0);
        GatherPixel out;
        out.history = history;
        out.hit = hit;
        out.sky = sky_sums;
        if (r.world != 0)
        {
            const GatherSums g = gather_add_of(h, float4(hit[0], hit[1], hit[2], hit[3]), float4(sky_sums[0], sky_sums[1], sky_sums[2], sky_sums[3]), r);
            out.world = true;
            out.history = { g.history.x, g.history.y, g.history.z, g.history.w };
            out.hit = { g.hit.x, g.hit.y, g.hit.z, g.hit.w };
            out.sky = { g.sky.x, g.sky.y, g.sky.z, g.sky.w };
            out.light = { r.light.x, r.light.y, r.light.z, r.light.w };
            out.occlusion = r.occlusion;
            out.lit = r.lit != 0;
            out.counters[static_cast<size_t>(GatherCounter::rays)] = r.rays;
            out.counters[static_cast<size_t>(GatherCounter::guard)] = r.guard;
            out.counters[static_cast<size_t>(GatherCounter::overflow)] = r.overflow;
            if (r.light.w < 1.5f)
                out.counters[static_cast<size_t>(GatherCounter::direct) + r.source] = 1;
            out.counters[static_cast<size_t>(GatherCounter::deviation)] = g.deviation;
            out.counters[static_cast<size_t>(GatherCounter::mean)] = g.mean;
        }
        shader::face_lights = nullptr;
        shader::face_materials = nullptr;
        shader::sky_texels = nullptr;
        shader::alpha = nullptr;
        shader::scene = nullptr;
        shader::image = nullptr;
        return out;
    }

    ReflectPixel reflect_pixel(const Bvh &bvh, const TraceImage &frame, const TraceConstants &constants, const GatherConstants &gather,
        const ReflectConstants &reflect, const std::vector<float> &sky, uint32_t x, uint32_t y, const std::array<float, 4> &sum,
        const std::vector<uint32_t> *alpha, const std::vector<FaceLight> *faces, const GatherLights *lights,
        const FaceMaterials *materials)
    {
        using namespace shader;
        set_faces(faces, materials);
        set_lights(lights);
        for (int i = 0; i < 4; i++)
        {
            shader::clip_rows[i] = row(constants.clip_rows[i]);
            shader::gather_ambient[i] = row(gather.ambient[i]);
        }
        shader::eye_position = row(constants.eye_position);
        shader::sun_cone = row(constants.sun_cone);
        shader::trace_params = row(constants.trace_params);
        shader::trace_counts = row(constants.trace_counts);
        if (!alpha)
            shader::trace_counts.z &= ~enhancements::kAlphaTests;
        shader::trace_tiles = row(constants.trace_tiles);
        shader::trace_render = row(constants.trace_render);
        shader::trace_water = row(constants.trace_water);
        shader::gather_sun = row(gather.sun);
        shader::gather_shade = row(gather.shade);
        shader::gather_counts = row(gather.counts);
        shader::reflect_params = row(reflect.params);
        shader::image = &frame;
        shader::scene = &bvh;
        shader::alpha = alpha;
        shader::sky_texels = &sky;
        const GatherData r = reflect_pixel_of(int2(int(x), int(y)), uint(reflect_count_of(sum[3])), 0);
        ReflectPixel out;
        out.sum = sum;
        if (r.world != 0)
        {
            out.world = true;
            const float4 added = reflect_add_of(float4(sum[0], sum[1], sum[2], sum[3]), r);
            out.sum = { added.x, added.y, added.z, added.w };
            out.rays = r.rays;
            out.guard = r.guard;
        }
        shader::face_lights = nullptr;
        shader::face_materials = nullptr;
        shader::sky_texels = nullptr;
        shader::alpha = nullptr;
        shader::scene = nullptr;
        shader::image = nullptr;
        return out;
    }

    MaterialHits kernel_material_hits()
    {
        const MaterialHits m = shader::material_hits;
        shader::material_hits = {};
        return m;
    }

    uint32_t sky_texel(const Vec3 &d) { return shader::sky_texel_of({ d[0], d[1], d[2] }); }

    Vec3 kernel_albedo(uint32_t light) { return shader::vec(shader::albedo_of(light)); }

    float kernel_source_gain(float seen, float gain, float above) { return shader::source_gain_of(seen, shader::float2(gain, above)); }

    float kernel_reflect_roughness(float smoothness, float keep) { return shader::reflect_roughness_of(smoothness, keep); }

    uint32_t kernel_mirror_bits(const Vec3 &d, float variance) { return shader::mirror_bits_of({ d[0], d[1], d[2] }, variance); }

    Vec3 kernel_mirror_direction(uint32_t bits) { return shader::vec(shader::mirror_direction_of(bits)); }

    float kernel_mirror_variance(uint32_t bits) { return shader::mirror_variance_of(bits); }

    Vec3 kernel_hdr_rgb(uint32_t stored) { return shader::vec(shader::hdr_rgb_of(stored)); }

    Vec3 kernel_local_light(const GatherLights &lights, uint32_t k, const Vec3 &p, const Vec3 &n)
    {
        shader::set_lights(&lights);
        return shader::vec(shader::local_light_of(k, shader::float3(p[0], p[1], p[2]), shader::float3(n[0], n[1], n[2])));
    }

    std::optional<Vec3> kernel_face_light(const std::vector<FaceLight> &faces, const Vec3 &q)
    {
        shader::set_faces(&faces);
        const shader::float4 light = shader::face_light_of({ q[0], q[1], q[2] });
        shader::set_faces(nullptr);
        if (light.w < 0.5f)
            return std::nullopt;
        return Vec3 { light.x, light.y, light.z };
    }

    std::optional<GatherStart> kernel_gather_start(const TraceImage &frame, const TraceConstants &constants, uint32_t x, uint32_t y)
    {
        for (int i = 0; i < 4; i++)
            shader::clip_rows[i] = shader::row(constants.clip_rows[i]);
        shader::eye_position = shader::row(constants.eye_position);
        shader::trace_params = shader::row(constants.trace_params);
        shader::trace_counts = shader::row(constants.trace_counts);
        shader::trace_tiles = shader::row(constants.trace_tiles);
        shader::trace_render = shader::row(constants.trace_render);
        shader::trace_water = shader::row(constants.trace_water);
        shader::image = &frame;
        const shader::GatherStart g = shader::gather_start_of(shader::int2(int(x), int(y)));
        if (g.world == 0)
            return std::nullopt;
        return enhancements::GatherStart { shader::vec(g.p), shader::vec(g.n), shader::vec(g.ng), shader::vec(g.o) };
    }

    uint32_t pixel_seed(uint32_t x, uint32_t y, uint32_t generation) { return shader::pixel_seed_of(shader::int2(int(x), int(y)), generation); }

    std::array<float, 2> sequence_point(uint32_t seed, uint32_t salt, uint32_t index)
    {
        const shader::float2 p = shader::sequence_point_of(seed, salt == 0 ? shader::kAoSalt : shader::kSunSalt, index);
        return { p.x, p.y };
    }

    Vec3 cosine_direction(const Vec3 &normal, const std::array<float, 2> &u)
    {
        return shader::vec(shader::cosine_direction_of({ normal[0], normal[1], normal[2] }, { u[0], u[1] }));
    }

    Vec3 cone_direction(const Vec3 &axis, float cos_max, const std::array<float, 2> &u)
    {
        return shader::vec(shader::cone_direction_of({ axis[0], axis[1], axis[2] }, cos_max, { u[0], u[1] }));
    }
}
