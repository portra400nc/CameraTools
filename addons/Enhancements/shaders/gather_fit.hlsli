// The gather's fit, which takes over from its filter's wide passes on world surfaces: a shot's 8 samples a pixel left the
// filter's three passes blotches on shaded snow, and passes wide enough to end them smeared the light over rock and ice,
// because it changes with the surface's direction from pixel to pixel (2026-12-02, checked against 1,024 samples a pixel).
// So the light is fitted as a linear function of the normal instead, at the center pixel of each cell of a grid, from the
// samples of some 100 pixels across at 4K, and every pixel evaluates the fits around it at its own normal:
//   gather_noise_ps.hlsl     the mean normal around each center, and how much the samples there differ from each other
//   gather_fit_ps.hlsl       the fit at each center over the centers around it, where the filter's second pass holds the
//                            mean of the 13x13 pixels around, so that every sample counts without the grid reading them
//   gather_refine_ps.hlsl    what that mean says past the fit, added as far as it is more than noise: contact light, narrow shade
//   apply_gather_ps.hlsl     fitted_light, at every pixel
// The grid's draws take few taps each: a cell shares no reads with its neighbors, and one that averaged 17x17 pixels of its
// own took 280 ms of the Deck's GPU at 4K, against 24 for a whole filter pass.
// Leaves' normals point every way over a few pixels, so they neither take the fit nor give to it, and keep the filter.
//
// A fit is seven targets, for the bounce B and the sky met K: each one's light at the center's own normal and how far
// below it a center in reach lay, its slope along x and how far above, and its slopes along y and z. The bounds keep a normal
// past those the fit saw, in a crease, from extrapolating to black or to a glare.
#include "gbuffer.hlsli"

static const int kFitReach = 6;             // the cells each way a fit takes
static const float kFitRidge = 2e-3;        // the slopes' damping, in normal squared
static const float kFilteredNoise = 1.0 / 129;   // the variance left of the samples' by the filter's two passes on a flat surface
static const float kFitNoise = 2;           // the residual counts for what its square exceeds this many noise variances by
static const float kFitCover = 0.3;         // a pixel whose four cells weigh less than this blends to the filter's result

// core/trace.cpp's gather_fit_cell.
int fit_cell() { return clamp(int(render_size.y / 270 + 0.5), 4, 16); }

int2 fit_center(int2 cell) { return min(cell * fit_cell() + fit_cell() / 2, int2(render_size.xy) - 1); }

float fit_luminance(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

float3 fit_normal(int2 pixel) { return normalize(normals.Load(int3(pixel, 0)).xyz * 2 - 1); }

bool fits(int2 pixel)
{
    if (any(pixel < 0) || any(pixel >= int2(render_size.xy)) || !(depth.Load(int3(pixel, 0)) > 0))
        return false;
    uint s = stencil.Load(int3(pixel, 0)).g;
    return is_world(s) && s != 136 && s != 137;
}

// blur_weight's, off leaves: a pixel's weight at q around one at view depth z with world normal n.
float fit_weight(int2 q, float z, float3 n)
{
    if (!fits(q))
        return 0;
    float near = saturate(1 - abs(view_position_at(q).z - z) / (max(-z, 0.05) * kDepthTolerance));
    float facing = dot(n, fit_normal(q)) * 0.5 + 0.5;
    return near * facing * facing;
}

struct Fit
{
    float4 light[2];    // B and K at the center's normal; how far below its luminance the fit may go
    float4 x[2];        // the slope along the normal's x; how far above
    float4 y[2];        // along y; the slope along z's red
    float2 z[2];        // the slope along z's green and blue
};

Texture2D<float4> fit_in[7] : register(t8);

Fit load_fit(int2 cell)
{
    Fit f;
    int3 at = int3(cell, 0);
    [unroll] for (int h = 0; h < 2; h++)
    {
        f.light[h] = fit_in[h].Load(at);
        f.x[h] = fit_in[2 + h].Load(at);
        f.y[h] = fit_in[4 + h].Load(at);
    }
    float4 z = fit_in[6].Load(at);
    f.z[0] = z.xy;
    f.z[1] = z.zw;
    return f;
}

// The fit's light h at a normal differing from the center's by away.
float3 fit_at(Fit f, int h, float3 away)
{
    float3 center = f.light[h].rgb;
    float3 light = max(center + f.x[h].rgb * away.x + f.y[h].rgb * away.y + float3(f.y[h].w, f.z[h]) * away.z, 0);
    float l = fit_luminance(light), m = fit_luminance(center);
    float bounded = max(clamp(l, m - f.light[h].w, m + f.x[h].w), 0);
    // Below the bound, the center's own color: the linear one's channels reach 0 one by one and would tint it.
    if (l < bounded && m > 0)
        return center * (bounded / m);
    return l > 1e-9 ? light * (bounded / l) : 0;
}

// A pixel's light from the four fits around it, weighted by its place between their centers and as the filter weighs: the
// share of it the pixel takes over the filter's result, 0 where no fit's center is like it, as on a slat narrower than a cell.
float fitted_light(int2 pixel, out float3 bounce, out float3 sky)
{
    bounce = 0;
    sky = 0;
    if (!fits(pixel))
        return 0;
    float z = view_position_at(pixel).z;
    float3 n = fit_normal(pixel);
    float2 at = float2(pixel - fit_cell() / 2) / fit_cell();
    int2 corner = int2(floor(at)), grid = (int2(render_size.xy) + fit_cell() - 1) / fit_cell();
    float2 part = at - corner;
    float total = 0;
    [unroll] for (int k = 0; k < 4; k++)
    {
        int2 side = int2(k & 1, k >> 1), cell = corner + side;
        if (any(cell < 0) || any(cell >= grid))
            continue;
        int2 center = fit_center(cell);
        float2 between = lerp(1 - part, part, float2(side));
        float weight = between.x * between.y * fit_weight(center, z, n);
        if (weight <= 0)
            continue;
        Fit f = load_fit(cell);
        float3 away = n - fit_normal(center);
        bounce += fit_at(f, 0, away) * weight;
        sky += fit_at(f, 1, away) * weight;
        total += weight;
    }
    if (total <= 0)
        return 0;
    bounce /= total;
    sky /= total;
    return min(total / kFitCover, 1);
}
