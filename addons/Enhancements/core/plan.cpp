#include "plan.h"
#include "../include/enhancements.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iterator>

namespace enhancements
{
    CloudType volume_cloud_type(uint32_t raw)
    {
        // The volume clouds are the RDR2 style's since 2026-11-28: the types before it, the noise and Disney's cloud, draw as
        // their RDR2 counterparts, and an unknown type as its cumulus.
        switch (raw)
        {
        case ENHANCEMENTS_CLOUD_TYPE_STRATOCUMULUS: return CloudType::rdr_stratocumulus;
        case ENHANCEMENTS_CLOUD_TYPE_STRATUS: return CloudType::rdr_stratus;
        case ENHANCEMENTS_CLOUD_TYPE_CUMULONIMBUS: case ENHANCEMENTS_CLOUD_TYPE_TOWERING: return CloudType::rdr_cumulonimbus;
        default: break;
        }
        return raw >= ENHANCEMENTS_CLOUD_TYPE_RDR_CUMULUS && raw < ENHANCEMENTS_CLOUD_TYPE_COUNT ? static_cast<CloudType>(raw) : CloudType::rdr_cumulus;
    }

    namespace
    {
        bool ambient_wanted(const Settings &s) { return s.ambient.enabled; }
        bool contact_shadows_wanted(const Settings &s) { return s.contact_shadows.enabled; }
        bool atmosphere_wanted(const Settings &s) { return s.atmosphere.enabled; }
        bool clouds_wanted(const Settings &s) { return s.clouds.enabled; }
        // The volume clouds shade the world; the painted patterns, a flat picture of the sky, do not.
        bool cloud_shadows_wanted(const Settings &s) { return s.clouds.enabled && s.clouds.pattern == CloudPattern::noise; }
        bool rain_wanted(const Settings &s) { return s.rain > 0 || s.lightning > 0; }
        bool sky_wanted(const Settings &s) { return s.sky.enabled; }
        bool traced_lights_wanted(const Settings &s) { return s.traced_lights; }
        bool traced_foliage_wanted(const Settings &s) { return s.trace.enabled; }
        bool transmission_wanted(const Settings &s) { return s.transmission > 0 || s.leaf_shading > 0; }
        bool grass_wanted(const Settings &s) { return s.grass_roots > 0; }
        bool character_light_wanted(const Settings &s) { return s.character_light.enabled; }
        bool tonemap_wanted(const Settings &s) { return s.tonemap.enabled; }
        bool sun_shadows_wanted(const Settings &s) { return s.sun_shadows.enabled; }
        bool wetness_wanted(const Settings &s) { return s.wetness.enabled; }
        bool light_shafts_wanted(const Settings &s) { return s.light_shafts.enabled; }
        bool trace_wanted(const Settings &s) { return s.trace.enabled; }
        bool depth_of_field_wanted(const Settings &s)
        {
            const DepthOfFieldSettings &d = s.depth_of_field;
            return d.enabled || d.softness > 0 || d.glare > 0 || d.diffusion != Diffusion::none;
        }
        bool lens_flare_wanted(const Settings &s) { return s.flare.enabled; }

        float finite_or(float value, float fallback, float low, float high)
        {
            return std::isfinite(value) ? std::fmin(std::fmax(value, low), high) : fallback;
        }

        constexpr uint32_t bit(PassId p) { return 1u << static_cast<uint32_t>(p); }

        static_assert(ENHANCEMENTS_PASS_AMBIENT == bit(PassId::ambient) && ENHANCEMENTS_PASS_CONTACT_SHADOWS == bit(PassId::contact_shadows)
            && ENHANCEMENTS_PASS_ATMOSPHERE == bit(PassId::atmosphere) && ENHANCEMENTS_PASS_TONEMAP == bit(PassId::tonemap)
            && ENHANCEMENTS_PASS_SUN_SHADOWS == bit(PassId::sun_shadows) && ENHANCEMENTS_PASS_WETNESS == bit(PassId::wetness)
            && ENHANCEMENTS_PASS_LIGHT_SHAFTS == bit(PassId::light_shafts) && ENHANCEMENTS_PASS_TRACE == bit(PassId::trace)
            && ENHANCEMENTS_PASS_DEPTH_OF_FIELD == bit(PassId::depth_of_field) && ENHANCEMENTS_PASS_LENS_FLARE == bit(PassId::lens_flare)
            && ENHANCEMENTS_PASS_TRACED_LIGHTS == bit(PassId::traced_lights) && ENHANCEMENTS_PASS_CHARACTER_LIGHT == bit(PassId::character_light)
            && ENHANCEMENTS_PASS_CLOUDS == bit(PassId::clouds) && ENHANCEMENTS_PASS_SKY == bit(PassId::sky) && ENHANCEMENTS_PASS_RAIN == bit(PassId::rain) && ENHANCEMENTS_PASS_TRACED_FOLIAGE == bit(PassId::traced_foliage) && ENHANCEMENTS_PASS_TRANSMISSION == bit(PassId::transmission) && ENHANCEMENTS_PASS_GRASS == bit(PassId::grass) && ENHANCEMENTS_PASS_CLOUD_SHADOWS == bit(PassId::cloud_shadows) && static_cast<int>(PassId::count) == 19);
        static_assert(ENHANCEMENTS_TRACE_STATE_FAILED == static_cast<int>(TraceState::failed) && static_cast<int>(TraceState::count) == 6);
        static_assert(ENHANCEMENTS_CURVE_AGX == static_cast<int>(Curve::agx) && ENHANCEMENTS_CURVE_COUNT == static_cast<int>(Curve::count));
        static_assert(ENHANCEMENTS_VIEW_COUNT == static_cast<int>(View::count) && ENHANCEMENTS_VIEW_STENCIL == static_cast<int>(View::stencil)
            && ENHANCEMENTS_VIEW_HDR_SCENE == static_cast<int>(View::hdr_scene) && ENHANCEMENTS_VIEW_BLOOM_FINAL == static_cast<int>(View::bloom_final)
            && ENHANCEMENTS_VIEW_SUN_ATLAS == static_cast<int>(View::sun_atlas) && ENHANCEMENTS_VIEW_LIGHT_SHAFTS == static_cast<int>(View::light_shafts)
            && ENHANCEMENTS_VIEW_TRACE == static_cast<int>(View::trace) && ENHANCEMENTS_VIEW_SKY_MAP == static_cast<int>(View::sky_map));
        static_assert(ENHANCEMENTS_GATHER_SKY_MAP == static_cast<int>(GatherSky::map) && ENHANCEMENTS_GATHER_SKY_COUNT == static_cast<int>(GatherSky::count));

        const char *const kErrorNames[] = { "none", "not-d3d11", "shader", "texture", "state" };
        static_assert(ENHANCEMENTS_ERROR_STATE == 4);
        // Callers built before foliage_ao_strength send 32 bytes, those before contact shadows 36, those before their
        // foliage_strength 52, those before atmosphere 56, those before tonemap 76, those before sun shadows 100, those
        // before light shafts 132, those before the trace 172, those before the gather 212, those before the depth of field 236, those before its highlights 304, those before its scatter 312, those before its bokeh contrast 316, those before its place 320, those before its eye 324, those before the lens flare 332, those before the ambient color 400, those before the tones 404, those before the lens softness 412, those before the auto exposure 416, those before the sky 420, those before the clouds 428, those before their shape 480. Version 6 dropped the leaves blocks, which moved wetness from 128 to 116, so a binding of
        // version 5 must not call EnhancementsApply; csharp/Enhancements.cs checks the version and marshals 484.
        static_assert(offsetof(EnhancementsSettings, ambient) + offsetof(EnhancementsAmbient, foliage_ao_strength) == 32
            && offsetof(EnhancementsSettings, contact_shadows) == 36
            && offsetof(EnhancementsSettings, contact_shadows) + offsetof(EnhancementsContactShadows, foliage_strength) == 52
            && offsetof(EnhancementsSettings, atmosphere) == 56 && offsetof(EnhancementsSettings, tonemap) == 76
            && offsetof(EnhancementsSettings, sun_shadows) == 100 && offsetof(EnhancementsSettings, wetness) == 116
            && offsetof(EnhancementsSettings, light_shafts) == 132 && offsetof(EnhancementsSettings, trace) == 172 && offsetof(EnhancementsSettings, gather) == 212
            && offsetof(EnhancementsSettings, depth_of_field) == 236 && offsetof(EnhancementsDepthOfField, highlight_threshold) == 68
            && offsetof(EnhancementsDepthOfField, scatter) == 76 && offsetof(EnhancementsDepthOfField, bokeh_contrast) == 80
            && offsetof(EnhancementsDepthOfField, place) == 84 && offsetof(EnhancementsDepthOfField, eye_distance) == 88
            && offsetof(EnhancementsSettings, lens_flare) == 332
            && offsetof(EnhancementsSettings, ambient_color) == 400 && offsetof(EnhancementsSettings, tones) == 404
            && offsetof(EnhancementsSettings, lens_softness) == 412 && offsetof(EnhancementsSettings, auto_exposure) == 416
            && offsetof(EnhancementsSettings, sky) == 420 && offsetof(EnhancementsSettings, clouds) == 428 && offsetof(EnhancementsSettings, aerial) == 484
            && offsetof(EnhancementsSettings, water) == 488 && offsetof(EnhancementsSettings, sunset) == 504 && offsetof(EnhancementsSettings, cloud_pattern) == 508 && offsetof(EnhancementsSettings, rain) == 512 && offsetof(EnhancementsSettings, mist) == 520 && offsetof(EnhancementsSettings, scene_light) == 528 && offsetof(EnhancementsSettings, transmission) == 532 && offsetof(EnhancementsSettings, grass) == 536 && sizeof(EnhancementsGrass) == 20 && offsetof(EnhancementsSettings, leaves) == 556 && offsetof(EnhancementsSettings, cloud_layers) == 560 && sizeof(EnhancementsCloudLayers) == 40 && offsetof(EnhancementsSettings, leaf_look) == 600 && offsetof(EnhancementsSettings, overcast_light) == 608 && offsetof(EnhancementsSettings, lens_glare) == 612 && offsetof(EnhancementsSettings, water_sparkles) == 620 && sizeof(EnhancementsSettings) == 624);
        static_assert(ENHANCEMENTS_CLOUD_TYPE_STRATOCUMULUS == static_cast<int>(CloudType::stratocumulus) && ENHANCEMENTS_CLOUD_TYPE_STRATUS == static_cast<int>(CloudType::stratus)
            && ENHANCEMENTS_CLOUD_TYPE_CUMULONIMBUS == static_cast<int>(CloudType::cumulonimbus)
            && ENHANCEMENTS_CLOUD_TYPE_TOWERING == static_cast<int>(CloudType::towering) && ENHANCEMENTS_CLOUD_TYPE_COUNT == static_cast<int>(CloudType::count));
        static_assert(ENHANCEMENTS_CLOUD_PATTERN_STREAKS == static_cast<int>(CloudPattern::streaks)
            && ENHANCEMENTS_CLOUD_PATTERN_COUNT == static_cast<int>(CloudPattern::count));
        static_assert(ENHANCEMENTS_FLARE_SOURCE_MANUAL == static_cast<int>(FlareSource::manual)
            && ENHANCEMENTS_FLARE_SOURCE_COUNT == static_cast<int>(FlareSource::count));
        static_assert(ENHANCEMENTS_FLARE_PLACE_DISPLAY == static_cast<int>(FlarePlace::display)
            && ENHANCEMENTS_FLARE_PLACE_COUNT == static_cast<int>(FlarePlace::count));
        static_assert(ENHANCEMENTS_DOF_PLACE_DISPLAY == static_cast<int>(DofPlace::display) && ENHANCEMENTS_DOF_PLACE_COUNT == static_cast<int>(DofPlace::count));
        static_assert(ENHANCEMENTS_DIFFUSION_BLACK_MIST_EIGHTH == static_cast<int>(Diffusion::black_mist_eighth)
            && ENHANCEMENTS_DIFFUSION_BLACK_MIST_HALF == static_cast<int>(Diffusion::black_mist_half) && ENHANCEMENTS_DIFFUSION_COUNT == static_cast<int>(Diffusion::count));
        static_assert(sizeof(EnhancementsCamera) == 52 * sizeof(float));
        static_assert(offsetof(EnhancementsCelestial, toward_sun) == 8 && offsetof(EnhancementsCelestial, stars_z) == 88
            && offsetof(EnhancementsCelestial, day_light) == 104 && sizeof(EnhancementsCelestial) == 132);
        static_assert(ENHANCEMENTS_ACCUMULATE_PRESENT == static_cast<int>(AccumulateMode::present) && ENHANCEMENTS_ACCUMULATE_SHUTTER == static_cast<int>(AccumulateMode::shutter)
            && ENHANCEMENTS_ACCUMULATE_COUNT == static_cast<int>(AccumulateMode::count));
        static_assert(offsetof(EnhancementsAccumulate, mode) == 4 && offsetof(EnhancementsAccumulate, gain) == 20 && offsetof(EnhancementsAccumulate, chromatic) == 24
            && offsetof(EnhancementsAccumulate, swirl) == 32 && offsetof(EnhancementsAccumulate, lift) == 36 && offsetof(EnhancementsAccumulate, lift_coc) == 44 && offsetof(EnhancementsAccumulate, window) == 52 && sizeof(EnhancementsAccumulate) == 56);
        static_assert(offsetof(EnhancementsCharacterLights, head) == 20 && offsetof(EnhancementsCharacterLights, count) == 36
            && offsetof(EnhancementsCharacterLights, lights) == 40 && offsetof(EnhancementsCharacterLights, world) == 296
            && sizeof(EnhancementsCharacterLights) == 336);
        static_assert(offsetof(EnhancementsShot, active) == 4 && offsetof(EnhancementsShot, budget_ms) == 12 && offsetof(EnhancementsShot, strength) == 16
            && offsetof(EnhancementsShot, outputs) == 20 && offsetof(EnhancementsShot, live) == 40 && offsetof(EnhancementsShot, anchor) == 44
            && offsetof(EnhancementsShot, materials) == 52 && sizeof(EnhancementsShot) == 56 && ENHANCEMENTS_BOUNCE_PHYSICAL == static_cast<int>(GatherMethod::physical)
            && ENHANCEMENTS_BOUNCE_COUNT == static_cast<int>(GatherMethod::count));

    namespace hlsl
    {
        float saturate(float x) { return std::fmin(std::fmax(x, 0.0f), 1.0f); }
        float lerp(float a, float b, float t) { return a + (b - a) * t; }
        float smoothstep(float edge0, float edge1, float x)
        {
            const float t = saturate((x - edge0) / (edge1 - edge0));
            return t * t * (3 - 2 * t);
        }
        float clamp(float x, float low, float high) { return std::fmin(std::fmax(x, low), high); }
        float max(float a, float b) { return std::fmax(a, b); }
        float exp(float x) { return std::exp(x); }
        float log(float x) { return std::log(x); }
        float sqrt(float x) { return std::sqrt(x); }
        // One color channel: the tests check scatter.hlsli's color formulas per channel.
        using float3 = float;

#include "../shaders/wet.hlsli"
#include "../shaders/scatter.hlsli"
    }
    }

    const std::array<PassSpec, static_cast<size_t>(PassId::count)> kPasses = { {
        // The camera only for the puddles, which lie still in the world.
        { PassId::wetness, "wetness", Step::gbuffer_done,
          { Entry::normals, Entry::albedo, Entry::specular, Entry::material_id, Entry::smoothness, Entry::depth }, true, SunUse::none, wetness_wanted },
        // First, so that once it writes the frame the passes it replaces never run; its own sun constants and scene come
        // from the shell. Not the shadow mask: the game draws none indoors, where the trace still lights the frame.
        { PassId::trace, "trace", Step::combine, { Entry::normals, Entry::depth, Entry::ambient_diffuse }, true, SunUse::none,
          trace_wanted },
        // Before contact shadows, which lower what it writes, and the camera only for its blur: it finds positions from
        // the game's own camera constants.
        { PassId::sun_shadows, "sun-shadows", Step::combine, { Entry::normals, Entry::depth, Entry::shadow_mask, Entry::sun_atlas }, true, SunUse::required,
          sun_shadows_wanted },
        { PassId::contact_shadows, "contact-shadows", Step::combine, { Entry::normals, Entry::depth, Entry::shadow_mask }, true, SunUse::none,
          contact_shadows_wanted },
        { PassId::ambient, "ambient", Step::combine, { Entry::normals, Entry::depth, Entry::ambient_diffuse }, true, SunUse::none, ambient_wanted },
        // First at bloom, so haze, mist and the depth of field take its light like the game's own.
        { PassId::character_light, "character-light", Step::bloom, { Entry::depth, Entry::hdr_scene, Entry::albedo, Entry::normals, Entry::material_id },
          true, SunUse::optional, character_light_wanted },
        { PassId::traced_lights, "traced-lights", Step::bloom, { Entry::depth, Entry::hdr_scene, Entry::albedo, Entry::normals }, true, SunUse::none,
          traced_lights_wanted },
        // Before the game draws anything see-through: the pass writes over its leaves' pixels, which would erase wings,
        // fountain water and mist drawn over them. So the traced lights, at bloom, light the leaves after their shade.
        { PassId::traced_foliage, "traced-foliage", Step::forward, { Entry::depth, Entry::hdr_scene }, true, SunUse::none, traced_foliage_wanted },
        // Light through leaves, after the traced foliage shade and before anything see-through, as that pass. Its leaves,
        // their colors and their sunlight were copied at the combine step.
        { PassId::transmission, "transmission", Step::forward, { Entry::depth, Entry::hdr_scene }, true, SunUse::none, transmission_wanted },
        { PassId::grass, "grass", Step::bloom, { Entry::depth, Entry::hdr_scene }, true, SunUse::none, grass_wanted },
        // Over the sky's pixels before the clouds, which lie in front of it, and the haze.
        // The sun's atlas shades the distance haze where the main light does not reach the air.
        { PassId::sky, "sky", Step::bloom, { Entry::depth, Entry::hdr_scene }, true, SunUse::optional, sky_wanted },
        // Before the haze and the mist, which lie in front of it. The game's camera constants place the camera in the world.
        { PassId::clouds, "clouds", Step::bloom, { Entry::depth, Entry::hdr_scene }, true, SunUse::none, clouds_wanted },
        { PassId::atmosphere, "atmosphere", Step::bloom, { Entry::depth, Entry::hdr_scene }, true, SunUse::none, atmosphere_wanted },
        // After atmosphere, so the haze lies behind the mist. The atlas and the game's camera constants place every step of
        // the march, and the camera brings the sun's direction and the sun and sky colors.
        { PassId::light_shafts, "light-shafts", Step::bloom, { Entry::depth, Entry::hdr_scene, Entry::sun_atlas }, true, SunUse::required,
          light_shafts_wanted },
        // In front of the mist and the shafts, and blurred with the rest by the depth of field. The sun's atlas keeps the
        // main light's glow off drops in shadow.
        { PassId::rain, "rain", Step::bloom, { Entry::depth, Entry::hdr_scene }, true, SunUse::optional, rain_wanted },
        // Last at bloom, so haze and mist blur with what lies behind them; the camera's projection gives the focal length.
        { PassId::depth_of_field, "depth-of-field", Step::bloom, { Entry::depth, Entry::hdr_scene }, true, SunUse::none, depth_of_field_wanted },
        // At bloom only the sun's visibility, from the depth and, off the picture, the atlas when this frame's passed their
        // checks; the flare itself is drawn on the back buffer after ReShade's effects.
        { PassId::lens_flare, "lens-flare", Step::bloom, { Entry::depth }, true, SunUse::optional, lens_flare_wanted },
        // bloom-final is optional: a tone map draw without one still gets ours, without bloom.
        { PassId::tonemap, "tonemap", Step::tonemap, { Entry::hdr_scene, Entry::tonemap_out }, false, SunUse::none, tonemap_wanted },
        // At the combine step after the game's and our shadows, which it lowers further by the clouds overhead, with last
        // frame's weather map; last in the table so the passes before it keep their places.
        { PassId::cloud_shadows, "cloud-shadows", Step::combine, { Entry::depth, Entry::shadow_mask }, true, SunUse::none, cloud_shadows_wanted },
    } };

    const std::array<const char *, static_cast<size_t>(Curve::count)> kCurveNames = { "game", "agx", "neutral" };

    const std::array<ViewSpec, static_cast<size_t>(View::count)> kViews = { {
        { View::off, "off", Entry::count, Step::count, Decode::rgb },
        { View::normals, "normals", Entry::normals, Step::combine, Decode::rgb },
        { View::albedo, "albedo", Entry::albedo, Step::combine, Decode::rgb },
        { View::specular, "specular", Entry::specular, Step::combine, Decode::rgb },
        { View::material_id, "material-id", Entry::material_id, Step::combine, Decode::material_palette },
        { View::smoothness, "smoothness", Entry::smoothness, Step::combine, Decode::gray },
        { View::character, "character", Entry::character, Step::combine, Decode::gray },
        { View::depth, "depth", Entry::depth, Step::combine, Decode::depth_reversed },
        { View::stencil, "stencil", Entry::depth, Step::combine, Decode::stencil_palette },
        { View::shadow_mask, "shadow-mask", Entry::shadow_mask, Step::combine, Decode::gray },
        { View::quarter_shadow, "quarter-shadow", Entry::quarter_shadow, Step::combine, Decode::gray },
        { View::ambient_diffuse, "ambient-diffuse", Entry::ambient_diffuse, Step::combine, Decode::hdr },
        { View::ambient_specular, "ambient-specular", Entry::ambient_specular, Step::combine, Decode::hdr },
        { View::hdr_scene, "hdr-scene", Entry::hdr_scene, Step::tonemap, Decode::hdr },
        { View::bloom_final, "bloom-final", Entry::bloom_final, Step::tonemap, Decode::hdr },
        // At the draw that samples it: the atlas then holds this frame's cascades.
        { View::sun_atlas, "sun-atlas", Entry::sun_atlas, Step::shadow_mask, Decode::gray },
        // The light the mist scatters alone, which the light-shaft pass draws for this view as it lays the mist over the HDR
        // scene.
        { View::light_shafts, "light-shafts", Entry::hdr_scene, Step::bloom, Decode::hdr, PassId::light_shafts },
        // The trace pass's history as averages, which the pass draws for this view at the combine step.
        { View::trace, "trace", Entry::depth, Step::combine, Decode::rgb, PassId::trace },
        // The gather's sums, which the pass draws for these views at the combine step.
        { View::bounce, "bounce", Entry::depth, Step::combine, Decode::hdr, PassId::trace },
        { View::sky_visibility, "sky-visibility", Entry::depth, Step::combine, Decode::rgb, PassId::trace },
        { View::sky_map, "sky-map", Entry::depth, Step::combine, Decode::hdr, PassId::trace },
    } };

    const std::array<const char *, static_cast<size_t>(GatherSky::count)> kGatherSkyNames = { "occlusion", "visibility", "weighted", "map" };
    const std::array<const char *, static_cast<size_t>(GatherMethod::count)> kGatherMethodNames = { "hybrid", "physical" };

    const std::array<const char *, static_cast<size_t>(TraceState::count)> kTraceStateNames = { "none", "building", "uploading", "ready", "stale",
        "failed" };

    bool replaced_by_trace(PassId pass, const TraceSettings &trace)
    {
        switch (pass)
        {
        // Contact shadows still run after the traced sun and only lower it: they add what the traced scene leaves out,
        // grass above all.
        case PassId::sun_shadows: return trace.sun;
        case PassId::ambient: return trace.ao;
        default: return false;
        }
    }

    namespace
    {
        // kPasses is in run order, so a pass is found by its id.
        const PassSpec &pass_spec(PassId id)
        {
            for (const PassSpec &spec : kPasses)
                if (spec.id == id)
                    return spec;
            return kPasses[0];
        }
    }

    const char *pass_name(PassId id) { return pass_spec(id).name; }

    Label encode_label(std::string_view text)
    {
        Label label;
        for (const char ch : text.substr(0, label.glyphs.size()))
        {
            uint8_t glyph = 38;
            if (ch == ' ')
                glyph = 0;
            else if (ch >= 'a' && ch <= 'z')
                glyph = static_cast<uint8_t>(1 + ch - 'a');
            else if (ch >= 'A' && ch <= 'Z')
                glyph = static_cast<uint8_t>(1 + ch - 'A');
            else if (ch >= '0' && ch <= '9')
                glyph = static_cast<uint8_t>(27 + ch - '0');
            else if (ch == '-')
                glyph = 37;
            else if (ch == ':')
                glyph = 39;
            else if (ch == ',')
                glyph = 40;
            label.glyphs[label.length++] = glyph;
        }
        return label;
    }

    Label view_label(View view, bool found, std::string_view why)
    {
        const std::string name = kViews[static_cast<size_t>(view)].name;
        return encode_label(found ? name : why.empty() ? name + " missing" : name + ": " + std::string(why));
    }

    std::string skip_text(const SkipReason &why, PassId pass)
    {
        std::string reasons;
        const auto add = [&reasons](const std::string &reason) { reasons += (reasons.empty() ? "" : ", ") + reason; };
        if (!why.missing.empty())
        {
            std::string missing = "missing";
            for (size_t e = 0; e < kEntryNames.size(); e++)
                if (why.missing.has(static_cast<Entry>(e)))
                    missing += std::string(" ") + kEntryNames[e];
            add(missing);
        }
        if (why.step_missed)
            add(std::string("no ") + kRecipe[static_cast<size_t>(pass_spec(pass).at)].name);
        if (why.camera_missing)
            add("no camera");
        if (why.sun != SunCheck::ok)
            add(std::string("sun constants ") + kSunCheckNames[static_cast<size_t>(why.sun)]);
        if (why.scene != TraceState::ready)
            add(std::string("scene ") + kTraceStateNames[static_cast<size_t>(why.scene)]);
        if (why.failed)
            add("no texture");
        return reasons;
    }

    std::string view_missing_why(const FrameReport &report)
    {
        if (report.view == View::off || report.view_found)
            return {};
        const PassId from = kViews[static_cast<size_t>(report.view)].from;
        if (from == PassId::count || report.ran.has(from))
            return {};
        if (report.skipped.has(from))
            return skip_text(report.why[static_cast<size_t>(from)], from);
        return "off";
    }

    Settings parse_settings(const EnhancementsSettings &raw)
    {
        const auto knows = [&raw](size_t offset, size_t bytes) { return raw.size >= offset + bytes; };
        Settings s;
        if (knows(offsetof(EnhancementsSettings, enabled), sizeof raw.enabled))
            s.enabled = raw.enabled != 0;
        if (knows(offsetof(EnhancementsSettings, view), sizeof raw.view) && raw.view < static_cast<uint32_t>(View::count))
            s.view = static_cast<View>(raw.view);
        if (knows(offsetof(EnhancementsSettings, flip), sizeof raw.flip))
            s.flip = raw.flip != 0;
        const AmbientSettings defaults;
        constexpr size_t ambient = offsetof(EnhancementsSettings, ambient);
        if (knows(ambient, offsetof(EnhancementsAmbient, foliage_ao_strength)))  // the block as version 1 first shipped it
        {
            s.ambient.enabled = raw.ambient.enabled != 0;
            s.ambient.level = finite_or(raw.ambient.level, defaults.level, 0.0f, 4.0f);
            s.ambient.ao_strength = finite_or(raw.ambient.ao_strength, defaults.ao_strength, 0.0f, 1.0f);
            s.ambient.ao_radius = finite_or(raw.ambient.ao_radius, defaults.ao_radius, 0.05f, 10.0f);
        }
        if (knows(ambient + offsetof(EnhancementsAmbient, foliage_ao_strength), sizeof raw.ambient.foliage_ao_strength))
            s.ambient.foliage_ao_strength = finite_or(raw.ambient.foliage_ao_strength, defaults.foliage_ao_strength, 0.0f, 1.0f);
        const ContactShadowSettings contact_defaults;
        const EnhancementsContactShadows &c = raw.contact_shadows;
        constexpr size_t contact = offsetof(EnhancementsSettings, contact_shadows);
        if (knows(contact, offsetof(EnhancementsContactShadows, foliage_strength)))  // the block as version 2 first shipped it
        {
            s.contact_shadows.enabled = c.enabled != 0;
            s.contact_shadows.length = finite_or(c.length, contact_defaults.length, 0.05f, 5.0f);
            s.contact_shadows.strength = finite_or(c.strength, contact_defaults.strength, 0.0f, 1.0f);
            s.contact_shadows.thickness = finite_or(c.thickness, contact_defaults.thickness, 0.01f, 2.0f);
        }
        if (knows(contact + offsetof(EnhancementsContactShadows, foliage_strength), sizeof c.foliage_strength))
            s.contact_shadows.foliage_strength = finite_or(c.foliage_strength, contact_defaults.foliage_strength, 0.0f, 1.0f);
        const AtmosphereSettings atmosphere_defaults;
        const EnhancementsAtmosphere &a = raw.atmosphere;
        if (knows(offsetof(EnhancementsSettings, atmosphere), sizeof a))
        {
            s.atmosphere.enabled = a.enabled != 0;
            s.atmosphere.density = finite_or(a.density, atmosphere_defaults.density, 0.0f, 0.01f);
            s.atmosphere.height_falloff = finite_or(a.height_falloff, atmosphere_defaults.height_falloff, 0.0f, 1.0f);
            s.atmosphere.sun_scatter = finite_or(a.sun_scatter, atmosphere_defaults.sun_scatter, 0.0f, 10.0f);
            s.atmosphere.anisotropy = finite_or(a.anisotropy, atmosphere_defaults.anisotropy, -0.95f, 0.95f);
        }
        const TonemapSettings tonemap_defaults;
        const EnhancementsTonemap &t = raw.tonemap;
        if (knows(offsetof(EnhancementsSettings, tonemap), sizeof t))
        {
            s.tonemap.enabled = t.enabled != 0;
            s.tonemap.exposure_ev = finite_or(t.exposure_ev, tonemap_defaults.exposure_ev, -10.0f, 10.0f);
            s.tonemap.curve = t.curve < static_cast<uint32_t>(Curve::count) ? static_cast<Curve>(t.curve) : Curve::game;
            s.tonemap.bloom_strength = finite_or(t.bloom_strength, tonemap_defaults.bloom_strength, 0.0f, 4.0f);
            s.tonemap.saturation = finite_or(t.saturation, tonemap_defaults.saturation, 0.0f, 2.0f);
            s.tonemap.contrast = finite_or(t.contrast, tonemap_defaults.contrast, 0.5f, 2.0f);
        }
        const SunShadowSettings sun_defaults;
        const EnhancementsSunShadows &u = raw.sun_shadows;
        if (knows(offsetof(EnhancementsSettings, sun_shadows), sizeof u))
        {
            s.sun_shadows.enabled = u.enabled != 0;
            s.sun_shadows.light_size = finite_or(u.light_size, sun_defaults.light_size, 0.0f, 0.2f);
            s.sun_shadows.min_penumbra = finite_or(u.min_penumbra, sun_defaults.min_penumbra, 0.0f, 0.5f);
            s.sun_shadows.strength = finite_or(u.strength, sun_defaults.strength, 0.0f, 1.0f);
        }
        const WetnessSettings wetness_defaults;
        const EnhancementsWetness &w = raw.wetness;
        if (knows(offsetof(EnhancementsSettings, wetness), sizeof w))
        {
            s.wetness.enabled = w.enabled != 0;
            s.wetness.wetness = finite_or(w.wetness, wetness_defaults.wetness, 0.0f, 1.0f);
            s.wetness.darkening = finite_or(w.darkening, wetness_defaults.darkening, 0.0f, 1.0f);
            s.wetness.puddles = finite_or(w.puddles, wetness_defaults.puddles, 0.0f, 1.0f);
        }
        const LightShaftSettings shaft_defaults;
        const EnhancementsLightShafts &f = raw.light_shafts;
        if (knows(offsetof(EnhancementsSettings, light_shafts), sizeof f))
        {
            s.light_shafts.enabled = f.enabled != 0;
            s.light_shafts.strength = finite_or(f.strength, shaft_defaults.strength, 0.0f, 10.0f);
            s.light_shafts.density = finite_or(f.density, shaft_defaults.density, 0.0f, 0.2f);
            s.light_shafts.height = finite_or(f.height, shaft_defaults.height, 0.5f, 500.0f);
            s.light_shafts.anisotropy = finite_or(f.anisotropy, shaft_defaults.anisotropy, -0.95f, 0.95f);
            s.light_shafts.distance = finite_or(f.distance, shaft_defaults.distance, 5.0f, 900.0f);
            s.light_shafts.patchiness = finite_or(f.patchiness, shaft_defaults.patchiness, 0.0f, 1.0f);
            s.light_shafts.patch_size = finite_or(f.patch_size, shaft_defaults.patch_size, 0.5f, 100.0f);
            s.light_shafts.ambient = finite_or(f.ambient, shaft_defaults.ambient, 0.0f, 4.0f);
            s.light_shafts.steps = std::clamp<uint32_t>(f.steps, 8, 128);
        }
        const TraceSettings trace_defaults;
        const EnhancementsTrace &r = raw.trace;
        if (knows(offsetof(EnhancementsSettings, trace), sizeof r))
        {
            s.trace.enabled = r.enabled != 0;
            const uint32_t outputs = r.outputs & (ENHANCEMENTS_TRACE_AO | ENHANCEMENTS_TRACE_SUN);
            s.trace.ao = outputs == 0 || (outputs & ENHANCEMENTS_TRACE_AO) != 0;
            s.trace.sun = outputs == 0 || (outputs & ENHANCEMENTS_TRACE_SUN) != 0;
            s.trace.characters = (r.casters & ENHANCEMENTS_TRACE_CAST_CHARACTERS) != 0;
            s.trace.alpha_cards = (r.casters & ENHANCEMENTS_TRACE_CAST_ALPHA_CARDS) != 0;
            s.trace.whole_cards = (r.casters & ENHANCEMENTS_TRACE_CAST_WHOLE_CARDS) != 0;
            s.trace.ao_distance = finite_or(r.ao_distance, trace_defaults.ao_distance, 0.1f, 20.0f);
            s.trace.ao_strength = finite_or(r.ao_strength, trace_defaults.ao_strength, 0.0f, 1.0f);
            s.trace.sun_size = finite_or(r.sun_size, trace_defaults.sun_size, 0.0f, 0.2f);
            s.trace.sun_strength = finite_or(r.sun_strength, trace_defaults.sun_strength, 0.0f, 1.0f);
            s.trace.ao_samples = std::clamp<uint32_t>(r.ao_samples, 1, 4096);
            s.trace.sun_samples = std::clamp<uint32_t>(r.sun_samples, 1, 4096);
            s.trace.budget_ms = finite_or(r.budget_ms, trace_defaults.budget_ms, 2.0f, 200.0f);
        }
        const GatherSettings gather_defaults;
        const EnhancementsGather &g = raw.gather;
        if (knows(offsetof(EnhancementsSettings, gather), sizeof g))
        {
            s.gather.enabled = g.enabled != 0;
            s.gather.samples = std::clamp<uint32_t>(g.samples, 1, 4096);
            s.gather.sky = g.sky < static_cast<uint32_t>(GatherSky::count) ? static_cast<GatherSky>(g.sky) : gather_defaults.sky;
            s.gather.filter = std::min<uint32_t>(g.filter, 3);
            s.gather.strength = finite_or(g.strength, gather_defaults.strength, 0.0f, 4.0f);
            s.gather.hit_ambient = finite_or(g.hit_ambient, gather_defaults.hit_ambient, 0.0f, 1.0f);
        }
        const EnhancementsDepthOfField &d = raw.depth_of_field;
        if (knows(offsetof(EnhancementsSettings, depth_of_field), offsetof(EnhancementsDepthOfField, highlight_threshold)))
        {
            DepthOfFieldSettings dof;
            dof.enabled = d.enabled != 0;
            dof.f_number = d.f_number;
            dof.sensor_height_mm = d.sensor_height_mm;
            dof.focus_distance = d.focus_distance;
            dof.focus_point[0] = d.focus_point[0];
            dof.focus_point[1] = d.focus_point[1];
            dof.focus_seconds = d.focus_seconds;
            dof.max_blur = d.max_blur;
            dof.blades = d.blades;
            dof.blade_roundness = d.blade_roundness;
            dof.blade_rotation = d.blade_rotation;
            dof.spherical_aberration = d.spherical_aberration;
            dof.cat_eye = d.cat_eye;
            dof.swirl = d.swirl;
            dof.anamorphic = d.anamorphic;
            dof.chromatic = d.chromatic;
            dof.samples = d.samples;
            if (knows(offsetof(EnhancementsSettings, depth_of_field) + offsetof(EnhancementsDepthOfField, highlight_threshold), 2 * sizeof(float)))
            {
                dof.highlight_threshold = d.highlight_threshold;
                dof.highlight_gain = d.highlight_gain;
            }
            if (knows(offsetof(EnhancementsSettings, depth_of_field) + offsetof(EnhancementsDepthOfField, scatter), sizeof d.scatter))
                dof.scatter = d.scatter != 0;
            if (knows(offsetof(EnhancementsSettings, depth_of_field) + offsetof(EnhancementsDepthOfField, bokeh_contrast), sizeof d.bokeh_contrast))
                dof.bokeh_contrast = d.bokeh_contrast;
            if (knows(offsetof(EnhancementsSettings, depth_of_field) + offsetof(EnhancementsDepthOfField, place), sizeof d.place))
                dof.place = d.place < static_cast<uint32_t>(DofPlace::count) ? static_cast<DofPlace>(d.place) : DofPlace::scene;
            if (knows(offsetof(EnhancementsSettings, depth_of_field) + offsetof(EnhancementsDepthOfField, eye_distance), 2 * sizeof(float)))
            {
                dof.eye_distance = d.eye_distance;
                dof.eye_size = d.eye_size;
            }
            s.depth_of_field = clamp_depth_of_field(dof);
        }
        const EnhancementsLensFlare &lf = raw.lens_flare;
        if (knows(offsetof(EnhancementsSettings, lens_flare), sizeof lf))
        {
            FlareSettings flare;
            flare.enabled = lf.enabled != 0;
            flare.source = lf.source < static_cast<uint32_t>(FlareSource::count) ? static_cast<FlareSource>(lf.source) : FlareSource::sun;
            flare.position[0] = lf.position[0];
            flare.position[1] = lf.position[1];
            flare.strength = lf.strength;
            flare.arcs = lf.arcs;
            flare.ghosts = lf.ghosts;
            flare.streaks = lf.streaks;
            flare.glare = lf.glare;
            flare.size = lf.size;
            flare.warmth = lf.warmth;
            flare.chromatic = lf.chromatic;
            flare.visibility_seconds = lf.visibility_seconds;
            flare.filled_arcs = lf.filled_arcs;
            flare.place = lf.place < static_cast<uint32_t>(FlarePlace::count) ? static_cast<FlarePlace>(lf.place) : FlarePlace::scene;
            flare.rainbow = lf.rainbow;
            flare.texture = lf.texture;
            s.flare = clamp_flare(flare);
        }
        if (knows(offsetof(EnhancementsSettings, ambient_color), sizeof raw.ambient_color))
            s.ambient.neutral = finite_or(raw.ambient_color.neutral, defaults.neutral, 0.0f, 1.0f);
        if (knows(offsetof(EnhancementsSettings, tones), sizeof raw.tones))
        {
            s.tonemap.shadows = finite_or(raw.tones.shadows, tonemap_defaults.shadows, -1.0f, 1.0f);
            s.tonemap.highlights = finite_or(raw.tones.highlights, tonemap_defaults.highlights, -1.0f, 1.0f);
        }
        if (knows(offsetof(EnhancementsSettings, lens_softness), sizeof raw.lens_softness))
        {
            s.depth_of_field.softness = raw.lens_softness.radius;
            s.depth_of_field = clamp_depth_of_field(s.depth_of_field);
        }
        if (knows(offsetof(EnhancementsSettings, lens_glare), sizeof raw.lens_glare))
        {
            s.depth_of_field.glare = raw.lens_glare.strength;
            s.depth_of_field.diffusion = raw.lens_glare.diffusion < static_cast<uint32_t>(Diffusion::count) ? static_cast<Diffusion>(raw.lens_glare.diffusion)
                                                                                                          : Diffusion::none;
            s.depth_of_field = clamp_depth_of_field(s.depth_of_field);
        }
        if (knows(offsetof(EnhancementsSettings, auto_exposure), sizeof raw.auto_exposure))
            s.tonemap.auto_exposure = finite_or(raw.auto_exposure.strength, tonemap_defaults.auto_exposure, 0.0f, 1.0f);
        if (knows(offsetof(EnhancementsSettings, sky), sizeof raw.sky))
        {
            const PhysicalSkySettings sky_defaults;
            s.sky.enabled = raw.sky.physical != 0;
            s.sky.haze = finite_or(raw.sky.haze, sky_defaults.haze, 0.0f, 0.5f);
            // A traced shot traces the physical sky's map, which only the map mode reads whole.
            if (s.sky.enabled)
                s.gather.sky = GatherSky::map;
        }
        if (knows(offsetof(EnhancementsSettings, aerial), sizeof raw.aerial))
            s.sky.aerial = finite_or(raw.aerial.distance, 0.0f, 0.0f, 100.0f);
        if (knows(offsetof(EnhancementsSettings, water), sizeof raw.water))
        {
            const PhysicalWaterSettings water_defaults;
            s.water.enabled = raw.water.enabled != 0;
            s.water.clarity = finite_or(raw.water.clarity, water_defaults.clarity, 0.5f, 20.0f);
            s.water.waves = finite_or(raw.water.waves, water_defaults.waves, 0.0f, 3.0f);
        }
        if (knows(offsetof(EnhancementsSettings, water) + offsetof(EnhancementsWater, size), sizeof raw.water.size))
            s.water.size = finite_or(raw.water.size, PhysicalWaterSettings {}.size, 0.25f, 4.0f);
        if (knows(offsetof(EnhancementsSettings, water_sparkles), sizeof raw.water_sparkles))
            s.water.sparkles = raw.water_sparkles.smooth == 0;
        if (knows(offsetof(EnhancementsSettings, sunset), sizeof raw.sunset))
            s.sky.sunset = finite_or(raw.sunset.strength, 0.0f, 0.0f, 1.0f);
        if (knows(offsetof(EnhancementsSettings, clouds), offsetof(EnhancementsClouds, type)))
        {
            const CloudSettings d;
            const EnhancementsClouds &c = raw.clouds;
            s.clouds.enabled = c.enabled != 0;
            s.clouds.coverage = finite_or(c.coverage, d.coverage, 0.0f, 1.0f);
            s.clouds.base = finite_or(c.base, d.base, -2000.0f, 20000.0f);
            s.clouds.thickness = finite_or(c.thickness, d.thickness, 10.0f, 5000.0f);
            s.clouds.size = finite_or(c.size, d.size, 20.0f, 20000.0f);
            s.clouds.stretch = finite_or(c.stretch, d.stretch, 1.0f, 6.0f);
            s.clouds.density = finite_or(c.density, d.density, 0.0f, 1.0f);
            s.clouds.detail = finite_or(c.detail, d.detail, 0.0f, 3.0f);
            s.clouds.wind_speed = finite_or(c.wind_speed, d.wind_speed, 0.0f, 200.0f);
            s.clouds.wind_direction = finite_or(c.wind_direction, d.wind_direction, -360.0f, 360.0f);
            s.clouds.sun = finite_or(c.sun, d.sun, 0.0f, 20.0f);
            s.clouds.ambient = finite_or(c.ambient, d.ambient, 0.0f, 20.0f);
            s.clouds.steps = std::clamp<uint32_t>(c.steps, 8, 64);
            if (knows(offsetof(EnhancementsSettings, clouds) + offsetof(EnhancementsClouds, type), sizeof c.type))
                s.clouds.type = volume_cloud_type(c.type);
        }
        if (knows(offsetof(EnhancementsSettings, cloud_pattern), sizeof raw.cloud_pattern))
        {
            const uint32_t p = raw.cloud_pattern.pattern;
            s.clouds.pattern = p < static_cast<uint32_t>(CloudPattern::count) ? static_cast<CloudPattern>(p) : CloudPattern::noise;
        }
        if (knows(offsetof(EnhancementsSettings, rain), sizeof raw.rain))
            s.rain = finite_or(raw.rain.amount, 0.0f, 0.0f, 1.0f);
        if (knows(offsetof(EnhancementsSettings, rain) + offsetof(EnhancementsRain, lightning), sizeof raw.rain.lightning))
            s.lightning = finite_or(raw.rain.lightning, 0.0f, 0.0f, 1.0f);
        if (knows(offsetof(EnhancementsSettings, scene_light), sizeof raw.scene_light))
            s.scene_light = finite_or(raw.scene_light.exposure_ev, 0.0f, -3.0f, 3.0f);
        if (knows(offsetof(EnhancementsSettings, transmission), sizeof raw.transmission))
            s.transmission = finite_or(raw.transmission.strength, 0.0f, 0.0f, 2.0f);
        if (knows(offsetof(EnhancementsSettings, grass), sizeof raw.grass.root_shade))
            s.grass_roots = finite_or(raw.grass.root_shade, 0.0f, 0.0f, 1.0f);
        if (knows(offsetof(EnhancementsSettings, grass) + offsetof(EnhancementsGrass, layers), sizeof raw.grass.layers))
            s.grass_layers = static_cast<uint32_t>(std::lround(finite_or(raw.grass.layers, 0.0f, 0.0f, 2.0f)));
        if (knows(offsetof(EnhancementsSettings, grass) + offsetof(EnhancementsGrass, port), sizeof raw.grass.port))
            s.grass_port = static_cast<uint8_t>(std::lround(finite_or(raw.grass.port, 0.0f, 0.0f, 2.0f)));
        if (knows(offsetof(EnhancementsSettings, grass) + offsetof(EnhancementsGrass, copies), sizeof raw.grass.copies))
            s.grass_copies = static_cast<uint32_t>(std::lround(finite_or(raw.grass.copies, 1.0f, 1.0f, 8.0f)));
        if (knows(offsetof(EnhancementsSettings, leaves), sizeof raw.leaves))
            s.leaf_shading = finite_or(raw.leaves.shading, 0.0f, 0.0f, 1.0f);
        if (knows(offsetof(EnhancementsSettings, leaf_look), sizeof raw.leaf_look))
        {
            s.leaf_brightness = 1 + finite_or(raw.leaf_look.brightness, 0.0f, -0.75f, 4.0f);
            s.leaf_saturation = 1 + finite_or(raw.leaf_look.saturation, 0.0f, -1.0f, 1.0f);
        }
        if (knows(offsetof(EnhancementsSettings, overcast_light), sizeof raw.overcast_light))
            s.overcast_sky_ev = finite_or(raw.overcast_light.sky_ev, 0.0f, 0.0f, 4.0f);
        if (knows(offsetof(EnhancementsSettings, cloud_layers), sizeof raw.cloud_layers))
        {
            const EnhancementsCloudLayers &l = raw.cloud_layers;
            if (l.middle != 0)
            {
                const CloudLayer d;
                const EnhancementsCloudLayer &m = l.middle_layer;
                s.clouds.middle = CloudLayer { finite_or(m.coverage, d.coverage, 0.0f, 1.0f), finite_or(m.base, d.base, -2000.0f, 20000.0f),
                    finite_or(m.thickness, d.thickness, 10.0f, 10000.0f), finite_or(m.size, d.size, 20.0f, 20000.0f), finite_or(m.stretch, d.stretch, 1.0f, 6.0f),
                    finite_or(m.density, d.density, 0.0f, 1.0f), finite_or(m.detail, d.detail, 0.0f, 3.0f),
                    volume_cloud_type(m.type) };
            }
            s.clouds.cirrus = finite_or(l.cirrus, 0.0f, 0.0f, 1.0f);
        }
        if (knows(offsetof(EnhancementsSettings, grass) + offsetof(EnhancementsGrass, height), sizeof raw.grass.height))
            s.grass_height = raw.grass.height == 0 ? 1.0f : finite_or(raw.grass.height, 1.0f, 0.5f, 3.0f);
        if (knows(offsetof(EnhancementsSettings, mist), sizeof raw.mist))
        {
            s.atmosphere.patchiness = finite_or(raw.mist.patchiness, 0.0f, 0.0f, 1.0f);
            // A caller that zeroes the block gets 40 m banks rather than the smallest.
            s.atmosphere.patch_size = raw.mist.size > 0 ? finite_or(raw.mist.size, atmosphere_defaults.patch_size, 5.0f, 500.0f) : atmosphere_defaults.patch_size;
        }
        return s;
    }

    DepthOfFieldSettings clamp_depth_of_field(const DepthOfFieldSettings &d)
    {
        const DepthOfFieldSettings defaults;
        DepthOfFieldSettings s;
        s.enabled = d.enabled;
        s.f_number = finite_or(d.f_number, defaults.f_number, 1.0f, 22.0f);
        s.sensor_height_mm = finite_or(d.sensor_height_mm, defaults.sensor_height_mm, 4.0f, 20000.0f);
        s.focus_distance = finite_or(d.focus_distance, defaults.focus_distance, 0.0f, 10000.0f);
        s.focus_point[0] = finite_or(d.focus_point[0], defaults.focus_point[0], 0.0f, 1.0f);
        s.focus_point[1] = finite_or(d.focus_point[1], defaults.focus_point[1], 0.0f, 1.0f);
        s.focus_seconds = finite_or(d.focus_seconds, defaults.focus_seconds, 0.0f, 10.0f);
        s.max_blur = finite_or(d.max_blur, defaults.max_blur, 0.002f, 0.1f);
        s.blades = d.blades == 0 ? 0 : std::clamp<uint32_t>(d.blades, 5, 16);
        s.blade_roundness = finite_or(d.blade_roundness, defaults.blade_roundness, 0.0f, 1.0f);
        s.blade_rotation = finite_or(d.blade_rotation, defaults.blade_rotation, -360.0f, 360.0f);
        s.spherical_aberration = finite_or(d.spherical_aberration, defaults.spherical_aberration, -1.0f, 1.0f);
        s.cat_eye = finite_or(d.cat_eye, defaults.cat_eye, 0.0f, 1.0f);
        s.swirl = finite_or(d.swirl, defaults.swirl, 0.0f, 1.0f);
        s.anamorphic = finite_or(d.anamorphic, defaults.anamorphic, 0.5f, 2.0f);
        s.chromatic = finite_or(d.chromatic, defaults.chromatic, 0.0f, 5.0f);
        s.samples = std::clamp<uint32_t>(d.samples, 9, 1089);
        s.highlight_threshold = finite_or(d.highlight_threshold, defaults.highlight_threshold, 1.0f, 16.0f);
        s.highlight_gain = finite_or(d.highlight_gain, defaults.highlight_gain, 0.0f, 8.0f);
        s.scatter = d.scatter;
        s.bokeh_contrast = finite_or(d.bokeh_contrast, defaults.bokeh_contrast, 0.0f, 2.0f);
        s.place = d.place;
        s.eye_distance = finite_or(d.eye_distance, defaults.eye_distance, 0.0f, 10000.0f);
        s.eye_size = finite_or(d.eye_size, defaults.eye_size, 0.005f, 0.1f);
        s.softness = finite_or(d.softness, defaults.softness, 0.0f, 4.0f);
        s.glare = finite_or(d.glare, defaults.glare, 0.0f, 2.0f);
        s.diffusion = d.diffusion < Diffusion::count ? d.diffusion : Diffusion::none;
        return s;
    }

    FlareSettings clamp_flare(const FlareSettings &f)
    {
        const FlareSettings defaults;
        FlareSettings s;
        s.enabled = f.enabled;
        s.source = f.source < FlareSource::count ? f.source : FlareSource::sun;
        s.position[0] = finite_or(f.position[0], defaults.position[0], -2.0f, 3.0f);
        s.position[1] = finite_or(f.position[1], defaults.position[1], -2.0f, 3.0f);
        s.strength = finite_or(f.strength, defaults.strength, 0.0f, 4.0f);
        s.arcs = finite_or(f.arcs, defaults.arcs, 0.0f, 4.0f);
        s.ghosts = finite_or(f.ghosts, defaults.ghosts, 0.0f, 4.0f);
        s.streaks = finite_or(f.streaks, defaults.streaks, 0.0f, 4.0f);
        s.glare = finite_or(f.glare, defaults.glare, 0.0f, 4.0f);
        s.size = finite_or(f.size, defaults.size, 0.25f, 4.0f);
        s.warmth = finite_or(f.warmth, defaults.warmth, 0.0f, 1.0f);
        s.chromatic = finite_or(f.chromatic, defaults.chromatic, 0.0f, 4.0f);
        s.visibility_seconds = finite_or(f.visibility_seconds, defaults.visibility_seconds, 0.0f, 5.0f);
        s.filled_arcs = finite_or(f.filled_arcs, defaults.filled_arcs, 0.0f, 4.0f);
        s.place = f.place < FlarePlace::count ? f.place : FlarePlace::scene;
        s.rainbow = finite_or(f.rainbow, defaults.rainbow, 0.0f, 4.0f);
        s.texture = finite_or(f.texture, defaults.texture, 0.0f, 2.0f);
        return s;
    }

    Camera parse_camera(const EnhancementsCamera &raw)
    {
        Camera c {};
        std::memcpy(c.world_to_view, raw.world_to_view, sizeof c.world_to_view);
        std::memcpy(c.view_to_clip, raw.view_to_clip, sizeof c.view_to_clip);
        const double x = raw.sun_direction[0], y = raw.sun_direction[1], z = raw.sun_direction[2];
        const double length = std::sqrt(x * x + y * y + z * z);
        if (std::isfinite(length) && length > 0)
            for (int i = 0; i < 3; i++)
                c.toward_sun[i] = static_cast<float>(raw.sun_direction[i] / length);
        for (int i = 0; i < 3; i++)
        {
            c.sun_color[i] = finite_or(raw.sun_color[i], 0.0f, 0.0f, INFINITY);
            c.sky_color[i] = finite_or(raw.sky_color[i], 0.0f, 0.0f, INFINITY);
        }
        c.wetness = finite_or(raw.sky_color[3], 0.0f, 0.0f, 1.0f);
        c.sun_gain = std::isfinite(raw.sun_color[3]) && raw.sun_color[3] > 0 ? std::min(raw.sun_color[3], 16.0f) : 1.0f;
        c.lens.x = finite_or(raw.lens_sample[0], 0.0f, -1.0f, 1.0f);
        c.lens.y = finite_or(raw.lens_sample[1], 0.0f, -1.0f, 1.0f);
        const float index = raw.lens_sample[2];
        c.lens.index = std::isfinite(index) && index >= 0 && index < 4294967296.0f ? static_cast<uint32_t>(index) : 0;
        c.lens.mark = std::isfinite(raw.lens_sample[3]) && raw.lens_sample[3] != 0;
        c.lens.present = c.lens.mark && raw.lens_sample[3] >= 1.5f;
        c.frame_seconds = std::isfinite(raw.sun_direction[3]) && raw.sun_direction[3] > 0 ? std::min(raw.sun_direction[3], 1.0f) : 0.0f;
        const double sx = raw.sky_sun[0], sy = raw.sky_sun[1], sz = raw.sky_sun[2];
        const double sky_length = std::sqrt(sx * sx + sy * sy + sz * sz);
        for (int i = 0; i < 3; i++)
            c.toward_sky_sun[i] = std::isfinite(sky_length) && sky_length > 0 ? static_cast<float>(raw.sky_sun[i] / sky_length) : c.toward_sun[i];
        return c;
    }

    std::optional<Celestial> parse_celestial(const EnhancementsCelestial *raw)
    {
        if (raw == nullptr || raw->size < offsetof(EnhancementsCelestial, toward_sun) + sizeof raw->toward_sun)
            return std::nullopt;
        EnhancementsCelestial copy {};
        std::memcpy(&copy, raw, std::min<size_t>(raw->size, sizeof copy));
        const auto knows = [&copy](size_t offset, size_t bytes) { return copy.size >= offset + bytes; };
        // The unit vector along v, or none when v is zero or not finite.
        const auto unit = [](const float *v) -> std::optional<std::array<float, 3>>
        {
            const double length = std::sqrt(double(v[0]) * v[0] + double(v[1]) * v[1] + double(v[2]) * v[2]);
            if (!std::isfinite(length) || length <= 0)
                return std::nullopt;
            return std::array<float, 3> { static_cast<float>(v[0] / length), static_cast<float>(v[1] / length), static_cast<float>(v[2] / length) };
        };
        Celestial c;
        c.toward_sun = unit(copy.toward_sun).value_or(std::array<float, 3> {});
        if (knows(offsetof(EnhancementsCelestial, stars_z), sizeof copy.stars_z) && copy.stars != 0)
        {
            const auto moon = unit(copy.toward_moon), north = unit(copy.moon_north), x = unit(copy.stars_x), y = unit(copy.stars_y), z = unit(copy.stars_z);
            c.stars = moon && north && x && y && z && std::isfinite(copy.toward_moon[3]);
            if (c.stars)
            {
                c.toward_moon = *moon;
                c.moon_phase = std::clamp(std::fabs(copy.toward_moon[3]), 0.0f, 3.14159265f);
                c.moon_north = *north;
                c.axes = { *x, *y, *z };
            }
        }
        const Celestial defaults;
        if (knows(offsetof(EnhancementsCelestial, day_light), sizeof copy.day_light) && std::isfinite(copy.day_light) && copy.day_light > 0)
            c.day_light = std::min(copy.day_light, 1000.0f);
        if (knows(offsetof(EnhancementsCelestial, twilight_power), sizeof copy.twilight_power))
            c.twilight_power = finite_or(copy.twilight_power, defaults.twilight_power, 0.0f, 2.0f);
        if (knows(offsetof(EnhancementsCelestial, night_stops), sizeof copy.night_stops))
            c.night_stops = finite_or(copy.night_stops, defaults.night_stops, 0.0f, 30.0f);
        if (knows(offsetof(EnhancementsCelestial, days), sizeof copy.days))
            c.days = finite_or(copy.days, 0.0f, -1e9f, 1e9f);
        if (knows(offsetof(EnhancementsCelestial, ambient_scale), sizeof copy.ambient_scale))
            c.ambient_scale = finite_or(copy.ambient_scale, 1.0f, 0.0f, 4.0f);
        if (knows(offsetof(EnhancementsCelestial, vegetation_scale), sizeof copy.vegetation_scale))
            c.vegetation_scale = finite_or(copy.vegetation_scale, 1.0f, 0.0f, 1.0f);
        if (knows(offsetof(EnhancementsCelestial, water_seconds), sizeof copy.water_seconds))
            c.water_seconds = finite_or(copy.water_seconds, 0.0f, 0.0f, 1e7f);
        return c;
    }

    AccumulateSettings parse_accumulate(const EnhancementsAccumulate &raw)
    {
        const auto knows = [&raw](size_t offset, size_t bytes) { return raw.size >= offset + bytes; };
        const AccumulateSettings defaults;
        AccumulateSettings a;
        if (knows(offsetof(EnhancementsAccumulate, mode), sizeof raw.mode) && raw.mode < static_cast<uint32_t>(AccumulateMode::count))
            a.mode = static_cast<AccumulateMode>(raw.mode);
        if (knows(offsetof(EnhancementsAccumulate, generation), sizeof raw.generation))
            a.generation = raw.generation;
        if (knows(offsetof(EnhancementsAccumulate, cat_eye), sizeof raw.cat_eye))
            a.cat_eye = finite_or(raw.cat_eye, defaults.cat_eye, 0.0f, 1.0f);
        if (knows(offsetof(EnhancementsAccumulate, cat_eye_falloff), sizeof raw.cat_eye_falloff))
            a.cat_eye_falloff = finite_or(raw.cat_eye_falloff, defaults.cat_eye_falloff, 0.01f, 1.0f);
        if (knows(offsetof(EnhancementsAccumulate, gain), sizeof raw.gain) && raw.gain > 0)
            a.gain = finite_or(raw.gain, defaults.gain, 1.0f / 64, 64.0f);
        if (knows(offsetof(EnhancementsAccumulate, chromatic), sizeof raw.chromatic))
            for (int c = 0; c < 2; c++)
                a.chromatic[c] = finite_or(raw.chromatic[c], 0.0f, -256.0f, 256.0f);
        if (knows(offsetof(EnhancementsAccumulate, swirl), sizeof raw.swirl))
            a.swirl = finite_or(raw.swirl, defaults.swirl, 0.0f, 1.0f);
        if (knows(offsetof(EnhancementsAccumulate, lift), sizeof raw.lift + sizeof raw.lift_threshold))
        {
            a.lift = finite_or(raw.lift, defaults.lift, 0.0f, 8.0f);
            a.lift_threshold = finite_or(raw.lift_threshold, defaults.lift_threshold, 1.0f, 16.0f);
        }
        if (knows(offsetof(EnhancementsAccumulate, lift_coc), sizeof raw.lift_coc))
        {
            a.lift_coc[0] = finite_or(raw.lift_coc[0], 0.0f, 0.0f, 1e6f);
            a.lift_coc[1] = finite_or(raw.lift_coc[1], 0.0f, 0.0f, 1e3f);
        }
        if (knows(offsetof(EnhancementsAccumulate, window), sizeof raw.window))
            a.window = finite_or(raw.window, defaults.window, 1.0f, 64.0f);
        return a;
    }

    ShotSettings parse_shot(const EnhancementsShot *raw)
    {
        ShotSettings shot;
        if (raw == nullptr)
            return shot;
        const auto knows = [raw](size_t offset, size_t bytes) { return raw->size >= offset + bytes; };
        if (knows(offsetof(EnhancementsShot, active), sizeof raw->active))
            shot.active = raw->active != 0;
        if (knows(offsetof(EnhancementsShot, samples), sizeof raw->samples))
            shot.samples = std::min<uint32_t>(raw->samples, 4096);
        if (knows(offsetof(EnhancementsShot, budget_ms), sizeof raw->budget_ms) && raw->budget_ms != 0)
            shot.budget_ms = finite_or(raw->budget_ms, 0.0f, 2.0f, 2000.0f);
        if (knows(offsetof(EnhancementsShot, strength), sizeof raw->strength) && std::isfinite(raw->strength))
            shot.strength = std::clamp(raw->strength, 0.0f, 4.0f);
        if (knows(offsetof(EnhancementsShot, outputs), sizeof raw->outputs))
        {
            const uint32_t outputs = raw->outputs & (ENHANCEMENTS_TRACE_AO | ENHANCEMENTS_TRACE_SUN);
            if (outputs != 0)
                shot.outputs = ShotOutputs { (outputs & ENHANCEMENTS_TRACE_AO) != 0, (outputs & ENHANCEMENTS_TRACE_SUN) != 0 };
        }
        if (knows(offsetof(EnhancementsShot, reflected_light), sizeof raw->reflected_light) && raw->reflections != 0)
        {
            shot.reflect.enabled = true;
            shot.reflect.gloss = finite_or(raw->gloss, shot.reflect.gloss, 0.0f, 1.0f);
            shot.reflect.reflected_light = finite_or(raw->reflected_light, shot.reflect.reflected_light, 1.0f, 32.0f);
        }
        if (knows(offsetof(EnhancementsShot, bounces), sizeof raw->bounces))
            shot.bounces = std::clamp<uint32_t>(raw->bounces, 1, 15);
        if (knows(offsetof(EnhancementsShot, live), sizeof raw->live))
            shot.live = raw->live != 0;
        if (knows(offsetof(EnhancementsShot, anchor), sizeof raw->anchor))
            shot.anchor = shot.live && raw->anchor != 0;
        if (knows(offsetof(EnhancementsShot, method), sizeof raw->method) && raw->method < static_cast<uint32_t>(GatherMethod::count))
            shot.method = static_cast<GatherMethod>(raw->method);
        if (knows(offsetof(EnhancementsShot, materials), sizeof raw->materials))
            shot.materials = raw->materials != 0;
        // A live shot's view moves, and reflections depend on it. An anchored one keeps them, carried from the anchor's
        // view: turning them off would start the samples again, and its moves are a lens's, a few centimeters.
        if (shot.live && !shot.anchor)
            shot.reflect.enabled = false;
        return shot;
    }

    Settings with_shot(const Settings &applied, const ShotSettings &shot)
    {
        if (!shot.active)
            return applied;
        Settings s = applied;
        if (!applied.enabled)
        {
            s.enabled = true;
            s.view = View::off;
            s.ambient.enabled = s.contact_shadows.enabled = s.atmosphere.enabled = s.tonemap.enabled = s.sun_shadows.enabled = s.wetness.enabled
                = s.light_shafts.enabled = s.depth_of_field.enabled = s.flare.enabled = s.clouds.enabled = false;
        }
        s.trace.enabled = true;
        s.gather.enabled = true;
        if (shot.samples != 0)
            s.gather.samples = shot.samples;
        if (shot.budget_ms != 0)
            s.trace.budget_ms = shot.budget_ms;
        if (shot.strength)
            s.gather.strength = *shot.strength;
        if (shot.outputs)
        {
            s.trace.ao = shot.outputs->ao;
            s.trace.sun = shot.outputs->sun;
        }
        s.reflect = shot.reflect;
        s.gather.bounces = shot.bounces;
        s.gather.method = shot.method;
        s.gather.materials = shot.materials;
        s.trace.reproject = shot.live;
        s.trace.anchor = shot.anchor;
        // Characters move once a live shot's game runs again, and the scene holds them where its capture saw them. An
        // anchored shot's game stays paused.
        if (shot.live && !shot.anchor)
            s.trace.characters = false;
        return s;
    }

    CharacterLightSettings parse_character_lights(const EnhancementsCharacterLights *raw)
    {
        CharacterLightSettings light;
        if (raw == nullptr)
            return light;
        const auto knows = [raw](size_t offset, size_t bytes) { return raw->size >= offset + bytes; };
        if (!knows(offsetof(EnhancementsCharacterLights, rim), sizeof raw->rim) || raw->enabled == 0)
            return light;
        light.enabled = true;
        light.soft = raw->shading == ENHANCEMENTS_CHARACTER_SHADING_SOFT;
        light.game_light = finite_or(raw->game_light, light.game_light, 0.0f, 1.0f);
        light.rim = finite_or(raw->rim, light.rim, 0.0f, 3.0f);
        if (knows(offsetof(EnhancementsCharacterLights, head_known), sizeof raw->head_known) && raw->head_known != 0
            && std::isfinite(raw->head[0]) && std::isfinite(raw->head[1]) && std::isfinite(raw->head[2]))
            light.head = std::array<float, 3> { raw->head[0], raw->head[1], raw->head[2] };
        if (knows(offsetof(EnhancementsCharacterLights, count), sizeof raw->count))
        {
            const size_t room = raw->size > offsetof(EnhancementsCharacterLights, lights)
                ? (raw->size - offsetof(EnhancementsCharacterLights, lights)) / sizeof(EnhancementsShotLight) : 0;
            const size_t count = std::min<size_t>({ raw->count, room, ENHANCEMENTS_MAX_CHARACTER_LIGHTS });
            for (size_t i = 0; i < count; i++)
            {
                const EnhancementsShotLight &l = raw->lights[i];
                CharacterLamp lamp;
                std::copy(l.position, l.position + 3, lamp.position.begin());
                std::copy(l.color, l.color + 3, lamp.color.begin());
                std::copy(l.direction, l.direction + 3, lamp.direction.begin());
                lamp.range = l.range;
                lamp.cos_outer = l.cos_outer;
                lamp.cos_inner = l.cos_inner;
                light.lights.push_back(lamp);
            }
        }
        if (knows(offsetof(EnhancementsCharacterLights, world_game), sizeof raw->world_game) && raw->world != 0)
        {
            CharacterWorldLight world;
            bool valid = true;
            for (int k = 0; k < 3; k++)
            {
                world.sun[k] = raw->world_sun[k];
                world.sky[k] = raw->world_sky[k];
                world.game[k] = raw->world_game[k];
                valid &= std::isfinite(world.sun[k]) && std::isfinite(world.sky[k]) && std::isfinite(world.game[k]) && world.sun[k] >= 0 && world.sky[k] >= 0
                    && world.game[k] > 0;
            }
            if (valid)
                light.world = world;
        }
        return light;
    }

    Settings with_character_light(const Settings &applied, const CharacterLightSettings &light)
    {
        if (!light.enabled)
            return applied;
        Settings s = applied;
        if (!applied.enabled)
        {
            s.enabled = true;
            s.view = View::off;
            s.ambient.enabled = s.contact_shadows.enabled = s.atmosphere.enabled = s.tonemap.enabled = s.sun_shadows.enabled = s.wetness.enabled
                = s.light_shafts.enabled = s.trace.enabled = s.gather.enabled = s.depth_of_field.enabled = s.flare.enabled = s.clouds.enabled = false;
        }
        s.character_light = light;
        return s;
    }

    float wetness_amount(const WetnessSettings &settings, const Camera &camera)
    {
        return settings.wetness > 0 ? settings.wetness : camera.wetness;
    }

    float puddle_cover(float noise, float up, float wetness, float puddles) { return hlsl::puddle_cover(noise, up, wetness, puddles); }
    float wet_share(float wetness, float up, float puddle) { return hlsl::wet_share(wetness, up, puddle); }
    float wet_smoothness(float smoothness, float wet, float puddle) { return hlsl::wet_smoothness(smoothness, wet, puddle); }
    float henyey_greenstein(float cosine, float g) { return hlsl::henyey_greenstein(cosine, g); }
    float mist_density(float density, float rise, float height, float noise, float patchiness)
    {
        return hlsl::mist_density(density, rise, height, noise, patchiness);
    }
    float march_at(float i, float n, float jitter, float ray_length) { return hlsl::march_at(i, n, jitter, ray_length); }
    float march_span(float i, float n, float ray_length) { return hlsl::march_span(i, n, ray_length); }
    float mist_light(float sun, float visibility, float sky) { return hlsl::mist_light(sun, visibility, sky); }
    Mist mist_step(Mist m, float density, float dt, float light)
    {
        const hlsl::Mist stepped = hlsl::mist_step({ m.inscatter, m.transmittance }, density, dt, light);
        return { stepped.inscatter, stepped.transmittance };
    }
    float mist_over(float scene, Mist m) { return hlsl::mist_over(scene, { m.inscatter, m.transmittance }); }
    Mist mist_rescale(Mist m, float ratio)
    {
        const hlsl::Mist rescaled = hlsl::mist_rescale({ m.inscatter, m.transmittance }, ratio);
        return { rescaled.inscatter, rescaled.transmittance };
    }

    std::vector<uint8_t> noise_lattice()
    {
        std::vector<uint8_t> lattice(size_t(kNoiseSize) * kNoiseSize * kNoiseSize);
        for (uint32_t i = 0; i < lattice.size(); i++)
        {
            uint32_t h = i * 2654435761u;
            h = (h ^ (h >> 15)) * 2246822519u;
            h = (h ^ (h >> 13)) * 3266489917u;
            lattice[i] = static_cast<uint8_t>((h ^ (h >> 16)) >> 24);
        }
        return lattice;
    }

    bool invert(const float m[16], float out[16])
    {
        float inv[16];
        inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
        inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
        inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
        inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
        inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
        inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
        inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
        inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
        inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
        inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
        inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
        inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
        inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
        inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
        inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
        inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
        const float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
        if (det == 0 || !std::isfinite(det))
            return false;
        for (int i = 0; i < 16; i++)
            out[i] = inv[i] / det;
        return true;
    }

    Plan plan(Step step, const FrameMap &map, const Settings &settings, const Inputs &inputs)
    {
        Plan p;
        const EntrySet found = map.found();
        for (const PassSpec &spec : kPasses)
        {
            if (spec.at != step)
                continue;
            Decision d { Decision::Kind::off, spec.id, {}, false, SunCheck::ok, false, TraceState::ready };
            // The traced foliage carries what the trace wrote this frame, and stays off in a frame it wrote nothing.
            const bool wanted = settings.enabled && spec.wanted(settings) && (spec.id != PassId::traced_foliage || inputs.traced);
            if (wanted && inputs.traced && replaced_by_trace(spec.id, settings.trace))
                d.kind = Decision::Kind::replaced;
            else if (wanted)
            {
                d.missing = spec.needs.minus(found);
                d.camera_missing = spec.needs_camera && !inputs.camera;
                d.sun = spec.sun == SunUse::required ? inputs.sun : SunCheck::ok;
                d.scene = spec.id == PassId::trace ? inputs.scene : TraceState::ready;
                d.kind = d.missing.empty() && !d.camera_missing && d.sun == SunCheck::ok && d.scene == TraceState::ready ? Decision::Kind::run
                                                                                                                          : Decision::Kind::skip;
                d.uses_sun = d.kind == Decision::Kind::run && spec.sun != SunUse::none && inputs.sun == SunCheck::ok;
            }
            p.items[p.count++] = d;
        }
        return p;
    }

    bool wants_sun(const Settings &settings)
    {
        if (!settings.enabled)
            return false;
        // Physical water reads the atlas at its surface; it is drawn in place of the game's water, not as a pass.
        if (settings.water.enabled)
            return true;
        for (const PassSpec &spec : kPasses)
            if (spec.sun != SunUse::none && spec.wanted(settings))
                return true;
        return false;
    }

    StepSet wanted_steps(const Settings &settings)
    {
        StepSet steps;
        if (!settings.enabled)
            return steps;
        for (const PassSpec &spec : kPasses)
            if (spec.wanted(settings))
                steps.add(spec.at);
        if (settings.view != View::off)
            steps.add(kViews[static_cast<size_t>(settings.view)].snapshot_at);
        // Light through leaves and Leaf shading copy the leaves at the combine step, where the stencil and the G-buffer still
        // hold them.
        if (settings.transmission > 0 || settings.leaf_shading > 0)
            steps.add(Step::combine);
        // Plug-ins draw into the G-buffer when its pass ends, and read it whole at the combine step.
        if (settings.plugins)
        {
            steps.add(Step::gbuffer_done);
            steps.add(Step::combine);
        }
        // So does the grass pass, its blades and ground.
        if (settings.grass_roots > 0)
            steps.add(Step::combine);
        // The scene's light lifts the tone map's output where the next draw reads it.
        if (settings.scene_light != 0)
            steps.add(Step::tonemap_read);
        // The character light pass reads the G-buffer copied at the combine step, before the game reuses its targets.
        if (settings.character_light.enabled)
            steps.add(Step::combine);
        for (StepSet closed; closed.bits != steps.bits;)
        {
            closed = steps;
            for (const StepSpec &spec : kRecipe)
                if (closed.has(spec.step))
                    steps |= spec.after;
        }
        return steps;
    }

    FrameReport FrameReport::start(const Settings &settings)
    {
        FrameReport report;
        report.armed = settings.enabled;
        report.view = settings.enabled ? settings.view : View::off;
        return report;
    }

    void FrameReport::note(const Plan &plan)
    {
        for (uint8_t i = 0; i < plan.count; i++)
        {
            const Decision &d = plan.items[i];
            if (d.kind == Decision::Kind::run)
                ran.add(d.pass);
            else if (d.kind == Decision::Kind::replaced)
                replaced.add(d.pass);
            else if (d.kind == Decision::Kind::skip)
            {
                skipped.add(d.pass);
                why[static_cast<size_t>(d.pass)] = { d.missing, false, d.camera_missing, false, d.sun, d.scene };
                missing |= d.missing;
            }
        }
    }

    bool FrameReport::note_view(Step step, const FrameMap &map)
    {
        if (view == View::off)
            return false;
        const ViewSpec &spec = kViews[static_cast<size_t>(view)];
        if (spec.snapshot_at != step)
            return false;
        if (spec.from != PassId::count)
            return view_found = ran.has(spec.from);
        view_found = map[spec.entry].has_value();
        if (!view_found)
            missing.add(spec.entry);
        return view_found;
    }

    void FrameReport::note_failed(PassId pass)
    {
        ran.remove(pass);
        skipped.add(pass);
        why[static_cast<size_t>(pass)] = { {}, false, false, true, SunCheck::ok, TraceState::ready };
    }

    void FrameReport::finish(const FrameTracker &tracker, const Settings &settings, const Inputs &inputs)
    {
        render = tracker.map().render;
        found = tracker.matched();
        fell_back = tracker.fell_back();
        restarts = tracker.restarts();
        wanted = wanted_steps(settings);
        const EntrySet entries = tracker.map().found();
        for (const PassSpec &spec : kPasses)
        {
            if (!settings.enabled || !spec.wanted(settings) || moments().has(spec.at))
                continue;
            const EntrySet absent = spec.needs.minus(entries);
            skipped.add(spec.id);
            why[static_cast<size_t>(spec.id)] = { absent, absent.empty(), spec.needs_camera && !inputs.camera, false,
                spec.sun == SunUse::required ? inputs.sun : SunCheck::ok, TraceState::ready };
            missing |= absent;
        }
        const ViewSpec &shown = kViews[static_cast<size_t>(view)];
        if (view != View::off && shown.from == PassId::count && !entries.has(shown.entry))
            missing.add(shown.entry);
    }

    std::string describe(const FrameReport &report)
    {
        std::string line;
        if (!report.armed)
            line = "off";
        else
        {
            if (report.found.empty())
                line = "found nothing";
            else
            {
                line = std::to_string(report.render.width) + "x" + std::to_string(report.render.height) + " found";
                for (const StepSpec &spec : kRecipe)
                    if (report.found.has(spec.step))
                        line += std::string(" ") + spec.name;
            }
            if (!report.ran.empty())
            {
                line += "; ran";
                for (const PassSpec &spec : kPasses)
                {
                    if (!report.ran.has(spec.id))
                        continue;
                    const Step at = report.fell_back.has(spec.at) ? kRecipe[static_cast<size_t>(spec.at)].fallback : spec.at;
                    line += std::string(" ") + spec.name + "@" + kRecipe[static_cast<size_t>(at)].name;
                    if (spec.id == PassId::trace)
                        line += " (" + (report.trace_gather != 0 ? std::to_string(report.trace_gather) + " gather, " : std::to_string(report.trace_ao) + " ao, ")
                            + std::to_string(report.trace_sun) + " sun)";
                }
            }
            if (!report.replaced.empty())
            {
                line += "; replaced";
                for (const PassSpec &spec : kPasses)
                    if (report.replaced.has(spec.id))
                        line += std::string(" ") + spec.name;
            }
            for (const PassSpec &spec : kPasses)
            {
                if (!report.skipped.has(spec.id))
                    continue;
                const std::string reasons = skip_text(report.why[static_cast<size_t>(spec.id)], spec.id);
                line += std::string("; skipped ") + spec.name + ":" + (reasons.empty() ? "" : " " + reasons);
            }
            if (report.gather_without_light && report.ran.has(PassId::trace))
                line += "; skipped gather: scene without light";
            if (report.view != View::off)
            {
                const ViewSpec &spec = kViews[static_cast<size_t>(report.view)];
                line += std::string("; view ") + spec.name;
                if (!report.moments().has(spec.snapshot_at))
                    line += std::string(": no ") + kRecipe[static_cast<size_t>(spec.snapshot_at)].name;
                else if (!report.view_found && spec.from != PassId::count)
                    line += std::string(": ") + pass_spec(spec.from).name + " did not run";
                else if (!report.view_found)
                    line += std::string(": missing ") + kEntryNames[static_cast<size_t>(spec.entry)];
            }
            if (report.restarts != 0)
                line += "; restarts " + std::to_string(report.restarts);
        }
        if (report.accumulate == AccumulateMode::add)
            line += "; accumulating";
        else if (report.accumulate == AccumulateMode::present)
            line += "; presenting " + std::to_string(report.accumulated) + " samples";
        else if (report.accumulate == AccumulateMode::shutter)
            line += "; shutter";
        if (report.compare_count != 0)
            line += "; comparing " + std::to_string(report.compare_saved) + "/" + std::to_string(report.compare_count);
        if (report.scene_count != 0)
            line += "; scene " + std::to_string(report.scene_saved) + "/" + std::to_string(report.scene_count);
        else if (!report.scene_stopped.empty())
            line += "; scene stopped: " + report.scene_stopped;
        if (!report.frame_saved.empty())
            line += "; saved " + report.frame_saved;
        if (report.error != ENHANCEMENTS_ERROR_NONE && report.error < std::size(kErrorNames))
            line += std::string("; error ") + kErrorNames[report.error];
        return line;
    }
}
