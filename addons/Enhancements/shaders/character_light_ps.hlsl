// The character light pass's last draw, at the bloom step before the traced lights: the world's light scales the game's
// on characters when it is on, from the trace's sun and sky where a traced shot has samples and from the game's sun atlas
// elsewhere, and CameraTools' lights light them as studio lamps. A character pixel keeps params.x of the game's light and takes each light's albedo-weighted
// key, a toon step or a soft falloff across its normal, behind character_shadow_ps.hlsl's visibility averaged over the 4x4
// window, and a rim where the light stands behind it. Writes the whole target, because the result is copied over the
// game's HDR scene whole.
#include "character_light.hlsli"
#include "character_pool.hlsli"

Texture2D<float3> scene : register(t0);     // mirror of the game's HDR scene
Texture2D<float4> shadow : register(t7);    // the first draw's raw visibility, a light a channel
Texture2D<float> sun : register(t8);        // character_sun_ps.hlsl's raw sun visibility
Texture2D<float4> pool_sun : register(t9);              // character_pool_ps.hlsl's fine cells: the sun's sums, distance and share
Texture2D<float4> coarse_sun : register(t10);           // character_pool_coarse_ps.hlsl's three
Texture2D<float4> coarse_light : register(t11);
Texture2D<float> balance : register(t12);   // character_balance_adapt_ps.hlsl's stops; unbound, 0
Texture2D<float4> coarse_sky : register(t13);

// The trace's pixels are noisy, and the toon shading must survive them: the game already shades a body's sides, so the
// traced light scales a character evenly and only the sun's shade draws edges. The sun's visibility pools over the fine
// cells around a pixel, some 15 pixels each way at 720 lines, the sky's over the coarse ones, some 75 with every facing
// alike, so it is about one value a body. Each read falls off smoothly over kPoolReach cells, by the pixel's own distance to
// the cells' centers, so no cell shows.
static const float kPoolReach = 3.67;
static const float kSkyTint = 0.5;

struct Traced
{
    float sun;          // the sun's visibility
    float3 sky;         // the hemisphere's light over the open sky's on this normal, per channel
    bool known;
};

// A cell's weight for a point at cells, in cells, at view distance d. A cell across a depth jump counts for next to
// nothing, yet for something, so a sliver of a body whose cells all went to a nearer one still has a value.
float cell_weight(float2 cells, int2 cell, float4 sun_of, float d, float tolerance)
{
    float2 apart = (cell + 0.5 - cells) / kPoolReach;
    float w = saturate(1 - dot(apart, apart));
    float near_enough = saturate(1 - abs(sun_of.z - d) / (max(d, 0.05) * tolerance));
    return sun_of.w > 0 ? w * w * max(near_enough, 1e-4) : 0;
}

// The traced sun's visibility and sky light at a character pixel, from the cells around it.
Traced traced_at(int2 pixel, float z)
{
    Traced t;
    t.known = false;
    t.sun = 1;
    t.sky = 1;
    static const int kReach = 4;
    float2 cells = (pixel + 0.5) / pool_cell();
    int2 here = int2(floor(cells));
    float2 sun = 0;
    [loop] for (int y = -kReach; y <= kReach; y++)
    {
        [loop] for (int x = -kReach; x <= kReach; x++)
        {
            int2 q = here + int2(x, y);
            float4 s = pool_sun.Load(int3(q, 0));       // zeros off the grid
            sun += s.xy * cell_weight(cells, q, s, -z, kSunTolerance);
        }
    }
    if (!(sun.y > 0))
        return t;
    t.known = true;
    t.sun = sun.x / sun.y;
    cells /= kPoolCoarse;
    here = int2(floor(cells));
    float4 light = 0, open_sky = 0;
    [loop] for (int v = -kReach; v <= kReach; v++)
    {
        [loop] for (int u = -kReach; u <= kReach; u++)
        {
            int2 q = here + int2(u, v);
            float4 s = coarse_sun.Load(int3(q, 0));
            float weight = cell_weight(cells, q, s, -z, kSkyTolerance);
            if (weight <= 0)
                continue;
            light += coarse_light.Load(int3(q, 0)) * weight;
            open_sky += coarse_sky.Load(int3(q, 0)) * weight;
        }
    }
    // The gathered light over what the open sky would give the same normals, the sky's and the bounce's together.
    if (traced.y > 0.5 && open_sky.w > 0)
        t.sky = clamp(light.rgb / max(open_sky.rgb, 1e-9), 0, 4);
    else if (open_sky.w > 0)
        t.sky = light.w / open_sky.w;
    // At most the open sky's brightness, keeping its color: a strong bounce lifted a whole body past the game's look in
    // the open, clipped its lit side to white and warmed its cool shaded side, which flattened the toon shading.
    float bright = dot(t.sky, float3(0.2126, 0.7152, 0.0722));
    t.sky *= bright > 1 ? 1 / bright : 1;
    // Half the bounce's tint: the grass's green and the ground's warmth, brightened by Bounce strength, painted bodies too
    // warm against the world.
    t.sky = lerp(min(bright, 1).xxx, t.sky, kSkyTint);
    return t;
}

float3 srgb_to_linear(float3 c) { return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4); }

// The raw visibility over one whole period of pattern(), so a smooth surface averages its 16 offsets. Taps off the
// character, and across a depth jump or a sharp normal change, fade out, as gbuffer.hlsli's blurred() weighs them.
float4 shadow_at(int2 pixel, float z, float3 n, bool of_sun)
{
    float4 sum = 0;
    float total = 0;
    [unroll] for (int y = -2; y < 2; y++)
    {
        [unroll] for (int x = -2; x < 2; x++)
        {
            int2 q = pixel + int2(x, y);
            if (any(q < 0) || any(q >= int2(render_size.xy)) || !is_character(stencil.Load(int3(q, 0)).g))
                continue;
            float depth_weight = saturate(1 - abs(view_position_at(q).z - z) / (max(-z, 0.05) * kDepthTolerance));
            float facing = dot(n, view_normal_at(q)) * 0.5 + 0.5;
            float weight = depth_weight * facing * facing;
            sum += (of_sun ? sun.Load(int3(q, 0)).xxxx : shadow.Load(int3(q, 0))) * weight;
            total += weight;
        }
    }
    return total > 0 ? sum / total : 1;
}

// The world's light over the game's on a character, as brightness only. The game lights characters in colors of its own,
// which a ratio by channel over-tints: at night its deep blue light against the physical moon's warm one turned characters
// orange while the ground beside them stayed gray, and half the ratio's color still left them tan.
float3 world_ratio(float3 ours)
{
    const float3 w = float3(0.2126, 0.7152, 0.0722);
    return (max(dot(ours, w), 0) / max(dot(world_game.rgb, w), 1e-6)).xxx;
}

float3 main(float4 position : SV_Position) : SV_Target0
{
    int2 pixel = int2(position.xy);
    float3 color = scene.Load(int3(pixel, 0));
    if (depth.Load(int3(pixel, 0)) <= 0 || !is_character(stencil.Load(int3(pixel, 0)).g))
        return color;
    float3 p = view_position_at(pixel);
    bool face = is_face(pixel);
    float3 n = character_normal(pixel, p, face);
    float3 v = normalize(-p);
    float4 seen = shadow_at(pixel, p.z, view_normal_at(pixel), false);
    // The world's light: the game's light on the character, scaled to the sun's and the sky's here.
    if (params.w > 0.5)
    {
        // A traced shot's sun and sky where the trace has samples here, else the sun's shade from the game's atlas.
        Traced t;
        t.known = false;
        if (traced.x > 0.5)
            t = traced_at(pixel, p.z);
        if (t.known)
            color *= world_ratio(t.sun * world_sun.rgb + t.sky * world_sky.rgb);
        else
        {
            float lit = world_sun.w > 0.5 ? shadow_at(pixel, p.z, view_normal_at(pixel), true).x : 1;
            color *= world_ratio(lit * world_sun.rgb + world_sky.rgb);
        }
        // Matched to the world around the characters: the game lights them in units of its own, brighter than its world.
        color *= exp2(balance.Load(int3(0, 0, 0)));
    }
    float3 base = srgb_to_linear(albedo.Load(int3(pixel, 0)).rgb);
    float facing = 1 - saturate(dot(n, v));
    float fresnel = facing * sqrt(facing);
    float2 edge = n.xy / max(length(n.xy), 1e-4);
    float3 key = 0, rim = 0;
    [unroll] for (uint k = 0; k < 4; k++)
    {
        if (k >= light_info.x)
            break;
        float4 r = local_reach_of(k, p);
        if (r.w <= 0)
            continue;
        float3 l = r.xyz;
        float3 radiance = light_rows[k * 4u + 1u].xyz * r.w;
        float nl = dot(n, l);
        float shade = params.z > 0.5 ? pow(saturate((nl + 0.2) / 1.2), 1.5) : smoothstep(0.55, 0.65, nl * 0.5 + 0.5);
        key += radiance * shade * (face ? max(seen[k], 0.5) : seen[k]);
        // Edges that turn away from the camera glow when the light stands behind them, on the light's side of the silhouette.
        float behind = saturate(0.5 - 0.5 * dot(v, l));
        float side = length(l.xy) > 0.2 ? saturate(dot(edge, normalize(l.xy)) * 1.5 + 0.25) : 1;
        rim += radiance * fresnel * behind * side;
    }
    return color * params.x + base * key + params.y * rim * (0.25 + base);
}
