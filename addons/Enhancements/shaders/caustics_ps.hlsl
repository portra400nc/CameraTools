// caustics_vs.hlsl's patches of light on the bed, added up: .x through the drawn surface, .y through flat water. A patch
// lands on the bed as a mesh, each corner at its own depth, so where the bed steps down away from the camera the cells
// across the step slant down behind the ledge in front, and the frame shows the ledge there: those parts of the patches
// are left out, or the ledge would take light twice, once from its own cells and once from the step's.
#include "common.hlsli"

Texture2D<float> game_depth : register(t0);         // a copy of the game's depth, which the water does not write: the bed

// How far behind the bed the frame shows a patch may lie and still be on it: a few centimeters, and the part of the
// depth by which a patch measured at its corners' mean depth can stand off a sloping bed.
static const float kOnBed = 0.05;
static const float kOnBedPerMeter = 0.15;

float2 main(float4 position : SV_Position, float light : LIGHT, float flat : FLAT, float3 at : AT, float depth_m : DEPTH) : SV_Target0
{
    int2 pixel = int2(position.xy);
    float bed = game_depth.Load(int3(pixel, 0));
    if (bed > 0 && length(at) > length(view_position((float2(pixel) + 0.5) * render_size.zw, bed)) + kOnBed + kOnBedPerMeter * depth_m)
        discard;
    return float2(light, flat);
}
