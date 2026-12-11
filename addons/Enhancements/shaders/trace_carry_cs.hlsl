// An anchored move's carry, before its reprojection: the view before's pixels its anchor did not see, as the move before
// listed them (trace_reproject_cs.hlsl), keep their sums, traced or filled, in the carried list's slots, so the move can
// overwrite every pixel's and still fill from them. Compiled with ENHANCEMENTS_CARRY_ANCHOR
// (trace_carry_anchor_cs.hlsl), it writes the anchor's own source map instead, which its first move reads as the view
// before: each world pixel the anchor traced is its own, and the rest are listed for that move's carry.

#include "trace_carry.hlsli"

cbuffer Reproject : register(b0)
{
    float4 to_rows[4];      // core/trace.h's ReprojectConstants
    float4 from_rows[4];
    float4 from_clip[4];
    float4 last_rows[4];
    float4 last_clip[4];
    float4 eye;
    uint4 render;
    uint4 lists;
};

#ifdef ENHANCEMENTS_CARRY_ANCHOR

StructuredBuffer<float4> history : register(t0);
Texture2D<float> depth : register(t1);
RWBuffer<uint> hole_list : register(u0);
RWBuffer<uint> hole_args : register(u1);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= render.x || id.y >= render.y)
        return;
    uint at = id.y * render.x + id.x;
    uint source = kSourceNone;
    if (depth.Load(int3(id.xy, 0)) > 0)
    {
        if (history[at].z > 0)
            source = at;
        else
        {
            uint slot;
            InterlockedAdd(hole_list[lists.x], 1u, slot);
            if (slot < lists.y)
            {
                hole_list[lists.x + 1u + slot] = id.x | (id.y << 16);
                source = kSourceCarried + slot;
                if (slot % kCarryGroup == 0u)
                    InterlockedAdd(hole_args[3], 1u);
            }
        }
    }
    hole_list[lists.w + at] = source;
}

#else

ByteAddressBuffer hole_list : register(t0);
StructuredBuffer<float4> history : register(t1);
StructuredBuffer<float4> hit : register(t2);
StructuredBuffer<float4> sky : register(t3);
StructuredBuffer<float4> lights : register(t4);
StructuredBuffer<float4> reflect : register(t5);
StructuredBuffer<float4> refract : register(t6);
RWStructuredBuffer<Carried> carried : register(u0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= min(hole_list.Load(lists.x * 4u), lists.y))
        return;
    uint p = hole_list.Load((lists.x + 1u + id.x) * 4u);
    uint at = (p >> 16) * render.x + (p & 0xFFFFu);
    Carried c;
    c.history = history[at];
    c.hit = hit[at];
    c.sky = sky[at];
    c.lights = lights[at];
    c.reflect = reflect[at];
    c.refract = refract[at];
    carried[id.x] = c;
}

#endif
