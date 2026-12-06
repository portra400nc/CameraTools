// The caustics' first step: for each point of a grid over the frame's water, which way the light entering there goes on
// through the drawn surface (water_surface.hlsli: the waves and the ripples on them) and through flat water, and how deep
// the bed is below. caustics_vs.hlsl then lands each grid cell's patch of light on the bed and draws it as bright as it
// shrank. Light from the sun, or from the moon while the sun is down: whichever the game's shadows follow.
//
// The surface is where water_ps.hlsl drew it the frame before, from its marks, which water_stamp stamps: this runs at a
// frame's first water draw, before that draw marks the frame's own. The bed's depth is the opaque scene's behind the
// entry, taken as straight below it. Reading it again where the light lands moved neighboring points' depths apart at
// every step in the bed, and the patches between them tore.
#include "common.hlsli"
#include "sky_camera.hlsli"
#include "water_surface.hlsli"
#include "caustics.hlsli"

Texture2D<float> game_depth : register(t0);         // the game's opaque depth: the bed under the water
Texture2D<uint> water_marks : register(t1);         // water_ps.hlsl's marks of the frame before
// Two a grid point, side by side: the entry's world offset from the camera in meters and the bed's depth below it (0: no
// light lands here), then the light's sideways run per meter down, in world x and z, through the drawn surface and
// through flat water. What floats on the water, as a petal, water_ps.hlsl shades pixel by pixel.
RWTexture2D<float4> landings : register(u0);

// Past this many meters of water the caustics are not drawn: the sun's half-degree disc blurs lines a centimeter wide
// over 4 cm there, and the water's haze hides the bed.
static const float kDeepest = 8;

// Something no more than this many meters off the water's level floats on it.
static const float kFloating = 0.1;

// How far around, in grid steps, a point with no water drawn, or no bed behind it, looks for water and bed: this far
// and two and a half times as far.
static const float kAround = 12;

// The reversed depth of the water water_ps.hlsl drew at pixel the frame before: 0 where it drew none.
float water_at(int2 pixel)
{
    if (any(pixel < 0) || any(pixel >= int2(render_size.xy)))
        return 0;
    uint mark = water_marks.Load(int3(pixel, 0));
    return (mark >> 24) == water_stamp ? float(mark & 0xFFFFFF) / 16777215.0 : 0;
}

// The bed's depth in meters below water at world height level, from the opaque depth at pixel: 0 where nothing is behind
// the water there or the pixel is off the frame.
float bed_depth(int2 pixel, float level)
{
    if (any(pixel < 0) || any(pixel >= int2(render_size.xy)))
        return 0;
    float bed = game_depth.Load(int3(pixel, 0));
    if (!(bed > 0))
        return 0;
    float depth_m = level - sky_world_from_view(view_position((float2(pixel) + 0.5) * render_size.zw, bed)).y;
    return depth_m > 0 ? depth_m : 0;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint2 grid = caustic_grid();
    if (any(id.xy >= grid))
        return;
    int2 out_at = int2(id.x * 2, id.y);
    landings[out_at] = 0;
    float3 toward_light = sky_toward_sun.y > 0 ? sky_toward_sun : sky_toward_moon;
    // In integers: vkd3d-compiler turns a float of the thread id times a float into a float multiply of its bits.
    uint step = caustic_step;
    int2 pixel = int2(min(id.xy * step, uint2(render_size.xy) - 1u));
    if (toward_light.y < 0.05 || water_stamp == 0)
        return;
    float2 uv = (float2(pixel) + 0.5) * render_size.zw;
    float3 at = 0;
    float depth_m = 0;
    float water = water_at(pixel);
    if (water > 0)
    {
        at = view_position(uv, water);
        depth_m = bed_depth(pixel, sky_world_from_view(at).y);
    }
    // No water drawn here: something floating on it or standing in front of it, or no water at all. With water around
    // it, two rings of points out, water under something floating, as a petal, runs on at the level around, over the bed
    // around. Behind something standing in it, as a passer-by, the water's entries taken from the level around did not
    // quite meet the ones drawn beside them, and their patches tore and overlapped around it: no light lands from there,
    // and the bed the frame shows around it takes the light flat water lets through.
    float level = 0, bed_sum = 0, found = 0, beds = 0;
    if (water == 0 || !(depth_m > 0))
    {
        [loop] for (uint k = 0; k < 16; k++)
        {
            float a = k * 0.785398 + (k >= 8 ? 0.392699 : 0);
            int2 q = pixel + int2(round(float2(cos(a), sin(a)) * (k < 8 ? kAround : 2.5 * kAround) * float(step)));
            float q_water = water_at(q);
            if (q_water > 0)
            {
                float3 q_rel = sky_world_from_view(view_position((float2(q) + 0.5) * render_size.zw, q_water));
                float q_depth = bed_depth(q, q_rel.y);
                level += q_rel.y;
                found += 1;
                bed_sum += q_depth;
                beds += q_depth > 0 ? 1 : 0;
            }
        }
        if (found == 0 || beds == 0)
            return;
        level /= found;
        if (water == 0)
        {
            float3 ray = sky_world_from_view(view_position(uv, 0.5));
            if (!(ray.y < 0))
                return;
            at = sky_view_from_world(ray * (level / ray.y));
            float front = game_depth.Load(int3(pixel, 0));
            float3 hider = sky_world_from_view(view_position(uv, front));
            if (!(front > 0) || abs(hider.y - level) > kFloating || length(hider) < length(at) - 2 * kFloating)
                return;
        }
        depth_m = bed_sum / beds;
    }
    float3 rel = sky_world_from_view(at);
    if (!(depth_m > 0) || depth_m > kDeepest)
        return;
    float3 world = water_world_of(at);
    float3 v_world = sky_world_from_view(-normalize(at));
    float pixel_m = length(at) / max(projection_scale, 1);
    WaveField field = wave_field(world.xz);
    float hidden;
    // The ripples this grid is too coarse to follow are left out, as the drawn surface leaves out those its grid is too
    // coarse for: followed only every few of their waves, they would focus into noise. A grid coarser than the drawn
    // surface's, the live view's, follows a wave only over two of its cells, so it leaves out twice as much.
    float coarser = step > uint(water_grid_pixels()) ? 2.0 * float(step) / water_grid_pixels() : float(step) / water_grid_pixels();
    float2 slope = surface_slope(world.xz, pixel_m * coarser, water_footprint(at, v_world) * coarser, field, hidden);
    float3 through = refract(-toward_light, normalize(float3(-slope.x, 1, -slope.y)), 1 / kWaterIor);
    float3 flat = refract(-toward_light, float3(0, 1, 0), 1 / kWaterIor);
    landings[out_at] = float4(rel, depth_m);
    landings[out_at + int2(1, 0)] = float4(through.xz / max(-through.y, 0.05), flat.xz / max(-flat.y, 0.05));
}
