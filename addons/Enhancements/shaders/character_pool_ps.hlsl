// The character light pass's first pooling draw (character_pool.hlsli): the trace's sums over a fine cell's pixels.
#include "character_light.hlsli"
#include "character_pool.hlsli"

StructuredBuffer<float4> history : register(t9);        // the trace's: occlusion sum, sun sum, their counts
StructuredBuffer<float4> gather_hit : register(t10);    // the gather's hits' light summed
StructuredBuffer<float4> gather_sky : register(t11);    // the misses' sky summed, and the misses

cbuffer GatherApply : register(b2)
{
    float4 gather_apply;        // strength, ...
    uint4 gather_modes;
    float4 sky_harmonics[9];    // core/light.h's SkyMap::harmonics: the sky map's light on a surface of normal n over pi
};

float3 sky_light(float3 n)
{
    return sky_harmonics[0].rgb + sky_harmonics[1].rgb * n.y + sky_harmonics[2].rgb * n.z + sky_harmonics[3].rgb * n.x + sky_harmonics[4].rgb * (n.x * n.y)
        + sky_harmonics[5].rgb * (n.y * n.z) + sky_harmonics[6].rgb * (3 * n.z * n.z - 1) + sky_harmonics[7].rgb * (n.x * n.z)
        + sky_harmonics[8].rgb * (n.x * n.x - n.y * n.y);
}

// The view distance of a character pixel, 0 elsewhere.
float distance_of(int2 q)
{
    if (any(q >= int2(render_size.xy)) || depth.Load(int3(q, 0)) <= 0 || !is_character(stencil.Load(int3(q, 0)).g))
        return 0;
    return -view_position_at(q).z;
}

Pooled main(float4 position : SV_Position)
{
    int cell = pool_cell();
    int2 corner = int2(position.xy) * cell;
    float nearest = 1e9;
    [loop] for (int v = 0; v < cell; v++)
    {
        [loop] for (int u = 0; u < cell; u++)
        {
            float d = distance_of(corner + int2(u, v));
            nearest = d > 0 ? min(nearest, d) : nearest;
        }
    }
    Pooled o;
    o.sun = 0;
    o.light = 0;
    o.open_sky = 0;
    if (nearest > 1e8)
        return o;
    float away = 0;
    [loop] for (int y = 0; y < cell; y++)
    {
        [loop] for (int x = 0; x < cell; x++)
        {
            int2 q = corner + int2(x, y);
            float d = distance_of(q);
            if (d <= 0)
                continue;
            float weight = saturate(1 - (d - nearest) / (max(nearest, 0.05) * kSunTolerance));
            if (weight <= 0)
                continue;
            uint at = uint(q.y) * uint(render_size.x) + uint(q.x);
            float4 h = history[at];
            if (!(h.z > 0) && !(h.w > 0))
                continue;
            o.sun += float4(h.y, h.w, 0, 1) * weight;
            away += d * weight;
            o.light.w += h.x * weight;
            o.open_sky.w += h.z * weight;
            if (traced.y > 0.5 && h.z > 0)
            {
                o.light.rgb += (gather_sky[at].rgb + gather_apply.x * gather_hit[at].rgb) * weight;
                o.open_sky.rgb += max(sky_light(normalize(normals.Load(int3(q, 0)).xyz * 2 - 1)), 1e-4) * h.z * weight;
            }
        }
    }
    float mean_distance = o.sun.w > 0 ? away / o.sun.w : 0;
    float share = 1.0 / (cell * cell);
    o.sun *= share;
    o.sun.z = mean_distance;
    o.light *= share;
    o.open_sky *= share;
    return o;
}
