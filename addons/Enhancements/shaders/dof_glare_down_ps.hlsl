// The glare's pyramid at half size, from the depth of field's chain's picture; its mips are generated after.
#include "dof.cbuffer.hlsli"

SamplerState linear_clamp : register(s1);
Texture2D<float3> scene : register(t0);     // the chain's picture before the glare

float3 dof_sample_scene(float2 at) { return scene.SampleLevel(linear_clamp, at / float2(dof_counts.yz), 0.0f); }

#define DOF_GLARE_DOWN
#include "dof.hlsli"

float4 main(float4 position : SV_Position) : SV_Target0
{
    return dof_glare_down(int2(position.xy));
}
