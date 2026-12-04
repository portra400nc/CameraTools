// The shutter's trails, step two: the window's whole frames and accum_partial's share of the one before them, averaged
// and times accum_gain, over the whole HDR scene.
#include "common.hlsli"

Texture2D<float4> window : register(t0);    // rgb: the sum of the whole frames' averages, a: how many there are
Texture2D<float4> partial : register(t1);   // unbound while no frame lies before them

float3 main(float4 position : SV_Position) : SV_Target0
{
    int3 pixel = int3(position.xy, 0);
    float4 w = window.Load(pixel) + accum_partial * partial.Load(pixel);
    return w.rgb / max(w.a, 1e-6) * accum_gain;
}
