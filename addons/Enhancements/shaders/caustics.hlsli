// The caustics' map: the light the drawn surface (water_surface.hlsli) focuses onto a level bed at four depths, over a
// square of the world around the camera. caustic_runs_ps.hlsl refracts the light at a grid of world points,
// caustics_vs.hlsl lands each grid cell's two triangles at each depth, and water_ps.hlsl reads the map at the point
// where the light reaching a bed point entered flat water, between the two depths around the bed's. The map is laid
// out by where light enters, so through flat water it is 1 everywhere. It depends on nothing the frame shows: not the
// bed's steps, not who stands in the water, not what lies off the frame.
#ifndef CAUSTICS_HLSLI
#define CAUSTICS_HLSLI

// The light's sideways run per meter down through flat water, in world x and z.
float2 flat_run(float3 toward_light)
{
    float3 flat = refract(-toward_light, float3(0, 1, 0), 1 / kWaterIor);
    return flat.xz / max(-flat.y, 0.05);
}

// The light toward which the caustics form: the sun, or the moon while the sun is down, whichever the game's shadows
// follow.
float3 caustic_light_direction() { return sky_toward_sun.y > 0 ? sky_toward_sun : sky_toward_moon; }

#endif
