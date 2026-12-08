// A level of the glare's pyramid from the level below it, which the view holds alone; the half size's comes from
// dof_glare_down_ps.hlsl.
#include "dof.cbuffer.hlsli"

SamplerState linear_clamp : register(s1);
Texture2D<float4> below : register(t0);     // the level below

float3 dof_sample_scene(float2 at)
{
    uint width, height;
    below.GetDimensions(width, height);
    return below.SampleLevel(linear_clamp, at / float2(float(width), float(height)), 0.0f).rgb;
}

#define DOF_GLARE_DOWN
#include "dof.hlsli"

float4 main(float4 position : SV_Position) : SV_Target0
{
    return dof_glare_down(int2(position.xy));
}
