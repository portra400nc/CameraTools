// What the reflection kernel and its apply draw agree on. keep is 1 - gloss. A gloss of 0 keeps the stored roughness, and of 1
// mirrors. Between them roughness has a floor, so a floor the rain made smooth still blurs its bumps a little: 0.12 at a gloss of 0.5.
#ifndef REFLECT_COMMON_HLSLI
#define REFLECT_COMMON_HLSLI

float reflect_roughness_of(float smoothness, float keep)
{
    return max((1.0f - smoothness) * keep, 0.48f * (1.0f - keep) * keep);
}

// A water pixel's sum in reflect_sum (reflect.hlsli): the light its mirrored ray met in rgb, over the samples that met
// something, and in w its samples past kWaterSamples, negative where the ray met the sky. The ray leaves along the one
// direction water_ps.hlsl mirrored for the pixel, so it meets the same thing every sample. Other pixels hold their light
// and their samples.
static const float kWaterSamples = 1048576.0f;
bool reflect_water_of(float w) { return abs(w) >= kWaterSamples; }
float reflect_count_of(float w) { return abs(w) >= kWaterSamples ? abs(w) - kWaterSamples : w; }

// A unit direction in 32 bits, octahedral, 16 bits a coordinate: water_ps.hlsl's mirrored ray for the reflection kernel.
uint mirror_bits_of(float3 d)
{
    float3 a = d * (1.0f / (abs(d.x) + abs(d.y) + abs(d.z)));
    float2 o = float2(a.x, a.z);
    if (a.y < 0.0f)
        o = float2((1.0f - abs(a.z)) * (a.x >= 0.0f ? 1.0f : -1.0f), (1.0f - abs(a.x)) * (a.z >= 0.0f ? 1.0f : -1.0f));
    uint2 q = uint2(saturate(o.x * 0.5f + 0.5f) * 65535.0f + 0.5f, saturate(o.y * 0.5f + 0.5f) * 65535.0f + 0.5f);
    return q.x | (q.y << 16u);
}

float3 mirror_direction_of(uint bits)
{
    float2 o = float2(float(bits & 65535u) * (2.0f / 65535.0f) - 1.0f, float(bits >> 16u) * (2.0f / 65535.0f) - 1.0f);
    float3 d = float3(o.x, 1.0f - abs(o.x) - abs(o.y), o.y);
    if (d.y < 0.0f)
        d = float3((1.0f - abs(o.y)) * (o.x >= 0.0f ? 1.0f : -1.0f), d.y, (1.0f - abs(o.x)) * (o.y >= 0.0f ? 1.0f : -1.0f));
    return normalize(d);
}

#endif
