// The physical water's surface, which water_ps.hlsl draws and caustics_cs.hlsl sends the sunlight through to the bed: one
// surface for the waves, the ripples on them, their glints and reflections, the bed seen through them and the caustics
// they focus. Needs common.hlsli's constants and sky_camera.hlsli.
#ifndef WATER_SURFACE_HLSLI
#define WATER_SURFACE_HLSLI

static const float kWaterIor = 1.333;
static const uint kWaveLayers = 7;

// The world point of a view space point on the water, in which the waves stand still as the camera moves. The turn
// between view and world is the dome's (sky_camera.hlsli), as the sky's and the clouds' is: the pushed camera's lags, so
// the waves' up and the mirrored sky swung against the sky as the camera turned or a lens sample shifted it.
float3 water_world_of(float3 at)
{
    float3x3 to_view = (float3x3)world_to_view;
    float3 eye_offset = float3(world_to_view[0].w, world_to_view[1].w, world_to_view[2].w);
    return sky_world_from_view(at) - mul(transpose(to_view), eye_offset);
}

// The meters between the caustics' grid points, and the surface's smallest drawn ripples, in render pixels: one up to
// 1920 pixels wide, two above.
float water_grid_pixels() { return render_size.x > 1920 ? 2 : 1; }

// The meters a pixel's step covers on a level surface at view space point at, seen along v_world: across the view, and
// longer along it as the view lowers, whichever is longer.
float water_footprint(float3 at, float3 v_world)
{
    return length(at) / max(projection_scale, 1) / max(abs(v_world.y), 0.15);
}

float hash3(float3 p)
{
    p = frac(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return frac((p.x + p.y) * p.z);
}

// Value noise over (x, z, time), smooth, from -1 to 1.
float noise3(float3 p)
{
    float3 i = floor(p), f = p - i;
    f = f * f * (3 - 2 * f);
    float a = lerp(lerp(hash3(i), hash3(i + float3(1, 0, 0)), f.x), lerp(hash3(i + float3(0, 1, 0)), hash3(i + float3(1, 1, 0)), f.x), f.y);
    float b = lerp(lerp(hash3(i + float3(0, 0, 1)), hash3(i + float3(1, 0, 1)), f.x), lerp(hash3(i + float3(0, 1, 1)), hash3(i + float3(1, 1, 1)), f.x), f.y);
    return lerp(a, b, f.z) * 2 - 1;
}

// What varies over tens of meters and breaks the waves' regularity seen from above: a warp in meters that bends the
// swells' crests, the swells' height, and the gusts that roughen or calm the short waves in patches drifting down the
// wind. It changes little over a pixel's few centimeters, so it is taken once a pixel.
struct WaveField
{
    float2 warp;
    float swell;
    float gust;
};

WaveField wave_field(float2 world)
{
    float2 p = world / water_size;
    float2 wind = float2(cos(water_wind), sin(water_wind));
    WaveField f;
    f.warp = float2(noise3(float3(p / 21, water_time * 0.02)), noise3(float3(p / 21 + 31.7, water_time * 0.02 + 5.3))) * 3;
    f.swell = saturate(0.45 + 0.75 * noise3(float3(p / 26 + 7.1, water_time * 0.01 + 2.9)));
    float2 drift = (p - wind * 2 * water_time) / 140;
    f.gust = 0.6 + 0.28 * noise3(float3(drift + 3.3, water_time * 0.02)) + 0.12 * noise3(float3(drift * 2.7 + 11.9, water_time * 0.03));
    return f;
}

// The water's height at world (x, z), in meters: seven layers of noise from eighteen meters long down to forty centimeters,
// each turned its own way and carried down the wind at the speed deep water carries waves of its length, which also
// sets how fast each one changes, all as rough as field's gust there, and three long swells along the wind, their crests
// bent by field's warp and as high as its swell. water_waves scales its height, water_size its length. A layer fades out
// where its waves span fewer than eight of pixel_m, the meters a pixel covers there, so far water does not shimmer; no
// layer shorter than shortest counts.
float wave_height(float2 world, float pixel_m, float shortest, WaveField field)
{
    // Wave size stretches the waves and their height alike, and slows them as longer waves are slower.
    float2 p = world / water_size;
    pixel_m /= water_size;
    shortest /= water_size;
    float2 wind = float2(cos(water_wind), sin(water_wind));
    float h = 0;
    // The two longest are gentler than the others' steepness: from above, waves of every length and no single one.
    float length_m = 18, amplitude = 0.2 * field.gust;
    [unroll] for (uint i = 0; i < kWaveLayers; i++)
    {
        float angle = water_wind + (i * 2.39996323 - 1.2) * 0.35;
        float2x2 turn = float2x2(cos(angle), -sin(angle), sin(angle), cos(angle));
        float speed = sqrt(9.81 * length_m / 6.2831853);
        float2 q = mul(turn, p - wind * speed * water_time) / length_m;
        float seen = saturate(length_m / (8 * pixel_m) - 1) * (length_m >= shortest ? 1 : 0);
        // Faded layers are skipped: far water would otherwise pay for every layer it no longer shows.
        [branch] if (seen > 0)
            h += seen * amplitude * noise3(float3(q, water_time * speed / length_m * 0.5 + i * 17.13));
        length_m *= 0.53;
        amplitude *= i == 0 ? 0.75 : i == 1 ? 0.8 : 0.5;
    }
    // Lengths and angles with no common period, so their crests never line up into a grid.
    static const float3 kSwells[3] = { float3(11, 0.3, 0.03), float3(7.3, -0.45, 0.025), float3(17.9, 1.05, 0.02) };
    float2 bent = p + field.warp;
    [unroll] for (uint k = 0; k < 3; k++)
    {
        float swell = kSwells[k].x, angle = water_wind + kSwells[k].y;
        float2 d = float2(cos(angle), sin(angle));
        float kw = 6.2831853 / swell;
        // Faded as the layers are: unfaded, far out the swells aliased into rings around the camera.
        float seen = saturate(swell / (8 * pixel_m) - 1);
        h += seen * kSwells[k].z * field.swell * sin(kw * dot(d, bent) - sqrt(9.81 * kw) * water_time + k * 2.1);
    }
    return h * water_waves * water_size;
}

// The surface's slope at world (x, z), from the heights a few centimeters apart.
float2 wave_slope(float2 p, float pixel_m, float shortest, WaveField field)
{
    const float e = 0.04;
    float h = wave_height(p, pixel_m, shortest, field);
    return float2(wave_height(p + float2(e, 0), pixel_m, shortest, field) - h, wave_height(p + float2(0, e), pixel_m, shortest, field) - h) / e;
}

// The ripples a breeze raises on sheltered water, a millimeter or two high and six to thirty-five centimeters long, on
// the waves: their slope at world (x, z). Sixteen trains spread around the wind, each at the speed gravity and surface
// tension give its length, cross into the net of bright lines they focus on a bed. Longer trains are steeper. They are
// as rough as the gusts and the Wave height make them, and rougher or calmer in patches a few meters wide that drift down
// the wind, the cat's paws a breeze lays on a pond. A train fades out where it spans fewer than six of the caustics' grid
// steps, footprint_m apart, which the surface and the caustics both resolve; hidden collects the slope variance of what
// faded, for the glints' roughness.
float2 ripple_slope(float2 p, float footprint_m, WaveField field, out float hidden)
{
    float2 wind = float2(cos(water_wind), sin(water_wind));
    float paws = saturate(0.45 + 0.8 * noise3(float3((p - wind * 1.2 * water_time) / 3.5, water_time * 0.07 + 41.3)));
    float strength = paws * field.gust * water_waves;
    float2 s = 0;
    hidden = 0;
    [unroll] for (uint i = 0; i < 16; i++)
    {
        float length_m = 0.06 * pow(0.35 / 0.06, i / 15.0);
        float angle = water_wind + (frac(i * 0.618034) - 0.5) * 2.8;
        float2 d = float2(cos(angle), sin(angle));
        float k = 6.2831853 / length_m;
        float omega = sqrt(9.81 * k + 7.28e-5 * k * k * k);
        float seen = saturate(length_m / (6 * footprint_m * water_grid_pixels()) - 1);
        float steep = 0.028 * sqrt(length_m / 0.35) * strength;
        s += d * (seen * steep * cos(k * dot(d, p) - omega * water_time + frac(i * 0.7548777) * 6.2831853));
        hidden += (1 - seen) * steep * steep * 0.5;
    }
    return s;
}

// The surface's slope at world (x, z): the waves' and the ripples' on them.
float2 surface_slope(float2 p, float pixel_m, float footprint_m, WaveField field, out float hidden)
{
    return wave_slope(p, pixel_m, 0, field) + ripple_slope(p, footprint_m, field, hidden);
}

#endif
