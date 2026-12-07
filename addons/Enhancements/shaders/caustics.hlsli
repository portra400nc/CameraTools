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

// The map holds three cascades side by side, each with 4 times the last's grid step and side: the finest from
// water_caustic_area, the coarser two from water_caustic_far. A grid follows only waves 6 to 8 of its steps long, so
// the coarser cascades show the longer waves' light, which is what a far pixel shows of the ripples' too: their mean.
static const uint kCausticCascades = 3;

// The caustics' focus at a bed depth_m under the water, whose light entered flat water at world (x, z) entry: 1 off
// the map, the finest cascade that holds the point, fading into the next over the last twentieth of its side.
float caustic_focus(Texture2D<float4> map, float2 entry, float depth_m)
{
    uint2 size;
    map.GetDimensions(size.x, size.y);
    if (size.x == 0 || !(water_caustic_area.w > 0))
        return 1;
    float focus = 1;
    float4 depths = water_caustic_depths;
    float2 texel = 1 / float2(size);
    // From the coarsest in, each finer one over the last.
    [unroll] for (int c = int(kCausticCascades) - 1; c >= 0; c--)
    {
        float2 origin = c == 0 ? water_caustic_area.xy : c == 1 ? water_caustic_far.xy : water_caustic_far.zw;
        float side = water_caustic_area.z * water_caustic_area.w * float(1u << (2u * uint(c)));
        float2 uv = (entry - origin) / side;
        float2 inside = saturate(min(uv, 1 - uv) * 20);
        float weight = inside.x * inside.y;
        [branch] if (weight > 0)
        {
            // Its square of the map, kept half a texel inside it so the filter reads none of the next.
            float2 at = float2((float(c) + clamp(uv.x, 0, 1)) / float(kCausticCascades), clamp(uv.y, 0, 1));
            at = clamp(at, float2(float(c) / float(kCausticCascades), 0) + texel * 0.5, float2(float(c + 1) / float(kCausticCascades), 1) - texel * 0.5);
            float4 layers = map.SampleLevel(linear_clamp, at, 0);
            float here = depth_m < depths.x ? lerp(1, layers.x, saturate(depth_m / depths.x))
                : depth_m < depths.y ? lerp(layers.x, layers.y, (depth_m - depths.x) / (depths.y - depths.x))
                : depth_m < depths.z ? lerp(layers.y, layers.z, (depth_m - depths.y) / (depths.z - depths.y))
                : depth_m < depths.w ? lerp(layers.z, layers.w, (depth_m - depths.z) / (depths.w - depths.z)) : layers.w;
            focus = lerp(focus, here, weight);
        }
    }
    return focus;
}

// The light toward which the caustics form: the sun, or the moon while the sun is down, whichever the game's shadows
// follow.
float3 caustic_light_direction() { return sky_toward_sun.y > 0 ? sky_toward_sun : sky_toward_moon; }

#endif
