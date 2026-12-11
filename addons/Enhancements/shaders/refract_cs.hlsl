// The trace pass's fourth kernel, a traced shot's light through the physical water: a sample of each water pixel's way in.
// The view ray enters through a facet of the waves under the pixel, drawn from the same Beckmann lobe as the reflection
// kernel's mirrored rays (reflect.hlsli), bends by Snell's law and goes on through the scene to the bed it meets. Its light
// is the bed's there as water_ps.hlsl relit it under the water, read from the frame's pixel that shows that point, through
// the water on the way, times the facet's Fresnel transmission and 1 / n^2: radiance leaving the water spreads into the
// wider cone above it. water_ps bent one ray a pixel at the waves' mean slope through the frame, which drew the bed's
// shadows' and caustics' edges sharp and wobbled them less than the waves do (2026-12-09, against Cycles).
//
// The bent view meets the bed nearer the camera than the straight one, and at the bottom of a frame looking down into
// the water that bed lies past the frame's edge: there it meets band_cs.hlsl's band, and is lit here as water_ps lights
// the frame's beds, from the scene: its triangle's albedo, the sun come down through the water behind a ray to it, with
// the band's caustics, and the game's ambient light across 1.15 depths of water. Read from the frame only, those rays all
// fell back to water_ps's single bent ray, whose sharp caustics ended at a ragged line across the bottom fifth of the
// frame. A bed the frame hides behind something nearer, under a hull or the underwater side of an ice floe, is lit from
// the scene the same way. A sample whose bed neither shows nor hides, off the frame's sides or in a gap of what it drew,
// counts without light: water_ps fills its share with its own bent ray. Registers stay inside gpu.h's ranges: t0-t12, u0-u5, b0-b4.
#define ENHANCEMENTS_GATHER_WATER 0
#include "gather_bindings.hlsli"
#include "work_pixel.hlsli"
#include "refract_common.hlsli"
#include "band.hlsli"

cbuffer Reflect : register(b4)
{
    float4 reflect_params;  // w: the rays a pixel takes a step
    float4 scene_to_clip[4];  // the inverse of clip_rows
};

Texture2D<float2> band_caustics : register(t9); // caustic_resolve_ps.hlsl's light over the band, as caustics_seen holds it
Texture2D<float> band_depth : register(t10);    // band_cs.hlsl's beds
Texture2D<uint2> water_mirror : register(t12);  // water_ps.hlsl's mirrored ray and its bed's light
RWStructuredBuffer<float4> refract_sum : register(u5);

static const uint kRefractSalt = 0x5BE0CD19u;
static const uint kRefractSunSalt = 0x6A09E667u;
// How far the bent ray goes: as far as water_ps.hlsl draws the bed (its kBentReach).
static const float kRefractReach = 60.0f;

groupshared uint group_counts[3];

// The frame's or the band's point at reversed depth depth must be the hit q, as face_light_of takes a face's.
bool shows_hit(float3 shown, float3 q, float3 eye)
{
    return length(shown - q) <= 0.05f + 0.02f * length(q - eye);
}

float4 refract_sample_of(int2 pixel, uint index, uint lane, inout uint3 counts)
{
    float depth = load_depth(pixel);
    float water = water_depth_of(pixel, depth);
    float3 eye = XYZ(eye_position);
    float3 w = scene_position(pixel, water);
    float dist = length(w - eye);
    float3 view = (eye - w) / dist;
    uint bits = water_mirror.Load(int3(pixel, 0)).x;
    float3 n = normalize(view + mirror_direction_of(bits));
    float a2 = mirror_variance_of(bits);
    float nv = max(dot(view, n), 1.0e-4f);
    float3 m = n;
    float c = 1.0f, g1 = 1.0f;
    uint seed = pixel_seed_of(pixel, trace_tiles.w);
    if (a2 > 0.0f)
    {
        float2 u = sequence_point_of(seed, kRefractSalt, index);
        c = rsqrt(1.0f - a2 * log(max(1.0f - u.x, 1.0e-7f)));
        float sine = sqrt(max(0.0f, 1.0f - c * c));
        float phi = 6.28318531f * u.y;
        Basis b = basis_of(n);
        m = b.t * (sine * cos(phi)) + b.b * (sine * sin(phi)) + n * c;
        float a = nv / sqrt(a2 * max(1.0f - nv * nv, 1.0e-8f));
        g1 = a < 1.6f ? (3.535f * a + 2.181f * a * a) / (1.0f + 2.276f * a + 2.577f * a * a) : 1.0f;
    }
    float vm = dot(view, m);
    float3 t = refract(-view, m, 1.0f / kWaterIor);
    // A facet turned from the view, or one whose bent ray climbs into the next wave: the sample brings nothing.
    if (!(vm > 0.0f) || !(t.y < -1.0e-3f))
        return float4(0.0f, 0.0f, 0.0f, 1.0f);
    float weight = (1.0f - water_fresnel_of(vm)) * g1 * vm / (nv * c) / (kWaterIor * kWaterIor);
    float3 absorb = water_absorb_of();
    float level = w.y;
    // The view ray, then for a bed in the band its sun: up through the water to the surface, and on toward the sun. One
    // traversal in a loop, as gather.hlsli keeps one.
    float3 o = w + t * (0.005f + 1.0e-5f * dist);
    float3 d = t;
    float reach = kRefractReach;
    bool any_hit = false;
    uint mask = trace_counts.z & ~kWaterClass;
    float3 shade = float3(0.0f, 0.0f, 0.0f), sunlit = float3(0.0f, 0.0f, 0.0f), entry = o;
    LOOP for (uint step = 0u; step < 3u; step++)
    {
        BvhHit h = trace_bvh(o, d, reach, any_hit, mask, lane);
        counts += uint3(1u, h.guard, h.overflow);
        if (step > 0u)
        {
            // Something between the bed and the sun.
            if (h.prim != kNoHit)
                return float4(shade, 1.0f);
            if (step == 2u)
                return float4(shade + sunlit, 1.0f);
            o = entry + float3(0.0f, 0.01f, 0.0f);
            d = cone_direction_of(XYZ(sun_cone), sun_cone.w, sequence_point_of(seed, kRefractSunSalt + 1u, index));
            reach = kSunReach;
            continue;
        }
        // Into deep water the bed is past what the water lets through.
        if (h.prim == kNoHit)
            return float4(0.0f, 0.0f, 0.0f, 1.0f);
        float3 q = o + d * h.t;
        float3 through = water_through_of(absorb, h.t) * weight;
        float4 clip = float4(dot(scene_to_clip[0], float4(q, 1.0f)), dot(scene_to_clip[1], float4(q, 1.0f)),
            dot(scene_to_clip[2], float4(q, 1.0f)), dot(scene_to_clip[3], float4(q, 1.0f)));
        if (!(clip.w > 0.0f))
            return float4(0.0f, 0.0f, 0.0f, 0.0f);
        float2 ndc = clip.xy / clip.w;
        // Down the image from its top, whichever way the frame is stored.
        float2 at = float2((0.5f * ndc.x + 0.5f) * float(trace_render.x), (0.5f - 0.5f * ndc.y) * float(trace_render.y));
        if (at.x < 0.0f || !(at.x < float(trace_render.x)) || at.y < 0.0f)
            return float4(0.0f, 0.0f, 0.0f, 0.0f);
        // Where the frame shows the hit, its light is the frame's bed there as water_ps relit it. A hit the frame hides
        // behind something nearer, as the underwater side of an ice floe behind the floe's top, is lit from the scene as the
        // band's beds are, without the caustics: left unseen, it fell back to water_ps's bent ray through the frame, which
        // drew the water beyond a floe in streaks of the floe's color.
        float focus = 1.0f;
        if (at.y < float(trace_render.y))
        {
            int2 seen = int2(at);
            if (trace_render.z != 0u)
                seen.y = int(trace_render.y) - 1 - seen.y;
            float seen_depth = load_depth(seen);
            if (!(seen_depth > 0.0f))
                return float4(0.0f, 0.0f, 0.0f, 0.0f);
            float3 shown = scene_position(seen, seen_depth);
            if (shows_hit(shown, q, eye))
            {
                if (!(water_depth_of(seen, seen_depth) > 0.0f))
                    return float4(0.0f, 0.0f, 0.0f, 0.0f);
                uint bed = water_mirror.Load(int3(seen, 0)).y;
                if (bed == 0u)
                    return float4(0.0f, 0.0f, 0.0f, 0.0f);
                return float4(bed_light_of(bed) * through, 1.0f);
            }
            // Only a hit something nearer hides; one the frame shows nothing in front of is a gap in what it drew.
            if (!(length(shown - eye) < length(q - eye)))
                return float4(0.0f, 0.0f, 0.0f, 0.0f);
        }
        else
        {
            uint2 band_size;
            band_depth.GetDimensions(band_size.x, band_size.y);
            int2 row = int2(int(at.x), int(at.y) - int(trace_render.y));
            if (!(row.y < int(band_size.y)))
                return float4(0.0f, 0.0f, 0.0f, 0.0f);
            float band_at = band_depth.Load(int3(row, 0));
            if (!(band_at > 0.0f) || !shows_hit(band_position(row, band_at), q, eye))
                return float4(0.0f, 0.0f, 0.0f, 0.0f);
            float2 caustic = band_caustics.Load(int3(row, 0));
            focus = caustic.y > 0.5f ? caustic.x / caustic.y : 1.0f;
        }
        // The band's bed, or a hidden one, lit as water_ps.hlsl's relit_bed lights the frame's.
        uint4 r0 = triangle_row(h.prim, 0u);
        uint4 r1 = triangle_row(h.prim, 1u);
        uint4 r2 = triangle_row(h.prim, 2u);
        float3 hn = cross(float3(asfloat(r1.x), asfloat(r1.y), asfloat(r1.z)), float3(asfloat(r2.x), asfloat(r2.y), asfloat(r2.z)));
        hn = hn * (1.0f / max(length(hn), 1.0e-20f));
        if (dot(hn, d) > 0.0f)
            hn = -hn;
        float3 albedo = albedo_of(r1.w) * through;
        float depth_m = max(level - q.y, 0.0f);
        float3 ambient = XYZ(gather_ambient[0]) + XYZ(gather_ambient[1]) * hn.x + XYZ(gather_ambient[2]) * hn.y + XYZ(gather_ambient[3]) * hn.z;
        shade = albedo * ambient * water_through_of(absorb, depth_m * 1.15f) * 0.934f;
        float3 sunward = XYZ(gather_shade);
        float cosine = dot(hn, sunward);
        if (!(cosine > 0.0f) || !(sun_cone.w > 0.0f) || !(sunward.y > 0.05f))
            return float4(shade, 1.0f);
        float sun_down = sqrt(max(1.0f - (1.0f - sunward.y * sunward.y) / (kWaterIor * kWaterIor), 0.0025f));
        sunlit = albedo * XYZ(gather_sun) * (cosine * focus * (1.0f - water_fresnel_of(sunward.y))) * water_through_of(absorb, depth_m / sun_down);
        // Up to where the sun's bent light entered, the waves' spread with it, as trace.hlsli's sun rays from a bed climb.
        o = q + hn * (0.02f + 1.0e-4f * length(q - eye));
        entry = water_entry_of(o, sunward, level, gather_shade.w, seed, kRefractSunSalt, index);
        d = entry - o;
        reach = length(d);
        d = reach > 1.0e-4f ? d * (1.0f / reach) : sunward;
        any_hit = true;
    }
    return float4(shade, 1.0f);
}

[numthreads(8, 8, 1)]
void main(uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID, uint lane : SV_GroupIndex)
{
    if (lane < 3u)
        group_counts[lane] = 0u;
    GroupMemoryBarrierWithGroupSync();
    int2 pixel = work_pixel(group, thread, lane);
    uint3 counts = uint3(0u, 0u, 0u);
    // A pixel water_ps wrote no bed's light for, the first frames of a shot or water whose bed the frame does not draw,
    // takes no samples: counted unseen, the first frames' took 13% of a shot's from the beds it could see.
    if (pixel.x < int(trace_render.x) && pixel.y < int(trace_render.y) && water_depth_of(pixel, load_depth(pixel)) > 0.0f
        && water_mirror.Load(int3(pixel, 0)).y != 0u)
    {
        uint at = uint(pixel.y) * trace_render.x + uint(pixel.x);
        float4 sum = refract_sum[at];
        float count = refract_count_of(sum.w);
        if (count < min(float(gather_counts.x) * reflect_params.w, kWaterSampleCap))
        {
            float4 s = refract_sample_of(pixel, uint(count), lane, counts);
            refract_sum[at] = float4(sum.x + s.x, sum.y + s.y, sum.z + s.z, sum.w + 1.0f + kWaterHitStride * s.w);
        }
    }
    if (counts.x != 0u)
    {
        InterlockedAdd(group_counts[0], counts.x);
        InterlockedAdd(group_counts[1], counts.y);
        InterlockedAdd(group_counts[2], counts.z);
    }
    GroupMemoryBarrierWithGroupSync();
    if (lane < 3u && group_counts[lane] != 0u)
        InterlockedAdd(counters[kTraceCounterCount + lane], group_counts[lane]);
}
