// The gather's last draw at the combine step: the diffuse irradiance on world pixels with samples, from the gather's
// averages (gather_average_ps.hlsl, through gather_filter_ps.hlsl's passes when the filter is on, and through its fit,
// gather_fit.hlsli, at the filter's highest), and the game's
// irradiance everywhere else, because the result is copied over the game's buffer whole. With W the sky's share, the
// pixel's own occlusion times the filtered sky's share over the filtered occlusion, so contact shadows keep their detail:
//   OCCLUSION:   level x game x lerp(1, own occlusion, ao_strength) + strength x B
//   VISIBILITY:  level x game x lerp(1, W, ao_strength) + strength x B
//   WEIGHTED:    as VISIBILITY, the share weighted by the sky's brightness
//   MAP:         level x K + strength x B
// While the pixels have under 16 samples the filter runs at least once and the own occlusion is the filtered one, as
// T1's apply draw blurs below 16. The shadow mask is apply_trace_ps.hlsl's, drawn before it.
#include "gather_fit.hlsli"
#include "gather.cbuffer.hlsli"

StructuredBuffer<float4> history : register(t0);    // the trace's: occlusion sum, sun sum, their counts
Texture2D<float4> bounce_in : register(t5);         // B, f
Texture2D<float4> sky_in : register(t6);            // K, occlusion
Texture2D<float3> irradiance : register(t7);        // mirror of the game's diffuse irradiance
Texture2D<uint> water_marks : register(t15);        // water_ps.hlsl's marks of the frame before, which gather_apply.z stamps

// Whether the pixel's surface lay under the physical water the frame before: its mark is that frame's and lies in front.
bool under_water(int2 pixel)
{
    uint stamp = uint(gather_apply.z);
    if (stamp == 0u)
        return false;
    uint mark = water_marks.Load(int3(pixel, 0));
    return (mark >> 24u) == stamp && float(mark & 0xFFFFFFu) * (1.0 / 16777215.0) > depth.Load(int3(pixel, 0));
}

float3 main(float4 position : SV_Position) : SV_Target0
{
    int2 pixel = int2(position.xy);
    float3 game = irradiance.Load(int3(pixel, 0));
    float4 h = history[uint(pixel.y) * trace_render.x + uint(pixel.x)];
    uint s = stencil.Load(int3(pixel, 0)).g;
    if (!is_world(s) || !(h.z > 0))
        return game;
    float4 bounce = bounce_in.Load(int3(pixel, 0));
    float4 sky = sky_in.Load(int3(pixel, 0));
    if (gather_modes.w != 0u)
    {
        float3 fitted_bounce, fitted_sky;
        float share_of_fit = fitted_light(pixel, fitted_bounce, fitted_sky);
        bounce.rgb = lerp(bounce.rgb, fitted_bounce, share_of_fit);
        sky.rgb = lerp(sky.rgb, fitted_sky, share_of_fit);
    }
    float level = trace_params.w;
    float strength = gather_apply.x;    // gather.strength up to 1: above, the gather brightened its hits
    float own = gather_modes.z != 0u ? sky.w : h.x / h.z;
    float3 lit = strength * bounce.rgb;
    // Trees' and bushes' leaves under Leaf shading, which lights them from this irradiance: the game's sky light by
    // their own traced occlusion, unfiltered, and the bounce. A canopy's leaves sit at about one depth and facing, so the
    // filtered sky light and share smoothed over their gaps the shade a leaf in front of another keeps.
    if (leaf_light > 0 && (s == 136 || s == 137))
        return game * (level * lerp(1, h.x / h.z, trace_params.y)) + lit;
    if (gather_modes.x == kSkyMap)
        return level * sky.rgb + lit;
    // Under the water the sky's share is the light its rays brought against the open sky's on the normal, channel by
    // channel: what came through Snell's window, by Fresnel's transmission and the n^2 the radiance gains under the
    // surface, less what the water absorbed on the way and what stands in it (gather.hlsli). The share of rays that met
    // the sky counted those the surface reflected back down as blocked and lost the water's color, and the bed came out
    // darker than with no gather. Without the sky map's harmonics there is no open sky to measure against.
    if (under_water(pixel))
    {
        float3 open = sky_light(normalize(normals.Load(int3(pixel, 0)).xyz * 2 - 1));
        if (min(open.x, min(open.y, open.z)) > 1e-4)
            return game * (level * (sky.rgb / open)) + lit;
    }
    float share = gather_modes.x == kSkyOcclusion ? own : own * bounce.w / max(sky.w, 1e-3);
    return game * (level * lerp(1, share, trace_params.y)) + lit;
}
