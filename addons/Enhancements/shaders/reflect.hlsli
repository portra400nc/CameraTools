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
static const uint kWaterReflectSalt = 0x1F83D9ABu;

// Materials whose G-buffer holds something else than F0 and smoothness (shaders/wetness_ps.hlsl): they keep the game's.
bool reflects_of(uint material)
{
    return !(material == 3u || material == 6u || material == 23u || material == 13u || material == 16u || material == 19u || material == 24u);
}

// Sample index of a pixel's lobe, mirrored above the surface where it leans past it. Over the physical water, the water's
// own reflection instead, from the surface, world 2 and its light's w 1 where it met something, 2 where it met the sky:
// the ray water_ps.hlsl mirrored off its waves and ripples, turned by a ripple too small to draw, a facet of the GGX lobe
// of the slope variance water_ps packed with it, as its glints take. A single ray drew the reflections as sharp-edged
// patches, liquid chrome, where real water smears them. A ray the facet tips under the next wave rises at least half as
// steeply as the view, as water_ps's does. The surface's Fresnel and the sky it shows are water_ps's.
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
    // One call of gather_ray_of for both, and one draw from the GGX lobe: vkd3d inlines each, and a second call took the
    // kernel from 2,031 instructions to 3,539.
    float3 o, d, view, n, ng;
    float a2;
    uint salt;
    float water = reflect_params.z > 0.5f ? water_depth_of(pixel, depth) : 0.0f;
    if (water > 0.0f)
    {
        r.world = 2u;
        float3 w = scene_position(pixel, water);
        float dist = length(w - eye);
        o = w + float3(0.0f, 0.02f + 1.0e-4f * dist, 0.0f);
        uint bits = load_water_mirror(pixel);
        d = mirror_direction_of(bits);
        view = (eye - w) / dist;
        n = normalize(view + d);
        ng = float3(0.0f, 1.0f, 0.0f);
        a2 = mirror_variance_of(bits);
        salt = kWaterReflectSalt;
    }
    else
    {
        if (!(reflect_params.y > 0.0f) || !is_world_stencil(s) || !(depth > 0.0f) || !reflects_of(load_material(pixel)))
            return r;
        r.world = 1u;
        float3 p = scene_position(pixel, depth);
        float dist = length(p - eye);
        view = (eye - p) / dist;
        float3 stored = load_normal(pixel);
        float stored_length = length(stored);
        ng = geometric_normal(pixel, p, eye, stored_length > 1.0e-6f ? stored / stored_length : view);
        n = stored_length > 1.0e-6f ? stored / stored_length : ng;
        float rough = reflect_roughness_of(load_smoothness(pixel), reflect_params.x);
        float a = max(rough * rough, 1.0e-3f);
        a2 = a * a;
        salt = kReflectSalt;
        o = p + ng * (0.02f + 1.0e-4f * dist);
        d = n * (2.0f * dot(view, n)) - view;
    }
    // A water sample's share of the pixel's light: the Fresnel of its facet, as much of it as the view sees, and the
    // next wave's Fresnel where it dips under. water_ps took one Fresnel at the pixel's mean normal for every facet, and
    // the samples' sky clamped up to the low horizon where they dipped, both from the GGX lobe's long tail: the low open
    // water mirrored 0.7 stops less than real waves (2026-12-09, tests/water_optics_reference.py).
    float weight = 1.0f;
    float nv = max(dot(view, n), 1.0e-4f);
    if (r.world == 2u)
        weight = water_fresnel_of(nv);
    if (a2 > 0.0f)
    {
        float2 u = sequence_point_of(seed, salt, index);
        // The waves' slopes under a pixel are Gaussian, Beckmann's facets of mean square slope a2; the world's GGX.
        float c = r.world == 2u ? rsqrt(1.0f - a2 * log(max(1.0f - u.x, 1.0e-7f))) : sqrt((1.0f - u.x) / (1.0f + (a2 - 1.0f) * u.x));
        float sine = sqrt(max(0.0f, 1.0f - c * c));
        float phi = 6.28318531f * u.y;
        Basis b = basis_of(n);
        float3 m = b.t * (sine * cos(phi)) + b.b * (sine * sin(phi)) + n * c;
        float vm = dot(view, m);
        if (r.world == 2u)
        {
            // Facets drawn by their area, D cos; the view sees each by its v.m over the pixel's v.n, less what the
            // facets before it mask (Smith's G1 for Beckmann).
            float a = nv / (sqrt(a2 * max(1.0f - nv * nv, 1.0e-8f)));
            float g1 = a < 1.6f ? (3.535f * a + 2.181f * a * a) / (1.0f + 2.276f * a + 2.577f * a * a) : 1.0f;
            weight = vm > 0.0f ? water_fresnel_of(vm) * g1 * vm / (nv * c) : 0.0f;
        }
        if (vm > 0.0f || r.world == 1u)
            d = m * (2.0f * vm) - view;
    }
    if (r.world == 2u)
    {
        float rise = 0.5f * max(view.y, 0.0f);
        if (d.y < rise)
        {
            weight *= water_fresnel_of(abs(d.y) / max(length(d), 1.0e-6f));
            d.y = max(-d.y, rise);
        }
    }
    else
    {
        float below = dot(d, ng);
        if (below < 0.0f)
            d = d - ng * (2.0f * below);
    }
    d = normalize(d);
    // The hybrid's hits show the faces' pictures, as its screen does. The physical method's are lit as its screen's surfaces
    // are, by the sun, the lamps and the gather's bounces after them: the pictures hold the game's light, and a bridge
    // the trace shaded stood in the water as the game lit it, its posts' reflections as bright as the open water's
    // (2026-12-07). Their rays meet the physical water as the gather's do: without it, a boat's hull, which the
    // water's reflection shows from below, took its bounce from the sand bed under the water, sunlit and unabsorbed, and
    // stood in the water orange where the screen showed it gray-teal (2026-12-10).
    bool pictures = gather_counts.z == kGatherHybrid;
    GatherData g = gather_ray_of(r, o, d, eye, seed, index, float2(reflect_params.y, gather_sun.w), pictures ? 1u : max(gather_counts.y, 1u) + 1u, 1.0f,
        pictures ? 1.0f : gather_ambient[2].w, trace_counts.z | (asfloat(gather_counts.w) > 0.0f ? kWaterClass : 0u), lane, pictures, false, 0.0f);
    g.light = float4(g.light.x * weight, g.light.y * weight, g.light.z * weight, g.light.w);
    return g;
}

// A pixel's sum with sample r added, as reflect_common.hlsli keeps it.
float4 reflect_add_of(float4 sum, GatherData r)
{
    if (r.world != 2u)
        return sum + float4(r.light.x, r.light.y, r.light.z, 1.0f);
    // The water's samples keep the sky they met too, the trace's sky map along their own way. Lit by water_ps's sky
    // along the pixel's one mirrored ray, the rays that passed beside a post or under a hull brought the bright sky
    // low behind it, and the water there mirrored 1.1 stops more than Cycles (2026-12-09).
    float count = reflect_count_of(sum.w) + 1.0f, hits = reflect_hits_of(sum.w);
    return float4(sum.x + r.light.x, sum.y + r.light.y, sum.z + r.light.z, -(1.0f + count + kWaterHitStride * (hits + 1.0f)));
}

#endif
