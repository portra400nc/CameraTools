// The lens glare and the diffusion filter at full size, last in the depth of field's chain, or alone while the rest of
// it is off.
#include "dof.cbuffer.hlsli"

SamplerState linear_clamp : register(s1);
Texture2D<float3> scene : register(t0);     // the chain's picture before the glare
Texture2D<float4> glare : register(t1);     // dof_glare_down_ps.hlsl's, with mips

float3 dof_load_scene(int2 p) { return scene.Load(int3(clamp(p, int2(0, 0), int2(dof_counts.yz) - 1), 0)); }
float3 dof_sample_glare(float2 uv, float lod) { return glare.SampleLevel(linear_clamp, uv, lod).rgb; }

#define DOF_GLARE
#include "dof.hlsli"

float3 main(float4 position : SV_Position) : SV_Target0
{
    return dof_glare_composite(int2(position.xy));
}
