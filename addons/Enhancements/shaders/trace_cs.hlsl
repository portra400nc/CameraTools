// The trace pass's kernel: one thread per pixel in 8x8 groups, 64 groups to a 64x64 tile, each group's tile from
// tile_list at trace_tiles.x + SV_GroupID.y, wrapping at trace_tiles.y. Each traced pixel adds one sample of each of
// its rays to its history (trace.hlsli), and each group adds its rays, guard stops, stack overflows and consistency
// checks, by stencil class and reason, into counters. A triangle with an alpha record counts only where its coverage mask
// (alpha_mask.hlsli) keeps the hit, when the caster classes ask for it. With each sun sample, each traced light gets a ray
// too, its visibility summed into light_history. Registers stay inside gpu.h's ranges: t0-t6 and t11, u0-u1 and u4, b0 and b3.

cbuffer Trace : register(b0)
{
    float4 clip_rows[4];
    float4 eye_position;
    float4 sun_cone;
    float4 trace_params;
    uint4 trace_counts;
    uint4 trace_tiles;
    uint4 trace_render;
    float4 trace_water;
};

cbuffer GatherLights : register(b3)
{
    float4 light_rows[16];      // core/trace.h's GatherLights: four rows a traced light
    uint4 light_info;           // x: the lights
};

ByteAddressBuffer nodes : register(t0);         // core/bvh.h's BvhNode, 64 bytes each
ByteAddressBuffer triangles : register(t1);     // core/bvh.h's BvhTriangle, 48 bytes each
Texture2D<float4> normals : register(t2);       // mirror of G-buffer rt0, world normal * 0.5 + 0.5
Texture2D<float> depth : register(t3);          // mirror of the main depth, reversed Z
Texture2D<uint2> stencil : register(t4);        // same mirror; stencil in .g
ByteAddressBuffer tile_list : register(t5);     // core/trace.h's tile_order, x | y << 16
ByteAddressBuffer alpha : register(t6);         // core/alpha_bake.h's mask buffer: each alpha triangle's record, and the masks
Texture2D<uint> water_marks : register(t11);    // water_ps.hlsl's marks of the frame before, which trace_counts.w stamps
RWStructuredBuffer<float4> history : register(u0);  // per pixel, row by row: occlusion sum, sun sum, their counts
RWStructuredBuffer<uint> counters : register(u1);   // core/trace.h's TraceCounter order
RWStructuredBuffer<float4> light_history : register(u4);    // per pixel: each traced light's visibility sum

groupshared uint stack_lds[64 * 24];

uint4 node_row(uint node, uint row) { return nodes.Load4(node * 64u + row * 16u); }
uint4 triangle_row(uint index, uint row) { return triangles.Load4(index * 48u + row * 16u); }
float load_depth(int2 pixel) { return depth.Load(int3(pixel, 0)); }
float3 load_normal(int2 pixel) { return normals.Load(int3(pixel, 0)).xyz * 2.0f - 1.0f; }
uint load_stencil(int2 pixel) { return stencil.Load(int3(pixel, 0)).g; }
uint load_water_mark(int2 pixel) { return water_marks.Load(int3(pixel, 0)); }
uint alpha_word(uint index) { return alpha.Load(index * 4u); }
uint4 alpha_row(uint index) { return alpha.Load4(index * 4u); }

#define LOOP [loop]
#define STACK_STORE(lane, slot, value) stack_lds[(lane) * 24u + (slot)] = (value)
#define STACK_LOAD(lane, slot) stack_lds[(lane) * 24u + (slot)]
#include "trace.hlsli"
#include "work_pixel.hlsli"

groupshared uint group_counts[kTraceCounterCount];

[numthreads(8, 8, 1)]
void main(uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID, uint lane : SV_GroupIndex)
{
    if (lane < kTraceCounterCount)
        group_counts[lane] = 0u;
    GroupMemoryBarrierWithGroupSync();
    int2 pixel = work_pixel(group, thread, lane);
    if (pixel.x < int(trace_render.x) && pixel.y < int(trace_render.y))
    {
        uint at = uint(pixel.y) * trace_render.x + uint(pixel.x);
        float4 lights = float4(0.0f, 0.0f, 0.0f, 0.0f);
        if (light_info.x > 0u)
            lights = light_history[at];
        PixelTraceData r = trace_pixel_of(pixel, history[at], lights, lane);
        if (r.world != 0u)
        {
            history[at] = r.history;
            if (light_info.x > 0u)
                light_history[at] = r.lights;
            InterlockedAdd(group_counts[0], r.rays);
            InterlockedAdd(group_counts[1], r.guard);
            InterlockedAdd(group_counts[2], r.overflow);
            InterlockedAdd(group_counts[3], r.tested);
            InterlockedAdd(group_counts[4], r.off);
            if (r.tested != 0u)
            {
                InterlockedAdd(group_counts[kGridCounters + r.grid_class * kGridSlots], 1u);
                if (r.off != 0u)
                    InterlockedAdd(group_counts[kGridCounters + r.grid_class * kGridSlots + r.grid_reason], 1u);
            }
        }
    }
    GroupMemoryBarrierWithGroupSync();
    if (lane < kTraceCounterCount && group_counts[lane] != 0u)
        InterlockedAdd(counters[lane], group_counts[lane]);
}
