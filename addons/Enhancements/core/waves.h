// The waves' spectrum (shaders/waves_cs.hlsli): the numbers its FFT passes take, and the noise they start from. Pure
// C++17 like caustics.h. The GPU side is in gpu.cpp.
#pragma once

#include <cstdint>
#include <vector>

namespace enhancements
{
    // As waves_cs.hlsli's: each tile's texels a side, and the tiles.
    constexpr uint32_t kWaveTexels = 256, kWaveTiles = 3;
    // Each tile's side at Wave size 100%, in meters, as water_surface.hlsli's: 62 m down to 8 mm waves, in sides with no
    // common period, so the tiles' repeats never line up.
    constexpr float kWaveTileSides[kWaveTiles] = { 61.7f, 7.93f, 1.03f };

    // waves_cs.hlsli's constant buffer.
    struct WaveConstants
    {
        float tile[4] = {};
        float band[4] = {};
        float wind[2] = {};
        float amplitude = 0, peak = 0, damping = 0, time = 0, omega_step = 0;
        float spread = 0;   // the waves' lean to the wind: (1 + spread cos 2a) / 2 at a from it, 1 being cos^2
    };
    static_assert(sizeof(WaveConstants) == 64, "waves_cs.hlsli's cbuffer");

    struct WaveSpectrum
    {
        WaveConstants constants;
        float hidden = 0;   // the slope variance of the waves shorter than the finest tile holds
        float target = 0;   // the mean square slope of all of them, Cox and Munk's for the wind
        float crest = 0;    // meters above the level the tiles' summed heights rarely pass: 3.5 standard deviations
    };

    // The spectrum for the Physical water's Wave height waves (1 at 100%, a wind of two meters a second, the Blender
    // reference's), Wave size size (1 at 100%, every length times it) and the wind blowing wind_radians from world +x
    // toward +z, at the water's clock seconds.
    WaveSpectrum wave_spectrum(float waves, float size, float wind_radians, double seconds);

    // The slope variance the tiles hold, texel by texel as the row pass sums it: with spectrum.hidden, its target.
    double wave_tiles_variance(const WaveConstants &constants);

    // The slope variance the tiles hold along world direction (x, z), a unit vector: along the wind and across it, Cox and
    // Munk's two.
    double wave_tiles_variance_along(const WaveConstants &constants, double x, double z);

    // The height variance the tiles hold, in square meters, texel by texel as the column pass sums it.
    double wave_tiles_height_variance(const WaveConstants &constants);

    // A standard normal complex number a texel of each tile, the tiles one after another, row by row: the same on every
    // machine.
    std::vector<float> wave_noise();
}
