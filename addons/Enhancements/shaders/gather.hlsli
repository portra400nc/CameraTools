// The gather kernel's work for one pixel in one dispatch: one sample of the light its hemisphere brings. A ray, the very
// one trace.hlsli's occlusion ray is but to any distance, finds the nearest surface, and where that surface faces the
// sun a second ray finds whether the sun reaches it. Shared by gather_cs.hlsl and, compiled as C++ through core/hlsl.h,
// by core/kernel.cpp, so the Mac's reference tracer gathers the very same samples; it keeps to what core/hlsl.h supports.
//
// A hit's light is the game's own where a scene face shows the hit: that face's HDR picture, which holds the game's sun,
// shadows and lights, and then no sun ray goes out. Elsewhere it is its triangle's albedo, from the light word
// core/light.h bakes into the triangle's spare word, times the sun's color by the cosine of its side where the second
// ray meets nothing, plus the game's ambient light for its side's normal. A miss reads the sky map. Nothing here runs a
// program at a hit.
//
// The includer defines, besides what trace_common.hlsli needs:
//   the Gather constants of core/trace.h's GatherConstants: float4 gather_sun, gather_shade, gather_ambient[4];
//     uint4 gather_counts
//   the GatherFaces constants of core/trace.h's GatherFaces: float4 face_rows[7][4], face_w[7]; uint4 face_info
//   the GatherLights constants of core/trace.h's GatherLights: float4 light_rows[16]; uint4 light_info
//   uint2 face_texel(uint face, uint2 pixel)   a face's lit picture at pixel: its HDR bits and its depth's bits
//   float3 load_normal(int2 pixel)     the G-buffer's world normal, decoded to -1..1 but not normalized
//   uint load_stencil(int2 pixel)
//   uint4 sky_row(uint index)          the sky map's texel index: its rgb as floats, and 1.0 for a real texel, 0.0 for a filled one
//   XYZ(v)                             a float4's first three components: v.xyz in HLSL, which vkd3d compiles to 8 fewer
//                                      temporaries and 42 fewer instructions here than three components put together
#include "trace_common.hlsli"
#include "water_fresnel.hlsli"
#include "local_light.hlsli"

// The sun ray from a hit takes its own sequence, by the sample's index; its choice between the sun and the traced lights
// takes its own hash.
static const uint kGatherSunSalt = 0x3C6EF372u;
// The most a light source gives off once brightened: more only adds speckle.
static const float kBrightestSource = 20.0f;
static const uint kGatherLightSalt = 0xA54FF53Au;
static const uint kGatherBounceSalt = 0x510E527Fu;
// A ray under water meeting the surface from below takes Fresnel's reflection or the way out by its own hash, and one
// from above meeting the water's triangles Fresnel's reflection or the way in by another.
static const uint kGatherSurfaceSalt = 0x9B05688Cu;
static const uint kGatherWaterSalt = 0x1F83D9ABu;
// The sky map's side: an octahedral map of kSkySide x kSkySide texels (core/light.h).
static const uint kSkySide = 128u;
// The bounce's methods, gather_counts.z (core/plan.h's GatherMethod): the hybrid's hits take their light from the faces'
// pictures, the physical method's from their albedo and the lights.
static const uint kGatherHybrid = 0u, kGatherPhysical = 1u;
// How many times brighter than the most its albedo could reflect a surface must show in a picture to count as a light source.
static const float kSourceAbove = 3.0f;
// The gather kernel's counters, after the trace kernel's in the same buffer (core/trace.h's GatherCounter order): rays,
// guard stops, stack overflows, hits by where their light came from (core/light.h's AlbedoSource, then kFaceSource for a
// face's picture), and the sums of each sample's distance from its pixel's mean so far and of that mean, in luminance.
static const uint kGatherCounterCount = 10u;
static const uint kGatherSourceCounters = 3u;
static const uint kFaceSource = 4u;
static const uint kGatherDeviationCounter = 8u;
static const uint kGatherMeanCounter = 9u;
// The noise sums count in 1 / 4096 (kNoiseScale) a pixel, capped at kNoiseCap, and a group adds them to the buffer in
// 1 / 16, so a dispatch of every pixel of a 3840x2160 frame stays under 2^32.
static const float kNoiseCap = 16.0f;
static const float kNoiseScale = 4096.0f;
static const uint kNoiseShift = 8u;

// A triangle's albedo from its light word: 10 bits a channel, each the square root of the linear value.
float3 albedo_of(uint w)
{
    float3 r = float3(float(w & 1023u), float((w >> 10) & 1023u), float((w >> 20) & 1023u)) * (1.0f / 1023.0f);
    return r * r;
}

// The sky map's texel a direction reads: the octahedron's upper half fills the diamond |u| + |v| <= 1 of the map, and
// its lower half is folded out into the four corners.
uint sky_texel_of(float3 d)
{
    float scale = 1.0f / (abs(d.x) + abs(d.y) + abs(d.z));
    float u = d.x * scale;
    float v = d.z * scale;
    if (d.y < 0.0f)
    {
        float fu = (1.0f - abs(v)) * (u >= 0.0f ? 1.0f : -1.0f);
        float fv = (1.0f - abs(u)) * (v >= 0.0f ? 1.0f : -1.0f);
        u = fu;
        v = fv;
    }
    uint x = min(uint(max(u * 0.5f + 0.5f, 0.0f) * float(kSkySide)), kSkySide - 1u);
    uint y = min(uint(max(v * 0.5f + 0.5f, 0.0f) * float(kSkySide)), kSkySide - 1u);
    return y * kSkySide + x;
}

float3 sky_at(float3 d)
{
    uint4 t = sky_row(sky_texel_of(d));
    return float3(asfloat(t.x), asfloat(t.y), asfloat(t.z));
}

float luminance_of(float3 c) { return c.x * 0.2126f + c.y * 0.7152f + c.z * 0.0722f; }

// What a meter of the water absorbs, per channel, at the clarity in gather_counts.w (water_ps.hlsl's): none without
// physical water.
float3 water_absorb_of()
{
    float clarity = asfloat(gather_counts.w);
    if (!(clarity > 0.0f))
        return float3(0.0f, 0.0f, 0.0f);
    return float3(0.45f, 0.07f, 0.035f) * (6.0f / clarity) + 0.01f;
}

// What meters of that water let through.
float3 water_through_of(float3 absorb, float meters)
{
    return float3(exp(-absorb.x * meters), exp(-absorb.y * meters), exp(-absorb.z * meters));
}


// One R11G11B10_FLOAT channel moved into a half float's bits, as core/light.h's hdr_rgb reads it: infinity as the
// channel's largest value, one step of its mantissa (step, in the half's bits) below, and NaN as nothing.
float half_of(uint h, uint step)
{
    return f16tof32(h > 0x7C00u ? 0u : min(h, 0x7C00u - step));
}

float3 hdr_rgb_of(uint bits)
{
    return float3(half_of((bits & 0x7FFu) << 4, 16u), half_of(((bits >> 11) & 0x7FFu) << 4, 16u), half_of((bits >> 22) << 5, 32u));
}

// The game's light at q from the first face that shows it: the face's HDR picture at q's pixel, where the face's depth
// puts the surface within max(0.05 m, 1%) of q's distance, as core/light.h's bake_albedo counts a direct sample. w is 1
// when a face shows q, else 0.
float4 face_light_of(float3 q)
{
    float4 p = float4(q.x, q.y, q.z, 1.0f);
    float width = float(face_info.y);
    float height = float(face_info.z);
    uint shown_by = 0u;
    uint bits = 0u;
    LOOP for (uint i = 0u; i < face_info.x; i++)
    {
        float w = dot(face_rows[i][3], p);
        float column = (dot(face_rows[i][0], p) / w * 0.5f + 0.5f) * width;
        float row = (0.5f - 0.5f * dot(face_rows[i][1], p) / w) * height;
        if (w > 1.0e-3f && column >= 0.0f && column < width && row >= 0.0f && row < height)
        {
            uint2 at = uint2(uint(column), uint(row));
            uint2 t = face_texel(i, at);
            float4 c = float4((float(at.x) + 0.5f) / width * 2.0f - 1.0f, 1.0f - (float(at.y) + 0.5f) / height * 2.0f, asfloat(t.y), 1.0f);
            float shown = 1.0f / dot(face_w[i], c);
            if (asfloat(t.y) > 0.0f && abs(shown - w) <= max(0.05f, 0.01f * w))
            {
                shown_by = 1u;
                bits = t.x;
                break;
            }
        }
    }
    float3 light = hdr_rgb_of(bits);
    return float4(light.x, light.y, light.z, float(shown_by));
}

#if ENHANCEMENTS_FACE_MATERIALS
// Phase A of docs/genshin-path-tracer-world-design.md: the surface at q as the first face that shows it saw it, found as
// face_light_of finds its face but at the materials' size (face_info.w): core/light.h's FaceMaterials words, the last the
// depth's bits, all 0 where no face shows q, and with no materials up (face_info.w 0, as the Mac's kernel runs without them).
uint4 face_material_of(float3 q)
{
    float4 p = float4(q.x, q.y, q.z, 1.0f);
    float width = float(face_info.w & 0xFFFFu);
    float height = float(face_info.w >> 16);
    uint faces = face_info.w != 0u ? face_info.x : 0u;
    LOOP for (uint i = 0u; i < faces; i++)
    {
        float w = dot(face_rows[i][3], p);
        float column = (dot(face_rows[i][0], p) / w * 0.5f + 0.5f) * width;
        float row = (0.5f - 0.5f * dot(face_rows[i][1], p) / w) * height;
        if (w > 1.0e-3f && column >= 0.0f && column < width && row >= 0.0f && row < height)
        {
            uint2 at = uint2(uint(column), uint(row));
            uint4 t = face_material_texel(i, at);
            float4 c = float4((float(at.x) + 0.5f) / width * 2.0f - 1.0f, 1.0f - (float(at.y) + 0.5f) / height * 2.0f, asfloat(t.w), 1.0f);
            float shown = 1.0f / dot(face_w[i], c);
            if (asfloat(t.w) > 0.0f && abs(shown - w) <= max(0.05f, 0.01f * w))
                return t;
        }
    }
    return uint4(0u, 0u, 0u, 0u);
}

// An sRGB byte's linear value.
float srgb_linear_of(uint stored)
{
    float c = float(stored & 255u) * (1.0f / 255.0f);
    return c <= 0.04045f ? c * (1.0f / 12.92f) : pow((c + 0.055f) * (1.0f / 1.055f), 2.4f);
}

// The Mac's kernel counts the hits and their two albedos here (core/kernel.cpp); the GPU's does nothing.
#ifndef FACE_MATERIAL_HIT
#define FACE_MATERIAL_HIT(triangle_albedo, face_albedo, shown)
#endif
#define SHADE_N ns
#else
#define SHADE_N hn
#endif

struct GatherData
{
    float4 light;       // this sample's light; w: 1 from a hit, 2 from the sky
    float occlusion;    // trace.hlsli's occlusion sample of the same ray: (t / ao_distance)^2 of a hit within it, else 1
    uint world;         // 1 when the pixel is traced
    uint rays;
    uint guard;         // rays that met a cap of bvh.hlsli's
    uint overflow;      // rays whose stack overflowed
    uint lit;           // 1 when the sun reaches the hit
    uint source;        // the hit triangle's albedo source, bits 30 and 31 of its light word, or kFaceSource
};

// How much brighter a light source is than the picture shows it, as the game stores a window or a tube only a little brighter
// than what it lights: 1 up to source.y, and the whole source.x from twice that.
float source_gain_of(float seen, float2 source)
{
    if (!(source.x > 1.0f) || !(source.y > 0.0f))
        return 1.0f;
    float x = saturate((seen - source.y) / source.y);
    return 1.0f + (source.x - 1.0f) * x * x * (3.0f - 2.0f * x);
}

// The light along a ray from o in direction d, over up to bounces hits: the sky's on a miss; at a hit, a face's picture where
// one shows it, its light sources brighter by source; else its baked lights and, behind a second ray, the sun or a traced
// light. From a hit that is not the last, a cosine-weighted ray takes the next, times its albedo. At the last, the hit's
// ambient light stands in for all that would follow, so at the others it is left out, also of the picture where the picture
// holds it (gather_ambient[0].w of the hit's ambient). Every hit reflects surface times what it would, up to an albedo of
// 0.9 or its own if brighter: the game stores its albedos dark and lights them brightly, so its surfaces would bounce little light. Paths whose
// light has faded end at random, and the survivors count for those that ended, so that 15 bounces cost little more than the
// few that matter. Without pictures (the physical method, gather_counts.z), every hit takes that second way: its albedo
// times the sun, the lamps and what the next ray brings, a path tracer's, and surface is 1. The light from the second hit on
// counts onward times: a reflection's hit is lit as the screen's surfaces, whose bounce from hits the apply draw scales.
//
// A ray that starts wet, under the water at world height level, travels in it: the water absorbs along its way, and where it climbs
// to the surface it leaves into the air with Fresnel's transmission, its radiance n^2 times what it brings (radiance over
// n^2 is kept across the surface), or is reflected back down, always past the critical angle of 48.6 degrees. So a bed
// under water sees the sky and the shore through Snell's window and, outside it, the water's other beds, slopes and what
// stands in it. A hit under water is lit through the water above it, along the sun's bent path, less what Fresnel
// reflects. A ray that starts dry travels as in air until it meets the water's triangles (kWaterClass, which the
// includer's classes hold while the physical water is on): it reflects with Fresnel's share or enters, its radiance 1/n^2
// of what it brings from the water, and goes on in it as one that started there, neither a bounce. Where it meets the
// water the sun's light off the ripples comes in by their slopes, GGX with gather_shade.w's mean square slope, behind a
// sun ray: what a bridge's underside or a bank takes from the sunlit water beside it. Sun rays, and rays in the water,
// pass the water's triangles.
// refract_cs and band_cs leave the water's code out, which vkd3d keeps for a wet that is false at every pass.
#ifndef ENHANCEMENTS_GATHER_WATER
#define ENHANCEMENTS_GATHER_WATER 1
#endif
static const bool kGatherWater = ENHANCEMENTS_GATHER_WATER;
GatherData gather_ray_of(GatherData r, float3 o, float3 d, float3 eye, uint seed, uint index, float2 source, uint bounces, float surface, float onward,
    uint classes,
    uint lane, bool pictures, bool wet, float level)
{
    float t_max = kSunReach;
    bool any_hit = false;
    float3 direct = float3(0.0f, 0.0f, 0.0f);   // the hit's sun light, added once the sun ray finds the sun
    float3 light = float3(0.0f, 0.0f, 0.0f);
    float3 through = float3(1.0f, 1.0f, 1.0f);  // what the hits so far let through
    float3 hn = float3(0.0f, 0.0f, 0.0f);       // the side of the last hit the next bounce leaves from
    float from = 2.0f;
    uint bounce = 0u;
    bool crossing = false;  // the next ray goes on from the water's surface along hn, after the sun ray
    // One traversal in a loop over the sample's rays, so the shader holds one copy of it. Every pass but a sun ray's takes the
    // next bounce or ends.
    LOOP for (;;)
    {
        // A ray under water climbing toward the surface goes as far as the surface, which one leaving a hit just under it,
        // a post standing in the water, starts above: a negative way through the water amplified its light, red the most
        // (2026-12-06, a red smear under the stairs at the shrine pond).
        float reach = t_max;
        if (kGatherWater && !any_hit && wet && d.y > 0.0f)
            reach = min(t_max, max(level - o.y, 0.0f) / d.y);
        uint mask = any_hit || wet ? classes & ~kWaterClass : classes;
        BvhHit h = trace_bvh(o, d, reach, any_hit, mask, lane);
        r.rays++;
        r.guard += h.guard;
        r.overflow += h.overflow;
        bool last = bounce + 1u >= bounces;
        uint mixed = seed ^ (index * 0x9E3779B9u) ^ (bounce * 0x85EBCA6Bu);
        if (any_hit)
        {
            if (h.prim == kNoHit)
            {
                light = light + direct;
                if (bounce == 0u)
                    r.lit = 1u;
            }
        }
        else
        {
            if (kGatherWater && wet)
            {
                float travelled = h.prim != kNoHit ? h.t : reach;
                through = through * water_through_of(water_absorb_of(), travelled);
            }
            if (kGatherWater && h.prim == kNoHit && wet)
            {
                // Down into nothing under the water: nothing comes back.
                if (!(reach < t_max))
                    break;
                // At the surface from below.
                o = o + d * reach;
                float3 leaving = float3(d.x * kWaterIor, 0.0f, d.z * kWaterIor);
                float sine2 = leaving.x * leaving.x + leaving.z * leaving.z;
                float reflected = 1.0f;
                if (sine2 < 1.0f)
                {
                    leaving.y = sqrt(1.0f - sine2);
                    reflected = water_fresnel_of(leaving.y);
                }
                if (float(hash32(mixed ^ kGatherSurfaceSalt) >> 8) * (1.0f / 16777216.0f) >= reflected)
                {
                    d = leaving;
                    wet = false;
                    through = through * (kWaterIor * kWaterIor);
                    o = o + d * 0.01f;
                }
                else
                {
                    d = float3(d.x, -d.y, d.z);
                    o = o + d * 0.01f;
                }
                t_max = kSunReach;
                continue;
            }
            if (h.prim == kNoHit)
            {
                light = light + through * sky_at(d);
                break;
            }
            if (bounce == 1u)
                through = through * onward;
            uint4 r0 = triangle_row(h.prim, 0u);
            uint4 r1 = triangle_row(h.prim, 1u);
            uint4 r2 = triangle_row(h.prim, 2u);
            float3 e1 = float3(asfloat(r1.x), asfloat(r1.y), asfloat(r1.z));
            float3 e2 = float3(asfloat(r2.x), asfloat(r2.y), asfloat(r2.z));
            float3 c = cross(e1, e2);
            // The side the ray met. The winding of a captured triangle gives the side the game draws.
            hn = c * (1.0f / max(length(c), 1.0e-20f));
            bool front = dot(hn, d) <= 0.0f;
            if (!front)
                hn = -hn;
            float3 q = o + d * h.t;
            o = q + hn * (0.02f + 1.0e-4f * length(q - eye));
            if (kGatherWater && ((r0.w >> 24) & 15u) == kWaterClassIndex)
            {
                // The water's surface from above, its normal up on average. The sun off the ripples: Fresnel's share of
                // GGX's lobe of slopes a2, with Smith's shadowing of both ways, over 4 cosines. A dry ray from below, which
                // only a mesh drawn under the level can give, passes.
                float c = -d.y;
                if (!(c > 1.0e-3f))
                {
                    o = q + d * 0.01f;
                    t_max = kSunReach;
                    continue;
                }
                float3 sunward = XYZ(sun_cone);
                float3 m = normalize(sunward - d);
                float a2 = max(gather_shade.w, 1.0e-4f);
                float spread = m.y * m.y * (a2 - 1.0f) + 1.0f;
                float seen_way = 2.0f * c / (c + sqrt(a2 + (1.0f - a2) * c * c));
                float lit_way = 2.0f * max(sunward.y, 0.0f) / (max(sunward.y, 0.0f) + sqrt(a2 + (1.0f - a2) * sunward.y * sunward.y));
                float glint = water_fresnel_of(dot(m, sunward)) * a2 * seen_way * lit_way / (4.0f * c * spread * spread);
                direct = through * XYZ(gather_sun) * (sun_cone.w > 0.0f && sunward.y > 0.0f ? glint : 0.0f);
                // On: reflected with Fresnel's share, else into the water, bent by Snell's law.
                hn = float3(d.x, c, d.z);
                o = q + float3(0.0f, 0.01f, 0.0f);
                if (float(hash32(mixed ^ kGatherWaterSalt) >> 8) * (1.0f / 16777216.0f) >= water_fresnel_of(c))
                {
                    hn = float3(d.x * (1.0f / kWaterIor), -sqrt(max(1.0f - (1.0f - c * c) * (1.0f / (kWaterIor * kWaterIor)), 0.0f)), d.z * (1.0f / kWaterIor));
                    through = through * (1.0f / (kWaterIor * kWaterIor));
                    wet = true;
                    level = q.y;
                }
                // Toward the sun's middle: the slopes spread its light far wider than its disc. Without its light, straight
                // on: a wet ray toward the sun would start above the level it climbs to.
                bool sunny = direct.x + direct.y + direct.z > 0.0f;
                crossing = sunny;
                any_hit = sunny;
                t_max = kSunReach;
                d = sunny ? sunward : hn;
                o.y = !sunny && wet ? q.y : o.y;
                continue;
            }
            // The light reaching a hit under the water comes down through it: the sun's along its bent path, less what
            // Fresnel reflects. The rest takes the same, where it crosses about 1.15 depths and loses some 7%: within a
            // few percent at a bounce, and a second factor cost the kernel temporaries.
            float3 sunk = float3(1.0f, 1.0f, 1.0f);
            if (kGatherWater && wet)
            {
                float sun_y = sun_cone.y;
                float sun_down = sqrt(max(1.0f - (1.0f - sun_y * sun_y) * (1.0f / (kWaterIor * kWaterIor)), 0.0025f));
                sunk = water_through_of(water_absorb_of(), max(level - q.y, 0.0f) / sun_down) * (1.0f - water_fresnel_of(sun_y));
            }
            float3 albedo = albedo_of(r1.w);
#if ENHANCEMENTS_FACE_MATERIALS
            // The surface a face saw here: its albedo, and its normal, which shades the hit while the ray leaves from the
            // triangle's side, so no bounce starts under the surface. A hit no face shows keeps its triangle's.
            float3 ns = hn;
            uint4 surface_seen = face_material_of(q);
            if (surface_seen.w != 0u)
            {
                float3 seen_albedo = float3(srgb_linear_of(surface_seen.x), srgb_linear_of(surface_seen.x >> 8), srgb_linear_of(surface_seen.x >> 16));
                FACE_MATERIAL_HIT(albedo, seen_albedo, 1u);
                albedo = seen_albedo;
                float3 stored = float3(float(surface_seen.y & 1023u), float((surface_seen.y >> 10) & 1023u), float((surface_seen.y >> 20) & 1023u))
                    * (2.0f / 1023.0f) + -1.0f;
                float stored_length = length(stored);
                if (stored_length > 1.0e-3f)
                    ns = dot(stored, hn) < 0.0f ? -stored / stored_length : stored / stored_length;
            }
            else
                FACE_MATERIAL_HIT(albedo, albedo, 0u);
#endif
            uint cls = (r0.w >> 24) & 15u;
            bool card = cls == 1u || cls == 2u;
            // Leaves and grass reflect what the game shows of them: brightened toward 0.9 as the rest, a purple canopy cast
            // saturated magenta over the ground beside it (2026-11-26), where real leaves reflect a tenth of the light.
            float gain = max(min(card ? 1.0f : surface, 0.9f / max(max(albedo.x, max(albedo.y, albedo.z)), 1.0e-3f)), 1.0f);
            // Later hits brighten by the gain too, but in gray: their own albedo plus (gain - 1) times its luminance. Light
            // that takes two or three bounces into a porch keeps its strength and warmth; carried at the first hit only, the
            // porch of path 15's castle lost a third of its light and turned blue (2026-12-03). Carried in full color, the
            // gain left a tint undimmed through every bounce, and ten in a crease turned a stone's faint warm tint into
            // saturated magenta (2026-11-30, the corner of scene-20261130-210018); in gray a tint compounds as the albedo's own.
            albedo = bounce == 0u ? albedo * gain : albedo + (gain - 1.0f) * luminance_of(albedo);
            if (bounce == 0u)
            {
                from = 1.0f;
                float near_share = min(h.t / trace_params.x, 1.0f);
                r.occlusion = near_share * near_share;
                r.source = r1.w >> 30;
            }
            // core/light.h keeps the rows from going below zero for any unit normal.
            float3 here = albedo * sunk * (XYZ(gather_ambient[0])
                + XYZ(gather_ambient[1]) * SHADE_N.x
                + XYZ(gather_ambient[2]) * SHADE_N.y
                + XYZ(gather_ambient[3]) * SHADE_N.z);
            float4 shown = face_light_of(q);
            if (pictures && shown.w > 0.5f)
            {
                float3 seen = XYZ(shown);
                float bright = max(source_gain_of(luminance_of(seen), source), 1.0f);
                // Capped whether boosted or not: the sun's glare on far ground in a face picture, some 300 times the sunlit
                // ground's light, drew a bright square wherever a gather ray hit there (2026-11-25, face 5 of
                // scene-20261125-173907).
                seen = float3(min(seen.x * bright, kBrightestSource), min(seen.y * bright, kBrightestSource), min(seen.z * bright, kBrightestSource));
                // The picture shows the game's light at the hit as if no water lay over it: under water most of it is
                // the sun's, which comes down through the water.
                seen = seen * gain * sunk;
                // The picture holds the game's ambient light, which the path goes on to gather itself: its share of the
                // brightness comes off, keeping the picture's color. Taken off channel by channel, the open sky's blue
                // ambient over a dim crease the game had shaded left its red and blue, saturated magenta (2026-11-30).
                if (!last)
                {
                    float total = luminance_of(seen);
                    float ambient = luminance_of(here * gather_ambient[0].w);
                    seen = seen * (total > 0.0f ? max(1.0f - ambient / total, 0.0f) : 0.0f);
                }
                light = light + through * seen;
                through = through * albedo;
                if (bounce == 0u)
                    r.source = kFaceSource;
            }
            else
            {
                float3 ambient_here = here;
                if (!last)
                    here = float3(0.0f, 0.0f, 0.0f);
                // The game's own lights, baked on the triangle's front (core/trace.h): 16 is kBakedLightRange.
                float3 lamps = front || card ? albedo_of(r2.w) * (16.0f * gain) : float3(0.0f, 0.0f, 0.0f);
                here = here + lamps;
                // The physical method's light sources: what a face's picture shows of the surface beyond three times the most
                // its albedo could reflect, the sun unshadowed, the game's ambient the picture holds and the lamps, its color
                // kept. A window, a sign or a screen glows past that; a lit wall does not. At once that most, the pictures'
                // highlights and texels brighter than their triangle's albedo passed as sources over every surface of a sunlit
                // street, 9% more bounce (2026-12-01, scene-20261201-075606).
                if (!pictures && shown.w > 0.5f)
                {
                    float3 seen = XYZ(shown);
                    seen = float3(min(seen.x, kBrightestSource), min(seen.y, kBrightestSource), min(seen.z, kBrightestSource));
                    float facing = card ? 0.5f : max(dot(SHADE_N, XYZ(gather_shade)), 0.0f);
                    float lit = kSourceAbove * luminance_of(albedo * XYZ(gather_sun) * facing + ambient_here * gather_ambient[0].w + lamps);
                    float total = luminance_of(seen);
                    here = here + seen * (total > 0.0f ? max(1.0f - lit / total, 0.0f) : 0.0f);
                }
                light = light + through * here;
                through = through * albedo;
                // Vegetation and foliage take the sun on either side at the middle of the game's wrapped cosine, from the side
                // that faces it.
                float cosine = card ? 0.5f : dot(SHADE_N, XYZ(gather_shade));
                direct = cosine > 0.0f && sun_cone.w > 0.0f ? XYZ(gather_sun) * cosine : float3(0.0f, 0.0f, 0.0f);
                // The one shadow ray goes to the sun or to a traced light: one light, taken at random, weighed against the sun by
                // their light here unshadowed (the light's times the count of lights), and what the ray finds is divided by the
                // chance of its choice. Each light's share comes back in the mean, and one light's geometry is all a hit pays.
                float share = luminance_of(albedo * direct);
                // Hashed, not from the sample's sequence: its points along one lattice would tie the choice to where the gather
                // ray went, which biased two lights at two places to a fourth of their light.
                uint coin = hash32(mixed ^ kGatherLightSalt);
                float2 u = float2(float(coin >> 8), float(hash32(coin) >> 8)) * (1.0f / 16777216.0f);
                float count = float(light_info.x);
                uint k = min(uint(u.y * count), light_info.x - 1u);
                float geometry = light_info.x > 0u ? local_geometry_of(k, q, SHADE_N) * count : 0.0f;
                float weight = light_rows[k * 4u + 3u].y * geometry;
                float total = share + weight;
                if (total > 0.0f)
                {
                    t_max = kSunReach;
                    float3 toward = XYZ(sun_cone);
                    if (u.x * total >= share)
                    {
                        direct = XYZ(light_rows[k * 4u + 1u]) * geometry;
                        share = weight;
                        float3 v = XYZ(light_rows[k * 4u]) - q;
                        t_max = length(v);
                        toward = v * (1.0f / t_max);
                        t_max = max(t_max - 0.05f, 0.0f);
                    }
                    direct = through * direct * (total / max(share, 1.0e-20f));
                    // A card's next bounce leaves from the side the sun ray does.
                    if (card && dot(hn, toward) < 0.0f)
                    {
                        hn = -hn;
                        o = q + hn * (0.02f + 1.0e-4f * length(q - eye));
                    }
                    // The sun's light at a hit under water comes down through it. Its ray goes straight from the hit,
                    // through what stands in the water, without the bend at the surface: a second origin for it cost
                    // the kernel three temporaries.
                    if (kGatherWater && wet && t_max >= kSunReach)
                        direct = direct * sunk;
                    d = t_max < kSunReach ? toward : cone_direction_of(XYZ(sun_cone), sun_cone.w, sequence_point_of(seed, kGatherSunSalt + bounce, index));
                    any_hit = true;
                    continue;
                }
            }
        }
        // On from the water's surface, past its sun ray. A wet ray starts on it, for it passes the water's triangles: from
        // a centimeter under it, clear water's red came back 1% bright.
        if (kGatherWater && crossing)
        {
            crossing = false;
            d = hn;
            o.y = wet ? o.y - 0.01f : o.y;
            t_max = kSunReach;
            any_hit = false;
            continue;
        }
        if (last)
            break;
        // The next hit.
        if (bounce > 0u)
        {
            float keep = clamp(max(through.x, max(through.y, through.z)), 0.05f, 1.0f);
            if (float(hash32(mixed ^ kGatherBounceSalt) >> 8) * (1.0f / 16777216.0f) >= keep)
                break;
            through = through * (1.0f / keep);
        }
        bounce++;
        d = cosine_direction_of(hn, sequence_point_of(seed, kGatherBounceSalt + bounce, index));
        t_max = kSunReach;
        any_hit = false;
    }
    r.light = float4(light.x, light.y, light.z, from);
    return r;
}

// Where a pixel's gather rays leave from: its surface p, its G-buffer normal n (the geometric normal where it stores none),
// the geometric normal ng, and o, just above p along ng. world is 0 for a pixel the gather skips. The same steps as the start
// of gather_pixel_of, which keeps its own copy: calling this from there cost gather_cs 50 instructions. Only the Mac's
// kernel calls it, so tests/export_mitsuba.cpp starts the reference's rays where the gather starts its own.
struct GatherStart
{
    float3 p;
    float3 n;
    float3 ng;
    float3 o;
    uint stencil;
    uint world;
};

GatherStart gather_start_of(int2 pixel)
{
    GatherStart g;
    g.p = float3(0.0f, 0.0f, 0.0f);
    g.n = g.p;
    g.ng = g.p;
    g.o = g.p;
    g.world = 0u;
    g.stencil = load_stencil(pixel);
    float depth = load_depth(pixel);
    if (!is_traced_stencil(g.stencil) || !(depth > 0.0f))
        return g;
    g.world = 1u;
    float3 eye = XYZ(eye_position);
    g.p = scene_position(pixel, depth);
    float dist = length(g.p - eye);
    float3 view = (eye - g.p) / dist;
    float3 stored = load_normal(pixel);
    float stored_length = length(stored);
    g.ng = geometric_normal(pixel, g.p, eye, stored_length > 1.0e-6f ? stored / stored_length : view);
    g.n = stored_length > 1.0e-6f ? stored / stored_length : g.ng;
    g.o = g.p + g.ng * (0.02f + 1.0e-4f * dist);
    return g;
}

// Sample index of a world or character pixel: the index-th ray of its occlusion sequence, cosine-weighted around the G-buffer's normal
// and mirrored above the surface, to the nearest surface at any distance; then, from a hit that no face shows and that
// the sun's shading direction lights, a ray in the sun's cone toward where the game's shadows put the sun.
GatherData gather_pixel_of(int2 pixel, uint index, uint lane)
{
    GatherData r;
    r.light = float4(0.0f, 0.0f, 0.0f, 0.0f);
    r.occlusion = 1.0f;
    r.world = 0u;
    r.guard = 0u;
    r.overflow = 0u;
    r.rays = 0u;
    r.lit = 0u;
    r.source = 0u;
    uint s = load_stencil(pixel);
    float depth = load_depth(pixel);
    if (!is_traced_stencil(s) || !(depth > 0.0f))
        return r;
    r.world = 1u;
    float level = water_level_of(pixel, depth);
    uint classes = (is_character_stencil(s) ? trace_counts.z & ~kCharacterClass : trace_counts.z) | (asfloat(gather_counts.w) > 0.0f ? kWaterClass : 0u);
    float3 eye = XYZ(eye_position);
    float3 p = scene_position(pixel, depth);
    float dist = length(p - eye);
    float3 view = (eye - p) / dist;
    float3 stored = load_normal(pixel);
    float stored_length = length(stored);
    float3 ng = geometric_normal(pixel, p, eye, stored_length > 1.0e-6f ? stored / stored_length : view);
    float3 n = stored_length > 1.0e-6f ? stored / stored_length : ng;
    uint seed = pixel_seed_of(pixel, trace_tiles.w);
    // The occlusion ray of trace.hlsli, sample for sample.
    float3 o = p + ng * (0.02f + 1.0e-4f * dist);
    float3 d = cosine_direction_of(n, sequence_point_of(seed, kAoSalt, index));
    float below = dot(d, ng);
    if (below < 0.0f)
        d = d - ng * (2.0f * below);
    bool pictures = gather_counts.z == kGatherHybrid;
    float surface = pictures ? max(gather_ambient[1].w, 1.0f) : 1.0f;
    return gather_ray_of(r, o, d, eye, seed, index, float2(1.0f, 0.0f), max(gather_counts.y, 1u), surface, 1.0f, classes, lane, pictures, o.y < level,
        level);
}

// A pixel's sample in a dispatch: none once it has gather_counts.x of them, else the next of its sequence.
GatherData gather_next_of(int2 pixel, float4 history, uint lane)
{
    if (history.z < float(gather_counts.x))
        return gather_pixel_of(pixel, uint(history.z), lane);
    GatherData none;
    none.light = float4(0.0f, 0.0f, 0.0f, 0.0f);
    none.occlusion = 1.0f;
    none.world = 0u;
    none.rays = 0u;
    none.guard = 0u;
    none.overflow = 0u;
    none.lit = 0u;
    none.source = 0u;
    return none;
}

struct GatherSums
{
    float4 history;     // the trace's: occlusion sum, sun sum, their counts
    float4 hit;         // the hits' light summed, and the sun-lit hits
    float4 sky;         // the misses' sky summed, and the misses
    uint deviation;     // the sample's distance from the pixel's mean before it, and that mean, in luminance, in 1 / kNoiseScale
    uint mean;
};

// A world pixel's sample added to its sums. The occlusion count is the gather's sample count, so the trace kernel, which
// then shoots no occlusion ray, leaves it alone.
GatherSums gather_add_of(float4 history, float4 hit, float4 sky, GatherData r)
{
    GatherSums o;
    float lum = luminance_of(XYZ(r.light));
    // The first sample is its own mean.
    float mean = lum;
    if (history.z > 0.0f)
        mean = luminance_of(XYZ(hit) + XYZ(sky)) / history.z;
    o.deviation = uint(min(abs(lum - mean), kNoiseCap) * kNoiseScale);
    o.mean = uint(min(mean, kNoiseCap) * kNoiseScale);
    o.history = float4(history.x + r.occlusion, history.y, history.z + 1.0f, history.w);
    o.hit = hit;
    o.sky = sky;
    if (r.light.w < 1.5f)
        o.hit = hit + float4(r.light.x, r.light.y, r.light.z, float(r.lit));
    else
        o.sky = sky + float4(r.light.x, r.light.y, r.light.z, 1.0f);
    return o;
}
