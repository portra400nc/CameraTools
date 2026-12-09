// What the trace pass's kernels share: their salts, reaches and counters, the pixel's hash and its samples' sequence, the
// cosine and cone samplers, the stencil tests, and a stored pixel's surface and its own normal from the depth buffer.
// Included by trace.hlsli and gather.hlsli, which shaders/trace_cs.hlsl and shaders/gather_cs.hlsl include and
// core/kernel.cpp compiles as C++ through core/hlsl.h, so it keeps to what core/hlsl.h supports.
//
// The includer defines, besides what bvh.hlsli needs:
//   the Trace constants of core/trace.h's TraceConstants: float4 clip_rows[4], eye_position, sun_cone, trace_params;
//     uint4 trace_counts, trace_tiles, trace_render
//   float load_depth(int2 pixel)       the stored reversed depth, 0 for the sky
//   uint load_water_mark(int2 pixel)   water_ps.hlsl's mark at the pixel: its frame's stamp in the top 8 bits, the water's
//                                      reversed depth in the low 24; 0 without one
#ifndef TRACE_COMMON_HLSLI
#define TRACE_COMMON_HLSLI
#include "bvh.hlsli"

static const uint kAoSalt = 0x68E31DA4u;
static const uint kSunSalt = 0xB5297A4Du;
static const uint kWaveSalt = 0x1B56C4E9u;  // and the next: the waves' slopes for the occlusion and sun rays under water
// Sun rays look this far: past everything a scene capture holds.
static const float kSunReach = 1.0e5f;
// The classes a ray from the camera checks the scene against: world and other, never cards nor characters.
static const uint kSolidClasses = 9u;
// The kernel's counters, core/trace.h's TraceCounter order: rays, guard stops, stack overflows, grid rays and those off,
// then for each grid class (stencil 128, 144, any other world stencil) its grid rays and those off by reason: met
// nothing, met the scene nearer than the depth buffer, or farther.
static const uint kGridCounters = 5u;
static const uint kGridSlots = 4u;
static const uint kTraceCounterCount = kGridCounters + 3u * kGridSlots;
static const uint kGridOn = 0u, kGridNoHit = 1u, kGridNearer = 2u, kGridFarther = 3u;

// lowbias32, Chris Wellons' integer hash.
uint hash32(uint x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

uint pixel_seed_of(int2 pixel, uint generation)
{
    return hash32(uint(pixel.x) + hash32(uint(pixel.y) + hash32(generation)));
}

// The index-th point of the R2 sequence (Roberts' plastic-number lattice), turned by a rotation of the seed, all in
// 32-bit integers, so the GPU and the C++ reference agree to the bit. 3242174889 and 2447445414 are 2^32 / g and
// 2^32 / g^2 for g = 1.3247179572.
float2 sequence_point_of(uint seed, uint salt, uint index)
{
    uint rx = hash32(seed ^ salt);
    uint ry = hash32(rx + 0x9E3779B9u);
    uint a = index * 3242174889u + rx;
    uint b = index * 2447445414u + ry;
    return float2(float(a >> 8), float(b >> 8)) * (1.0f / 16777216.0f);
}

struct Basis
{
    float3 t;
    float3 b;
};

// Two tangents of a unit normal (Duff et al. 2017), with no singularity.
Basis basis_of(float3 n)
{
    float s = n.z >= 0.0f ? 1.0f : -1.0f;
    float a = -1.0f / (s + n.z);
    float b = n.x * n.y * a;
    Basis o;
    o.t = float3(1.0f + s * n.x * n.x * a, s * b, -s * n.x);
    o.b = float3(b, s + n.y * n.y * a, -n.y);
    return o;
}

float3 cosine_direction_of(float3 n, float2 u)
{
    float r = sqrt(u.x);
    float phi = 6.28318531f * u.y;
    Basis o = basis_of(n);
    return normalize(o.t * (r * cos(phi)) + o.b * (r * sin(phi)) + n * sqrt(max(0.0f, 1.0f - u.x)));
}

// Uniform over the solid angle of the cone.
float3 cone_direction_of(float3 axis, float cos_max, float2 u)
{
    float c = 1.0f - u.x * (1.0f - cos_max);
    float s = sqrt(max(0.0f, 1.0f - c * c));
    float phi = 6.28318531f * u.y;
    Basis o = basis_of(axis);
    return normalize(o.t * (s * cos(phi)) + o.b * (s * sin(phi)) + axis * c);
}

bool is_world_stencil(uint s) { return (s & 0x84u) == 0x80u; }

// Characters (stencil 133 and 165) are traced too, for the character light pass, but their own class casts nothing on
// them: the game's toon shading already shades a body by itself, and a sun ray from an arm would meet the arm.
static const uint kCharacterClass = 16u;    // core/trace_scene.h's TraceClass::character
// The game's water (TraceClass::water): a surface the gather's own rays cross (gather.hlsli), which casts nothing.
static const uint kWaterClassIndex = 5u, kWaterClass = 32u;
bool is_character_stencil(uint s) { return (s & 0x84u) == 0x84u; }
bool is_traced_stencil(uint s) { return is_world_stencil(s) || is_character_stencil(s); }

// Grass, vegetation and foliage, whose alpha-tested depth the scene's full cards do not match.
bool is_alpha_stencil(uint s) { return s == 129u || s == 136u || s == 137u; }

// A stored pixel's surface in the scene's frame. The stored row runs upside down when trace_render.z is set, as
// common.hlsli's stored_uv has it.
float3 scene_position(int2 pixel, float depth)
{
    float u = (float(pixel.x) + 0.5f) / float(trace_render.x);
    float v = (float(pixel.y) + 0.5f) / float(trace_render.y);
    if (trace_render.z != 0u)
        v = 1.0f - v;
    float4 clip = float4(u * 2.0f - 1.0f, 1.0f - v * 2.0f, depth, 1.0f);
    float w = dot(clip_rows[3], clip);
    return float3(dot(clip_rows[0], clip), dot(clip_rows[1], clip), dot(clip_rows[2], clip)) / w;
}

// The height of the water the frame before drew over a pixel whose bed lies at reversed depth bed, which trace_counts.w's
// bits 8 to 15 stamp; -1e30 with no water there, or no mark of that frame. Water is not in the scene, so a ray from a
// pond's bed went straight to the sun and the sky, as if the bed lay in air, and a deck's shadow fell where a straight
// ray puts it.
static const float kWaterIor = 1.333f;
// The reversed depth of that water, 0 without.
float water_depth_of(int2 pixel, float bed)
{
    uint stamp = (trace_counts.w >> 8u) & 255u;
    uint mark = stamp != 0u ? load_water_mark(pixel) : 0u;
    float water = float(mark & 0xFFFFFFu) * (1.0f / 16777215.0f);
    // Reversed depth: water in front of the bed is the greater.
    if (stamp == 0u || (mark >> 24u) != stamp || !(water > bed))
        return 0.0f;
    return water;
}

float water_level_of(int2 pixel, float bed)
{
    float water = water_depth_of(pixel, bed);
    return water > 0.0f ? scene_position(pixel, water).y : -1.0e30f;
}

// Where a ray from o under water at level, leaving the surface along d, meets the surface: its start in place of o. Light
// bends as it enters the water, toward the normal of the wave it enters through, so under it the ray climbs along the light
// refracted at that wave (Snell's law turned around) and enters the air where it meets the level: a deck's shadow lies
// closer under the deck, and the bed sees the whole sky through a cone 49 degrees wide. The waves bend each ray a little
// differently, so a shadow's edge on a bed meters down blurs by the depth times their spread, as under real waves: the
// wave a ray leaves through has a slope drawn from the sequence's point (seed, salt, index), normal with variance
// mean_square / 2 along each of x and z, as wind waves' slopes are (Cox and Munk); mean_square 0 is a flat surface.
// trace.hlsli tests the climb to it for what stands in the water. Above the water, or for a ray not climbing, o.
float3 water_entry_of(float3 o, float3 d, float level, float mean_square, uint seed, uint salt, uint index)
{
    if (!(d.y > 0.0f) || !(o.y < level))
        return o;
    float2 u = sequence_point_of(seed, salt, index);
    float2 slope = sqrt(-mean_square * log(max(u.x, 1.0e-7f))) * float2(cos(6.2831853f * u.y), sin(6.2831853f * u.y));
    float3 n = normalize(float3(-slope.x, 1.0f, -slope.y));
    // The light down into the water along -d, refracted at n; the ray climbs back up it.
    float c1 = dot(n, d), eta = 1.0f / kWaterIor;
    float3 climb = eta * d + (sqrt(max(1.0f - eta * eta * (1.0f - c1 * c1), 0.0f)) - eta * c1) * n;
    if (!(climb.y > 0.05f))
        return o;
    return o + climb * ((level - o.y) / climb.y);
}

struct Neighbor
{
    float3 p;
    uint valid;
};

Neighbor neighbor_at(int2 q)
{
    Neighbor n;
    n.p = float3(0.0f, 0.0f, 0.0f);
    n.valid = 0u;
    if (q.x < 0 || q.y < 0 || q.x >= int(trace_render.x) || q.y >= int(trace_render.y))
        return n;
    float d = load_depth(q);
    if (!(d > 0.0f))
        return n;
    n.p = scene_position(q, d);
    n.valid = 1u;
    return n;
}

// The edge from p along one axis, to the nearer of its two neighbors with depth, so a silhouette does not tilt it.
float4 edge_of(float3 p, Neighbor after, Neighbor before)
{
    float la = after.valid != 0u ? length(after.p - p) : kMiss;
    float lb = before.valid != 0u ? length(p - before.p) : kMiss;
    if (after.valid == 0u && before.valid == 0u)
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    float3 e = la <= lb ? after.p - p : p - before.p;
    return float4(e.x, e.y, e.z, 1.0f);
}

// The surface's own normal from the depth buffer, facing the camera; fallback where the neighbors cannot give one.
float3 geometric_normal(int2 pixel, float3 p, float3 eye, float3 fallback)
{
    float4 ex = edge_of(p, neighbor_at(int2(pixel.x + 1, pixel.y)), neighbor_at(int2(pixel.x - 1, pixel.y)));
    float4 ey = edge_of(p, neighbor_at(int2(pixel.x, pixel.y + 1)), neighbor_at(int2(pixel.x, pixel.y - 1)));
    float3 n = fallback;
    if (ex.w > 0.0f && ey.w > 0.0f)
    {
        float3 c = cross(float3(ex.x, ex.y, ex.z), float3(ey.x, ey.y, ey.z));
        float l = length(c);
        if (l > 1.0e-12f)
            n = c / l;
    }
    return dot(n, eye - p) < 0.0f ? -n : n;
}
#endif
