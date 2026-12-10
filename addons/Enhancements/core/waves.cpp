#include "waves.h"

#include <algorithm>
#include <cmath>

namespace enhancements
{
    namespace
    {
        constexpr double kPi = 3.14159265358979323846;
        constexpr double kGravity = 9.81;
        // The angular frequencies are whole multiples of 2 pi over this many seconds, so the clock can wrap there and a
        // float keeps the phases of the fastest ripples, some 200 radians a second, exact.
        constexpr double kWavePeriod = 256;

        // Phillips' spectrum without its scale or spreading: its density over the wavenumber plane at wavenumber k, per
        // meter, for Phillips' L peak and damping, both in meters.
        double phillips(double k, double peak, double damping)
        {
            return std::exp(-1 / (k * peak * k * peak) - k * k * damping * damping) / (k * k * k * k);
        }

        // The slope variance a spectrum of scale 1 holds past wavenumber from, per meter: k^2 times Phillips' density
        // over the plane, its spreading giving pi around a circle, both of h(k)'s terms.
        double variance_past(double from, double peak, double damping)
        {
            const int steps = 4000;
            const double a = std::log(from), b = std::log(std::max(from * 1e4, 1e5));
            double sum = 0;
            for (int i = 0; i < steps; i++)
            {
                const double k = std::exp(a + (b - a) * (i + 0.5) / steps);
                sum += k * k * phillips(k, peak, damping) * k * k;
            }
            return 2 * kPi * sum * (b - a) / steps;
        }

        uint32_t mix(uint32_t x)
        {
            x ^= x >> 16;
            x *= 0x7FEB352Du;
            x ^= x >> 15;
            x *= 0x846CA68Bu;
            return x ^ (x >> 16);
        }
    }

    namespace
    {
        // The tiles' texels' sum of k^power times each one's share of the variance, both of h(k)'s terms: power 2 the
        // slopes', 0 the heights'. With a direction, the slope's along it instead: (k.d)^2 in place of k^2.
        double tiles_sum(const WaveConstants &c, int power, const double *along = nullptr)
        {
            double sum = 0;
            for (uint32_t tile = 0; tile < kWaveTiles; tile++)
            {
                const double cell = 2 * kPi / c.tile[tile];
                const double lo = c.band[tile], hi = tile + 1 < kWaveTiles ? c.band[tile + 1] : 1e30;
                const int half = static_cast<int>(kWaveTexels / 2);
                for (int y = -half + 1; y < half; y++)
                    for (int x = -half + 1; x < half; x++)
                    {
                        const double kx = x * cell, kz = y * cell, k = std::hypot(kx, kz);
                        if (k < lo || k >= hi || k <= 0)
                            continue;
                        const double cosine = (kx * c.wind[0] + kz * c.wind[1]) / k;
                        const double lean = (1 + c.spread * (2 * cosine * cosine - 1)) / 2;
                        const double weight = along ? (kx * along[0] + kz * along[1]) * (kx * along[0] + kz * along[1]) : std::pow(k, power);
                        sum += 2 * weight * c.amplitude * phillips(k, c.peak, c.damping) * lean * cell * cell;
                    }
            }
            return sum;
        }
    }

    double wave_tiles_variance(const WaveConstants &c) { return tiles_sum(c, 2); }

    double wave_tiles_height_variance(const WaveConstants &c) { return tiles_sum(c, 0); }

    double wave_tiles_variance_along(const WaveConstants &c, double x, double z)
    {
        const double along[2] = { x, z };
        return tiles_sum(c, 2, along);
    }

    WaveSpectrum wave_spectrum(float waves, float size, float wind_radians, double seconds)
    {
        WaveSpectrum s;
        WaveConstants &c = s.constants;
        size = std::max(size, 0.05f);
        for (uint32_t i = 0; i < kWaveTiles; i++)
            c.tile[i] = kWaveTileSides[i] * size;
        // Each tile holds the waves from its predecessor's thirty-second up: eight texels or more a wave in every tile but
        // the finest, which goes on to its Nyquist. From the sixteenth, a tile's longest waves, which carry most of its
        // slope, fit only twice into it, and the water repeated every 7.93 m and every 1.03 m in a visible lattice; now
        // four times.
        c.band[0] = static_cast<float>(2 * kPi / c.tile[0]);
        c.band[1] = static_cast<float>(2 * kPi * 32 / c.tile[0]);
        c.band[2] = static_cast<float>(2 * kPi * 32 / c.tile[1]);
        c.wind[0] = std::cos(wind_radians);
        c.wind[1] = std::sin(wind_radians);
        const double wind = 2.0 * std::max(waves, 0.0f);
        c.peak = static_cast<float>(std::max(wind * wind / kGravity, 1e-3) * size);
        c.damping = 0.002f * size;
        c.omega_step = static_cast<float>(2 * kPi / kWavePeriod);
        c.time = static_cast<float>(std::fmod(std::max(seconds, 0.0), kWavePeriod));
        // Cox and Munk's mean square slope for a clean sea, 0.003 + 0.00512 per meter a second of wind; the calm part
        // fades with Wave height under 100%, so 0% is a mirror.
        s.target = static_cast<float>(0.003 * std::min(waves, 1.0f) + 0.00512 * wind);
        if (!(s.target > 0))
            return s;
        // Their lean to the wind, from Cox and Munk's two parts of it: 0.00316 per meter a second along the wind, the calm
        // part and 0.00192 per meter a second across it. Phillips' cos^2 held three times the slope along the wind as
        // across it at any wind, and the crests lay in parallel lines; at 2 m/s the sea leans neither way, and at 6 m/s
        // across is three quarters of along. A sea that would lean across the wind is taken as leaning neither way.
        const double up = 0.00316 * wind, across = 0.003 * std::min(waves, 1.0f) + 0.00192 * wind;
        c.spread = static_cast<float>(std::clamp(2 * (up - across) / (up + across), 0.0, 1.0));
        const double nyquist = kPi * kWaveTexels / c.tile[kWaveTiles - 1];
        c.amplitude = 1;
        const double held = wave_tiles_variance(c), past = variance_past(nyquist, c.peak, c.damping);
        if (!(held + past > 0))
            return s;
        c.amplitude = static_cast<float>(s.target / (held + past));
        s.hidden = static_cast<float>(past * c.amplitude);
        s.crest = static_cast<float>(3.5 * std::sqrt(wave_tiles_height_variance(c)));
        return s;
    }

    std::vector<float> wave_noise()
    {
        std::vector<float> noise(2 * kWaveTiles * kWaveTexels * kWaveTexels);
        for (size_t i = 0; i < noise.size() / 2; i++)
        {
            const uint32_t a = mix(static_cast<uint32_t>(i) * 2 + 0x9E3779B9u), b = mix(a ^ 0x68E31DA4u);
            const double u = (static_cast<double>(a >> 8) + 0.5) / 16777216.0, v = (static_cast<double>(b >> 8) + 0.5) / 16777216.0;
            const double r = std::sqrt(-2 * std::log(u));
            noise[2 * i] = static_cast<float>(r * std::cos(2 * kPi * v));
            noise[2 * i + 1] = static_cast<float>(r * std::sin(2 * kPi * v));
        }
        return noise;
    }
}
