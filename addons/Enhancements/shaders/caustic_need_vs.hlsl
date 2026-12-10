// The tiles the frame's pixels need of the caustics (caustics.hlsli): a point a pixel and an instance, drawn into the
// need map, a row of kCausticWindow texels for each row of tiles of each level's window, levels one under the other, and
// each depth set's levels under the last's. An
// instance is one of the pixel's two levels and one corner of a square around its entry point, as wide as the tiles'
// overlap, so a tile whose overlap holds the entry point is listed too.
#include "common.hlsli"
#include "sky_camera.hlsli"
#include "water_surface.hlsli"
#include "caustics.hlsli"

Texture2D<float> depth : register(t0);      // the frame's depth, reversed Z
Texture2D<uint> water_marks : register(t1); // water_ps.hlsl's marks

float4 main(uint vertex : SV_VertexID, uint instance : SV_InstanceID) : SV_Position
{
    const float4 nowhere = float4(2, 2, 0, 1);
    uint width = uint(render_size.x);
    int2 pixel = int2(vertex % width, vertex / width);
    CausticPixel p;
    if (!caustic_pixel(depth, water_marks, pixel, p))
        return nowhere;
    bool upper = instance >= 4;
    if (upper && !(p.upper > 0))
        return nowhere;
    uint level = p.level + (upper ? 1 : 0);
    float reach = kCausticOverlap * caustic_owned_side(level);
    float2 corner = float2(instance & 1 ? reach : -reach, instance & 2 ? reach : -reach);
    int2 tile = caustic_tile_of(p.entry + corner, level);
    if (any(tile < 0) || any(tile >= int(kCausticWindow)))
        return nowhere;
    float2 at = (float2(tile.x, tile.y + int((p.set * kCausticLevels + level) * kCausticWindow)) + 0.5)
        / float2(kCausticWindow, kCausticWindow * kCausticLevels * kCausticSets);
    return float4(at.x * 2 - 1, 1 - at.y * 2, 0, 1);
}
