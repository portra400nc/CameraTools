// A traced shot's reflections: one ray a sample from the GGX lobe of a world pixel, lit as the gather's rays are, whose mean
// replaces the probes the game's combine pass reads. The includer defines what gather.hlsli asks for, and
//   float load_smoothness(int2 pixel), uint load_material(int2 pixel)  G-buffer rt4, and rt3's id without its top two bits
//   uint load_water_mirror(int2 pixel)   water_ps.hlsl's mirrored ray over the pixel, where its water mark is the frame's
//   float4 reflect_params   x: what scales roughness, y: how much brighter light sources get, 0 without the G-buffer's
//                           reflections, z: 1 to trace the physical water's reflections, w the rays a pixel takes a pass
#ifndef REFLECT_HLSLI
#define REFLECT_HLSLI
#include "reflect_common.hlsli"

static const uint kReflectSalt = 0x9B05688Cu;

// Materials whose G-buffer holds something else than F0 and smoothness (shaders/wetness_ps.hlsl): they keep the game's.
bool reflects_of(uint material)
{
    return !(material == 3u || material == 6u || material == 23u || material == 13u || material == 16u || material == 19u || material == 24u);
}

// Sample index of a pixel's lobe, mirrored above the surface where it leans past it. Over the physical water, the water's
// own reflection instead: the ray water_ps.hlsl mirrored off its waves and ripples, from the surface, world 2 and its
// light's w 1 where it met something, 2 where it met the sky. The surface's Fresnel and the sky it shows are water_ps's.
GatherData reflect_pixel_of(int2 pixel, uint index, uint lane)
{
    GatherData r;
    r.light = float4(0.0f, 0.0f, 0.0f, 0.0f);
    r.occlusion = 1.0f;
    r.world = 0u;
    r.guard = 0u;
    r.overflow = 0u;
    r.rays = 0u;
    r.lit = 0u;
    r.source = 0u;
    uint s = load_stencil(pixel);
    float depth = load_depth(pixel);
    float3 eye = XYZ(eye_position);
    uint seed = pixel_seed_of(pixel, trace_tiles.w);
    // One call of gather_ray_of for both: vkd3d inlines each, and a second took the kernel from 2,031 instructions to 3,539.
    float3 o, d;
    float water = reflect_params.z > 0.5f ? water_depth_of(pixel, depth) : 0.0f;
    if (water > 0.0f)
    {
        r.world = 2u;
        float3 w = scene_position(pixel, water);
        o = w + float3(0.0f, 0.02f + 1.0e-4f * length(w - eye), 0.0f);
        d = mirror_direction_of(load_water_mirror(pixel));
    }
    else
    {
        if (!(reflect_params.y > 0.0f) || !is_world_stencil(s) || !(depth > 0.0f) || !reflects_of(load_material(pixel)))
            return r;
        r.world = 1u;
        float3 p = scene_position(pixel, depth);
        float dist = length(p - eye);
        float3 view = (eye - p) / dist;
        float3 stored = load_normal(pixel);
        float stored_length = length(stored);
        float3 ng = geometric_normal(pixel, p, eye, stored_length > 1.0e-6f ? stored / stored_length : view);
        float3 n = stored_length > 1.0e-6f ? stored / stored_length : ng;
        float rough = reflect_roughness_of(load_smoothness(pixel), reflect_params.x);
        float a = max(rough * rough, 1.0e-3f);
        float2 u = sequence_point_of(seed, kReflectSalt, index);
        float c = sqrt((1.0f - u.x) / (1.0f + (a * a - 1.0f) * u.x));
        float sine = sqrt(max(0.0f, 1.0f - c * c));
        float phi = 6.28318531f * u.y;
        Basis b = basis_of(n);
        float3 m = b.t * (sine * cos(phi)) + b.b * (sine * sin(phi)) + n * c;
        d = m * (2.0f * dot(view, m)) - view;
        float below = dot(d, ng);
        if (below < 0.0f)
            d = d - ng * (2.0f * below);
        d = normalize(d);
        o = p + ng * (0.02f + 1.0e-4f * dist);
    }
    return gather_ray_of(r, o, d, eye, seed, index, float2(reflect_params.y, gather_sun.w), 1u, 1.0f, trace_counts.z, lane, true, false, 0.0f);
}

// A pixel's sum with sample r added, as reflect_common.hlsli keeps it.
float4 reflect_add_of(float4 sum, GatherData r)
{
    if (r.world != 2u)
        return sum + float4(r.light.x, r.light.y, r.light.z, 1.0f);
    float count = reflect_count_of(sum.w) + 1.0f + kWaterSamples;
    if (r.light.w > 1.5f)
        return float4(sum.x, sum.y, sum.z, -count);
    return float4(sum.x + r.light.x, sum.y + r.light.y, sum.z + r.light.z, count);
}

#endif
