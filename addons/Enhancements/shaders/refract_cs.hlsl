// The trace pass's fourth kernel, a traced shot's light through the physical water: a sample of each water pixel's way in.
// The view ray enters through a facet of the waves under the pixel, drawn from the same Beckmann lobe as the reflection
// kernel's mirrored rays (reflect.hlsli), bends by Snell's law and goes on through the scene to the bed it meets. Its light
// is the bed's there as water_ps.hlsl relit it under the water, read from the frame's pixel that shows that point, through
// the water on the way, times the facet's Fresnel transmission and 1 / n^2: radiance leaving the water spreads into the
// wider cone above it. water_ps bent one ray a pixel at the waves' mean slope through the frame, which drew the bed's
// shadows' and caustics' edges sharp and wobbled them less than the waves do (2026-12-09, against Cycles). A sample whose
// bed the frame does not show, under a hull or behind a rock, counts without light: water_ps fills its share with its own
// bent ray. Registers stay inside gpu.h's ranges: t0-t12, u0-u5, b0-b4.
#define ENHANCEMENTS_GATHER_WATER 0
#include "gather_bindings.hlsli"
#include "work_pixel.hlsli"
#include "refract_common.hlsli"

cbuffer Reflect : register(b4)
{
    float4 reflect_params;  // w: the rays a pixel takes a pass
    float4 scene_to_clip[4];  // the inverse of clip_rows
};

Texture2D<uint2> water_mirror : register(t12);  // water_ps.hlsl's mirrored ray and its bed's light
RWStructuredBuffer<float4> refract_sum : register(u5);

static const uint kRefractSalt = 0x5BE0CD19u;
// How far the bent ray goes: as far as water_ps.hlsl draws the bed (its kBentReach).
static const float kRefractReach = 60.0f;

groupshared uint group_counts[3];

float4 refract_sample_of(int2 pixel, uint index, uint lane, inout uint3 counts)
{
    float depth = load_depth(pixel);
    float water = water_depth_of(pixel, depth);
    float3 eye = XYZ(eye_position);
    float3 w = scene_position(pixel, water);
    float dist = length(w - eye);
    float3 view = (eye - w) / dist;
    uint bits = water_mirror.Load(int3(pixel, 0)).x;
    float3 n = normalize(view + mirror_direction_of(bits));
    float a2 = mirror_variance_of(bits);
    float nv = max(dot(view, n), 1.0e-4f);
    float3 m = n;
    float c = 1.0f, g1 = 1.0f;
    if (a2 > 0.0f)
    {
        float2 u = sequence_point_of(pixel_seed_of(pixel, trace_tiles.w), kRefractSalt, index);
        c = rsqrt(1.0f - a2 * log(max(1.0f - u.x, 1.0e-7f)));
        float sine = sqrt(max(0.0f, 1.0f - c * c));
        float phi = 6.28318531f * u.y;
        Basis b = basis_of(n);
        m = b.t * (sine * cos(phi)) + b.b * (sine * sin(phi)) + n * c;
        float a = nv / sqrt(a2 * max(1.0f - nv * nv, 1.0e-8f));
        g1 = a < 1.6f ? (3.535f * a + 2.181f * a * a) / (1.0f + 2.276f * a + 2.577f * a * a) : 1.0f;
    }
    float vm = dot(view, m);
    float3 t = refract(-view, m, 1.0f / kWaterIor);
    // A facet turned from the view, or one whose bent ray climbs into the next wave: the sample brings nothing.
    if (!(vm > 0.0f) || !(t.y < -1.0e-3f))
        return float4(0.0f, 0.0f, 0.0f, 1.0f);
    float weight = (1.0f - water_fresnel_of(vm)) * g1 * vm / (nv * c) / (kWaterIor * kWaterIor);
    float3 o = w + t * (0.005f + 1.0e-5f * dist);
    BvhHit h = trace_bvh(o, t, kRefractReach, false, trace_counts.z & ~kWaterClass, lane);
    counts += uint3(1u, h.guard, h.overflow);
    // Into deep water the bed is past what the water lets through.
    if (h.prim == kNoHit)
        return float4(0.0f, 0.0f, 0.0f, 1.0f);
    float3 q = o + t * h.t;
    float4 clip = float4(dot(scene_to_clip[0], float4(q, 1.0f)), dot(scene_to_clip[1], float4(q, 1.0f)),
        dot(scene_to_clip[2], float4(q, 1.0f)), dot(scene_to_clip[3], float4(q, 1.0f)));
    if (!(clip.w > 0.0f))
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    float2 ndc = clip.xy / clip.w;
    float v = 0.5f - 0.5f * ndc.y;
    if (trace_render.z != 0u)
        v = 1.0f - v;
    float2 at = float2((0.5f * ndc.x + 0.5f) * float(trace_render.x), v * float(trace_render.y));
    if (any(at < 0.0f) || !(at.x < float(trace_render.x)) || !(at.y < float(trace_render.y)))
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    int2 seen = int2(at);
    float seen_depth = load_depth(seen);
    // The frame's point there must be the hit, as face_light_of takes a face's, and under water this frame.
    if (!(seen_depth > 0.0f) || length(scene_position(seen, seen_depth) - q) > 0.05f + 0.02f * length(q - eye) || !(water_depth_of(seen, seen_depth) > 0.0f))
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    uint bed = water_mirror.Load(int3(seen, 0)).y;
    if (bed == 0u)
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    return float4(bed_light_of(bed) * water_through_of(water_absorb_of(), h.t) * weight, 1.0f);
}

[numthreads(8, 8, 1)]
void main(uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID, uint lane : SV_GroupIndex)
{
    if (lane < 3u)
        group_counts[lane] = 0u;
    GroupMemoryBarrierWithGroupSync();
    int2 pixel = work_pixel(group, thread, lane);
    uint3 counts = uint3(0u, 0u, 0u);
    // A pixel water_ps wrote no bed's light for, the first frames of a shot or water whose bed the frame does not draw,
    // takes no samples: counted unseen, the first frames' took 13% of a shot's from the beds it could see.
    if (pixel.x < int(trace_render.x) && pixel.y < int(trace_render.y) && water_depth_of(pixel, load_depth(pixel)) > 0.0f
        && water_mirror.Load(int3(pixel, 0)).y != 0u)
    {
        uint at = uint(pixel.y) * trace_render.x + uint(pixel.x);
        float4 sum = refract_sum[at];
        float count = refract_count_of(sum.w);
        if (count < min(float(gather_counts.x) * reflect_params.w, kWaterSampleCap))
        {
            float4 s = refract_sample_of(pixel, uint(count), lane, counts);
            refract_sum[at] = float4(sum.x + s.x, sum.y + s.y, sum.z + s.z, sum.w + 1.0f + kWaterHitStride * s.w);
        }
    }
    if (counts.x != 0u)
    {
        InterlockedAdd(group_counts[0], counts.x);
        InterlockedAdd(group_counts[1], counts.y);
        InterlockedAdd(group_counts[2], counts.z);
    }
    GroupMemoryBarrierWithGroupSync();
    if (lane < 3u && group_counts[lane] != 0u)
        InterlockedAdd(counters[kTraceCounterCount + lane], group_counts[lane]);
}
