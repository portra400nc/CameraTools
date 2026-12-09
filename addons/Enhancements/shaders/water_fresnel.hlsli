// Fresnel's reflection at water and air, unpolarized, by the cosine of the angle in the air: the exact law, which both
// sides of the surface share. Schlick's fit with water's 2% head on reflected a tenth more toward a grazing view,
// where the physical water's mirror is brightest (2026-12-09, tests/water_optics_reference.py).
#ifndef WATER_FRESNEL_HLSLI
#define WATER_FRESNEL_HLSLI

static const float kWaterFresnelIor = 1.333f;

float water_fresnel_of(float air_cosine)
{
    float c = clamp(air_cosine, 1.0e-4f, 1.0f);
    float s = sqrt(max(1.0f - (1.0f - c * c) / (kWaterFresnelIor * kWaterFresnelIor), 0.0f));
    float rs = (c - kWaterFresnelIor * s) / (c + kWaterFresnelIor * s);
    float rp = (kWaterFresnelIor * c - s) / (kWaterFresnelIor * c + s);
    return 0.5f * (rs * rs + rp * rp);
}

#endif
