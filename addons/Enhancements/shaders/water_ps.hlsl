// Physical water, drawn in place of the game's water pixel shaders with their geometry, so only the water's light is
// ours, added to the target as the change it makes to the opaque scene: the bed, dimmed by the water's depth and filled
// with the water's own color as Clarity sets it,
// and, by Fresnel's law, what the surface mirrors on small waves: the scene in front of it where the frame shows it,
// else the physical sky and the clouds in it, and the sun's and the moon's glints. The frame lights the bed as if no
// water lay over it, so the bed's light is put back as the water passes it on: the light's share focused by the surface
// into caustics (caustics_cs.hlsl) and absorbed on the way down, and the sky's share absorbed too; a traced shot's shadows on the bed
// already follow the light bent through the surface. The glints and the light in the water's own color take the shadow at the
// surface. In a traced shot the sky's light in the water's own color, and the sky the surface mirrors where the frame
// shows nothing, take the share of the sky the bed under the pixel sees, so water under a deck or a bridge darkens with
// it instead of glowing as open water. Everything is in the physical sky's units, so the water darkens with the night as
// the sky does.
#include "common.hlsli"
#include "sky.hlsli"
#include "sky_octahedron.hlsli"
#include "sky_camera.hlsli"
#include "water_surface.hlsli"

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
Texture2D<float2> caustic_light : register(t25);    // caustics_ps.hlsl's light on the bed through the waves, and through flat water, of the frame before
SamplerState linear_wrap : register(s3);

static const float kWaterF0 = 0.02;                 // Fresnel at normal incidence, water against air
static const uint kReflectSteps = 48;

float3 air_light(float3 view)
{
    float2 uv = sky_view_uv(view);
    float cs = dot(view, sky_toward_sun), cm = dot(view, sky_toward_moon);
    return view_rest.SampleLevel(linear_wrap, uv, 0).rgb
        + view_sun_rayleigh.SampleLevel(linear_wrap, uv, 0).rgb * sky_rayleigh_phase(cs) + view_sun_mie.SampleLevel(linear_wrap, uv, 0).rgb * sky_mie_phase(cs)
        + view_moon_rayleigh.SampleLevel(linear_wrap, uv, 0).rgb * sky_rayleigh_phase(cm) + view_moon_mie.SampleLevel(linear_wrap, uv, 0).rgb * sky_mie_phase(cm);
}

// A light's glint off the waves: GGX with the roughness of the ripples too small to draw, whose slope variance is hidden,
// over the capillary waves under six centimeters that nothing draws, Fresnel at the half vector.
float3 glint(float3 n, float3 v, float3 l, float3 light, float hidden)
{
    float nl = dot(n, l), nv = max(dot(n, v), 0.05);
    if (nl <= 0)
        return 0;
    float3 h = normalize(l + v);
    float a2 = 1e-4 + 2 * hidden, nh = saturate(dot(n, h));
    float d = a2 / (kSkyPi * pow(nh * nh * (a2 - 1) + 1, 2));
    float f = kWaterF0 + (1 - kWaterF0) * pow(1 - saturate(dot(v, h)), 5);
    return light * d * f * nl / (4 * nv);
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

// The shadow mask's light at the bed point offset world meters from the surface point at (view space), where the frame
// shows that bed; fallback where the point is off the frame or something in front of it, such as a deck seen from
// above, hides it, or where the offset reaches too far to trust a flat bed.
float mask_at(float3 at, float3 offset, float tolerance, float fallback)
{
    float3 q = at + sky_view_from_world(offset);
    float2 q_uv = stored_of(q);
    if (length(offset.xz) > 4 || q.z > -0.05 || any(q_uv <= 0) || any(q_uv >= 1))
        return fallback;
    int2 q_pixel = int2(q_uv * render_size.xy);
    float d = game_depth.Load(int3(q_pixel, 0));
    if (d <= 0 || length(view_position(q_uv, d)) < length(q) - tolerance)
        return fallback;
    return shadow_mask.Load(int3(q_pixel, 0)).x;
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
    float3 world = water_world_of(at);
    float3 v = -normalize(at);
    float3 v_world = sky_world_from_view(v);
    // The meters a pixel covers on the water here, across the view, and along it on the level surface.
    float pixel_m = length(at) / max(projection_scale, 1);
    WaveField field = wave_field(world.xz);
    // One surface, the waves' and the ripples' on them, for the reflections, the glints, the bed through it and, in
    // caustics_cs.hlsl, the caustics.
    float hidden;
    float2 slope = surface_slope(world.xz, pixel_m, water_footprint(at, v_world), field, hidden);
    float3 n_world = normalize(float3(-slope.x, 1, -slope.y));
    float3 n = normalize(sky_view_from_world(n_world));
    float nv = saturate(dot(n, v));
    float fresnel = kWaterF0 + (1 - kWaterF0) * pow(1 - nv, 5);

    // What the surface mirrors: the frame, else the sky. At a low view a long wave tilts the mirrored ray down into the
    // water, where it met the bed through the frame and flickered as the wave passed; a slope that steep hides behind
    // the next wave, so the ray rises at least half as steeply as off still water.
    float3 r_world = sky_world_from_view(reflect(-v, n));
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
    // The view ray bends toward the vertical as it enters, so it crosses less water to the bed than the straight ray
    // through the depth buffer's bed: at a low view about a quarter. Deep water, whose bed is far or not drawn, keeps
    // the straight path: its depth is a stand-in that hides the missing seabed.
    float3 v_down = -v_world;
    float depth_m = path * max(-v_down.y, 0.05);
    float3 view_in = refract(v_down, float3(0, 1, 0), 1 / kWaterIor);
    float bend = lerp(max(-v_down.y, 0.05) / max(-view_in.y, 0.05), 1, smoothstep(10, 30, path));
    float3 through = exp(-absorb * path * bend);
    // The sun's or the moon's light here, whichever the game's shadows follow, from the mask; 1 without one.
    uint2 mask_size;
    shadow_mask.GetDimensions(mask_size.x, mask_size.y);
    float lit = mask_size.x > 0 ? shadow_mask.Load(int3(pixel, 0)).x : 1;
    bool sun_casts = sky_toward_sun.y > 0;
    float3 toward_light = sun_casts ? sky_toward_sun : sky_toward_moon;
    float3 light = sun_casts ? sky_light_at(sky_viewer_radius(), sky_toward_sun.y)
        : sky_light_at(sky_viewer_radius(), sky_toward_moon.y) * sky_moon_illuminance;
    bool shallow = bed_depth > 0 && path < 30;
    // The light bent into the water: its way down from a point of the surface.
    float3 flat = refract(-toward_light, float3(0, 1, 0), 1 / kWaterIor);
    // The light at the surface: the mask's at the bed point the light reaches through it, as a traced shot's mask
    // follows the light bent into the water (trace_common.hlsli's water_entry_of). The mask at the pixel is the bed's
    // straight under the view, so a deck's shadow on the bed darkened the glints and the water's glow beside the
    // shadow's edge on the surface.
    float tolerance = max(0.15, 0.3 * depth_m);
    float lit_surface = shallow && mask_size.x > 0 && toward_light.y > 0.05 ? mask_at(at, flat * (depth_m / max(-flat.y, 0.05)), tolerance, lit) : lit;

    // The bed is seen along the view ray bent by the surface, so ripples wobble it and still water lifts it: the bed is
    // taken as flat at its depth under the surface here, and the frame's pixel where the bent ray meets it shows it. A
    // pixel whose scene lies in front of the water, as a post standing in it, or off the frame, leaves the straight view.
    // Deep water past the frame's bed keeps the straight view, which its depth hides anyway.
    float3 bed_offset = bent_offset(v_down, n_world, depth_m);
    int2 bed_pixel = pixel;
    if (bed_depth > 0 && path < 30)
    {
        float3 q = at + sky_view_from_world(bed_offset);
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
    // The frame lights the bed with no water over it, as a path tracer does when water lets its shadow rays through:
    // its light is taken apart into the light's share and the sky's and each put back as the water passes it on. A
    // traced shot's shadows already follow the light bent through the surface. The waves and ripples focus the light into
    // caustics (caustics_cs.hlsl), it loses what Fresnel reflects as it enters, and the water absorbs it on the way down as on the way up;
    // the sky's light comes from every side through the surface, about 1.15 depths of water on average, and loses some
    // 7% to Fresnel. Sunlight is never put on a bed the frame shaded: its shade holds
    // bounce light no model here knows, and sunlight put on it by the ratio of sun to sky came out brighter than the
    // sunlit bed beside it.
    if (shallow)
    {
        float bed_lit = mask_size.x > 0 ? shadow_mask.Load(int3(bed_pixel, 0)).x : 1;
        float3 sky_light = air_light(float3(0, 1, 0)) * kSkyPi * sky_seen;
        float3 direct = light * max(toward_light.y, 0) * bed_lit;
        float3 down_sky = sky_light * exp(-absorb * depth_m * 1.15) * 0.934;
        float3 down_light = 0;
        if (toward_light.y > 0.05)
        {
            // The caustics caustics_ps.hlsl drew on the bed through this surface, against flat water's: 1 where it drew none.
            uint2 caustic_size;
            caustic_light.GetDimensions(caustic_size.x, caustic_size.y);
            float2 drawn = caustic_size.x > 0 ? caustic_light.Load(int3(bed_pixel, 0)) : float2(1, 1);
            float focus = drawn.y > 0.25 ? drawn.x / drawn.y : 1;
            float enter = 1 - (kWaterF0 + (1 - kWaterF0) * pow(1 - toward_light.y, 5));
            down_light = direct * focus * enter * exp(-absorb * depth_m / max(-flat.y, 0.05));
        }
        bed *= (down_light + down_sky) / max(direct + sky_light, 1e-9);
    }
    // The water's own color: the sky's and the light's scattered back by the water it lies in.
    float3 lit_by = (air_light(float3(0, 1, 0)) * kSkyPi * sky_seen + lit_surface * (sky_light_at(sky_viewer_radius(), sky_toward_sun.y) * max(sky_toward_sun.y, 0)
        + sky_light_at(sky_viewer_radius(), sky_toward_moon.y) * sky_moon_illuminance * max(sky_toward_moon.y, 0))) * sky_scale;
    float3 body = lit_by * float3(0.004, 0.012, 0.014) * (1 - through);

    float3 sun = sky_light_at(sky_viewer_radius(), sky_toward_sun.y) * sky_scale;
    float3 moon = sky_light_at(sky_viewer_radius(), sky_toward_moon.y) * sky_moon_illuminance * sky_scale;
    float3 glints = lit_surface * (glint(n_world, v_world, sky_toward_sun, sun, hidden) + glint(n_world, v_world, sky_toward_moon, moon, hidden));
    // The blend adds the change the water makes to the opaque scene, so what the game drew over that scene first, such as
    // ice it sorts before the water in some frames and after it in others, stays as it was.
    float3 water = min(fresnel * mirrored + glints + (1 - fresnel) * (body + bed * through), 60000);
    return float4(water - here, 0);
}
