// The gather's fit, last draw on its grid (gather_fit.hlsli): each fit's light at the center's normal with the filtered light's
// difference from the fit, the residual, added by the share of its square, over the cells next to it, that noise does not
// explain. Flat shaded ground keeps the fit alone; a contact's glow or a narrow shade, which its neighbors show too, comes back.
#include "gather_fit.hlsli"

Texture2D<float4> noise_in : register(t0);
Texture2D<float4> bounce_in : register(t5);     // B after the filter's second pass
Texture2D<float4> sky_in : register(t6);        // K after it
Texture2D<float4> normal_in : register(t7);

struct Targets
{
    float4 bounce : SV_Target0;
    float4 sky : SV_Target1;
};

Targets main(float4 position : SV_Position)
{
    Targets o;
    int2 cell = int2(position.xy);
    o.bounce = 0;
    o.sky = 0;
    int2 center = fit_center(cell);
    if (!fits(center))
        return o;
    int2 grid = (int2(render_size.xy) + fit_cell() - 1) / fit_cell();
    float z = view_position_at(center).z;
    float3 n = fit_normal(center);
    float2 found = 0, noise = 0;
    float3 bounce = 0, sky = 0;
    [loop] for (int y = -1; y <= 1; y++)
    {
        [loop] for (int x = -1; x <= 1; x++)
        {
            int2 q = cell + int2(x, y);
            if (any(q < 0) || any(q >= grid))
                continue;
            int2 at = fit_center(q);
            float weight = fit_weight(at, z, n);
            if (weight <= 0)
                continue;
            // The fit is linear, so the mean of its light over the pixels the filter averaged is its light at their mean normal.
            Fit f = load_fit(q);
            float3 away = normal_in.Load(int3(q, 0)).xyz - fit_normal(at);
            float3 past_bounce = bounce_in.Load(int3(at, 0)).rgb - fit_at(f, 0, away), past_sky = sky_in.Load(int3(at, 0)).rgb - fit_at(f, 1, away);
            float2 l = float2(fit_luminance(past_bounce), fit_luminance(past_sky)), deviation = noise_in.Load(int3(q, 0)).xy;
            found += l * l * weight;
            noise += deviation * deviation * weight;
            if (x == 0 && y == 0)
            {
                bounce = past_bounce;
                sky = past_sky;
            }
        }
    }
    float2 share = saturate(1 - kFitNoise * noise / max(found, 1e-20));
    o.bounce = fit_in[0].Load(int3(cell, 0));
    o.sky = fit_in[1].Load(int3(cell, 0));
    o.bounce.rgb = max(o.bounce.rgb + share.x * bounce, 0);
    o.sky.rgb = max(o.sky.rgb + share.y * sky, 0);
    return o;
}
