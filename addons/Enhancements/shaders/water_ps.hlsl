// Physical water, drawn in place of the game's water pixel shaders with their geometry, so only the water's light is
// ours, added to the target as the change it makes to the opaque scene: the bed, dimmed by the water's depth and filled
// with the water's own color as Clarity sets it,
// and, by Fresnel's law, what the surface mirrors on small waves: the scene in front of it where the frame shows it,
// else the physical sky and the clouds in it, and the sun's and the moon's glints. The glints and the sunlight in the
// water's own color take the shadow mask's light at the pixel: the bed's under it, which a traced shot's mask holds
// traced. In a traced shot the sky's light in the water's own color, and the sky the surface mirrors where the frame
// shows nothing, take the share of the sky the bed under the pixel sees, so water under a deck or a bridge darkens with
// it instead of glowing as open water. Everything is in the physical sky's units, so the water darkens with the night as
// the sky does.
#include "common.hlsli"
#include "sky.hlsli"
#include "sky_octahedron.hlsli"
#include "sky_camera.hlsli"

Texture2D<float> game_depth : register(t0);         // the game's own copy of the opaque scene's depth, which its water reads
Texture2D<float3> scene : register(t16);            // the HDR scene as the first water draw found it
Texture2D<float4> view_sun_rayleigh : register(t17);
Texture2D<float4> view_sun_mie : register(t18);
Texture2D<float4> view_moon_rayleigh : register(t19);
Texture2D<float4> view_moon_mie : register(t20);
Texture2D<float4> view_rest : register(t21);
Texture2D<float4> cloud_sky : register(t22);        // cloud_sky_ps.hlsl's: the clouds' light and opacity by direction
Texture2D<float2> shadow_mask : register(t23);      // the game's shadow mask as the first water draw found it: .x the light
Texture2D<float> traced_sky : register(t24);        // apply_trace_ps.hlsl's share of the sky each pixel sees, in a traced shot
SamplerState linear_wrap : register(s3);

static const float kWaterF0 = 0.02;                 // Fresnel at normal incidence, water against air
static const uint kWaveLayers = 7;
static const uint kReflectSteps = 48;

float3 air_light(float3 view)
{
    float2 uv = sky_view_uv(view);
    float cs = dot(view, sky_toward_sun), cm = dot(view, sky_toward_moon);
    return view_rest.SampleLevel(linear_wrap, uv, 0).rgb
        + view_sun_rayleigh.SampleLevel(linear_wrap, uv, 0).rgb * sky_rayleigh_phase(cs) + view_sun_mie.SampleLevel(linear_wrap, uv, 0).rgb * sky_mie_phase(cs)
        + view_moon_rayleigh.SampleLevel(linear_wrap, uv, 0).rgb * sky_rayleigh_phase(cm) + view_moon_mie.SampleLevel(linear_wrap, uv, 0).rgb * sky_mie_phase(cm);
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

// A light's glint off the waves: GGX with the roughness of the ripples too small to draw, Fresnel at the half vector.
float3 glint(float3 n, float3 v, float3 l, float3 light)
{
    float nl = dot(n, l), nv = max(dot(n, v), 0.05);
    if (nl <= 0)
        return 0;
    float3 h = normalize(l + v);
    float a = 0.01 + 0.04 * water_waves, a2 = a * a, nh = saturate(dot(n, h));
    float d = a2 / (kSkyPi * pow(nh * nh * (a2 - 1) + 1, 2));
    float f = kWaterF0 + (1 - kWaterF0) * pow(1 - saturate(dot(v, h)), 5);
    return light * d * f * nl / (4 * nv);
}

static const float kWaterIor = 1.333;

float luminance_of(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

// The ripples a breeze raises on sheltered water, a few millimeters high and five to thirty centimeters long, too small
// for the waves to draw: their slope at world (x, z). Only the caustics take them, which they draw as bright lines on a
// bed; each layer fades out where its lines would span fewer than four of pixel_m.
float ripple_height(float2 p, float pixel_m, WaveField field)
{
    float2 wind = float2(cos(water_wind), sin(water_wind));
    float h = 0, length_m = 0.3, amplitude = 0.006;
    [unroll] for (uint i = 0; i < 3; i++)
    {
        float angle = water_wind + (i * 2.39996323 + 0.7) * 0.5;
        float2x2 turn = float2x2(cos(angle), -sin(angle), sin(angle), cos(angle));
        float speed = sqrt(9.81 * length_m / 6.2831853 + 0.4635 / length_m);
        float2 q = mul(turn, p - wind * speed * water_time) / length_m;
        float seen = saturate(length_m / (4 * pixel_m) - 1);
        h += seen * amplitude * noise3(float3(q, water_time * speed / length_m * 0.5 + i * 7.31));
        length_m *= 0.55;
        amplitude *= 0.55;
    }
    return h * field.gust * water_waves;
}

float2 ripple_slope(float2 p, float pixel_m, WaveField field)
{
    const float e = 0.005;
    float h = ripple_height(p, pixel_m, field);
    return float2(ripple_height(p + float2(e, 0), pixel_m, field) - h, ripple_height(p + float2(0, e), pixel_m, field) - h) / e;
}

// Where sunlight entering the surface at world (x, z) reaches a flat bed depth_m below, as an offset in meters from
// straight under the entry: the waves' and the ripples' slope bends each ray its own way.
float2 caustic_offset(float2 p, float depth_m, float pixel_m, WaveField field)
{
    float2 s = wave_slope(p, pixel_m, 0, field) + ripple_slope(p, pixel_m, field);
    float3 t = refract(-sky_toward_sun, normalize(float3(-s.x, 1, -s.y)), 1 / kWaterIor);
    return t.xz * depth_m / max(-t.y, 0.05);
}

// The sun's light on a bed depth_m under the surface at world (x, z), against flat water's: the waves gather the rays
// entering a patch of surface onto a smaller or larger patch of bed, by the ratio of the two areas, which draws the
// bright lines of caustics. Flat water gives 1, and the bed's light averages to about 1, as the rays only move.
float caustics(float2 p, float depth_m, float pixel_m, WaveField field)
{
    const float e = 0.01;
    float2 o = caustic_offset(p, depth_m, pixel_m, field);
    float2 dx = float2(e, 0) + caustic_offset(p + float2(e, 0), depth_m, pixel_m, field) - o;
    float2 dz = float2(0, e) + caustic_offset(p + float2(0, e), depth_m, pixel_m, field) - o;
    float area = abs(dx.x * dz.y - dx.y * dz.x) / (e * e);
    return min(1 / max(area, 1e-3), 8);
}

// The offset in world meters from the surface to the bed depth_m under it along the view ray v_down bent by normal n.
float3 bent_offset(float3 v_down, float3 n, float depth_m)
{
    float3 bent = refract(v_down, n, 1 / kWaterIor);
    return bent * (depth_m / max(-bent.y, 0.05));
}

// How far behind the frame's surface view space point q lies, in meters, and that surface's pixel: below 0 in front of
// it, and in front of nothing over the sky. off: q is off the frame or behind the camera.
float behind_frame(float3 q, out int2 pixel, out bool off)
{
    float2 uv = stored_of(q);
    pixel = int2(uv * render_size.xy);
    off = q.z > -0.05 || any(uv < 0) || any(uv > 1);
    float d = off ? 0 : game_depth.Load(int3(pixel, 0));
    return d > 0 ? view_position(uv, d).z - q.z : -1e30;
}

// The scene the reflected ray meets in the frame, in view space from p along r, or a = 0 where it leaves the frame or
// meets the sky. Where it crosses behind a surface, the crossing is found by halving the step, and taken when the ray
// passed close to the surface there; where it went under something, as through a gap in leaves, it marches on.
float4 reflected_scene(float3 p, float3 r)
{
    float t = 0.1, last = 0;
    int2 pixel;
    bool off;
    [loop] for (uint i = 0; i < kReflectSteps; i++)
    {
        last = t;
        t *= 1.13;
        float behind = behind_frame(p + r * t, pixel, off);
        if (off)
            return 0;
        if (behind <= 0)
            continue;
        float lo = last, hi = t;
        [unroll] for (uint k = 0; k < 5; k++)
        {
            float mid = 0.5 * (lo + hi);
            if (behind_frame(p + r * mid, pixel, off) > 0)
                hi = mid;
            else
                lo = mid;
        }
        // How sure the crossing is: fully where the ray met the surface within a tolerance, fading over a second one.
        float tolerance = max(0.3, 0.04 * hi), miss = behind_frame(p + r * hi, pixel, off);
        float sure = saturate(2 - miss / tolerance);
        if (sure > 0)
        {
            float2 uv = stored_of(p + r * hi);
            float2 edge = saturate(min(uv, 1 - uv) * 12);
            return float4(scene.Load(int3(pixel, 0)), edge.x * edge.y * sure);
        }
    }
    return 0;
}

RWTexture2D<uint> water_marks : register(u7);  // the frame (top 8 bits) and depth (low 24) of the water each pixel took

// Early depth, so a mesh's water hidden behind the scene leaves no mark.
[earlydepthstencil]
float4 main(float4 position : SV_Position) : SV_Target0
{
    int2 pixel = int2(position.xy);
    // A pixel takes a surface's water once a frame: where two of the game's water meshes overlap, the second one's would
    // add the change again. Another surface, one at another depth, still takes its own.
    uint depth_bits = uint(saturate(position.z) * 16777215.0);
    uint before;
    InterlockedExchange(water_marks[pixel], (water_stamp << 24) | depth_bits, before);
    float before_depth = float(before & 0xFFFFFF);
    if ((before >> 24) == water_stamp && abs(before_depth - float(depth_bits)) <= max(0.01 * float(depth_bits), 16.0))
        discard;
    float2 uv = position.xy * render_size.zw;
    float3 at = view_position(uv, position.z);
    // The turn between view and world is the dome's (sky_camera.hlsli), as the sky's and the clouds' is: the pushed
    // camera's lags, so the waves' up and the mirrored sky swung against the sky as the camera turned or a lens sample
    // shifted it.
    float3x3 to_view = (float3x3)world_to_view;
    float3 eye_offset = float3(world_to_view[0].w, world_to_view[1].w, world_to_view[2].w);
    float3 world = sky_world_from_view(at) - mul(transpose(to_view), eye_offset);
    // The meters a pixel covers on the water here, along the view.
    float pixel_m = length(at) / max(projection_scale, 1);
    WaveField field = wave_field(world.xz);
    float2 slope = wave_slope(world.xz, pixel_m, 0, field);
    float3 n_world = normalize(float3(-slope.x, 1, -slope.y));
    float3 n = normalize(sky_view_from_world(n_world));
    // The mirrored ray follows only the waves a meter and longer: the small ripples' reflections would change from
    // pixel to pixel and frame to frame.
    float2 swell = wave_slope(world.xz, pixel_m, 1, field);
    float3 n_mirror = normalize(sky_view_from_world(normalize(float3(-swell.x, 1, -swell.y))));
    float3 v = -normalize(at);
    float3 v_world = sky_world_from_view(v);
    float nv = saturate(dot(n, v));
    float fresnel = kWaterF0 + (1 - kWaterF0) * pow(1 - nv, 5);

    // What the surface mirrors: the frame, else the sky. At a low view a long wave tilts the mirrored ray down into the
    // water, where it met the bed through the frame and flickered as the wave passed; a slope that steep hides behind
    // the next wave, so the ray rises at least half as steeply as off still water.
    float3 r_world = sky_world_from_view(reflect(-v, n_mirror));
    r_world.y = max(r_world.y, 0.5 * max(v_world.y, 0));
    r_world = normalize(r_world);
    float3 r = sky_view_from_world(r_world);
    float3 toward_sky = normalize(float3(r_world.x, max(r_world.y, 0.01), r_world.z));
    float4 clouds = cloud_sky.SampleLevel(linear_wrap, octahedron_uv(toward_sky), 0);
    // The share of the sky the bed under the pixel sees; 1 outside a traced shot.
    uint2 sky_size;
    traced_sky.GetDimensions(sky_size.x, sky_size.y);
    float sky_seen = sky_size.x > 0 ? traced_sky.Load(int3(pixel, 0)) : 1;
    float3 sky = (air_light(toward_sky) * sky_scale * (1 - saturate(clouds.a)) + max(clouds.rgb, 0)) * sky_seen;
    float4 met = reflected_scene(at, r);
    float3 mirrored = lerp(sky, met.rgb, met.a);

    // The bed through the water: the opaque scene behind, dimmed by the water between.
    float bed_depth = game_depth.Load(int3(pixel, 0));
    float path = bed_depth > 0 ? max(length(view_position(uv, bed_depth)) - length(at), 0) : 100;
    // Far out the depth buffer cannot part the bed from the surface, and the water read a few centimeters deep in bands,
    // showing the sunlit bed through it; past a hundred meters the water is taken to be at least a twentieth as deep as
    // it is far, which a sea's floor is at such a slant anyway.
    path = max(path, max(length(at) - 100, 0) * 0.05);
    // Near the end of the seabed the game draws, the water deepens over some 120 m of the surface instead of at once: past
    // it the depth buffer holds no bed, and the shallows' sunlit sand ended at a hard line against deep water.
    if (bed_depth > 0)
    {
        float reach = clamp(120 / max(pixel_m, 1e-3), 4, 160);
        float bedded = 0;
        [unroll] for (uint k = 0; k < 18; k++)
        {
            float angle = k * 2.3999632, radius = reach * (k % 3 + 1) / 3;
            int2 q = clamp(pixel + int2(float2(cos(angle), sin(angle)) * radius), int2(0, 0), int2(render_size.xy) - 1);
            bedded += game_depth.Load(int3(q, 0)) > 0 ? 1 : 0;
        }
        path = lerp(max(path, 100), path, smoothstep(0.3, 1, bedded / 18));
    }
    float3 absorb = float3(0.45, 0.07, 0.035) * (6 / water_clarity) + 0.01;
    float3 through = exp(-absorb * path);
    // The sun's or the moon's light here, whichever the game's shadows follow, from the mask; 1 without one.
    uint2 mask_size;
    shadow_mask.GetDimensions(mask_size.x, mask_size.y);
    float lit = mask_size.x > 0 ? shadow_mask.Load(int3(pixel, 0)).x : 1;

    // The bed is seen along the view ray bent by the surface, so ripples wobble it and still water lifts it: the bed is
    // taken as flat at its depth under the surface here, and the frame's pixel where the bent ray meets it shows it. A
    // pixel whose scene lies in front of the water, as a post standing in it, or off the frame, leaves the straight view.
    // Deep water past the frame's bed keeps the straight view, which its depth hides anyway.
    float3 v_down = -v_world;
    float depth_m = path * max(-v_down.y, 0.05);
    int2 bed_pixel = pixel;
    if (bed_depth > 0 && path < 30)
    {
        float3 q = at + sky_view_from_world(bent_offset(v_down, n_world, depth_m));
        float2 bed_uv = stored_of(q);
        int2 seen_pixel = int2(bed_uv * render_size.xy);
        if (all(bed_uv > 0) && all(bed_uv < 1))
        {
            float d = game_depth.Load(int3(seen_pixel, 0));
            if (d > 0 && length(view_position(bed_uv, d)) > length(at) + 0.02)
                bed_pixel = seen_pixel;
        }
    }
    float3 here = scene.Load(int3(pixel, 0));
    float3 bed = scene.Load(int3(bed_pixel, 0));
    // The sunlit bed takes the caustics the waves focus onto it: on the share of its light that is the sun's, as the
    // sky's light comes from every side and the waves do not gather it. They fade out in water deeper than a few meters,
    // whose depth and haze blur them.
    if (bed_depth > 0 && path < 30 && sky_toward_sun.y > 0)
    {
        float bed_lit = mask_size.x > 0 ? shadow_mask.Load(int3(bed_pixel, 0)).x : 1;
        float sun_light = luminance_of(sky_light_at(sky_viewer_radius(), sky_toward_sun.y)) * sky_toward_sun.y * bed_lit;
        float sky_light = luminance_of(air_light(float3(0, 1, 0))) * kSkyPi * sky_seen;
        float share = sun_light / max(sun_light + sky_light, 1e-6) * (1 - smoothstep(2, 8, depth_m));
        float3 bed_world = world + bent_offset(v_down, n_world, depth_m);
        bed *= 1 + share * (caustics(bed_world.xz, depth_m, pixel_m, field) - 1);
    }
    // The water's own color: the sky's and the sun's light scattered back by the water it lies in.
    float3 lit_by = (air_light(float3(0, 1, 0)) * kSkyPi * sky_seen + lit * (sky_light_at(sky_viewer_radius(), sky_toward_sun.y) * max(sky_toward_sun.y, 0)
        + sky_light_at(sky_viewer_radius(), sky_toward_moon.y) * sky_moon_illuminance * max(sky_toward_moon.y, 0))) * sky_scale;
    float3 body = lit_by * float3(0.004, 0.012, 0.014) * (1 - through);

    float3 sun = sky_light_at(sky_viewer_radius(), sky_toward_sun.y) * sky_scale;
    float3 moon = sky_light_at(sky_viewer_radius(), sky_toward_moon.y) * sky_moon_illuminance * sky_scale;
    float3 glints = lit * (glint(n_world, v_world, sky_toward_sun, sun) + glint(n_world, v_world, sky_toward_moon, moon));
    // The blend adds the change the water makes to the opaque scene, so what the game drew over that scene first, such as
    // ice it sorts before the water in some frames and after it in others, stays as it was.
    float3 water = min(fresnel * mirrored + glints + (1 - fresnel) * (body + bed * through), 60000);
    return float4(water - here, 0);
}
