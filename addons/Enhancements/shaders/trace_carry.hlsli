// An anchored move's carried samples (trace_reproject_cs.hlsl): a pixel the anchor did not see keeps its sums here for the
// next move, which reads every other pixel of the view before from the anchor's copy. A source map word below
// kSourceCarried is the anchor's pixel; from it up, a slot here; kSourceNone, nothing, as the sky has.
#ifndef TRACE_CARRY_HLSLI
#define TRACE_CARRY_HLSLI

struct Carried
{
    float4 history;
    float4 hit;
    float4 sky;
    float4 lights;
    float4 reflect;
    float4 refract;
};

static const uint kSourceCarried = 0x80000000u;
static const uint kSourceNone = 0xFFFFFFFFu;
static const uint kCarryGroup = 64u;

#endif
