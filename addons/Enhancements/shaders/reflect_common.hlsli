// What the reflection kernel and its apply draw agree on. keep is 1 - gloss. A gloss of 0 keeps the stored roughness, and of 1
// mirrors. Between them roughness has a floor, so a floor the rain made smooth still blurs its bumps a little: 0.12 at a gloss of 0.5.
#ifndef REFLECT_COMMON_HLSLI
#define REFLECT_COMMON_HLSLI

float reflect_roughness_of(float smoothness, float keep)
{
    return max((1.0f - smoothness) * keep, 0.48f * (1.0f - keep) * keep);
}

// A water pixel's sum in reflect_sum (reflect.hlsli): the light its mirrored rays met summed in rgb, and in w, below zero,
// -(1 + its samples + kWaterHitStride times those whose light rgb holds), water_ps.hlsl lighting the rest with its own
// sky. reflect.hlsli now keeps every sample's light, the sky's too. Its samples stop at kWaterSampleCap, which keeps w an exact integer. Other pixels hold their light and their
// samples, never below zero.
static const float kWaterHitStride = 4096.0f;
static const float kWaterSampleCap = 4095.0f;
bool reflect_water_of(float w) { return w < 0.0f; }
float reflect_hits_of(float w) { return w < 0.0f ? floor((-w - 1.0f) / kWaterHitStride) : 0.0f; }
float reflect_count_of(float w) { return w < 0.0f ? -w - 1.0f - kWaterHitStride * reflect_hits_of(w) : w; }

// water_ps.hlsl's mirrored ray for the reflection kernel, with the slope variance of the ripples under the pixel that the
// surface does not draw, in 32 bits: the direction octahedral, 13 bits a coordinate, and the variance's logarithm in 6,
// a quarter of an octave a step from 2^-17 up; 0 is a mirror.
uint mirror_bits_of(float3 d, float variance)
{
    float3 a = d * (1.0f / (abs(d.x) + abs(d.y) + abs(d.z)));
    float2 o = float2(a.x, a.z);
    if (a.y < 0.0f)
        o = float2((1.0f - abs(a.z)) * (a.x >= 0.0f ? 1.0f : -1.0f), (1.0f - abs(a.x)) * (a.z >= 0.0f ? 1.0f : -1.0f));
    uint2 q = uint2(saturate(o.x * 0.5f + 0.5f) * 8191.0f + 0.5f, saturate(o.y * 0.5f + 0.5f) * 8191.0f + 0.5f);
    uint v = variance > 0.0f ? uint(clamp(round((log2(variance) + 17.0f) * 4.0f), 1.0f, 63.0f)) : 0u;
    return q.x | (q.y << 13u) | (v << 26u);
}

float3 mirror_direction_of(uint bits)
{
    float2 o = float2(float(bits & 8191u) * (2.0f / 8191.0f) - 1.0f, float((bits >> 13u) & 8191u) * (2.0f / 8191.0f) - 1.0f);
    float3 d = float3(o.x, 1.0f - abs(o.x) - abs(o.y), o.y);
    if (d.y < 0.0f)
        d = float3((1.0f - abs(o.y)) * (o.x >= 0.0f ? 1.0f : -1.0f), d.y, (1.0f - abs(o.x)) * (o.y >= 0.0f ? 1.0f : -1.0f));
    return normalize(d);
}

float mirror_variance_of(uint bits)
{
    uint v = bits >> 26u;
    return v == 0u ? 0.0f : exp2(float(v) * 0.25f - 17.0f);
}

#endif
