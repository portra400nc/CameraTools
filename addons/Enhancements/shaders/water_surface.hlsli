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
// strength. Forty-eight lengths from twenty centimeters to 2.5 meters, one in each of as many equal steps of the
// logarithm, at a jittered place in it, so no two share a period; their turns spread around the wind as a tent two
// radians to a side wide, a few against it, each turn at a jittered place in a golden-ratio sequence over all of them,
// so no length band runs one way alone; slope variance shared out in proportion to length, give or take a quarter.
// Sixteen trains in six lengths drew a regular net of same-sized cells, like a honeycomb, on a traced shot's bed, and
// trains down to three centimeters a dense, harsh net of thin lines: the ripples under twenty centimeters curve the
// surface most, and focused into lines a few centimeters apart. Longer trains draw the wide, soft cells of
// sunlit shallows. The table comes from a search over such draws for one whose caustics on a bed half a meter to two
// meters down show no streaks.
static const uint kRippleTrains = 48;
static const float4 kRipples[kRippleTrains] = {
    float4(0.91377, -0.40623, 0.2053, 0.01281), float4(0.93299, 0.35991, 0.2165, 0.01197),
    float4(0.96272, -0.27049, 0.2330, 0.01359), float4(0.32621, 0.94530, 0.2435, 0.01355),
    float4(0.87168, 0.49007, 0.2549, 0.01206), float4(0.99793, -0.06425, 0.2668, 0.01197),
    float4(-0.01314, -0.99991, 0.2825, 0.01497), float4(-0.95494, 0.29681, 0.2914, 0.01332),
    float4(0.18768, 0.98223, 0.3115, 0.01577), float4(0.70456, 0.70964, 0.3257, 0.01322),
    float4(0.84632, -0.53267, 0.3474, 0.01529), float4(0.46615, -0.88470, 0.3748, 0.01445),
    float4(0.86628, 0.49956, 0.3769, 0.01746), float4(0.69708, -0.71699, 0.3985, 0.01647),
    float4(0.41633, 0.90921, 0.4188, 0.01765), float4(0.84866, 0.52893, 0.4566, 0.01955),
    float4(-0.86539, 0.50110, 0.4742, 0.01838), float4(0.68894, 0.72481, 0.4940, 0.01706),
    float4(-0.97536, -0.22063, 0.5252, 0.02004), float4(0.49461, -0.86912, 0.5441, 0.01986),
    float4(0.91780, 0.39705, 0.5914, 0.01999), float4(0.88669, -0.46237, 0.6207, 0.02248),
    float4(0.59706, 0.80220, 0.6615, 0.02337), float4(0.98442, -0.17585, 0.6761, 0.02299),
    float4(0.04679, -0.99890, 0.7298, 0.02270), float4(0.60786, 0.79404, 0.7685, 0.02281),
    float4(0.86770, -0.49709, 0.8079, 0.02499), float4(0.58480, -0.81118, 0.8546, 0.02429),
    float4(0.98602, 0.16660, 0.9069, 0.02602), float4(0.52807, -0.84920, 0.9233, 0.02647),
    float4(0.20891, 0.97793, 1.0015, 0.02721), float4(0.95316, -0.30246, 1.0229, 0.02920),
    float4(0.64749, -0.76208, 1.0936, 0.02562), float4(0.91151, 0.41127, 1.1586, 0.02870),
    float4(0.83540, -0.54965, 1.2522, 0.03228), float4(0.61375, 0.78950, 1.3019, 0.02622),
    float4(0.96629, 0.25745, 1.3944, 0.02725), float4(0.05334, 0.99858, 1.4409, 0.03343),
    float4(0.99972, 0.02372, 1.5236, 0.02987), float4(0.90720, -0.42071, 1.5849, 0.03522),
    float4(-0.53668, -0.84379, 1.6605, 0.03690), float4(-0.99953, -0.03050, 1.7366, 0.03417),
    float4(0.21135, -0.97741, 1.8745, 0.03123), float4(0.34436, -0.93884, 1.9504, 0.03320),
    float4(0.96638, 0.25712, 2.0285, 0.03809), float4(-0.08693, -0.99621, 2.1556, 0.04099),
    float4(0.74609, 0.66584, 2.3215, 0.03746), float4(0.89152, -0.45298, 2.4760, 0.03851)
};
// The slope variance of the ripples under twenty centimeters: kCapillaryCalm on any water the Wave height leaves rough,
// and kCapillaryWind more for each unit of the ripples' strength, as Cox and Munk's mean square slope grows with the
// wind. kCapillaries draws a little of it where the surface shows them; the rest, and what fades, roughens the glints
// and the traced reflections. It is the mean square slope over both directions, Cox and Munk's 0.003 + 0.00512 per meter a
// second of wind, which is GGX's alpha squared. At 0.0018 times the strength squared, the water was glassier than the
// calmest sea they measured: each glint lobe was a degree wide, and the sunlight off the water came in flat white
// patches the shape of the long waves' faces instead of glitter. At 0.045 a unit, a wind of five to ten meters a second,
// the sun's path was a white column over most of the view where photographs of coastal water show a narrow path of
// separate sparkles; 0.015 a unit is some two meters a second at the usual strength.
static const float kCapillaryCalm = 0.003;
static const float kCapillaryWind = 0.015;
// The most it reaches, Cox and Munk's at some ten meters a second.
static const float kCapillaryMost = 0.05;
// The wavenumber of the ripples under kCapillaries' shortest, about a centimeter long, which nothing draws, per meter.
static const float kCapillaryWavenumber = 6.2831853 / 0.01;

// The capillary ripples a breeze raises with the longer ones, 1.5 to 17 centimeters long, as kRipples' trains: their turn
// from the wind, length and steepness. Their turns spread wider, as far as 2.6 radians to a side, and three in ten run
// against the wind, as surface tension, more than the wind, steers them; their slope variance is shared out evenly over
// the lengths' logarithm, 0.0014 at full strength. They stay that gentle where the capillary variance is far more:
// drawn as steep as it, their few regular trains crossed the water in stripes, so the rest roughens the glints and
// the traced reflections unseen, as the ripples too short to draw do. Only the surface draws them: on the bed their caustics, a
// net of thin lines a few centimeters apart, were harsh where the sun's disc and the depth would blur them, and the
// caustics' finest grid step is a centimeter.
static const uint kCapillaryTrains = 24;
static const float4 kCapillaries[kCapillaryTrains] = {
    float4(-0.40149, -0.91586, 0.0153, 0.01195), float4(0.84066, 0.54157, 0.0181, 0.01027),
    float4(-0.81754, 0.57588, 0.0195, 0.01063), float4(-0.74658, 0.66530, 0.0205, 0.01089),
    float4(-0.98137, -0.19212, 0.0229, 0.00974), float4(-0.52135, 0.85334, 0.0259, 0.01111),
    float4(-0.21899, -0.97573, 0.0309, 0.01037), float4(0.60333, 0.79749, 0.0324, 0.01095),
    float4(0.79386, -0.60810, 0.0344, 0.01059), float4(0.20602, 0.97855, 0.0401, 0.01040),
    float4(0.94858, 0.31652, 0.0448, 0.01158), float4(0.11171, 0.99374, 0.0506, 0.01028),
    float4(0.25698, 0.96642, 0.0555, 0.01171), float4(-0.82794, 0.56081, 0.0577, 0.01174),
    float4(-0.53431, -0.84529, 0.0668, 0.01211), float4(0.95156, 0.30747, 0.0735, 0.01052),
    float4(0.42006, -0.90750, 0.0806, 0.01040), float4(0.74887, 0.66271, 0.0915, 0.00983),
    float4(0.35883, -0.93340, 0.1001, 0.01008), float4(0.55220, -0.83371, 0.1177, 0.01150),
    float4(0.46730, 0.88410, 0.1294, 0.00971), float4(-0.80954, 0.58706, 0.1379, 0.00942),
    float4(-0.55616, 0.83108, 0.1615, 0.01133), float4(0.99769, 0.06792, 0.1697, 0.01149)
};

// One ripple train's direction from the wind, as kRipples' and kCapillaries' rows hold its turn.
float2 train_direction(float2 wind, float4 train)
{
    return float2(wind.x * train.x - wind.y * train.y, wind.y * train.x + wind.x * train.y);
}

// One ripple train's slope at p along direction d, at its jittered phase, faded by seen.
float2 train_slope(float2 p, float2 d, float4 train, float steep, float seen, float phase)
{
    float k = 6.2831853 / train.z;
    float omega = sqrt(9.81 * k + 7.28e-5 * k * k * k);
    return d * (seen * steep * cos(k * dot(d, p) - omega * water_time + phase * 6.2831853));
}

// The ripples a breeze raises on sheltered water, a few millimeters high and twenty centimeters to 2.5 meters long, on
// the waves: their slope at world (x, z), kRipples' trains, each at the speed gravity and surface tension give its length,
// crossing into the net of bright lines they focus on a bed. They are as rough as the gusts and the Wave height make
// them, and rougher or calmer in patches a few meters wide that drift down the wind, the cat's paws a breeze lays on a
// pond. A train fades out where it spans fewer than six of the meters the surface's pixel or the caustics' grid step
// covers along it, times water_grid_pixels: footprint_m across the view, longer along it by the length of lean, the
// view's level direction times how much longer, as a low view stretches a pixel along it. Fading every train by the
// stretched length hid at a low view the short ripples that run across it and that the pixels show. hidden collects the
// slope variance of what faded and of the capillary ripples, for the glints' and the traced reflections' roughness, and
// curved the variance of their curvature, which sets how many sparkles the glints break into. With fine, the
// capillary ripples are drawn too.
float2 ripple_slope(float2 p, float footprint_m, float2 lean, WaveField field, bool fine, out float hidden, out float curved)
{
    float2 wind = float2(cos(water_wind), sin(water_wind));
    float paws = saturate(0.45 + 0.8 * noise3(float3((p - wind * 1.2 * water_time) / 3.5, water_time * 0.07 + 41.3)));
    float strength = paws * field.gust * water_waves;
    float shortest = 6 * footprint_m * water_grid_pixels();
    float2 s = 0;
    float capillary = min(kCapillaryCalm * water_waves + kCapillaryWind * strength, kCapillaryMost);
    hidden = capillary;
    curved = hidden * kCapillaryWavenumber * kCapillaryWavenumber;
    [unroll] for (uint i = 0; i < kRippleTrains; i++)
    {
        float4 train = kRipples[i];
        float2 d = train_direction(wind, train);
        float steep = train.w * strength;
        float along = dot(d, lean);
        float seen = saturate(train.z / (shortest * sqrt(1 + along * along)) - 1);
        float k = 6.2831853 / train.z;
        hidden += (1 - seen) * steep * steep * 0.5;
        curved += (1 - seen) * steep * steep * 0.5 * k * k;
        // Faded trains are skipped, as the waves' faded layers are: far water would otherwise pay for all forty-eight.
        [branch] if (seen > 0)
            s += train_slope(p, d, train, steep, seen, frac(i * 0.7548777));
    }
    [branch] if (fine)
    {
        [loop] for (uint j = 0; j < kCapillaryTrains; j++)
        {
            float4 train = kCapillaries[j];
            float2 d = train_direction(wind, train);
            float steep = train.w * strength;
            float along = dot(d, lean);
            float seen = saturate(train.z / (shortest * sqrt(1 + along * along)) - 1);
            float k = 6.2831853 / train.z;
            hidden -= seen * steep * steep * 0.5;
            curved -= seen * steep * steep * 0.5 * k * k;
            [branch] if (seen > 0)
                s += train_slope(p, d, train, steep, seen, frac(j * 0.5698403 + 0.37));
        }
    }
    return s;
}

// The surface's slope at world (x, z): the waves' and the ripples' on them, with the capillary ripples where fine.
float2 surface_slope(float2 p, float pixel_m, float footprint_m, float2 lean, WaveField field, bool fine, out float hidden,
    out float curved)
{
    return wave_slope(p, pixel_m, 0, field) + ripple_slope(p, footprint_m, lean, field, fine, hidden, curved);
}

#endif
