// The waves' spectrum (core/waves.h): its slopes' mean square is Cox and Munk's for the wind, its tiles' bands meet, and
// its noise is a standard normal.
#include "../core/waves.h"

#include <cmath>
#include <cstdio>

using namespace enhancements;

namespace
{
    int failures = 0;

    void check(const char *name, bool ok)
    {
        std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
        failures += ok ? 0 : 1;
    }
}

int main()
{
    const WaveSpectrum reference = wave_spectrum(1, 1, 0.5f, 0);
    check("Wave height 100% is the Blender reference's 2 m/s: mean square slope 0.01324", std::fabs(reference.target - 0.01324f) < 1e-6f);
    const double held = wave_tiles_variance(reference.constants);
    std::printf("INFO held %.5f, hidden %.6f\n", held, reference.hidden);
    check("the tiles and the hidden tail add up to the target", std::fabs(held + reference.hidden - reference.target) < 1e-4 * reference.target);
    check("the tiles hold almost all of it at 2 m/s", reference.hidden < 0.01f * reference.target);
    const WaveConstants &c = reference.constants;
    check("each tile's band starts at least one wave a tile", c.band[0] >= 6.2831f / c.tile[0] && c.band[1] >= 6.2831f / c.tile[1] && c.band[2] >= 6.2831f / c.tile[2]);
    check("each band ends at least 8 texels a wave", c.band[1] <= 6.2832f * 32 / c.tile[0] && c.band[2] <= 6.2832f * 32 / c.tile[1]);
    check("each tile's longest waves fit four times into it", c.band[1] * c.tile[1] >= 6.2831f * 4 && c.band[2] * c.tile[2] >= 6.2831f * 4);

    const WaveSpectrum strong = wave_spectrum(3, 1, 0, 0);
    check("Wave height 300% is a 6 m/s wind", std::fabs(strong.target - (0.003f + 0.00512f * 6)) < 1e-6f);
    check("at 6 m/s too the parts add up", std::fabs(wave_tiles_variance(strong.constants) + strong.hidden - strong.target) < 1e-4 * strong.target);
    const WaveSpectrum large = wave_spectrum(1, 4, 0, 0);
    check("Wave size stretches the waves but keeps their slopes", std::fabs(wave_tiles_variance(large.constants) + large.hidden - reference.target) < 1e-4 * reference.target
        && std::fabs(large.constants.tile[0] - 4 * c.tile[0]) < 1e-3f);
    std::printf("INFO crests to %.2f cm at 2 m/s\n", 100 * reference.crest);
    check("at 2 m/s the crests stand a few centimeters high", reference.crest > 0.01f && reference.crest < 0.08f);
    check("Wave size scales the crests' height with the waves' lengths", std::fabs(large.crest / reference.crest - 4) < 0.01f);
    const double along = wave_tiles_variance_along(c, c.wind[0], c.wind[1]), across = wave_tiles_variance_along(c, -c.wind[1], c.wind[0]);
    const WaveConstants &s = strong.constants;
    const double strong_along = wave_tiles_variance_along(s, s.wind[0], s.wind[1]), strong_across = wave_tiles_variance_along(s, -s.wind[1], s.wind[0]);
    std::printf("INFO across / along the wind: %.3f at 2 m/s, %.3f at 6 m/s\n", across / along, strong_across / strong_along);
    check("at 2 m/s the slopes lean to no side, as Cox and Munk measured", std::fabs(across / along - 1) < 0.03);
    check("at 6 m/s across the wind holds Cox and Munk's 0.766 of along", std::fabs(strong_across / strong_along - 0.766) < 0.03);
    check("Wave height 0% is a mirror", wave_spectrum(0, 1, 0, 0).constants.amplitude == 0);
    check("the clock wraps at 256 s", std::fabs(wave_spectrum(1, 1, 0, 1000.5).constants.time - 232.5f) < 1e-3f);

    const std::vector<float> noise = wave_noise();
    double mean = 0, square = 0;
    for (float v : noise)
    {
        mean += v;
        square += v * v;
    }
    mean /= noise.size();
    square /= noise.size();
    std::printf("INFO noise mean %.4f, mean square %.4f\n", mean, square);
    check("the noise is a standard normal", noise.size() == 2 * kWaveTiles * kWaveTexels * kWaveTexels && std::fabs(mean) < 0.01 && std::fabs(square - 1) < 0.01);
    check("the noise is the same every time", wave_noise() == noise);
    return failures ? 1 : 0;
}
