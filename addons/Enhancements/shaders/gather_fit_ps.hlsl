// The gather's fit, second draw (gather_fit.hlsli): at each cell's center the least squares fit of the filtered light at
// the centers around it, every other one, to 1 and their mean normals' distance from the center's own, weighted by the
// distance on screen and as the filter weighs.
#include "gather_fit.hlsli"

Texture2D<float4> bounce_in : register(t5);     // B after the filter's second pass
Texture2D<float4> sky_in : register(t6);        // K after it
Texture2D<float4> normal_in : register(t7);

struct Targets
{
    float4 bounce : SV_Target0;
    float4 sky : SV_Target1;
    float4 bounce_x : SV_Target2;
    float4 sky_x : SV_Target3;
    float4 bounce_y : SV_Target4;
    float4 sky_y : SV_Target5;
    float4 z : SV_Target6;
};

Targets main(float4 position : SV_Position)
{
    Targets o = (Targets)0;
    int2 cell = int2(position.xy);
    int2 center = fit_center(cell);
    if (!fits(center))
        return o;
    int2 grid = (int2(render_size.xy) + fit_cell() - 1) / fit_cell();
    float view_z = view_position_at(center).z;
    float3 n = fit_normal(center);
    float4x4 a = 0;
    float4x3 b[2] = { (float4x3)0, (float4x3)0 };
    float2 least = 1e9, most = 0;
    [loop] for (int y = -kFitReach; y <= kFitReach; y++)
    {
        [loop] for (int x = -kFitReach; x <= kFitReach; x++)
        {
            float disc = 1 - float(x * x + y * y) / ((kFitReach + 0.5) * (kFitReach + 0.5));
            int2 q = cell + int2(x, y);
            if (((x + y) & 1) != 0 || disc <= 0 || any(q < 0) || any(q >= grid))
                continue;
            int2 at = fit_center(q);
            float weight = disc * fit_weight(at, view_z, n);
            if (weight <= 0)
                continue;
            float3 light[2] = { bounce_in.Load(int3(at, 0)).rgb, sky_in.Load(int3(at, 0)).rgb };
            float4 v = float4(1, normal_in.Load(int3(q, 0)).xyz - n);
            if (weight > 0.02)
            {
                float2 l = float2(fit_luminance(light[0]), fit_luminance(light[1]));
                least = min(least, l);
                most = max(most, l);
            }
            [unroll] for (int r = 0; r < 4; r++)
            {
                a[r] += weight * v[r] * v;
                b[0][r] += weight * v[r] * light[0];
                b[1][r] += weight * v[r] * light[1];
            }
        }
    }
    float damping = a[0][0] * kFitRidge;
    a[1][1] += damping;
    a[2][2] += damping;
    a[3][3] += damping;
    // Gauss-Jordan; the matrix is positive definite.
    [unroll] for (int p = 0; p < 4; p++)
    {
        float scale = 1 / a[p][p];
        a[p] *= scale;
        b[0][p] *= scale;
        b[1][p] *= scale;
        [unroll] for (int r = 0; r < 4; r++)
        {
            if (r == p)
                continue;
            float m = a[r][p];
            a[r] -= m * a[p];
            b[0][r] -= m * b[0][p];
            b[1][r] -= m * b[1][p];
        }
    }
    float3 bounce = max(b[0][0], 0), sky = max(b[1][0], 0);
    float2 m = float2(fit_luminance(bounce), fit_luminance(sky));
    float2 below = max(m - least, 0), above = max(most - m, 0);
    o.bounce = float4(bounce, below.x);
    o.sky = float4(sky, below.y);
    o.bounce_x = float4(b[0][1], above.x);
    o.sky_x = float4(b[1][1], above.y);
    o.bounce_y = float4(b[0][2], b[0][3].r);
    o.sky_y = float4(b[1][2], b[1][3].r);
    o.z = float4(b[0][3].gb, b[1][3].gb);
    return o;
}
