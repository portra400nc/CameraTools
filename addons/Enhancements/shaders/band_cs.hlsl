// The seabed below the frame's bottom edge, for the light through the water (refract_cs.hlsl): the view bent at the
// surface meets the bed nearer the camera than the straight view, and at the bottom of a frame looking down into water
// that bed lies past the frame, where it holds no light. A band of rows under the frame, as the camera would see them
// were the frame taller, takes the frame's depth and water marks by tracing the scene: each pixel's ray meets the water's
// triangles, then the bed under them. The caustics (caustics.hlsli) light the band's beds as the frame's.
//   band_depth   the bed's reversed depth, 0 where the ray meets no bed under water
//   band_marks   the water's reversed depth in the low 24 bits, as water_ps.hlsl marks it, 255 in the top 8
// Registers stay inside gpu.h's ranges: t0-t12, u0-u5, b0-b4.
#define ENHANCEMENTS_GATHER_WATER 0
#include "gather_bindings.hlsli"
#include "band.hlsli"

cbuffer Reflect : register(b4)
{
    float4 reflect_params;
    float4 scene_to_clip[4];
};

RWTexture2D<float> band_depth : register(u4);
RWTexture2D<uint> band_marks : register(u5);

float reversed_depth_of(float3 q)
{
    float4 c = float4(q, 1.0f);
    return dot(scene_to_clip[2], c) / dot(scene_to_clip[3], c);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID, uint lane : SV_GroupIndex)
{
    uint2 size = uint2(trace_render.x, (trace_render.y + 2u) / 3u);
    if (id.x >= size.x || id.y >= size.y)
        return;
    float3 eye = XYZ(eye_position);
    float3 d = normalize(band_position(int2(id.xy), 0.5f) - eye);
    // The water first, then the bed under it: one traversal in a loop, as gather.hlsli keeps one.
    float3 o = eye;
    float water = 0.0f, bed = 0.0f;
    uint mask = trace_counts.z | kWaterClass;
    LOOP for (uint step = 0u; step < 2u; step++)
    {
        BvhHit h = trace_bvh(o, d, kSunReach, false, mask, lane);
        if (h.prim == kNoHit)
            break;
        float3 q = o + d * h.t;
        bool wet = ((triangle_row(h.prim, 0u).w >> 24) & 15u) == kWaterClassIndex;
        if (step == 0u)
        {
            // Something standing above the water hides the bed there, as a hull in the frame does.
            if (!wet)
                break;
            water = reversed_depth_of(q);
            o = q + d * 0.01f;
            mask = trace_counts.z & ~kWaterClass;
        }
        else
            bed = reversed_depth_of(q);
    }
    bool seen = water > 0.0f && bed > 0.0f && bed < water;
    band_depth[id.xy] = seen ? bed : 0.0f;
    band_marks[id.xy] = seen ? (255u << 24) | uint(saturate(water) * 16777215.0f) : 0u;
}
