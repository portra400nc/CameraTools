// The gather kernel compiled as C++ (shaders/gather.hlsli through core/kernel.cpp): a white furnace, a wall above lit
// ground, the same ground under a roof and under a face's picture, a foliage card lit from behind, the energy bound over a
// courtyard, the gather's occlusion sample against the trace kernel's for the same pixel and index, its counters, the
// gather's constants, and its R11G11B10_FLOAT decode against core/light.h's.
#include "../core/trace.h"
#include "../include/enhancements.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

using namespace enhancements;

namespace
{
    int failures = 0;

    void check(const std::string &name, bool ok)
    {
        std::printf("%s %s\n", ok ? "PASS" : "FAIL", name.c_str());
        failures += ok ? 0 : 1;
    }

    bool near(float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; }

    void set_unity(float out[16], const double rows[16])
    {
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++)
                out[c * 4 + r] = float(rows[r * 4 + c]);
    }

    Vec3 cross(const Vec3 &a, const Vec3 &b) { return { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] }; }
    float dot(const Vec3 &a, const Vec3 &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    Vec3 unit(const Vec3 &a)
    {
        const float l = std::sqrt(dot(a, a));
        return { a[0] / l, a[1] / l, a[2] / l };
    }

    uint32_t encode_normal(const Vec3 &n)
    {
        uint32_t v = 0;
        for (int k = 0; k < 3; k++)
            v |= static_cast<uint32_t>(std::lround((n[k] * 0.5f + 0.5f) * 1023)) << (k * 10);
        return v;
    }

    TraceTriangle triangle(Vec3f a, Vec3f b, Vec3f c, uint32_t light, TraceClass cls = TraceClass::world)
    {
        TraceTriangle t;
        t.corner = { a, b, c };
        t.info = triangle_info(cls);
        t.light = light;
        return t;
    }

    void quad(std::vector<TraceTriangle> &out, Vec3f a, Vec3f b, Vec3f c, Vec3f d, uint32_t light, TraceClass cls = TraceClass::world)
    {
        out.push_back(triangle(a, b, c, light, cls));
        out.push_back(triangle(a, c, d, light, cls));
    }

    // A camera at eye looking along forward with up, 90 degrees vertical, a reversed infinite projection whose clip z is
    // 0.25, and its frame of size: each pixel's depth, normal (the surface's, facing the camera) and stencil (137 on
    // foliage, else 128) cast through the scene, the reference at the world's origin.
    struct Frame
    {
        Camera camera;
        TraceImage image;
    };

    Frame cast(const Bvh &bvh, const Vec3 &eye, const Vec3 &forward, const Vec3 &up, Size size)
    {
        Frame f;
        const Vec3 right = cross(up, forward);
        const double view[16] = { right[0], right[1], right[2], -dot(right, eye), up[0], up[1], up[2], -dot(up, eye), -forward[0], -forward[1], -forward[2],
            dot(forward, eye), 0, 0, 0, 1 };
        const double aspect = double(size.width) / size.height;
        const double projection[16] = { 1 / aspect, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0.25, 0, 0, -1, 0 };
        set_unity(f.camera.world_to_view, view);
        set_unity(f.camera.view_to_clip, projection);
        f.image.size = size;
        f.image.depth.assign(size_t(size.width) * size.height, 0);
        f.image.normals.assign(f.image.depth.size(), 0);
        f.image.stencil.assign(f.image.depth.size(), 0);
        for (uint32_t y = 0; y < size.height; y++)
            for (uint32_t x = 0; x < size.width; x++)
            {
                const float vx = float(((x + 0.5) / size.width * 2 - 1) * aspect), vy = float(1 - (y + 0.5) / size.height * 2);
                const Vec3 d = { right[0] * vx + up[0] * vy + forward[0], right[1] * vx + up[1] * vy + forward[1], right[2] * vx + up[2] * vy + forward[2] };
                const std::optional<Hit> hit = trace_nearest(bvh, eye, d, 1e5f);
                if (!hit)
                    continue;
                const BvhTriangle &t = bvh.triangles[hit->triangle];
                Vec3 n = unit(cross({ t.e1[0], t.e1[1], t.e1[2] }, { t.e2[0], t.e2[1], t.e2[2] }));
                if (dot(n, d) > 0)
                    n = { -n[0], -n[1], -n[2] };
                const size_t at = size_t(y) * size.width + x;
                f.image.depth[at] = 0.25f / hit->t;
                f.image.normals[at] = encode_normal(n);
                f.image.stencil[at] = info_class(t.info) == TraceClass::foliage ? 137 : 128;
            }
        return f;
    }

    // The sums of samples gather dispatches, from none.
    struct Sums
    {
        std::array<float, 4> history {}, hit {}, sky {};
        uint64_t lit = 0;
    };

    Sums gather(const Bvh &bvh, const TraceImage &image, const TraceConstants &c, const GatherConstants &g, const std::vector<float> &sky, uint32_t x, uint32_t y,
        uint32_t samples, std::vector<std::array<float, 4>> *lights = nullptr, const GatherLights *traced = nullptr)
    {
        Sums s;
        for (uint32_t i = 0; i < samples; i++)
        {
            const GatherPixel p = gather_pixel(bvh, image, c, g, sky, x, y, s.history, s.hit, s.sky, nullptr, nullptr, traced);
            s.history = p.history;
            s.hit = p.hit;
            s.sky = p.sky;
            s.lit += p.lit;
            if (lights)
                lights->push_back(p.light);
        }
        return s;
    }

    std::vector<float> even_sky(float value)
    {
        std::vector<float> sky(size_t(kSkyMapSide) * kSkyMapSide * 4, value);
        for (size_t i = 3; i < sky.size(); i += 4)
            sky[i] = 1;
        return sky;
    }

    GatherConstants constants(const Vec3 &sun, const Vec3 &shade, float ambient, uint32_t samples)
    {
        GatherSettings settings;
        settings.samples = samples;
        settings.hit_ambient = 1;
        SunLight light;
        light.color = sun;
        light.shade = shade;
        AmbientFit fit;
        fit.rows[0] = { ambient, ambient, ambient };
        return gather_constants(settings, light, fit);
    }
}

int main()
{
    const uint32_t white = pack_light({ 1, 1, 1 }, AlbedoSource::direct);
    {
        // A box 6 m wide and 3 m high around the camera, open above, every surface white. Its light is 1 from every side
        // and its sky 1, without a sun, so every sample brings exactly 1.
        std::vector<TraceTriangle> box;
        quad(box, { -3, 0, -3 }, { 3, 0, -3 }, { 3, 0, 3 }, { -3, 0, 3 }, white);
        quad(box, { -3, 0, -3 }, { -3, 0, 3 }, { -3, 3, 3 }, { -3, 3, -3 }, white);
        quad(box, { 3, 0, -3 }, { 3, 3, -3 }, { 3, 3, 3 }, { 3, 0, 3 }, white);
        quad(box, { -3, 0, -3 }, { -3, 3, -3 }, { 3, 3, -3 }, { 3, 0, -3 }, white);
        quad(box, { -3, 0, 3 }, { 3, 0, 3 }, { 3, 3, 3 }, { -3, 3, 3 }, white);
        const Bvh bvh = build_bvh(box);
        const Frame f = cast(bvh, { 0.3f, 2, 0.2f }, unit({ 0.2f, -1, 0.1f }), unit({ 0, 0.1f, 1 }), { 16, 16 });
        TraceSettings trace;
        const TraceConstants c = *trace_constants(trace, 1, f.camera, false, f.image.size, { 0, 0, 0 }, { 0, 0, 0 }, 3);
        const GatherConstants g = constants({ 0, 0, 0 }, { 0, 0, 0 }, 1, 64);
        const std::vector<float> sky = even_sky(1);
        bool exact = true, mixed = false;
        uint32_t pixels = 0;
        for (uint32_t y = 0; y < 16; y += 3)
            for (uint32_t x = 0; x < 16; x += 3)
            {
                std::vector<std::array<float, 4>> lights;
                const Sums s = gather(bvh, f.image, c, g, sky, x, y, 64, &lights);
                if (s.history[2] != 64)
                    continue;
                pixels++;
                for (const auto &l : lights)
                    exact &= l[0] == 1 && l[1] == 1 && l[2] == 1;
                exact &= (s.hit[0] + s.sky[0]) / 64 == 1 && (s.hit[2] + s.sky[2]) / 64 == 1 && s.hit[3] == 0 && s.sky[3] + s.hit[0] == 64;
                mixed |= s.sky[3] > 0 && s.sky[3] < 64;
            }
        check("a white furnace: every sample of " + std::to_string(pixels) + " pixels brings exactly 1, and the hits' and the sky's sums over the samples are 1",
            exact && mixed && pixels > 20);
    }
    // A wall facing +x at x = 0, seen from 2 m away, its pixel (3, 3) 1.25 m above a ground 2 km wide of albedo 0.5,
    // under a sun 30 degrees up and no ambient light: half its rays meet the ground, a fourth of whose light comes back.
    const uint32_t half = pack_light({ 0.5f, 0.5f, 0.5f }, AlbedoSource::direct);
    const float a = light_albedo(half)[0];
    const Vec3 sun = { std::cos(0.5235988f), std::sin(0.5235988f), 0 };
    std::vector<TraceTriangle> ground;
    quad(ground, { -1000, 0, -1000 }, { -1000, 0, 1000 }, { 1000, 0, 1000 }, { 1000, 0, -1000 }, half);
    TraceImage wall;
    wall.size = { 8, 8 };
    wall.depth.assign(64, 0.125f);
    wall.normals.assign(64, encode_normal({ 1, 0, 0 }));
    wall.stencil.assign(64, 128);
    Camera side {};
    {
        const double view[16] = { 0, 0, 1, 0, 0, 1, 0, -1, 1, 0, 0, -2, 0, 0, 0, 1 };
        const double projection[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0.25, 0, 0, -1, 0 };
        set_unity(side.world_to_view, view);
        set_unity(side.view_to_clip, projection);
    }
    TraceSettings trace;
    trace.sun_size = 0;
    const TraceConstants c = *trace_constants(trace, 1, side, false, wall.size, { 0, 0, 0 }, sun, 5);
    const GatherConstants g = constants({ 1, 1, 1 }, sun, 0, 4096);
    const std::vector<float> sky = even_sky(0.7f);
    {
        // The game's lights baked on the ground: 3 m above it a light of range 1000 lights its hits by the law at their
        // centroid. From below, the ground's back, nothing comes. A blocker shadows the light only if the game shadows it.
        std::vector<TraceTriangle> floor, blocked;
        quad(floor, { -1000, 0, -1000 }, { -1000, 0, 1000 }, { 1000, 0, 1000 }, { 1000, 0, -1000 }, half);
        blocked = floor;
        const size_t blocker = blocked.size();
        quad(blocked, { -1000, 1, -1000 }, { -1000, 1, 1000 }, { 1000, 1, 1000 }, { 1000, 1, -1000 }, half);
        EnhancementsShotLight raw {};
        raw.position[1] = 3;
        raw.range = 1000;
        raw.color[0] = raw.color[1] = raw.color[2] = 2;
        raw.cos_outer = raw.cos_inner = -2;
        const auto bake = [&](const std::vector<TraceTriangle> &triangles, uint32_t flags) {
            raw.reserved[0] = flags;
            Bvh b = build_bvh(triangles);
            const uint64_t hash = b.hash;
            const GameLightCounts counts = bake_game_lights(b, parse_trace_lights(&raw, 1, ENHANCEMENTS_MAX_GAME_LIGHTS), { 0, 0, 0 }, nullptr, 1);
            check("the bake leaves the scene's hash", b.hash == hash);
            return std::make_pair(std::move(b), counts);
        };
        const auto lit_word = [&](const Bvh &b, float y) {
            for (const BvhTriangle &t : b.triangles)
                if (t.v0[1] == y)
                    return t.pad1;
            return 0xFFFFFFFFu;
        };
        const auto [plain, plain_counts] = bake(floor, 0);
        const auto [shadowless, shadowless_counts] = bake(blocked, 0);
        const auto [shadowed, shadowed_counts] = bake(blocked, ENHANCEMENTS_SHOT_LIGHT_SHADOWS);
        (void)blocker;
        const BvhTriangle &first = plain.triangles[0];
        const Vec3d centroid = { first.v0[0] + (first.e1[0] + first.e2[0]) / 3.0, 0, first.v0[2] + (first.e1[2] + first.e2[2]) / 3.0 };
        const double distance = std::sqrt(centroid[0] * centroid[0] + 9 + centroid[2] * centroid[2]);
        const double x = distance / 1000;
        const float want_light = float(std::pow(2.0, 2.2) * (3 / distance) * 1 / (1 + 25 * x * x)) * a;
        const Vec3 unpacked = kernel_albedo(first.pad1);
        check("the bake holds the law's light at a triangle's centroid times its albedo, with no ray for a light the game does not shadow",
            near(unpacked[0] * kBakedLightRange, want_light, 0.05f * want_light) && plain_counts.lit == 2 && plain_counts.rays == 0);
        check("a light the game draws without shadows passes a blocker, as the game shows it; one with shadows stops at it",
            lit_word(shadowless, 0) != 0 && lit_word(shadowless, 0) != 0xFFFFFFFFu && shadowed_counts.rays > 0 && lit_word(shadowed, 0) == 0 && lit_word(shadowed, 1) != 0);
        check("the words are 10 bits a channel of the square root over the range", pack_baked_light({ 16, 4, 0 }) == (1023u | 512u << 10));
        (void)shadowless_counts;
        // The same ground lights a wall's bounce through the kernel: the sun gone, so all of it is the bake's.
        const GatherConstants dark = constants({ 0, 0, 0 }, sun, 0, 4096);
        const float flat = 0.2f;
        Bvh front = build_bvh(ground);
        for (BvhTriangle &t : front.triangles)
            t.pad1 = pack_baked_light({ flat, flat, flat });
        const float seen = gather(front, wall, c, dark, sky, 3, 3, 4096).hit[0] / 4096;
        std::vector<TraceTriangle> flipped;
        quad(flipped, { -1000, 0, -1000 }, { 1000, 0, -1000 }, { 1000, 0, 1000 }, { -1000, 0, 1000 }, half);
        Bvh back = build_bvh(flipped);
        for (BvhTriangle &t : back.triangles)
            t.pad1 = pack_baked_light({ flat, flat, flat });
        const float behind = gather(back, wall, c, dark, sky, 3, 3, 4096).hit[0] / 4096;
        check("a hit on a triangle's front takes its baked light, half the wall's rays times 0.2, and one on its back none",
            near(seen, 0.5f * flat, 0.01f) && behind == 0.0f);
    }
    {
        const Bvh bvh = build_bvh(ground);
        const Sums s = gather(bvh, wall, c, g, sky, 3, 3, 4096);
        const float vis = s.sky[3] / 4096, bounce = s.hit[0] / 4096, want = 0.5f * a * 0.5f;
        std::printf("INFO above lit ground: sky visibility %.5f, bounce %.5f (want %.5f)\n", vis, bounce, want);
        check("above lit ground at 4096 samples: the sky's share 0.5 and the bounce 0.5 x 0.5 x S x sin 30, within 3 standard errors",
            near(vis, 0.5f, 3 * 0.5f / 64) && near(bounce, want, 3 * want / 64) && s.hit[3] == float(s.lit) && s.lit == 4096 - uint64_t(s.sky[3])
                && near(s.sky[0] / s.sky[3], 0.7f, 1e-5f));
        std::vector<TraceTriangle> roofed = ground;
        quad(roofed, { -1000, 10, -1000 }, { 1000, 10, -1000 }, { 1000, 10, 1000 }, { -1000, 10, 1000 }, half);
        const Bvh under = build_bvh(roofed);
        const Sums r = gather(under, wall, c, g, sky, 3, 3, 512);
        check("the same ground under a roof 10 m up brings nothing: the roof's underside faces away from the sun, the ground is in its shadow, and "
              "only rays within half a degree of the horizon pass between them",
            r.hit[0] == 0 && r.hit[1] == 0 && r.hit[3] == 0 && r.lit == 0 && r.sky[3] < 512 / 100);
        std::vector<TraceTriangle> lifted = ground;
        for (TraceTriangle &t : lifted)
            t.light = pack_light({ 0.5f, 0.5f, 0.5f }, AlbedoSource::material);
        const Bvh material = build_bvh(lifted);
        uint32_t direct = 0, by_material = 0;
        std::array<float, 4> history {}, hit {}, sky_sums {};
        for (uint32_t i = 0; i < 64; i++)
        {
            const GatherPixel p = gather_pixel(material, wall, c, g, sky, 3, 3, history, hit, sky_sums);
            history = p.history;
            hit = p.hit;
            sky_sums = p.sky;
            direct += p.counters[static_cast<size_t>(GatherCounter::direct)];
            by_material += p.counters[static_cast<size_t>(GatherCounter::material)];
        }
        check("the gather counts a hit by its triangle's albedo source, and 2 rays a lit hit", direct == 0 && by_material == 64 - uint32_t(sky_sums[3])
            && by_material > 20);

        // A face 3 m above the ground at x = 3 looking straight down, 90 degrees across x and 1.6 times that across z, its
        // picture (0.75, 0.375, 0.1875) everywhere: a hit it shows takes that, with no sun ray; a hit beyond it the
        // albedo's light and its sun ray.
        Camera down {};
        {
            const double view[16] = { 0, 0, 1, 0, 1, 0, 0, -3, 0, 1, 0, -3, 0, 0, 0, 1 };
            const double projection[16] = { 1 / 1.6, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0.25, 0, 0, -1, 0 };
            set_unity(down.world_to_view, view);
            set_unity(down.view_to_clip, projection);
        }
        FaceImages picture = *face_images(kFaceView, *scene_camera(down, false), { 32, 20 });
        picture.depth.assign(640, 0.25f / 3);
        picture.hdr.assign(640, hdr_stored({ 0.75f, 0.375f, 0.1875f }));
        const std::vector<FaceLight> faces = face_lights({ picture }, { 0, 0, 0 });
        uint32_t face_lit = 0, sun_lit = 0;
        bool face_right = true, sun_right = true;
        std::array<float, 4> fh {}, fhit {}, fsky {};
        for (uint32_t i = 0; i < 256; i++)
        {
            const GatherPixel p = gather_pixel(bvh, wall, c, g, sky, 3, 3, fh, fhit, fsky, nullptr, &faces);
            fh = p.history;
            fhit = p.hit;
            fsky = p.sky;
            if (p.light[3] != 1)
                continue;
            if (p.counters[static_cast<size_t>(GatherCounter::face)] == 1)
            {
                face_lit++;
                face_right &= p.light[0] == 0.75f && p.light[1] == 0.375f && p.light[2] == 0.1875f && p.counters[0] == 1 && !p.lit
                    && p.counters[static_cast<size_t>(GatherCounter::direct)] == 0;
            }
            else
            {
                sun_lit++;
                sun_right &= p.light[0] == a * 0.5f && p.counters[0] == 2 && p.lit && p.counters[static_cast<size_t>(GatherCounter::direct)] == 1;
            }
        }
        std::printf("INFO under the face's picture: %u hits it shows, %u beyond it\n", face_lit, sun_lit);
        check("a hit the face shows takes its picture's (0.75, 0.375, 0.1875) and shoots 1 ray, counted as the face's", face_right && face_lit > 20);
        check("a hit the face does not show takes the albedo times the sun at 30 degrees, 0.5 a, and shoots 2 rays", sun_right && sun_lit > 20);

        // Traced lights over the lit ground: a point 0.5 m up at x = 2, range 8.
        const auto point_at = [](float radiance, float x = 2) {
            EnhancementsShotLight l {};
            l.position[0] = x;
            l.position[1] = 0.5f;
            l.range = 8;
            l.color[0] = l.color[1] = l.color[2] = radiance;
            l.cos_outer = l.cos_inner = -2;
            return l;
        };
        const EnhancementsShotLight one[] = { point_at(2) }, other[] = { point_at(1, 4) }, two[] = { point_at(2), point_at(1, 4) };
        const GatherLights lit_one = gather_lights(parse_trace_lights(one, 1), { 0, 0, 0 });
        const GatherLights lit_other = gather_lights(parse_trace_lights(other, 1), { 0, 0, 0 });
        const GatherLights lit_two = gather_lights(parse_trace_lights(two, 2), { 0, 0, 0 });
        const GatherConstants dark = constants({ 0, 0, 0 }, sun, 0, 4096);
        // The standard error of a run's mean hit light, from its samples.
        const auto error_of = [](const std::vector<std::array<float, 4>> &samples) {
            double sum = 0, squares = 0;
            for (const auto &v : samples)
            {
                const double x = v[3] == 1 ? v[0] : 0;
                sum += x;
                squares += x * x;
            }
            const double n = double(samples.size()), mean = sum / n;
            return float(std::sqrt(std::max(squares / n - mean * mean, 0.0) / n));
        };
        std::vector<std::array<float, 4>> s_one, s_other, s_two;
        const Sums none = gather(bvh, wall, c, dark, sky, 3, 3, 4096);
        const Sums by_one = gather(bvh, wall, c, dark, sky, 3, 3, 4096, &s_one, &lit_one);
        const Sums by_other = gather(bvh, wall, c, dark, sky, 3, 3, 4096, &s_other, &lit_other);
        const Sums by_two = gather(bvh, wall, c, dark, sky, 3, 3, 4096, &s_two, &lit_two);
        const float m1 = by_one.hit[0] / 4096, m2 = by_two.hit[0] / 4096, apart_two = m1 + by_other.hit[0] / 4096;
        std::printf("INFO the ground lit by traced lights: bounce %.5f from one, %.5f from the other, %.5f from both, %.5f with none\n", m1,
            by_other.hit[0] / 4096, m2, none.hit[0] / 4096);
        check("with the sun off, no traced light brings no bounce, and one lights the ground the gather's rays meet within its range",
            none.hit[0] == 0 && none.lit == 0 && m1 > 0.01f && by_one.lit > 0 && by_one.lit <= 4096 - uint64_t(by_one.sky[3]));
        const float spread = std::sqrt(error_of(s_one) * error_of(s_one) + error_of(s_other) * error_of(s_other) + error_of(s_two) * error_of(s_two));
        std::printf("INFO both lights against each alone: %.5f against %.5f, standard error %.5f\n", m2, apart_two, spread);
        check("two lights at two places bring what each brings alone, the chosen one's light divided by the chance of its choice, within 3 standard errors",
            near(m2, apart_two, 3 * spread));
        const Sums sun_and_light = gather(bvh, wall, c, g, sky, 3, 3, 4096, nullptr, &lit_one);
        const Sums sun_alone = gather(bvh, wall, c, g, sky, 3, 3, 4096);
        const float sum = sun_and_light.hit[0] / 4096, apart = sun_alone.hit[0] / 4096 + m1;
        std::printf("INFO the sun and the light together: %.5f, apart %.5f\n", sum, apart);
        check("the sun and a light together bring what each brings alone, one shadow ray chosen between them, within 4%", near(sum, apart, 0.04f * apart));
    }
    {
        // A foliage card 1 m in front of the wall, facing it, with the sun behind it: the card takes the sun at half on
        // the side the rays meet. A world card of the same shape is dark on that side.
        const uint32_t green = pack_light({ 0.2f, 0.8f, 0.2f }, AlbedoSource::direct);
        for (TraceClass cls : { TraceClass::foliage, TraceClass::world })
        {
            std::vector<TraceTriangle> card;
            quad(card, { 1, 0.25f, -1 }, { 1, 0.25f, 1 }, { 1, 2.25f, 1 }, { 1, 2.25f, -1 }, green, cls);
            const Bvh bvh = build_bvh(card);
            std::vector<std::array<float, 4>> lights;
            gather(bvh, wall, c, g, sky, 3, 3, 256, &lights);
            uint32_t hits = 0;
            bool right = true;
            const Vec3f albedo = light_albedo(green);
            for (const auto &l : lights)
                if (l[3] == 1)
                {
                    hits++;
                    right &= cls == TraceClass::foliage ? l[0] == albedo[0] * 0.5f && l[1] == albedo[1] * 0.5f : l[0] == 0 && l[1] == 0;
                }
            check(cls == TraceClass::foliage ? "a foliage card lit from behind gives each ray that meets it its albedo times the sun at half, " + std::to_string(hits)
                        + " hits"
                                             : "a world card of that shape gives its back side no sun",
                right && hits > 50);
        }
    }
    {
        // The courtyard: a floor, three walls 4 m high and a cube, of albedos up to 1, the sun low over the open side, an
        // ambient light at most the sky's 0.4 and a sky of 0.4: each sample brings at most 0.4 from the sky, or from a
        // surface 0.4 and the sun, so sky visibility x 0.4 + bounce is at most 0.4 + (1 - visibility) x S.
        std::vector<TraceTriangle> yard;
        quad(yard, { -5, 0, -5 }, { 5, 0, -5 }, { 5, 0, 5 }, { -5, 0, 5 }, pack_light({ 0.6f, 0.5f, 0.4f }, AlbedoSource::direct));
        quad(yard, { -5, 0, -5 }, { -5, 0, 5 }, { -5, 4, 5 }, { -5, 4, -5 }, white);
        quad(yard, { 5, 0, -5 }, { 5, 4, -5 }, { 5, 4, 5 }, { 5, 0, 5 }, pack_light({ 0.9f, 0.2f, 0.2f }, AlbedoSource::direct));
        quad(yard, { -5, 0, -5 }, { -5, 4, -5 }, { 5, 4, -5 }, { 5, 0, -5 }, pack_light({ 0.3f, 0.3f, 0.9f }, AlbedoSource::direct));
        quad(yard, { 0.5f, 0, -1.5f }, { 1.5f, 0, -1.5f }, { 1.5f, 1, -1.5f }, { 0.5f, 1, -1.5f }, white);
        quad(yard, { 0.5f, 1, -1.5f }, { 1.5f, 1, -1.5f }, { 1.5f, 1, -0.5f }, { 0.5f, 1, -0.5f }, white);
        const Bvh bvh = build_bvh(yard);
        const Frame f = cast(bvh, { 0, 1.6f, 4 }, unit({ 0, -0.3f, -1 }), unit({ 0, 1, -0.3f }), { 24, 16 });
        TraceSettings courtyard;
        const Vec3 low = unit({ 0.5f, 0.4f, 0.6f });
        const TraceConstants cy = *trace_constants(courtyard, 1, f.camera, false, f.image.size, { 0, 0, 0 }, low, 11);
        SunLight light;
        light.color = { 2, 2, 2 };
        light.shade = low;
        AmbientFit fit;
        fit.rows = { { { 0.3f, 0.3f, 0.3f }, { 0, 0, 0 }, { 0.1f, 0.1f, 0.1f }, { 0, 0, 0 } } };
        GatherSettings settings;
        settings.hit_ambient = 1;
        settings.samples = 48;
        const GatherConstants gy = gather_constants(settings, light, fit);
        const std::vector<float> sky04 = even_sky(0.4f);
        bool bounded = true, occlusion_same = true;
        uint32_t pixels = 0, compared = 0;
        double worst = -1;
        for (uint32_t y = 0; y < 16; y++)
            for (uint32_t x = 0; x < 24; x++)
            {
                const Sums s = gather(bvh, f.image, cy, gy, sky04, x, y, 48);
                if (s.history[2] == 0)
                    continue;
                pixels++;
                const float vis = s.sky[3] / 48;
                for (int k = 0; k < 3; k++)
                {
                    const double excess = vis * 0.4 + s.hit[k] / 48 - (0.4 + (1 - vis) * 2);
                    worst = std::max(worst, excess);
                    bounded &= excess <= 1e-5;
                }
                // The trace kernel's occlusion ray of each index against the gather's.
                for (uint32_t index = 0; index < 8; index++)
                {
                    const PixelTrace t = trace_pixel(bvh, f.image, cy, x, y, { 0, 0, float(index), 1e9f });
                    TraceConstants one = cy;
                    const GatherPixel p = gather_pixel(bvh, f.image, one, gy, sky04, x, y, { 0, 0, float(index), 0 }, {}, {});
                    occlusion_same &= t.history[0] == p.occlusion;
                    compared++;
                }
            }
        std::printf("INFO the courtyard: %u pixels, the bound's largest excess %.6f\n", pixels, worst);
        check("over the courtyard, sky visibility x L + bounce never exceeds L + (1 - visibility) x S", bounded && pixels > 300);
        check("the gather's occlusion sample is the trace kernel's, to the bit, for " + std::to_string(compared) + " pixels and indexes", occlusion_same && compared > 2400);
        const GatherPixel done = gather_pixel(bvh, f.image, cy, gy, sky04, 12, 8, { 3, 0, 48, 0 }, {}, {});
        check("a pixel with all its gather samples takes none", !done.world && done.history[2] == 48 && done.counters[0] == 0);
    }
    {
        GatherSettings settings;
        settings.hit_ambient = 0.5f;
        SunLight light;
        light.color = { 2.8f, 2.5f, 1.1f };
        light.shade = { 0, 2, 0 };
        AmbientFit fit;
        fit.rows = { { { 0.2f, 0.4f, 0.6f }, { 0, 0, 0 }, { 0.1f, 0.2f, 0.3f }, { 0, 0, 0 } } };
        const GatherConstants k = gather_constants(settings, light, fit);
        check("the gather's constants: the sun's color, the shading direction made unit, the ambient rows times hit_ambient, 64 samples",
            k.sun[0] == 2.8f && k.sun[2] == 1.1f && k.shade[1] == 1 && k.ambient[0][2] == 0.3f && k.ambient[2][1] == 0.1f && k.counts[0] == 64);
        light.shade = { 0, 0, 0 };
        const GatherConstants dark = gather_constants(settings, light, fit);
        check("without a sun, no sun color either", dark.sun[0] == 0 && dark.shade[1] == 0);
        Camera camera {};
        const double identity[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
        set_unity(camera.world_to_view, identity);
        const TraceKey off = trace_key(1, { 8, 8 }, camera, { 0, 1, 0 }, TraceSettings {}), on = trace_key(1, { 8, 8 }, camera, { 0, 1, 0 }, TraceSettings {}, &k);
        GatherConstants brighter = k;
        brighter.sun[0] += 0.01f;
        GatherConstants more = k;
        more.counts[0] = 512;
        check("the samples start again when the gather goes on or off, or its sun or ambient light changes, not for more samples",
            trace_reset(off, on) && trace_reset(on, trace_key(1, { 8, 8 }, camera, { 0, 1, 0 }, TraceSettings {}, &brighter))
                && !trace_reset(on, trace_key(1, { 8, 8 }, camera, { 0, 1, 0 }, TraceSettings {}, &more)) && !trace_reset(on, on));
        // A sun that brightens by 0.6e-5 a frame: no frame differs enough from the last, the second does from the start.
        GatherConstants drift1 = k, drift2 = k;
        drift1.sun[0] += 6e-6f;
        drift1.counts[0] = 256;
        drift2.sun[0] += 1.2e-5f;
        const TraceKey key1 = trace_key(1, { 8, 8 }, camera, { 0, 1, 0 }, TraceSettings {}, &drift1), key2 = trace_key(1, { 8, 8 }, camera, { 0, 1, 0 }, TraceSettings {}, &drift2);
        const GatherConstants held = held_gather(k, drift1);
        check("a light that drifts starts the samples again once it is 1e-5 from what they started with, though no frame is from the last, and until "
              "then they keep the start's sun and ambient rows with the frame's samples",
            !trace_reset(on, key1) && !trace_reset(key1, key2) && trace_reset(on, key2) && held.sun[0] == k.sun[0] && held.shade[1] == k.shade[1]
                && held.ambient[2][1] == k.ambient[2][1] && held.counts[0] == 256);
        TraceSettings t;
        GatherSettings gs;
        check("the target: the larger of the gather's and the sun's samples while gathering, else of the occlusion's and the sun's",
            (gs.samples = 128, trace_target(t, gs, true)) == 128 && trace_target(t, gs, false) == 64 && (gs.samples = 16, trace_target(t, gs, true)) == 32);
        check("the trace kernel runs beside the gather while the sun has samples to take, then every 8th pass",
            trace_kernel_runs(0, 32) && trace_kernel_runs(31, 32) && trace_kernel_runs(32, 32) && !trace_kernel_runs(33, 32) && !trace_kernel_runs(39, 32)
                && trace_kernel_runs(40, 32));
        check("the error: 1.25 x deviations / (means x sqrt(samples))", near(float(gather_error(1000, 10000, 64)), 0.015625f, 1e-7f) && gather_error(5, 0, 64) == 0);
    }
    {
        // Every channel's infinity reads as its largest value and NaN as 0, as core/light.h's hdr_rgb has them.
        std::mt19937 random(20261031);
        bool same = true;
        for (int i = 0; i < 10000; i++)
        {
            const uint32_t word = random();
            const Vec3 kernel = kernel_hdr_rgb(word), cpu = hdr_rgb(word);
            same &= std::memcmp(kernel.data(), cpu.data(), sizeof kernel) == 0;
        }
        check("the kernel decodes 10,000 random R11G11B10_FLOAT words to hdr_rgb's bits", same);
        check("the kernel reads each channel's infinity as its largest value, 65024 or 64512, and NaN as 0",
            kernel_hdr_rgb(0x7C0u | 0x7C0u << 11 | 0x3E0u << 22) == Vec3 { 65024, 65024, 64512 } && kernel_hdr_rgb(0x7C1u | 0x7FFu << 11 | 0x3E1u << 22) == Vec3 { 0, 0, 0 });
    }
    {
        // The measured law: a light of color times intensity 2, range 8, 2 m above a floor point; 7.5 m above it in its fade; a
        // spot aimed down with a 60 degree cone and a 30 degree inner cone.
        const auto light_at = [](float y, float cos_outer, float cos_inner) {
            EnhancementsShotLight l {};
            l.position[1] = y;
            l.range = 8;
            l.color[0] = l.color[1] = l.color[2] = 2;
            l.cos_outer = cos_outer;
            l.cos_inner = cos_inner;
            l.direction[1] = -1;
            return l;
        };
        const EnhancementsShotLight raw[] = { light_at(2, -2, -2), light_at(7.5f, -2, -2), light_at(2, 0.8660254f, 0.9659258f) };
        const GatherLights lights = gather_lights(parse_trace_lights(raw, 3), { 0, 0, 0 });
        const Vec3 up = { 0, 1, 0 };
        const float power = std::pow(2.0f, 2.2f);
        const float full = kernel_local_light(lights, 0, { 0, 0, 0 }, up)[0], fading = kernel_local_light(lights, 1, { 0, 0, 0 }, up)[0];
        const float under_spot = kernel_local_light(lights, 2, { 0, 0, 0 }, up)[0], beside_spot = kernel_local_light(lights, 2, { 2, 0, 0 }, up)[0];
        // Between the cones: 22.5 degrees off the axis, 2 / cos 22.5 away.
        const float offset = 2 * std::tan(0.3926991f), d = 2 / std::cos(0.3926991f), x = d / 8;
        const float between = kernel_local_light(lights, 2, { offset, 0, 0 }, up)[0];
        const float ramp = (std::cos(0.3926991f) - 0.8660254f) / (0.9659258f - 0.8660254f);
        check("the measured law: 2^2.2 / (1 + 25 x^2) at x = 0.25, with the fade at 7.5 of 8 m, a spot full inside its inner cone, 0 past its outer, "
              "and a linear ramp in the cosine between",
            near(full, power / (1 + 25 * 0.0625f), 1e-4f) && near(fading, power / (1 + 25 * 0.87890625f) * 0.3125f, 1e-4f)
                && near(under_spot, full, 1e-4f) && beside_spot == 0.0f && near(between, power * std::cos(0.3926991f) * ramp / (1 + 25 * x * x), 1e-4f));
    }
    {
        // Bounces: a pixel on the floor of a closed box whose walls of albedo 0.5 each give off 0.2. The light after n hits is
        // 0.2 (1 + 0.5 + ... + 0.5^(n-1)), and random ends of faded paths must leave that sum as it is.
        const uint32_t half = pack_light({ 0.5f, 0.5f, 0.5f }, AlbedoSource::direct);
        std::vector<TraceTriangle> box;
        quad(box, { -9, -9, -9 }, { -9, -9, 9 }, { 9, -9, 9 }, { 9, -9, -9 }, half);
        quad(box, { -9, 9, -9 }, { 9, 9, -9 }, { 9, 9, 9 }, { -9, 9, 9 }, half);
        quad(box, { -9, -9, -9 }, { -9, 9, -9 }, { -9, 9, 9 }, { -9, -9, 9 }, half);
        quad(box, { 9, -9, -9 }, { 9, -9, 9 }, { 9, 9, 9 }, { 9, 9, -9 }, half);
        quad(box, { -9, -9, -9 }, { 9, -9, -9 }, { 9, 9, -9 }, { -9, 9, -9 }, half);
        quad(box, { -9, -9, 9 }, { -9, 9, 9 }, { 9, 9, 9 }, { 9, -9, 9 }, half);
        Bvh closed = build_bvh(box);
        const float glow = 0.2f;
        for (BvhTriangle &t : closed.triangles)
            t.pad1 = pack_baked_light({ glow, glow, glow });
        const Frame inside = cast(closed, { 0, 0, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 16, 16 });
        const TraceConstants view = *trace_constants(TraceSettings {}, 0.6f, inside.camera, true, inside.image.size, { 0, 0, 0 }, { 0, 1, 0 }, 1);
        const auto mean_after = [&](uint32_t bounces, uint32_t &longest) {
            GatherConstants g = constants({ 0, 0, 0 }, { 0, 1, 0 }, 0, 4096);
            g.counts[1] = bounces;
            longest = 0;
            std::array<float, 4> history {}, hit {}, sky_sum {};
            const std::vector<float> black = even_sky(0);
            for (uint32_t i = 0; i < 4096; i++)
            {
                const GatherPixel p = gather_pixel(closed, inside.image, view, g, black, 8, 8, history, hit, sky_sum);
                history = p.history;
                hit = p.hit;
                sky_sum = p.sky;
                longest = std::max(longest, p.counters[static_cast<size_t>(GatherCounter::rays)]);
            }
            return hit[0] / 4096;
        };
        uint32_t rays_1 = 0, rays_2 = 0, rays_15 = 0;
        const float once = mean_after(1, rays_1), twice = mean_after(2, rays_2), most = mean_after(15, rays_15);
        check("one bounce brings the first hit's light on one ray", near(once, 0.2f, 0.002f) && rays_1 == 1);
        check("two bring half as much again on two rays", near(twice, 0.3f, 0.004f) && rays_2 == 2);
        check("15 bring nearly twice the first, past 2 rays on some paths and within 15", near(most, 0.4f * (1 - 1.0f / 32768), 0.008f) && rays_15 > 2 && rays_15 <= 15);
        // With a face's picture over the floor: at a hit that is not the last, the picture's ambient light is left out for what
        // the next hit brings, but all of it stays at the last.
        GatherConstants lit = constants({ 0, 0, 0 }, { 0, 1, 0 }, 0.4f, 1);
        lit.ambient[0][3] = 1;
        const float kept = gather_pixel(closed, inside.image, view, lit, even_sky(0), 8, 8, {}, {}, {}).light[0];
        check("the box's walls, no face: the last hit keeps its ambient light", near(kept, 0.2f + 0.5f * 0.4f, 0.002f));
        // Bounce strength 2 brightens what the walls reflect, but no albedo past 0.9: 1.8 times here.
        GatherSettings stronger;
        stronger.samples = 1;
        stronger.strength = 2;
        const GatherConstants g2 = gather_constants(stronger, SunLight {}, AmbientFit {});
        const float brighter = gather_pixel(closed, inside.image, view, g2, even_sky(0), 8, 8, {}, {}, {}).light[0];
        check("Bounce strength 2 has the walls reflect 1.8 times their light, to an albedo of 0.9, and applies the bounce at 1",
            near(brighter, 0.2f * 1.8f, 0.004f) && gather_apply_constants(stronger, {}, GatherView::none, 64, 1).apply[0] == 1
            && gather_apply_constants(GatherSettings {}, {}, GatherView::none, 64, 1).apply[0] == 1);
        // The physical method: the walls reflect their own albedo, and the strength multiplies the bounce in the apply draw.
        GatherSettings physical = stronger;
        physical.method = GatherMethod::physical;
        const GatherConstants gp = gather_constants(physical, SunLight {}, AmbientFit {});
        const float own = gather_pixel(closed, inside.image, view, gp, even_sky(0), 8, 8, {}, {}, {}).light[0];
        check("the physical bounce at strength 2: the walls reflect their own 0.2, and the apply draw doubles the bounce",
            near(own, 0.2f, 0.002f) && gp.counts[2] == static_cast<uint32_t>(GatherMethod::physical) && gp.ambient[1][3] == 1
            && gather_apply_constants(physical, {}, GatherView::none, 64, 1).apply[0] == 2);
        // A crease of faintly warm stone, albedo 0.19, 0.16, 0.18, lit by its own neutral glow, at Bounce strength 4 over 15
        // bounces: later hits brighten in gray, so the light keeps growing past the first bounce while the tint stays near
        // the stone's own. Carried in full color, 4 times the albedo at every hit made it saturated magenta (2026-11-30).
        const uint32_t stone = pack_light({ 0.19f, 0.16f, 0.18f }, AlbedoSource::direct);
        Bvh warm = closed;
        for (BvhTriangle &t : warm.triangles)
            t.light = stone;
        GatherSettings crease;
        crease.samples = 4096;
        crease.strength = 4;
        const auto warm_mean = [&](uint32_t bounces) {
            GatherConstants g = gather_constants(crease, SunLight {}, AmbientFit {});
            g.counts[1] = bounces;
            std::array<float, 4> history {}, hit {}, sky_sum {};
            const std::vector<float> black = even_sky(0);
            for (uint32_t i = 0; i < 4096; i++)
            {
                const GatherPixel p = gather_pixel(warm, inside.image, view, g, black, 8, 8, history, hit, sky_sum);
                history = p.history;
                hit = p.hit;
                sky_sum = p.sky;
            }
            return std::array<float, 3> { hit[0] / 4096, hit[1] / 4096, hit[2] / 4096 };
        };
        const std::array<float, 3> one = warm_mean(1), many = warm_mean(15);
        check("a warm stone crease at Bounce strength 4: 15 bounces bring more than 2.5 times the first's light (the first hit's "
              "gain alone brought 1.8), and the light's tint stays within the stone's own",
            many[1] > 2.5f * one[1] && many[0] / many[1] < 0.19f / 0.16f + 0.02f && many[2] / many[1] < 0.18f / 0.16f + 0.02f);
    }
    {
        // The fit's grid: cells of 8 pixels at 4K, covering the last pixels of an odd size, and of 4 at the Deck's own.
        const Size shot = gather_fit_grid({ 3840, 2160 }), deck = gather_fit_grid({ 1280, 800 }), odd = gather_fit_grid({ 3841, 2161 });
        GatherSettings two, three;
        two.filter = 2;
        three.filter = 3;
        check("the fit's grid is 480x270 at 4K, 320x200 on the Deck and covers an odd size, and the highest filter alone uses it",
            shot.width == 480 && shot.height == 270 && deck.width == 320 && deck.height == 200 && odd.width == 481 && odd.height == 271
            && gather_apply_constants(two, {}, GatherView::none, 8, 1).modes[3] == 0 && gather_apply_constants(three, {}, GatherView::none, 8, 1).modes[3] == 1);
    }
    {
        // Reflections: a wall's pixel with stored smoothness 0.5 under an even sky, and a card in its mirror direction.
        TraceImage shiny = wall;
        shiny.smoothness.assign(64, 128);
        shiny.material.assign(64, 0);
        const uint32_t white = pack_light({ 1, 1, 1 }, AlbedoSource::direct);
        std::vector<TraceTriangle> far_away;
        quad(far_away, { -900, -900, -900 }, { -900, -900, -899 }, { -899, -900, -899 }, { -899, -900, -900 }, white);
        const Bvh open = build_bvh(far_away);
        const GatherConstants dark = constants({ 0, 0, 0 }, sun, 0, 64);
        const std::vector<float> even = even_sky(0.7f);
        ReflectSettings settings;
        settings.enabled = true;
        settings.gloss = 0.5f;
        settings.reflected_light = 16;
        const ReflectConstants half = reflect_constants(settings);
        check("the constants: roughness times 1 - gloss, and the light sources' gain; none without reflections", half.params[0] == 0.5f && half.params[1] == 16
            && reflect_constants(ReflectSettings {}).params[1] == 0);
        std::array<float, 4> sum {};
        bool even_light = true;
        for (int i = 0; i < 64; i++)
        {
            const ReflectPixel p = reflect_pixel(open, shiny, c, dark, half, even, 3, 3, sum);
            even_light = even_light && p.world && p.rays == 1;
            sum = p.sum;
        }
        check("under an even sky each sample of 64 brings its light, one ray each", even_light && near(sum[0] / sum[3], 0.7f, 1e-4f) && sum[3] == 64);
        TraceImage snow = shiny;
        snow.material.assign(64, 19);
        check("a material whose G-buffer holds something else keeps the game's reflections", !reflect_pixel(open, snow, c, dark, half, even, 3, 3, {}).world);
        // The wall faces +x at x = 0, the camera 2 m out: a pixel's mirror ray leaves toward +x. A card at x = 3 across its path.
        settings.gloss = 1;
        const ReflectConstants mirror = reflect_constants(settings);
        std::vector<TraceTriangle> card;
        quad(card, { 3, -100, -100 }, { 3, 100, -100 }, { 3, 100, 100 }, { 3, -100, 100 }, white);
        const Bvh ahead = build_bvh(card);
        GatherConstants lit = constants({ 0, 0, 0 }, sun, 0, 64);
        for (int k = 0; k < 3; k++)
            lit.ambient[0][k] = 0.25f;
        std::array<float, 4> hits {};
        for (int i = 0; i < 16; i++)
            hits = reflect_pixel(ahead, shiny, c, lit, mirror, even, 3, 3, hits).sum;
        check("a gloss of 1 mirrors: every sample meets the card ahead and brings its ambient light, not the sky's", near(hits[0] / hits[3], 0.25f, 1e-3f));
        check("light sources: none below the mark, all of the gain from twice it, and a smooth step between", kernel_source_gain(0.5f, 16, 1) == 1 && kernel_source_gain(2, 16, 1) == 16
            && near(kernel_source_gain(1.5f, 16, 1), 8.5f, 1e-4f) && kernel_source_gain(5, 1, 1) == 1 && kernel_source_gain(5, 16, 0) == 1);
        check("gloss: 0 keeps the stored roughness, 0.5 halves it with a floor of 0.12, and 1 mirrors", kernel_reflect_roughness(0.4f, 1) == 0.6f
            && near(kernel_reflect_roughness(0.2f, 0.5f), 0.4f, 1e-6f) && near(kernel_reflect_roughness(0.9f, 0.5f), 0.12f, 1e-6f) && kernel_reflect_roughness(0.4f, 0) == 0);
        const TraceKey plain = trace_key(1, { 8, 8 }, side, sun, TraceSettings {}, &dark, {}, half);
        check("reflections that change start the samples again", trace_reset(plain, trace_key(1, { 8, 8 }, side, sun, TraceSettings {}, &dark, {}, mirror))
            && !trace_reset(plain, trace_key(1, { 8, 8 }, side, sun, TraceSettings {}, &dark, {}, half)));
    }
    {
        // A pond 1 m deep over ground 2 km wide, its marks over every pixel, under an even sky of 1 and water of clarity 3. A
        // bed ray in the water leaves through Snell's window with Fresnel's transmission and n^2 its radiance: what a sample
        // brings is 2 x the integral over the air's angles of T x the water's absorption along the bent climb x cos x sin,
        // the irradiance the bed gets as a share of the air's (n^2 cancels the window's narrowing). A sample outside it, or
        // reflected, meets the bed again, 2 climbs of water away: with no sky, the bed's own ambient light times the reflected
        // share. Within 3 standard errors over 4 pixels.
        std::vector<TraceTriangle> bed;
        quad(bed, { -1000, 0, -1000 }, { -1000, 0, 1000 }, { 1000, 0, 1000 }, { 1000, 0, -1000 }, half);
        const Bvh pond = build_bvh(bed);
        const Vec3 eye = { 0.3f, 3, 0.2f };
        Frame f = cast(pond, eye, unit({ 0.1f, -1, 0.05f }), unit({ 0, 0.05f, 1 }), { 8, 8 });
        const uint32_t stamp = 7;
        f.image.water.assign(f.image.depth.size(), 0);
        for (size_t i = 0; i < f.image.depth.size(); i++)
            if (f.image.depth[i] > 0)
                f.image.water[i] = stamp << 24 | uint32_t(std::lround(f.image.depth[i] * eye[1] / (eye[1] - 1) * 16777215.0));
        TraceConstants c = *trace_constants(TraceSettings {}, 1, f.camera, false, f.image.size, { 0, 0, 0 }, { 0, 1, 0 }, 5);
        c.trace_counts[3] |= stamp << 8;
        const float clarity = 3, n = 1.333f;
        const float absorb[3] = { 0.45f * 6 / clarity + 0.01f, 0.07f * 6 / clarity + 0.01f, 0.035f * 6 / clarity + 0.01f };
        const auto fresnel = [](double air_cos) {
            // The exact law of shaders/water_fresnel.hlsli, unpolarized, water of IOR 1.333.
            const double c = std::min(std::max(air_cos, 1e-4), 1.0), n = 1.333, t = std::sqrt(std::max(1 - (1 - c * c) / (n * n), 0.0));
            const double rs = (c - n * t) / (c + n * t), rp = (n * c - t) / (n * c + t);
            return 0.5 * (rs * rs + rp * rp);
        };
        double window[3] = {}, reflected[3] = {};
        const int steps = 20000;
        for (int i = 0; i < steps; i++)
        {
            const double t = (i + 0.5) / steps * 1.5707963267948966, dt = 1.5707963267948966 / steps;
            // t is the angle in the air for the window, and in the water for the reflection.
            const double cos_sin = std::cos(t) * std::sin(t) * dt * 2, out_sin = std::sin(t) * n;
            const double bent_cos = std::sqrt(1 - std::sin(t) * std::sin(t) / (n * n));
            const double r = out_sin < 1 ? fresnel(std::sqrt(1 - out_sin * out_sin)) : 1;
            for (int k = 0; k < 3; k++)
            {
                window[k] += (1 - fresnel(std::cos(t))) * std::exp(-absorb[k] / bent_cos) * cos_sin;
                reflected[k] += r * std::exp(-2 * absorb[k] / std::cos(t)) * cos_sin;
            }
        }
        const auto mean = [&](const GatherConstants &g, const std::vector<float> &sky, double &deviation) {
            std::array<double, 3> sum {};
            double squares = 0;
            uint32_t count = 0;
            for (uint32_t y = 2; y < 6; y += 2)
                for (uint32_t x = 2; x < 6; x += 2)
                    for (std::array<float, 4> history {}; history[2] < 4096;)
                    {
                        const GatherPixel p = gather_pixel(pond, f.image, c, g, sky, x, y, history, {}, {});
                        history = p.history;
                        for (int k = 0; k < 3; k++)
                            sum[k] += p.light[k];
                        squares += double(p.light[1]) * p.light[1];
                        count++;
                    }
            for (double &v : sum)
                v /= count;
            deviation = std::sqrt(std::max(squares / count - sum[1] * sum[1], 0.0) / count);
            return sum;
        };
        GatherConstants g = constants({ 0, 0, 0 }, { 0, 1, 0 }, 0, 1 << 20);
        g.counts[1] = 1;
        std::memcpy(&g.counts[3], &clarity, sizeof clarity);
        double error = 0;
        const std::array<double, 3> seen = mean(g, even_sky(1), error);
        std::printf("INFO under 1 m of water: the window brings %.4f %.4f %.4f (want %.4f %.4f %.4f, error %.4f)\n", seen[0], seen[1], seen[2], window[0],
            window[1], window[2], error);
        bool through = true;
        for (int k = 0; k < 3; k++)
            through &= std::abs(seen[k] - window[k]) < 3 * error + 1e-3;
        check("a bed under 1 m of water sees the even sky through Snell's window: Fresnel's transmission times the water's absorption, each channel",
            through && seen[0] < seen[1] && seen[1] < seen[2]);
        GatherConstants own = g;
        for (int k = 0; k < 3; k++)
            own.ambient[0][k] = 1;
        const std::array<double, 3> back = mean(own, even_sky(0), error);
        bool returned = true;
        for (int k = 0; k < 3; k++)
        {
            const double want = reflected[k] * a * std::exp(-absorb[k]) * (1 - 0.02);
            returned &= std::abs(back[k] - want) < 3 * error + 1e-3;
            std::printf("INFO channel %d: the surface returns the bed's light %.4f (want %.4f)\n", k, back[k], want);
        }
        check("with no sky, the surface returns the bed's own light: past the critical angle all of it, inside Fresnel's share, 2 climbs absorbed", returned);
    }
    {
        // A bed 8 m under the water, seen from 0.5 m above it, and a roof 4 m over the water whose edge casts a shadow across
        // the bed point of pixel (4, 4) with the sun 37 degrees off vertical, the roof's edge moved by offset past where flat
        // water puts that point's light. Through flat water the shadow's edge is sharp; through waves of mean square slope
        // 0.0132 (Waves 100%) each sun ray leaves through its own wave's slope and the edge blurs: the light there reaches
        // the roof's plane 0.27 m apart (standard deviation, the same refraction in Monte Carlo), so a point that far into
        // the shadow keeps some 16% of its sun, and one that far out of it loses some 16%.
        const float level = 8, roof = 12;
        const Vec3 eye = { 0, level + 0.5f, 0 }, toward = unit({ 0.6f, 0.8f, 0 });
        const float vx = 4.5f / 8 * 2 - 1, vy = 1 - 4.5f / 8 * 2, bed_x = eye[1] * vx;
        // The pixel's ray starts 0.02 m + 1e-4 of its distance off the bed; it climbs the flat water's refracted light to the
        // level, then goes on toward the sun.
        const float start = 0.02f + 1e-4f * eye[1] * std::sqrt(1 + vx * vx + vy * vy), run = toward[0] / 1.333f;
        const float flat_edge = bed_x + (level - start) * run / std::sqrt(1 - run * run) + (roof - level) * toward[0] / toward[1];
        const auto sun_share = [&](float offset, float slopes) {
            std::vector<TraceTriangle> scene;
            quad(scene, { -1000, 0, -1000 }, { -1000, 0, 1000 }, { 1000, 0, 1000 }, { 1000, 0, -1000 }, 0);
            const float edge = flat_edge + offset;
            quad(scene, { -1000, roof, -1000 }, { -1000, roof, 1000 }, { edge, roof, 1000 }, { edge, roof, -1000 }, 0);
            const Bvh bvh = build_bvh(scene);
            Frame f = cast(bvh, eye, { 0, -1, 0 }, { 0, 0, 1 }, { 8, 8 });
            const uint32_t stamp = 9;
            f.image.water.assign(f.image.depth.size(), 0);
            for (size_t i = 0; i < f.image.depth.size(); i++)
                if (f.image.depth[i] > 0)
                    f.image.water[i] = stamp << 24 | uint32_t(std::lround(f.image.depth[i] * eye[1] / (eye[1] - level) * 16777215.0));
            TraceSettings settings;
            settings.sun_size = 0;
            TraceConstants c = *trace_constants(settings, 1, f.camera, false, f.image.size, { 0, 0, 0 }, toward, 3);
            c.trace_counts[3] |= stamp << 8;
            c.trace_water[0] = slopes;
            std::array<float, 4> h = {};
            for (int i = 0; i < 256; i++)
                h = trace_pixel(bvh, f.image, c, 4, 4, h).history;
            return h[1] / h[3];
        };
        const float sharp_in = sun_share(0.05f, 0), sharp_out = sun_share(-0.05f, 0);
        const float in = sun_share(0.27f, 0.0132f), at = sun_share(0, 0.0132f), out = sun_share(-0.27f, 0.0132f);
        const float deep_in = sun_share(1.2f, 0.0132f), far_out = sun_share(-1.2f, 0.0132f);
        std::printf("INFO a bed 8 m down by a shadow's edge: flat water %.3f in, %.3f out; waves %.3f at 1.2 m in, %.3f at 0.27 m in, %.3f at the "
            "edge, %.3f at 0.27 m out, %.3f at 1.2 m out\n", sharp_in, sharp_out, deep_in, in, at, out, far_out);
        check("through flat water a bed 8 m down has a sharp shadow: no sun 5 cm inside its edge, all of it 5 cm outside", sharp_in == 0 && sharp_out == 1);
        check("through waves its edge blurs by their slopes: half the sun at the edge, some 16% 0.27 m inside, some 84% 0.27 m outside",
            at > 0.4f && at < 0.6f && in > 0.08f && in < 0.26f && out > 0.74f && out < 0.92f);
        check("and 1.2 m from the edge the bed is in full shadow or full sun", deep_in < 0.01f && far_out > 0.99f);
    }
    {
        // The water's own reflection: the ray water_ps mirrored over a pixel, traced from the surface 1 m above the bed. One
        // toward a card 3 m off meets it every sample and brings its ambient light; one toward the sky brings the sky map's
        // light along its own way. A ray 6 cm past a card's edge misses it off still water, and off rough water meets it
        // with some of its samples. Without the water's flag, or the G-buffer's reflections, the pixel takes nothing.
        std::vector<TraceTriangle> scene;
        quad(scene, { -1000, 0, -1000 }, { -1000, 0, 1000 }, { 1000, 0, 1000 }, { 1000, 0, -1000 }, half);
        quad(scene, { 3, -100, -100 }, { 3, 100, -100 }, { 3, 100, 100 }, { 3, -100, 100 }, white);
        quad(scene, { -3, -100, 0 }, { -3, 10, 0 }, { -3, 10, 100 }, { -3, -100, 100 }, white);
        const Bvh bvh = build_bvh(scene);
        const Vec3 eye = { 0, 3, 0 };
        Frame f = cast(bvh, eye, unit({ 0.05f, -1, 0.02f }), unit({ 0, 0.02f, 1 }), { 8, 8 });
        const uint32_t stamp = 9;
        f.image.water.assign(f.image.depth.size(), 0);
        for (size_t i = 0; i < f.image.depth.size(); i++)
            if (f.image.depth[i] > 0)
                f.image.water[i] = stamp << 24 | uint32_t(std::lround(f.image.depth[i] * eye[1] / (eye[1] - 1) * 16777215.0));
        TraceConstants c = *trace_constants(TraceSettings {}, 1, f.camera, false, f.image.size, { 0, 0, 0 }, { 0, 1, 0 }, 5);
        c.trace_counts[3] |= stamp << 8;
        GatherConstants lit = constants({ 0, 0, 0 }, { 0, 1, 0 }, 0, 64);
        for (int k = 0; k < 3; k++)
            lit.ambient[0][k] = 0.25f;
        ReflectConstants water;
        water.params[2] = 1;
        water.params[3] = 1;
        const std::vector<float> sky = even_sky(0.7f);
        const auto run = [&](const Vec3 &toward, const ReflectConstants &k, float variance = 0, int samples = 16) {
            f.image.mirror.assign(f.image.depth.size(), kernel_mirror_bits(unit(toward), variance));
            std::array<float, 4> sum {};
            bool world = true;
            for (int i = 0; i < samples; i++)
            {
                const ReflectPixel p = reflect_pixel(bvh, f.image, c, lit, k, sky, 4, 4, sum);
                world = world && p.world;
                sum = p.sum;
            }
            return world ? sum : std::array<float, 4> { -1, -1, -1, -1 };
        };
        // A still water sample's share: the Fresnel at the normal between the view of pixel (4, 4), half a pixel off the
        // camera's axis, and the mirrored ray; one that dips under the 0.5 rise of a view from nearly straight above takes
        // the next wave's Fresnel too and climbs to it.
        const Vec3 forward = unit({ 0.05f, -1, 0.02f }), up = unit({ 0, 0.02f, 1 }), right = cross(up, forward);
        const Vec3 seen = unit({ -(right[0] * 0.125f - up[0] * 0.125f + forward[0]), -(right[1] * 0.125f - up[1] * 0.125f + forward[1]),
            -(right[2] * 0.125f - up[2] * 0.125f + forward[2]) });
        const auto mirror_weight = [&seen](const Vec3 &toward) {
            const auto fresnel = [](double air_cos) {
                const double c = std::min(std::max(air_cos, 1e-4), 1.0), n = 1.333, t = std::sqrt(std::max(1 - (1 - c * c) / (n * n), 0.0));
                const double rs = (c - n * t) / (c + n * t), rp = (n * c - t) / (n * c + t);
                return 0.5 * (rs * rs + rp * rp);
            };
            const Vec3 v = seen, d = unit(toward), n = unit({ v[0] + d[0], v[1] + d[1], v[2] + d[2] });
            double w = fresnel(dot(v, n));
            if (d[1] < 0.5f * v[1])
                w *= fresnel(std::abs(d[1]));
            return static_cast<float>(w);
        };
        const float card_weight = mirror_weight({ 1, 0.3f, 0 }), open_weight = mirror_weight({ -0.2f, 1, 0.1f });
        const std::array<float, 4> card = run({ 1, 0.3f, 0 }, water), open = run({ -0.2f, 1, 0.1f }, water);
        std::printf("INFO a mirrored ray toward a card brings %.5f a sample (want %.5f), toward the sky %.5f (want %.5f)\n", card[0] / 16,
            0.25f * card_weight, open[0] / 16, 0.7f * open_weight);
        check("over the water a mirrored ray toward a card meets it every sample and brings its ambient light times its Fresnel, its 16 hits of 16 in w",
            card[3] == -(1 + 16 + 4096 * 16) && near(card[0] / 16, 0.25f * card_weight, 0.02f * 0.25f * card_weight));
        check("one toward the sky brings the sky map's 0.7 times its Fresnel each of its 16 samples, all counted as met",
            open[3] == -(1 + 16 + 4096 * 16) && near(open[0] / 16, 0.7f * open_weight, 0.02f * 0.7f * open_weight));
        // The half card at x = -3 covers z >= 0 up to 10 m; the ray meets its plane at z = -0.06.
        const Vec3 past_edge = { -1, 1, -0.02f };
        const std::array<float, 4> still = run(past_edge, water, 0, 64), rough = run(past_edge, water, 0.01f, 64);
        // Each sample brings the card's 0.25 or the sky's 0.7 times about the same Fresnel, so the light tells how many met
        // the card.
        const float edge_weight = mirror_weight(past_edge), rough_hits = (0.7f - rough[0] / 64 / edge_weight) / (0.7f - 0.25f) * 64;
        std::printf("INFO rough water past a card's edge: %.1f of 64 samples meet it\n", rough_hits);
        check("still water mirrors a ray 6 cm past a card's edge past it every sample, to the sky",
            near(still[0] / 64, 0.7f * edge_weight, 0.02f * 0.7f * edge_weight));
        check("rough water of slope variance 0.01 meets the card with some samples, not all", rough_hits >= 12 && rough_hits <= 44
            && rough[3] == -(1 + 64 + 4096 * 64));
        check("without the water's flag a pixel under it takes no sample", run({ 1, 0.3f, 0 }, ReflectConstants {})[0] == -1);
        // Two white walls facing each other at x = 3 and x = -3 under a black sky, ambient light 0.25. The hybrid's mirrored ray
        // takes the wall's light at its hit. The physical method's lights the hit as its screen's surfaces are: one bounce,
        // to the other wall, whose light from a hit the bounce strength of 3 scales as the apply draw scales the screen's.
        {
            std::vector<TraceTriangle> walls;
            quad(walls, { 3, -100, -100 }, { 3, 100, -100 }, { 3, 100, 100 }, { 3, -100, 100 }, white);
            quad(walls, { -3, -100, -100 }, { -3, 100, -100 }, { -3, 100, 100 }, { -3, -100, 100 }, white);
            const Bvh facing = build_bvh(walls);
            GatherSettings method;
            method.samples = 64;
            method.hit_ambient = 1;
            method.strength = 3;
            method.bounces = 1;
            AmbientFit fit;
            fit.rows[0] = { 0.25f, 0.25f, 0.25f };
            const GatherConstants hybrid = gather_constants(method, SunLight {}, fit);
            method.method = GatherMethod::physical;
            const GatherConstants physical = gather_constants(method, SunLight {}, fit);
            const std::vector<float> black = even_sky(0);
            f.image.mirror.assign(f.image.depth.size(), kernel_mirror_bits(unit({ 1, 0.3f, 0 }), 0));
            std::array<float, 4> by_hybrid {}, by_physical {};
            for (int i = 0; i < 64; i++)
            {
                by_hybrid = reflect_pixel(facing, f.image, c, hybrid, water, black, 4, 4, by_hybrid).sum;
                by_physical = reflect_pixel(facing, f.image, c, physical, water, black, 4, 4, by_physical).sum;
            }
            std::printf("INFO a mirrored ray's wall between walls, over its Fresnel: hybrid %.4f, physical at strength 3 %.4f\n",
                by_hybrid[0] / 64 / card_weight, by_physical[0] / 64 / card_weight);
            check("a mirrored ray's hit takes, times its Fresnel, the hybrid's light at the hit, 0.25, and the physical method's bounce from "
                  "the other wall times the strength, 0.75 less the rays that pass its edges",
                near(by_hybrid[0] / 64, 0.25f * card_weight, 0.02f * 0.25f * card_weight) && by_physical[0] / 64 > 0.72f * card_weight * 0.98f
                && by_physical[0] / 64 <= 0.75f * card_weight * 1.02f);
            ReflectConstants none;
            GatherSettings stronger = method;
            stronger.strength = 4;
            const GatherConstants physical4 = gather_constants(stronger, SunLight {}, fit);
            check("a new bounce strength starts the samples again while the physical method's reflections are traced, and only then",
                trace_reset(trace_key(1, { 8, 8 }, f.camera, { 0, 1, 0 }, TraceSettings {}, &physical, {}, water),
                    trace_key(1, { 8, 8 }, f.camera, { 0, 1, 0 }, TraceSettings {}, &physical4, {}, water))
                && !trace_reset(trace_key(1, { 8, 8 }, f.camera, { 0, 1, 0 }, TraceSettings {}, &physical, {}, none),
                    trace_key(1, { 8, 8 }, f.camera, { 0, 1, 0 }, TraceSettings {}, &physical4, {}, none)));
        }
        bool round = true;
        for (const Vec3 &d : { Vec3 { 0, 1, 0 }, Vec3 { 0.6f, 0.8f, 0 }, Vec3 { -0.3f, 0.1f, -0.95f }, Vec3 { 0.2f, -0.9f, 0.4f } })
        {
            const uint32_t bits = kernel_mirror_bits(unit(d), 0.0018f);
            const Vec3 u = unit(d), back = kernel_mirror_direction(bits);
            round = round && dot(u, back) > 0.99999f && std::fabs(kernel_mirror_variance(bits) / 0.0018f - 1) < 0.1f;
        }
        check("the mirrored rays pack into 32 bits with their slope variance and back, within a few thousandths of a degree and 10%",
            round && kernel_mirror_variance(kernel_mirror_bits(unit({ 0, 1, 0 }), 0)) == 0);
    }
    {
        // The water's triangles from above: a ceiling 1.6 m wide, 3 m over water that reaches 1 km out, seen from below. Its
        // rays down meet the water. The sun 45 degrees up comes off the ripples by their slopes: what a sample brings is the
        // sun's color times the lobe's glint along it, whose mean over the cosine is the integral below (about Fresnel's
        // share times the sun's cosine, as off a mirror). With no sun, a bed 1 m under the water of ambient light 1 shows
        // through the surface: Fresnel's transmission times 1/n^2 times the water's absorption both ways.
        const float clarity = 3, n = 1.333f, a2 = 0.05f;
        const float absorb[3] = { 0.45f * 6 / clarity + 0.01f, 0.07f * 6 / clarity + 0.01f, 0.035f * 6 / clarity + 0.01f };
        const auto fresnel = [](double air_cos) {
            // The exact law of shaders/water_fresnel.hlsli, unpolarized, water of IOR 1.333.
            const double c = std::min(std::max(air_cos, 1e-4), 1.0), n = 1.333, t = std::sqrt(std::max(1 - (1 - c * c) / (n * n), 0.0));
            const double rs = (c - n * t) / (c + n * t), rp = (n * c - t) / (n * c + t);
            return 0.5 * (rs * rs + rp * rp);
        };
        const Vec3 sunward = unit({ 1, 1, 0.2f });
        std::vector<TraceTriangle> base;
        quad(base, { -1000, 0, -1000 }, { -1000, 0, 1000 }, { 1000, 0, 1000 }, { 1000, 0, -1000 }, white, TraceClass::water);
        quad(base, { -0.8f, 3, -0.8f }, { 0.8f, 3, -0.8f }, { 0.8f, 3, 0.8f }, { -0.8f, 3, 0.8f }, half);
        std::vector<TraceTriangle> bedded = base;
        quad(bedded, { -1000, -1, -1000 }, { -1000, -1, 1000 }, { 1000, -1, 1000 }, { 1000, -1, -1000 }, half);
        const Bvh open_water = build_bvh(base), over_bed = build_bvh(bedded);
        const Frame f = cast(open_water, { 0.05f, 1, 0.03f }, { 0, 1, 0 }, { 0, 0, 1 }, { 8, 8 });
        const std::vector<float> black = even_sky(0);
        double peak = 0;    // the brightest sample's red
        const auto mean = [&](const Bvh &bvh, const TraceConstants &c, const GatherConstants &g, double &error) {
            std::array<double, 3> sum {};
            double squares = 0;
            uint32_t count = 0;
            for (uint32_t y = 3; y < 5; y++)
                for (uint32_t x = 3; x < 5; x++)
                    for (std::array<float, 4> history {}; history[2] < 16384;)
                    {
                        const GatherPixel p = gather_pixel(bvh, f.image, c, g, black, x, y, history, {}, {});
                        if (!p.world)
                            return std::array<double, 3> { -1, -1, -1 };
                        history = p.history;
                        for (int k = 0; k < 3; k++)
                            sum[k] += p.light[k];
                        squares += double(p.light[0]) * p.light[0];
                        peak = std::max(peak, double(p.light[0]));
                        count++;
                    }
            for (double &v : sum)
                v /= count;
            error = std::sqrt(std::max(squares / count - sum[0] * sum[0], 0.0) / count);
            return sum;
        };
        // The glint's mean, by the kernel's own formula, over cosine-weighted directions down: 2 x the integral over the
        // hemisphere of glint x cos / pi, in angles about the vertical.
        double glint_mean = 0;
        const int rings = 1500, spokes = 720;
        for (int i = 0; i < rings; i++)
            for (int j = 0; j < spokes; j++)
            {
                const double t = (i + 0.5) / rings * 1.5707963267948966, p = (j + 0.5) / spokes * 6.283185307179586;
                const double c = std::cos(t), d[3] = { std::sin(t) * std::cos(p), -c, std::sin(t) * std::sin(p) };
                double m[3] = { sunward[0] - d[0], sunward[1] - d[1], sunward[2] - d[2] };
                const double ml = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
                for (double &v : m)
                    v /= ml;
                const double spread = m[1] * m[1] * (a2 - 1) + 1;
                const double seen = 2 * c / (c + std::sqrt(a2 + (1 - a2) * c * c)), lit = 2 * sunward[1] / (sunward[1] + std::sqrt(a2 + (1 - a2) * sunward[1] * sunward[1]));
                const double glint = fresnel(m[0] * sunward[0] + m[1] * sunward[1] + m[2] * sunward[2]) * a2 * seen * lit / (4 * c * spread * spread);
                glint_mean += glint * c * std::sin(t) * (1.5707963267948966 / rings) * (6.283185307179586 / spokes) / 3.141592653589793;
            }
        TraceConstants sunny = *trace_constants(TraceSettings {}, 1, f.camera, false, f.image.size, { 0, 0, 0 }, sunward, 5);
        GatherConstants g = constants({ 1, 1, 1 }, sunward, 0, 1 << 20);
        g.counts[1] = 1;
        std::memcpy(&g.counts[3], &clarity, sizeof clarity);
        g.shade[3] = a2;
        double error = 0;
        const std::array<double, 3> glints = mean(open_water, sunny, g, error);
        std::printf("INFO the sun off the water onto a ceiling: %.5f (want %.5f, error %.5f; a mirror's Fresnel x cos %.5f)\n", glints[0], glint_mean, error,
            fresnel(sunward[1]) * sunward[1]);
        check("a ceiling over sunlit water takes the sun off its ripples, Fresnel's share of GGX's lobe, near a mirror's Fresnel x cos",
            std::abs(glints[0] - glint_mean) < 3 * error + 1e-5 && std::abs(glint_mean / (fresnel(sunward[1]) * sunward[1]) - 1) < 0.15);
        GatherConstants without = g;
        without.counts[3] = 0;
        check("without the physical water the ceiling's rays pass its triangles and bring nothing", mean(open_water, sunny, without, error)[0] == 0);
        // The bed: no sun, ambient 1, the sun's direction straight up for the light coming down through the water.
        TraceConstants c = *trace_constants(TraceSettings {}, 1, f.camera, false, f.image.size, { 0, 0, 0 }, { 0, 1, 0 }, 5);
        GatherConstants lit = constants({ 0, 0, 0 }, { 0, 1, 0 }, 1, 1 << 20);
        lit.counts[1] = 1;
        std::memcpy(&lit.counts[3], &clarity, sizeof clarity);
        lit.shade[3] = a2;
        // Less what the open water alone brings: its Fresnel reflection of the lit ceiling.
        const std::array<double, 3> mirrored = mean(open_water, c, lit, error), bed = mean(over_bed, c, lit, error);
        bool through = true;
        for (int k = 0; k < 3; k++)
        {
            double want = 0;
            const int steps = 20000;
            for (int i = 0; i < steps; i++)
            {
                const double t = (i + 0.5) / steps * 1.5707963267948966;
                const double bent = std::sqrt(1 - std::sin(t) * std::sin(t) / (n * n));
                want += (1 - fresnel(std::cos(t))) / (n * n) * std::exp(-absorb[k] / bent) * std::cos(t) * std::sin(t) * 2 * (1.5707963267948966 / steps);
            }
            want *= a * std::exp(-absorb[k]) * (1 - 0.02);
            std::printf("INFO channel %d: the bed through the water from above %.5f (want %.5f)\n", k, bed[k] - mirrored[k], want);
            through &= std::abs(bed[k] - mirrored[k] - want) < 3 * error * std::max(want / std::max(bed[0], 1e-9), 1.0) + 2e-4;
        }
        check("from above, a bed 1 m under the water shows through it: Fresnel's transmission, 1/n^2 and the absorption", through);
        // A bed 1 cm under the surface, as where a post stands in the water: a hit's next ray leaves from 2 cm above the hit,
        // above the level, and climbs no water. Its 2 bounces' samples bring at most what the ambient light could: a negative
        // way through the water grew rays' red, grazing ones' without bound.
        std::vector<TraceTriangle> under = base;
        quad(under, { -1000, -0.01f, -1000 }, { -1000, -0.01f, 1000 }, { 1000, -0.01f, 1000 }, { 1000, -0.01f, -1000 }, half);
        // In murky water, where any negative way shows: red absorbed 54 times a meter.
        GatherConstants two = lit;
        two.counts[1] = 2;
        const float murky = 0.05f;
        std::memcpy(&two.counts[3], &murky, sizeof murky);
        peak = 0;
        mean(build_bvh(under), c, two, error);
        std::printf("INFO a bed 1 cm under the water: its brightest sample %.3f\n", peak);
        check("a bed 1 cm under the water brings no sample brighter than its ambient light, its rays climbing no negative way", peak <= 1);
    }
    std::printf("%s: %d failed\n", __FILE__, failures);
    return failures == 0 ? 0 : 1;
}
