// The waves' column pass (waves_cs.hlsli): the rows transformed along z into each tile's slopes, written with their
// squares' sum, so the mip levels' filtering keeps the slope variance a texel averages away (LEAN mapping), and its
// heights.
#include "waves_cs.hlsli"

Texture2D<float4> rows : register(t1);
RWTexture2D<float4> slopes0 : register(u0);
RWTexture2D<float4> slopes1 : register(u1);
RWTexture2D<float4> slopes2 : register(u2);

[numthreads(128, 1, 1)]
void main(uint3 group : SV_GroupID, uint thread : SV_GroupIndex)
{
    uint x = group.x, tile = group.y;
    [unroll] for (uint i = 0; i < 2; i++)
    {
        uint y = thread + i * 128;
        wave_line[wave_reversed(y)] = rows.Load(int3(x, tile * kWaveTexels + y, 0));
    }
    wave_fft(thread);
    [unroll] for (uint j = 0; j < 2; j++)
    {
        uint y = thread + j * 128;
        float4 s = wave_line[y];
        float4 texel = float4(s.xy, dot(s.xy, s.xy), s.z);
        if (tile == 0)
            slopes0[uint2(x, y)] = texel;
        else if (tile == 1)
            slopes1[uint2(x, y)] = texel;
        else
            slopes2[uint2(x, y)] = texel;
    }
}
