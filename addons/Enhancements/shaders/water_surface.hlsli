// The physical water's surface, which water_ps.hlsl draws and caustics.hlsli sends the sunlight through to the bed: one
// surface for the waves, their glints and reflections, the bed seen through them and the caustics they focus. Needs
// common.hlsli's constants and sky_camera.hlsli.
#ifndef WATER_SURFACE_HLSLI
#define WATER_SURFACE_HLSLI

static const float kWaterIor = 1.333;

// The world point of a view space point on the water, in which the waves stand still as the camera moves. The turn
// between view and world is the dome's (sky_camera.hlsli), as the sky's and the clouds' is: the pushed camera's lags, so
// the waves' up and the mirrored sky swung against the sky as the camera turned or a lens sample shifted it.
float3 water_world_of(float3 at)
{
    float3x3 to_view = (float3x3)world_to_view;
    float3 eye_offset = float3(world_to_view[0].w, world_to_view[1].w, world_to_view[2].w);
    return sky_world_from_view(at) - mul(transpose(to_view), eye_offset);
}

// The meters a pixel's step covers on a level surface at view space point at, seen along v_world: across the view, and
// longer along it as the view lowers, whichever is longer.
float water_footprint(float3 at, float3 v_world)
{
    return length(at) / max(projection_scale, 1) / max(abs(v_world.y), 0.15);
}

// The waves (waves_cs.hlsli): each tile's slopes in world x and z, their squares' sum and its height, remade every frame
// for the water's clock, with mip levels. Unbound, the water is flat.
Texture2D<float4> wave_slopes0 : register(t30);
Texture2D<float4> wave_slopes1 : register(t31);
Texture2D<float4> wave_slopes2 : register(t32);
SamplerState wave_sampler : register(s4);   // anisotropic, wrapping
// As core/waves.h's: each tile's side at Wave size 100%, in meters.
static const float kWaveTileSides[3] = { 61.7, 7.93, 1.03 };
// The wavenumber of the centimeter ripples whose curvature sets how many sparkles the glints break into, per meter.
static const float kRippleWavenumber = 6.2831853 / 0.01;

// The surface's height over its level at world (x, z), in meters, as the patch of it a pixel covers shows it.
float surface_height(float2 p, float2 dx, float2 dy)
{
    float h = 0;
    [unroll] for (uint i = 0; i < 3; i++)
    {
        float side = kWaveTileSides[i] * water_size;
        float2 uv = p / side, du = dx / side, dv = dy / side;
        h += i == 0 ? wave_slopes0.SampleGrad(wave_sampler, uv, du, dv).w
            : i == 1 ? wave_slopes1.SampleGrad(wave_sampler, uv, du, dv).w : wave_slopes2.SampleGrad(wave_sampler, uv, du, dv).w;
    }
    return h;
}

// Where a view ray down to the level at world point at first meets the waves, from the eye at world point eye: marched
// from where it passes the crests' height (water_wave_shape.x) to where it passes as far under the level, over the
// heights a pixel's patch shows, then the last step's crossing taken between its ends. The eye sees the faces the waves
// turn toward it, and the crests hide the backs; read at the level, every slope was seen as often, and the low water
// mirrored a tenth to a third more than real waves do (2026-12-09, tests/water_optics_reference.py).
float2 surface_seen(float3 at, float3 eye, float2 dx, float2 dy)
{
    float crest = water_wave_shape.x;
    float3 d = at - eye;
    float range = length(d);
    d /= max(range, 1e-6);
    if (!(crest > 0) || d.y > -1e-3)
        return at.xz;
    // Along the ray from the level point: s < 0 toward the eye.
    float first = max(crest / d.y, 0.02 - range), last = min(-crest / d.y, 50);
    const uint kSteps = 24;
    float step = (last - first) / kSteps;
    float before = first, above = crest;
    [loop] for (uint i = 1; i <= kSteps; i++)
    {
        float s = first + step * i;
        float3 p = at + d * s;
        float gap = p.y - at.y - surface_height(p.xz, dx, dy);
        if (gap < 0)
        {
            float t = above / max(above - gap, 1e-6);
            return (at + d * lerp(before, s, t)).xz;
        }
        before = s;
        above = gap;
    }
    return at.xz;
}

// The surface's slope at world (x, z) as the patch of it a pixel covers shows it: each tile read over the patch the
// world steps dx and dy span, so the waves shorter than the patch average out. The slope variance they carried, which the
// tiles' squares keep, and that of the waves too short for any tile, is hidden, for the glints' and the traced
// reflections' roughness; curved is the variance of its curvature, which sets how many sparkles the glints break into.
float2 surface_slope(float2 p, float2 dx, float2 dy, out float hidden, out float curved)
{
    float2 slope = 0;
    float spread = 0;
    [unroll] for (uint i = 0; i < 3; i++)
    {
        float side = kWaveTileSides[i] * water_size;
        float2 uv = p / side, du = dx / side, dv = dy / side;
        float4 t = i == 0 ? wave_slopes0.SampleGrad(wave_sampler, uv, du, dv)
            : i == 1 ? wave_slopes1.SampleGrad(wave_sampler, uv, du, dv) : wave_slopes2.SampleGrad(wave_sampler, uv, du, dv);
        slope += t.xy;
        spread += max(t.z - dot(t.xy, t.xy), 0);
    }
    hidden = water_wave_hidden + spread;
    float patch_k = 3.1415927 / max(max(length(dx), length(dy)), 1e-4);
    curved = water_wave_hidden * kRippleWavenumber * kRippleWavenumber + spread * min(patch_k * patch_k, kRippleWavenumber * kRippleWavenumber);
    return slope;
}

#endif
