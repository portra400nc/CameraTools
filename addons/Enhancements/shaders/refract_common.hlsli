// What water_ps.hlsl and the refraction kernel (refract_cs.hlsl) agree on: the light leaving the bed under each water
// pixel, as water_ps relit it under the water, beside the pixel's mirrored ray, and the refraction's sums.
#ifndef REFRACT_COMMON_HLSLI
#define REFRACT_COMMON_HLSLI
#include "reflect_common.hlsli"

// The bed's light in 32 bits, shared-exponent RGB9E5. 0 is no light written there; a black bed keeps an exponent bit.
uint bed_bits_of(float3 c)
{
    c = clamp(c, 0.0f, 65408.0f);
    float top = max(max(c.x, c.y), c.z);
    int e = max(-16, int(floor(log2(max(top, 1.0e-30f))))) + 16;
    float step = exp2(float(e - 24));
    if (floor(top / step + 0.5f) >= 512.0f)
    {
        e++;
        step *= 2.0f;
    }
    uint3 m = uint3(min(floor(c / step + 0.5f), 511.0f));
    return max(m.x | (m.y << 9u) | (m.z << 18u) | (uint(e) << 27u), 1u << 27u);
}

float3 bed_light_of(uint bits)
{
    float step = exp2(float(int(bits >> 27u) - 24));
    return float3(float(bits & 511u), float((bits >> 9u) & 511u), float((bits >> 18u) & 511u)) * step;
}

// A water pixel's refraction sum (refract_cs.hlsl): the light its samples brought through the surface summed in rgb, and
// in w the samples, plus kWaterHitStride times those whose bed the frame showed. The rest stand for beds it hides.
float refract_count_of(float w) { return w - kWaterHitStride * floor(w / kWaterHitStride); }
float refract_seen_of(float w) { return floor(w / kWaterHitStride); }

#endif
