// The gather's fit, first draw (gather_fit.hlsli): around each cell's center, at 13 pixels over the 13x13 the filter's first two
// passes average, the mean normal, and the standard deviation the filtered light has from the samples' noise.
#include "gather_fit.hlsli"

Texture2D<float4> bounce_in : register(t5);     // B, f, unfiltered
Texture2D<float4> sky_in : register(t6);        // K, occlusion, unfiltered

struct Targets
{
    float4 normal : SV_Target0;
    float4 noise : SV_Target1;      // B's and K's, in luminance
};

Targets main(float4 position : SV_Position)
{
    Targets o;
    o.normal = 0;
    o.noise = 0;
    int2 center = fit_center(int2(position.xy));
    if (!fits(center))
        return o;
    float z = view_position_at(center).z;
    float3 n = fit_normal(center);
    float total = 0;
    float2 mean = 0, square = 0;
    [loop] for (int y = -2; y <= 2; y++)
    {
        [loop] for (int x = -2; x <= 2; x++)
        {
            if (((x + y) & 1) != 0)
                continue;
            int2 q = center + int2(x, y) * 3;
            float weight = fit_weight(q, z, n);
            if (weight <= 0)
                continue;
            float2 l = float2(fit_luminance(bounce_in.Load(int3(q, 0)).rgb), fit_luminance(sky_in.Load(int3(q, 0)).rgb));
            o.normal.xyz += fit_normal(q) * weight;
            mean += l * weight;
            square += l * l * weight;
            total += weight;
        }
    }
    // The center fits and counts with weight 1.
    o.normal /= total;
    mean /= total;
    // The deviation, not the variance, which at night falls below what a half float holds.
    o.noise.xy = sqrt(max(square / total - mean * mean, 0) * kFilteredNoise);
    return o;
}
