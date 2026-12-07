// The physical water's surface, which water_ps.hlsl draws and caustics.hlsli sends the sunlight through to the bed: one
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

// The surface's smallest drawn ripples, in render pixels: one up to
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

// The ripple trains: the cosine and sine of each one's turn from the wind, its length in meters and its steepness at full
// strength. Forty-eight lengths from three to sixty centimeters, one in each of as many equal steps of the logarithm,
// at a jittered place in it, so no two share a period; their turns spread around the wind as a tent two radians to a
// side wide, a few against it, each turn at a jittered place in a golden-ratio sequence over all of them, so no length
// band runs one way alone; slope variance shared out in proportion to length, give or take a quarter. Sixteen trains in
// six lengths drew a regular net of same-sized cells, like a honeycomb, on a traced shot's bed. The table comes from
// a search over such draws for the one whose caustics on a bed half a meter to a meter down show no streaks.
static const uint kRippleTrains = 48;
static const float4 kRipples[kRippleTrains] = {
    float4(0.91377, -0.40623, 0.0309, 0.00690), float4(0.93299, 0.35991, 0.0330, 0.00648),
    float4(0.96272, -0.27049, 0.0359, 0.00741), float4(0.32621, 0.94530, 0.0379, 0.00742),
    float4(0.87168, 0.49007, 0.0400, 0.00663), float4(0.99793, -0.06425, 0.0422, 0.00660),
    float4(-0.01314, -0.99991, 0.0452, 0.00830), float4(-0.95494, 0.29681, 0.0469, 0.00741),
    float4(0.18768, 0.98223, 0.0507, 0.00883), float4(0.70456, 0.70964, 0.0535, 0.00743),
    float4(0.84632, -0.53267, 0.0577, 0.00865), float4(0.46615, -0.88470, 0.0632, 0.00823),
    float4(0.86628, 0.49956, 0.0636, 0.00995), float4(0.69708, -0.71699, 0.0680, 0.00943),
    float4(0.41633, 0.90921, 0.0721, 0.01016), float4(0.84866, 0.52893, 0.0799, 0.01134),
    float4(-0.86539, 0.50110, 0.0835, 0.01070), float4(0.68894, 0.72481, 0.0877, 0.00997),
    float4(-0.97536, -0.22063, 0.0943, 0.01178), float4(0.49461, -0.86912, 0.0983, 0.01171),
    float4(0.91780, 0.39705, 0.1085, 0.01188), float4(0.88669, -0.46237, 0.1149, 0.01342),
    float4(0.59706, 0.80220, 0.1240, 0.01403), float4(0.98442, -0.17585, 0.1272, 0.01383),
    float4(0.04679, -0.99890, 0.1393, 0.01376), float4(0.60786, 0.79404, 0.1481, 0.01389),
    float4(0.86770, -0.49709, 0.1571, 0.01528), float4(0.58480, -0.81118, 0.1680, 0.01494),
    float4(0.98602, 0.16660, 0.1802, 0.01609), float4(0.52807, -0.84920, 0.1841, 0.01639),
    float4(0.20891, 0.97793, 0.2027, 0.01698), float4(0.95316, -0.30246, 0.2079, 0.01826),
    float4(0.64749, -0.76208, 0.2250, 0.01612), float4(0.91151, 0.41127, 0.2410, 0.01815),
    float4(0.83540, -0.54965, 0.2643, 0.02056), float4(0.61375, 0.78950, 0.2767, 0.01677),
    float4(0.96629, 0.25745, 0.3002, 0.01754), float4(0.05334, 0.99858, 0.3121, 0.02158),
    float4(0.99972, 0.02372, 0.3335, 0.01938), float4(0.90720, -0.42071, 0.3494, 0.02294),
    float4(-0.53668, -0.84379, 0.3693, 0.02414), float4(-0.99953, -0.03050, 0.3895, 0.02244),
    float4(0.21135, -0.97741, 0.4264, 0.02066), float4(0.34436, -0.93884, 0.4470, 0.02204),
    float4(0.96638, 0.25712, 0.4683, 0.02538), float4(-0.08693, -0.99621, 0.5033, 0.02747),
    float4(0.74609, 0.66584, 0.5495, 0.02528), float4(0.89152, -0.45298, 0.5932, 0.02614)
};

// The ripples a breeze raises on sheltered water, a millimeter or two high and three to sixty centimeters long, on the
// waves: their slope at world (x, z), kRipples' trains, each at the speed gravity and surface tension give its length,
// crossing into the net of bright lines they focus on a bed. They are as rough as the gusts and the Wave height make
// them, and rougher or calmer in patches a few meters wide that drift down the wind, the cat's paws a breeze lays on a
// pond. A train fades out where it spans fewer than six of footprint_m, the meters the surface's pixel or the caustics'
// grid step covers, times water_grid_pixels; hidden collects the slope variance of what faded, for the glints'
// roughness.
float2 ripple_slope(float2 p, float footprint_m, WaveField field, out float hidden)
{
    float2 wind = float2(cos(water_wind), sin(water_wind));
    float paws = saturate(0.45 + 0.8 * noise3(float3((p - wind * 1.2 * water_time) / 3.5, water_time * 0.07 + 41.3)));
    float strength = paws * field.gust * water_waves;
    float shortest = 6 * footprint_m * water_grid_pixels();
    float2 s = 0;
    hidden = 0;
    [unroll] for (uint i = 0; i < kRippleTrains; i++)
    {
        float4 train = kRipples[i];
        float steep = train.w * strength;
        float seen = saturate(train.z / shortest - 1);
        hidden += (1 - seen) * steep * steep * 0.5;
        // Faded trains are skipped, as the waves' faded layers are: far water would otherwise pay for all forty-eight.
        [branch] if (seen > 0)
        {
            float2 d = float2(wind.x * train.x - wind.y * train.y, wind.y * train.x + wind.x * train.y);
            float k = 6.2831853 / train.z;
            float omega = sqrt(9.81 * k + 7.28e-5 * k * k * k);
            s += d * (seen * steep * cos(k * dot(d, p) - omega * water_time + frac(i * 0.7548777) * 6.2831853));
        }
    }
    return s;
}

// The surface's slope at world (x, z): the waves' and the ripples' on them.
float2 surface_slope(float2 p, float pixel_m, float footprint_m, WaveField field, out float hidden)
{
    return wave_slope(p, pixel_m, 0, field) + ripple_slope(p, footprint_m, field, hidden);
}

#endif
