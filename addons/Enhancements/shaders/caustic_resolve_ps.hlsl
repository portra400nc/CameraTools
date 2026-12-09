// The caustics' last step (caustics.hlsli): one tile's light at the pixels whose entry point it owns, at their level of
// detail, added with its weight into the frame-sized texture: .x the light times the weight, .y the weight, so the
// pixels both a tile and its neighbor own take their mean. Each map texel is a point of the landed light; the pixel
// reads the mip whose texels are as wide as its footprint and the sun's disc spread it, so a line thinner than the pixel
// adds its share of the pixel's light instead of all or nothing.
#include "common.hlsli"
#include "sky_camera.hlsli"
#include "water_surface.hlsli"
#include "caustics.hlsli"

Texture2D<float> depth : register(t0);      // the frame's depth, reversed Z
Texture2D<uint> water_marks : register(t1); // water_ps.hlsl's marks
Texture2D<float4> map : register(t2);       // caustics_vs.hlsl's light at the tile's set's four depths, with mips

float2 main(float4 position : SV_Position) : SV_Target0
{
    CausticPixel p;
    if (!caustic_pixel(depth, water_marks, int2(position.xy), p) || p.set != uint(water_caustic_set.x))
        discard;
    uint level = uint(water_caustic_tile.w);
    float weight = level == p.level ? 1 - p.upper : level == p.level + 1 ? p.upper : 0;
    float side = water_caustic_area.z * water_caustic_area.w;
    float owned = caustic_owned_side(level);
    float2 own_corner = water_caustic_area.xy + float(kCausticMargin) * water_caustic_area.z;
    float2 inside = (p.entry - own_corner) / owned;
    if (!(weight > 0) || any(inside < -kCausticOverlap) || any(inside > 1 + kCausticOverlap))
        discard;
    float texel = water_caustic_area.z * 0.5;
    float lod = log2(max(p.blur_m / texel, 1));
    float4 layers = map.SampleLevel(linear_clamp, (p.entry - water_caustic_area.xy) / side, lod);
    float4 depths = kCausticDepths[p.set];
    float d = p.depth_m;
    float light = d < depths.x ? lerp(1, layers.x, saturate(d / depths.x))
        : d < depths.y ? lerp(layers.x, layers.y, (d - depths.x) / (depths.y - depths.x))
        : d < depths.z ? lerp(layers.y, layers.z, (d - depths.y) / (depths.z - depths.y))
        : d < depths.w ? lerp(layers.z, layers.w, (d - depths.z) / (depths.w - depths.z)) : layers.w;
    return float2(light * weight, weight);
}
