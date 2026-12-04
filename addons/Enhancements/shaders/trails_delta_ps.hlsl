// The shutter's trails, step one: the newest video frame's average comes into the window's running sum and the frame
// leaving the window's whole frames goes out, drawn with additive blending into our RGBA32F window sum. The ring's
// R11G11B10 frames read alpha 1 and an unbound one reads 0, so alpha counts the whole frames the sum holds.
Texture2D<float4> newest : register(t0);
Texture2D<float4> leaving : register(t1);   // unbound until the window holds its whole frames

float4 main(float4 position : SV_Position) : SV_Target0
{
    int3 pixel = int3(position.xy, 0);
    return newest.Load(pixel) - leaving.Load(pixel);
}
