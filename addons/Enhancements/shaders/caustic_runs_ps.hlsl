// The caustics' first step (caustics.hlsli): at each grid point of a tile, which way the light goes on through the drawn
// surface, as its sideways run per meter down in world x and z, and the point's place in the tile in meters. The ripples
// the grid is too coarse to follow, under three to six of its steps, are left out: followed every cell or two, they focus
// into noise.
#include "common.hlsli"
#include "sky_camera.hlsli"
#include "water_surface.hlsli"
#include "caustics.hlsli"

float4 main(float4 position : SV_Position) : SV_Target0
{
    float cell = water_caustic_area.z;
    float2 from_corner = floor(position.xy) * cell;
    float2 p = water_caustic_area.xy + from_corner;
    WaveField field = wave_field(p);
    float hidden;
    float curved;
    // ripple_slope fades a train out below six footprints times water_grid_pixels: here, below three to six steps.
    float2 slope = surface_slope(p, cell, cell / (2 * water_grid_pixels()), 0, field, false, hidden, curved);
    float3 through = refract(-caustic_light_direction(), normalize(float3(-slope.x, 1, -slope.y)), 1 / kWaterIor);
    return float4(through.xz / max(-through.y, 0.05), from_corner);
}
