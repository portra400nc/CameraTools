// The waves' row pass (waves_cs.hlsli): each row of a tile's slope spectrum transformed along x into rows.
#include "waves_cs.hlsli"

RWTexture2D<float4> rows : register(u0);    // the tiles side by side along y, kWaveTexels rows each: slopes, heights

[numthreads(128, 1, 1)]
void main(uint3 group : SV_GroupID, uint thread : SV_GroupIndex)
{
    uint y = group.x, tile = group.y;
    [unroll] for (uint i = 0; i < 2; i++)
    {
        uint x = thread + i * 128;
        wave_line[wave_reversed(x)] = slope_spectrum(x, y, tile);
    }
    wave_fft(thread);
    [unroll] for (uint j = 0; j < 2; j++)
    {
        uint x = thread + j * 128;
        rows[uint2(x, tile * kWaveTexels + y)] = wave_line[x];
    }
}
