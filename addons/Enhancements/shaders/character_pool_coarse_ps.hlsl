// The character light pass's second pooling draw (character_pool.hlsli): the fine cells of a coarse one.
#include "common.hlsli"
#include "character_pool.hlsli"

Texture2D<float4> fine_sun : register(t0);
Texture2D<float4> fine_light : register(t1);
Texture2D<float4> fine_sky : register(t2);

Pooled main(float4 position : SV_Position)
{
    int2 corner = int2(position.xy) * kPoolCoarse;
    float nearest = 1e9;
    [unroll] for (int v = 0; v < kPoolCoarse; v++)
    {
        [unroll] for (int u = 0; u < kPoolCoarse; u++)
        {
            float4 s = fine_sun.Load(int3(corner + int2(u, v), 0));    // zeros past the edge
            nearest = s.w > 0 ? min(nearest, s.z) : nearest;
        }
    }
    Pooled o;
    o.sun = 0;
    o.light = 0;
    o.open_sky = 0;
    if (nearest > 1e8)
        return o;
    float away = 0;
    [unroll] for (int y = 0; y < kPoolCoarse; y++)
    {
        [unroll] for (int x = 0; x < kPoolCoarse; x++)
        {
            int3 q = int3(corner + int2(x, y), 0);
            float4 s = fine_sun.Load(q);
            if (s.w <= 0)
                continue;
            float weight = saturate(1 - (s.z - nearest) / (max(nearest, 0.05) * kSkyTolerance));
            o.sun += float4(s.x, s.y, 0, s.w) * weight;
            away += s.z * s.w * weight;
            o.light += fine_light.Load(q) * weight;
            o.open_sky += fine_sky.Load(q) * weight;
        }
    }
    float mean_distance = o.sun.w > 0 ? away / o.sun.w : 0;
    float share = 1.0 / (kPoolCoarse * kPoolCoarse);
    o.sun *= share;
    o.sun.z = mean_distance;
    o.light *= share;
    o.open_sky *= share;
    return o;
}
