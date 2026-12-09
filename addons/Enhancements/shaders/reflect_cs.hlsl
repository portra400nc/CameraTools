// The trace pass's third kernel: a sample of each traced pixel's reflection (reflect.hlsli), or of the physical water's over
// it, over the gather's tiles, added to reflect_sum as reflect_common.hlsli keeps it: its light summed, and the samples, up
// to reflect_params.w times the gather's, as it runs that many times a pass. Each group adds its rays, guard stops and stack overflows to the gather's
// counters. Registers stay inside gpu.h's ranges: t0-t12, u0-u5, b0-b4.
#define ENHANCEMENTS_GATHER_WATER 0
#include "gather_bindings.hlsli"
#include "work_pixel.hlsli"

cbuffer Reflect : register(b4)
{
    float4 reflect_params;
};

Texture2D<float> smoothness : register(t9);     // mirror of G-buffer rt4
Texture2D<float> material : register(t10);      // mirror of G-buffer rt3
Texture2D<uint2> water_mirror : register(t12); // water_ps.hlsl's mirrored rays in .x, beside the water marks at t11
RWStructuredBuffer<float4> reflect_sum : register(u5);

float load_smoothness(int2 pixel) { return smoothness.Load(int3(pixel, 0)); }
uint load_water_mirror(int2 pixel) { return water_mirror.Load(int3(pixel, 0)).x; }
uint load_material(int2 pixel) { return uint(material.Load(int3(pixel, 0)) * 255.0f + 0.5f) & 0x3Fu; }

#include "reflect.hlsli"

groupshared uint group_counts[3];

[numthreads(8, 8, 1)]
void main(uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID, uint lane : SV_GroupIndex)
{
    if (lane < 3u)
        group_counts[lane] = 0u;
    GroupMemoryBarrierWithGroupSync();
    int2 pixel = work_pixel(group, thread, lane);
    if (pixel.x < int(trace_render.x) && pixel.y < int(trace_render.y))
    {
        uint at = uint(pixel.y) * trace_render.x + uint(pixel.x);
        float4 sum = reflect_sum[at];
        float count = reflect_count_of(sum.w);
        float cap = float(gather_counts.x) * reflect_params.w;
        if (count < (reflect_water_of(sum.w) ? min(cap, kWaterSampleCap) : cap))
        {
            GatherData r = reflect_pixel_of(pixel, uint(count), lane);
            if (r.world != 0u)
            {
                reflect_sum[at] = reflect_add_of(sum, r);
                InterlockedAdd(group_counts[0], r.rays);
                InterlockedAdd(group_counts[1], r.guard);
                InterlockedAdd(group_counts[2], r.overflow);
            }
        }
    }
    GroupMemoryBarrierWithGroupSync();
    if (lane < 3u && group_counts[lane] != 0u)
        InterlockedAdd(counters[kTraceCounterCount + lane], group_counts[lane]);
}
