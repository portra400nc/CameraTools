// The physical sky over the sky's pixels (depth 0), sky_drawn.hlsli's, unless sky_dome_ps.hlsl drew it in place of the
// game's dome this frame; and over the scene's pixels the air between them and the viewer. Writes every pixel, because
// the result is copied over the game's HDR scene whole.
#include "common.hlsli"
#include "sky.hlsli"
#include "vegetation.hlsli"
#include "sky_drawn.hlsli"

Texture2D<float3> scene : register(t0);             // mirror of the game's HDR scene
Texture2D<float> depth : register(t2);              // mirror of the main depth, reversed Z
Texture2D<float> aerial_lit : register(t8);         // aerial_lit_ps.hlsl's share of lit air, half size, while sky_aerial_lit
Texture2D<uint> water_marks : register(t15);        // water_ps.hlsl's marks: the frame (top 8 bits) and depth (low 24) of the water

// The reversed depth of the water drawn over the pixel this frame, or 0. The game's water writes no depth, so the haze
// over a sea took the seabed's distance in the shallows and none past the seabed's end, a hard line between the two.
float water_depth_at(int2 pixel)
{
    if (water_stamp == 0)
        return 0;
    uint mark = water_marks.Load(int3(pixel, 0));
    return (mark >> 24) == water_stamp ? float(mark & 0xFFFFFF) / 16777215.0 : 0;
}

// A lit-air sample's weight falls to its floor at this difference between the meters to its ray's pixel and to this
// pixel's, relative to this pixel's, as light_shafts_ps.hlsl weighs its rays.
static const float kLitTolerance = 0.1;
static const float kLitWeightFloor = 1e-3;

// The share of the air in front of the pixel, meters away, that the sun reaches: aerial_lit_ps.hlsl's half-size rays,
// over a 4x4 window of them, one whole period of the pattern their steps are offset by, weighted toward rays whose pixel
// lies about as far. One ray alone drew the shafts in 2x2 blocks and steps.
float lit_air(int2 pixel, float meters)
{
    int2 half_size = (int2(render_size.xy) + 1) / 2;
    int2 corner = int2(floor((pixel + 0.5) * 0.5 - 0.5)) - 1;
    float sum = 0, total = 0;
    [unroll] for (int y = 0; y < 4; y++)
    {
        [unroll] for (int x = 0; x < 4; x++)
        {
            int2 q = clamp(corner + int2(x, y), 0, half_size - 1);
            // The full-size pixel the ray looked through, as aerial_lit_ps.hlsl picks it.
            int2 source = min(q * 2 + int2(q.y & 1, q.x & 1), int2(render_size.xy) - 1);
            float d = depth.Load(int3(source, 0));
            float source_meters = d > 0 ? length(view_position((source + 0.5) * render_size.zw, d)) : 1e30;
            float weight = kLitWeightFloor + saturate(1 - abs(source_meters - meters) / (meters * kLitTolerance));
            sum += aerial_lit.Load(int3(q, 0)) * weight;
            total += weight;
        }
    }
    return sum / total;
}

// Aerial perspective: the scene point's light through the air between, sky_aerial times as far as it is (sky.hlsli's
// aerial_light).
float3 aerial(float3 color, float meters, float3 view, float lit)
{
    float3 through;
    float3 inscatter = aerial_light(meters * 0.001 * sky_aerial, view, lit, through);
    return color * through + inscatter;
}

float3 main(float4 position : SV_Position) : SV_Target0
{
    int2 pixel = int2(position.xy);
    float3 color = scene.Load(int3(pixel, 0));
    float scene_depth = depth.Load(int3(pixel, 0));
    // Over water, the haze to its surface: nearer than the seabed under it, and over the deep sea, where the depth holds
    // only the sky, there.
    float water_depth = water_depth_at(pixel);
    bool over_water = water_depth > scene_depth;
    if (over_water)
        scene_depth = water_depth;
    if (scene_depth > 0)
    {
        float3 at = view_position(position.xy * render_size.zw, scene_depth);
        if (!over_water)
            color = night_vegetation(color, pixel, at);
        if (sky_aerial <= 0)
            return color;
        float3 toward = normalize(mul(normalize(at), (float3x3)world_to_view));
        float lit = sky_aerial_lit > 0.5 ? lit_air(pixel, length(at)) : 1;
        return min(aerial(color, length(at), toward, lit), kMostLight);
    }
    // Drawn in place of the game's dome this frame, under what the game drew over it since.
    if (sky_dome > 0.5)
        return color;
    return drawn_sky(position.xy);
}
