// The waves' slopes, made fresh each frame for water_surface.hlsli: the wind's spectrum over three square tiles of the
// water, each kWaveTexels a side, turned into slopes by an inverse FFT, a row pass (waves_rows_cs.hlsl) and a column pass
// (waves_columns_cs.hlsl). The spectrum is Phillips', spread around the wind as Cox and Munk's slopes lean (core/waves.cpp), damped under a few
// millimeters and scaled so the slopes' mean square is Cox and Munk's for a clean sea in the wind (core/waves.h), as
// tests/blender_water_reference.py makes Cycles' waves. Each tile holds its own band of wavenumbers, so every wave is in
// one tile only. The two slopes are the real and imaginary parts of one transform, both fields being real; the heights
// are a second transform beside it, for water_ps.hlsl's march to the wave the eye meets.
#ifndef WAVES_CS_HLSLI
#define WAVES_CS_HLSLI

static const uint kWaveTexels = 256;
static const uint kWaveTiles = 3;

cbuffer WaveConstants : register(b0)
{
    float4 wave_tile;       // each tile's side in meters
    float4 wave_band;       // the wavenumbers, per meter, where the tiles' bands meet: tile 0 from .x to .y, 1 to .z, 2 to
                            // its Nyquist
    float2 wave_wind;       // the wind's direction in world x and z
    float wave_amplitude;   // the spectrum's scale, so the slopes' mean square comes out as Cox and Munk's
    float wave_peak;        // Phillips' L, the wind's speed squared over g, in meters
    float wave_damping;     // the length under which the waves die away, in meters
    float wave_time;        // seconds, modulo the period wave_omega_step repeats in
    float wave_omega_step;  // the angular frequencies are whole multiples of it, so the waves repeat exactly
    float wave_spread;      // the lean to the wind: (1 + wave_spread cos 2a) / 2 at a from it
};

StructuredBuffer<float2> wave_noise : register(t0);    // a standard normal complex number a texel of each tile

float2 complex_mul(float2 a, float2 b) { return float2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x); }

// The signed wavenumber index of texel j along a side: 0 to half, then the negative half.
int wave_index(uint j) { return j < kWaveTexels / 2 ? int(j) : int(j) - int(kWaveTexels); }

// The amplitude a tile's texel at wavenumber k, per meter, holds: Phillips' spectrum over the texel's cell of the
// wavenumber plane, or 0 outside the tile's band.
float wave_amplitude_at(float2 k, uint tile)
{
    float kk = length(k);
    float lo = tile == 0 ? wave_band.x : tile == 1 ? wave_band.y : wave_band.z;
    float hi = tile == 0 ? wave_band.y : tile == 1 ? wave_band.z : 1e30;
    if (kk < lo || kk >= hi || kk <= 0)
        return 0;
    float cosine = dot(k / kk, wave_wind);
    float cell = 6.2831853 / wave_tile[tile];
    float phillips = exp(-1 / (kk * wave_peak * kk * wave_peak)) / (kk * kk * kk * kk) * 0.5 * (1 + wave_spread * (2 * cosine * cosine - 1))
        * exp(-kk * kk * wave_damping * wave_damping);
    return sqrt(wave_amplitude * phillips * 0.5) * cell;
}

// Tile tile's spectra at texel (x, y) at wave_time: in .xy i k times Tessendorf's h(k, t) = h0(k) e^(i w t) +
// conj(h0(-k)) e^(-i w t), the x slope's in the real part and the z slope's times i in the imaginary part; in .zw h itself.
float4 slope_spectrum(uint x, uint y, uint tile)
{
    int2 m = int2(wave_index(x), wave_index(y));
    if (m.x == -int(kWaveTexels / 2) || m.y == -int(kWaveTexels / 2))
        return 0;
    float2 k = float2(m) * (6.2831853 / wave_tile[tile]);
    float amplitude = wave_amplitude_at(k, tile);
    if (amplitude == 0)
        return 0;
    uint2 mirror = uint2((kWaveTexels - x) % kWaveTexels, (kWaveTexels - y) % kWaveTexels);
    uint base = tile * kWaveTexels * kWaveTexels;
    float2 h0 = wave_noise[base + y * kWaveTexels + x] * amplitude;
    float2 h0_mirror = wave_noise[base + mirror.y * kWaveTexels + mirror.x] * amplitude;
    float kk = length(k);
    float omega = sqrt(9.81 * kk + 7.28e-5 * kk * kk * kk);
    omega = max(round(omega / wave_omega_step), 1) * wave_omega_step;
    float phase = omega * wave_time;
    float2 turn = float2(cos(phase), sin(phase));
    float2 h = complex_mul(h0, turn) + complex_mul(float2(h0_mirror.x, -h0_mirror.y), float2(turn.x, -turn.y));
    // i kx h + i (i kz h) = i kx h - kz h.
    return float4(float2(-k.x * h.y, k.x * h.x) - k.y * h, h);
}

// An inverse FFT of kWaveTexels points in groupshared memory, by kWaveTexels / 2 threads: the points were stored at
// their bit-reversed places, and each stage's butterflies combine pairs half a span apart.
groupshared float4 wave_line[kWaveTexels];   // two lines of complex numbers, .xy and .zw

void wave_fft(uint thread)
{
    [unroll] for (uint span = 2; span <= kWaveTexels; span *= 2)
    {
        GroupMemoryBarrierWithGroupSync();
        uint half_span = span / 2, at = thread % half_span;
        uint a = (thread / half_span) * span + at, b = a + half_span;
        float angle = 6.2831853 * float(at) / float(span);
        float2 twiddle = float2(cos(angle), sin(angle));
        float4 odd = float4(complex_mul(wave_line[b].xy, twiddle), complex_mul(wave_line[b].zw, twiddle));
        float4 even = wave_line[a];
        wave_line[a] = even + odd;
        wave_line[b] = even - odd;
    }
    GroupMemoryBarrierWithGroupSync();
}

// j's eight bits in reverse order.
uint wave_reversed(uint j)
{
    j = ((j & 0xF0u) >> 4) | ((j & 0x0Fu) << 4);
    j = ((j & 0xCCu) >> 2) | ((j & 0x33u) << 2);
    return ((j & 0xAAu) >> 1) | ((j & 0x55u) << 1);
}

#endif
