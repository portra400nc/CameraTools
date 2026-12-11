// The C interface of CameraToolsEnhancements.addon64, a ReShade add-on that relights Genshin's world inside its own frame.
// ReShade loads the add-on. A mod finds the loaded module by name and calls these exports.
//
// Every function may be called from any thread and returns at once. The add-on applies settings and the camera at the
// next frame boundary on ReShade's render thread, so a whole frame always sees one settings value.
#pragma once

#include <stdint.h>

#define ENHANCEMENTS_VERSION 67

// The native tests compile this header on macOS, where there is nothing to export.
#ifdef _WIN32
#define ENHANCEMENTS_EXPORT __declspec(dllexport)
#else
#define ENHANCEMENTS_EXPORT
#endif

#ifdef __cplusplus
extern "C" {
#endif

// Debug views. Each shows one frame-map entry full screen, decoded for the eye.
enum
{
    ENHANCEMENTS_VIEW_OFF = 0,
    ENHANCEMENTS_VIEW_NORMALS,
    ENHANCEMENTS_VIEW_ALBEDO,
    ENHANCEMENTS_VIEW_SPECULAR,
    ENHANCEMENTS_VIEW_MATERIAL_ID,
    ENHANCEMENTS_VIEW_SMOOTHNESS,
    ENHANCEMENTS_VIEW_CHARACTER,
    ENHANCEMENTS_VIEW_DEPTH,
    ENHANCEMENTS_VIEW_STENCIL,
    ENHANCEMENTS_VIEW_SHADOW_MASK,
    ENHANCEMENTS_VIEW_QUARTER_SHADOW,
    ENHANCEMENTS_VIEW_AMBIENT_DIFFUSE,
    ENHANCEMENTS_VIEW_AMBIENT_SPECULAR,
    ENHANCEMENTS_VIEW_HDR_SCENE,
    ENHANCEMENTS_VIEW_BLOOM_FINAL,
    ENHANCEMENTS_VIEW_SUN_ATLAS,
    ENHANCEMENTS_VIEW_LIGHT_SHAFTS,    // not an entry: the light the light-shaft pass's mist scatters, drawn by the pass for it
    ENHANCEMENTS_VIEW_TRACE,           // not an entry: the trace pass's averages, occlusion red and sun green, blue where a pixel
                                    // has no sample yet; drawn by the pass for it
    ENHANCEMENTS_VIEW_BOUNCE,          // not an entry: the gathered bounce light, unfiltered, tone mapped; drawn by the trace pass
    ENHANCEMENTS_VIEW_SKY_VISIBILITY,  // not an entry: the share of the gather's rays that met the sky, gray, blue where a pixel has
                                    // no sample; drawn by the trace pass
    ENHANCEMENTS_VIEW_SKY_MAP,         // not an entry: the traced scene's sky map stretched over the screen, filled texels dimmed by
                                    // half; drawn by the trace pass
    ENHANCEMENTS_VIEW_COUNT,
};

// Steps of the game's frame the add-on recognizes, as bits of EnhancementsStatus.steps_*.
enum
{
    ENHANCEMENTS_STEP_GBUFFER = 1u << 0,
    ENHANCEMENTS_STEP_QUARTER_SHADOW = 1u << 1,
    ENHANCEMENTS_STEP_SHADOW_MASK = 1u << 2,
    ENHANCEMENTS_STEP_AMBIENT_PAIR = 1u << 3,
    ENHANCEMENTS_STEP_COMBINE = 1u << 4,
    ENHANCEMENTS_STEP_BLOOM = 1u << 5,
    ENHANCEMENTS_STEP_TONEMAP = 1u << 6,
    ENHANCEMENTS_STEP_FORWARD = 1u << 7,   // the first forward draw into the HDR scene, after the deferred combine draws
    ENHANCEMENTS_STEP_GBUFFER_DONE = 1u << 8,  // the first draw that samples the G-buffer's smoothness, after its last write
    ENHANCEMENTS_STEP_TONEMAP_READ = 1u << 9,  // the first draw that samples the tone map's output: before the game's UI
};

// Frame-map entries, as bits of EnhancementsStatus.entries_missing.
enum
{
    ENHANCEMENTS_ENTRY_NORMALS = 1u << 0,
    ENHANCEMENTS_ENTRY_ALBEDO = 1u << 1,
    ENHANCEMENTS_ENTRY_SPECULAR = 1u << 2,
    ENHANCEMENTS_ENTRY_MATERIAL_ID = 1u << 3,
    ENHANCEMENTS_ENTRY_SMOOTHNESS = 1u << 4,
    ENHANCEMENTS_ENTRY_CHARACTER = 1u << 5,
    ENHANCEMENTS_ENTRY_DEPTH = 1u << 6,
    ENHANCEMENTS_ENTRY_QUARTER_SHADOW = 1u << 7,
    ENHANCEMENTS_ENTRY_SHADOW_MASK = 1u << 8,
    ENHANCEMENTS_ENTRY_AMBIENT_SPECULAR = 1u << 9,
    ENHANCEMENTS_ENTRY_AMBIENT_DIFFUSE = 1u << 10,
    ENHANCEMENTS_ENTRY_HDR_SCENE = 1u << 11,
    ENHANCEMENTS_ENTRY_BLOOM = 1u << 12,
    ENHANCEMENTS_ENTRY_TONEMAP_OUT = 1u << 13,
    ENHANCEMENTS_ENTRY_BLOOM_FINAL = 1u << 14,
    ENHANCEMENTS_ENTRY_SUN_ATLAS = 1u << 15,
};

// Our passes, as bits of EnhancementsStatus.passes_*.
enum
{
    ENHANCEMENTS_PASS_AMBIENT = 1u << 0,
    ENHANCEMENTS_PASS_CONTACT_SHADOWS = 1u << 1,
    ENHANCEMENTS_PASS_ATMOSPHERE = 1u << 2,
    ENHANCEMENTS_PASS_TONEMAP = 1u << 3,
    ENHANCEMENTS_PASS_SUN_SHADOWS = 1u << 4,
    ENHANCEMENTS_PASS_WETNESS = 1u << 5,
    ENHANCEMENTS_PASS_LIGHT_SHAFTS = 1u << 6,
    ENHANCEMENTS_PASS_TRACE = 1u << 7,
    ENHANCEMENTS_PASS_DEPTH_OF_FIELD = 1u << 8,
    ENHANCEMENTS_PASS_LENS_FLARE = 1u << 9,
    ENHANCEMENTS_PASS_TRACED_LIGHTS = 1u << 10,
    ENHANCEMENTS_PASS_CHARACTER_LIGHT = 1u << 11,
    ENHANCEMENTS_PASS_CLOUDS = 1u << 12,
    ENHANCEMENTS_PASS_SKY = 1u << 13,
    ENHANCEMENTS_PASS_RAIN = 1u << 14,
    ENHANCEMENTS_PASS_TRACED_FOLIAGE = 1u << 15,
    ENHANCEMENTS_PASS_TRANSMISSION = 1u << 16,
    ENHANCEMENTS_PASS_GRASS = 1u << 17,
    ENHANCEMENTS_PASS_CLOUD_SHADOWS = 1u << 18,     // version 53
};

// The tonemap pass's curves, values of EnhancementsTonemap.curve.
enum
{
    ENHANCEMENTS_CURVE_GAME = 0,   // the game's filmic x(1.36x + 0.047) / (x(0.93x + 0.56) + 0.14)
    ENHANCEMENTS_CURVE_AGX,        // AgX, after Benjamin Wrensch's minimal fit
    ENHANCEMENTS_CURVE_NEUTRAL,    // Khronos PBR Neutral
    ENHANCEMENTS_CURVE_COUNT,
};

// What the accumulator does with the HDR scene at the bloom step, values of EnhancementsAccumulate.mode.
enum
{
    ENHANCEMENTS_ACCUMULATE_OFF = 0,   // nothing; the sum is kept
    ENHANCEMENTS_ACCUMULATE_ADD,       // adds each marked frame's HDR scene into the sum
    ENHANCEMENTS_ACCUMULATE_PRESENT,   // writes the sum's average over the HDR scene every frame
    ENHANCEMENTS_ACCUMULATE_SHUTTER,   // a video's shutter: adds each marked frame into the sum like ADD, and on a frame whose
                                       // lens sample presents, writes the sum's average over the HDR scene and empties the sum
                                       // for the next video frame; with window above 1, the average of that many video
                                       // frames' sums. Version 64 added it.
    ENHANCEMENTS_ACCUMULATE_COUNT,
};

enum
{
    ENHANCEMENTS_ERROR_NONE = 0,
    ENHANCEMENTS_ERROR_NOT_D3D11,  // the game's device is not D3D11; the add-on never arms
    ENHANCEMENTS_ERROR_SHADER,     // a shader or state object of ours failed to create; the add-on never arms
    ENHANCEMENTS_ERROR_TEXTURE,    // a texture of ours failed to create last frame; the pass or view that needed it skipped
    ENHANCEMENTS_ERROR_STATE,      // the game's render target, depth or pixel shader differed after we restored state;
                                // the add-on disarmed until it reloads, and ReShade.log says which binding moved
};

// The ambient pass replaces the game's diffuse irradiance on world pixels (stencil & 0x84 == 0x80) before the combine
// pass reads it. Characters and the sky keep the game's value. contact_shadows follows it in EnhancementsSettings, so this
// block keeps its size.
typedef struct EnhancementsAmbient
{
    uint32_t enabled;           // default 0
    float level;                // multiplies the game's irradiance; default 0.6, clamped to 0..4
    float ao_strength;          // 0 no ambient occlusion, 1 full; default 0.5
    float ao_radius;            // in world units (meters), default 1, clamped to 0.05..10
    float foliage_ao_strength;  // multiplies ao_strength on grass, vegetation and foliage (stencil 129, 136, 137),
                                // whose alpha-tested depth makes noisy occlusion; default 0.5, clamped to 0..1
} EnhancementsAmbient;

// Screen-space contact shadows: each world pixel looks toward the sun through the depth buffer for length meters, and a
// surface in the way lowers the sun's visibility in the game's shadow mask before the combine pass reads it. They add
// the small shadows the game's shadow map is too coarse for, such as a character's feet on the ground. Never brightens.
// Grass (stencil 129) casts onto the ground under it but not onto grass, vegetation or foliage, whose dense blades would
// shadow each other into speckle. In a traced shot they run after the trace and lower its sun visibility, since its scene
// leaves grass out.
// atmosphere follows it in EnhancementsSettings, so this block keeps its size.
typedef struct EnhancementsContactShadows
{
    uint32_t enabled;           // default 0
    float length;               // how far each pixel looks toward the sun, in meters; default 0.6, clamped to 0.05..5
    float strength;             // 0 no contact shadows, 1 full; default 1, clamped to 0..1
    float thickness;            // how deep a surface in the depth buffer is taken to be, in meters, so a ray passing
                                // behind a thin pole is not shadowed; default 0.25, clamped to 0.01..2
    float foliage_strength;     // multiplies strength on grass, vegetation and foliage (stencil 129, 136, 137), whose
                                // dense alpha-tested blades shadow each other into speckle; default 0, clamped to 0..1
} EnhancementsContactShadows;

// Aerial perspective: haze between the camera and each pixel dims the HDR scene and scatters sky and sun light into the
// view, before the game's bloom and tone map read it. The haze thins with height above the camera, and the sun's part
// gathers around the sun. The sky (depth 0) keeps the game's color. Light comes from EnhancementsCamera's sun and sky colors.
// tonemap follows it in EnhancementsSettings, so this block keeps its size.
typedef struct EnhancementsAtmosphere
{
    uint32_t enabled;           // default 0
    float density;              // extinction per meter at the camera's height; default 0.000325, which hazes a pixel 500 m
                                // away level with the camera by 15%; clamped to 0..0.01
    float height_falloff;       // per meter: the haze thins by e every 1 / height_falloff meters above the camera and
                                // thickens as fast below it; default 0.02, clamped to 0..1
    float sun_scatter;          // multiplies the sun light scattered toward the camera; default 1, clamped to 0..10
    float anisotropy;           // Henyey-Greenstein g: 0 scatters sun light evenly, toward 1 into a glow around the sun;
                                // default 0.7, clamped to -0.95..0.95
} EnhancementsAtmosphere;

// Our tone map in place of the game's: the add-on skips the game's tone map draw and draws into its output instead,
// from the HDR scene, the game's final bloom, and the game's exposure, bloom intensity, color matrix and display gamma,
// read each frame from the skipped draw's constants. With the defaults it reproduces the game's image.
// sun_shadows follows it in EnhancementsSettings, so this block keeps its size.
typedef struct EnhancementsTonemap
{
    uint32_t enabled;           // default 0
    float exposure_ev;          // stops added to the game's exposure; default 0, clamped to -10..10
    uint32_t curve;             // ENHANCEMENTS_CURVE_*; unknown values read as the game's, the default
    float bloom_strength;       // multiplies the game's bloom intensity; default 1, clamped to 0..4
    float saturation;           // 0 gray, 1 unchanged; default 1, clamped to 0..2
    float contrast;             // a power around middle gray (0.18) before the curve; default 1, clamped to 0.5..2
} EnhancementsTonemap;

// Soft sun shadows from the game's own shadow atlas and cascades: on world pixels, the sun's visibility in the shadow
// mask is drawn again with a penumbra that widens with the distance between the shadow and what casts it, and replaces
// the game's, before the combine pass reads it. Characters, the sky, and pixels past the game's cascades or shadow
// distance keep the game's value.
// wetness follows it in EnhancementsSettings, so this block keeps its size.
typedef struct EnhancementsSunShadows
{
    uint32_t enabled;           // default 0
    float light_size;           // the penumbra's width per meter between caster and shadow: 0.0093 is the real sun's; default
                                // 0.03, so a branch 10 m up casts a shadow with a 0.3 m soft edge; clamped to 0..0.2
    float min_penumbra;         // the soft edge's least width in meters, at the caster; default 0.02, clamped to 0..0.5
    float strength;             // 0 no sun shadow, 1 full; default 1, clamped to 0..1
} EnhancementsSunShadows;

// Wet surfaces: on world pixels, after the game's last G-buffer write and before anything reads it, the G-buffer's albedo
// darkens, its smoothness rises and its specular color moves toward water's, more on surfaces that face up, and puddles
// form on flat ground. The game's reflections, sun light and ambient light then all see the wet surface.
// light_shafts follows it in EnhancementsSettings, so this block keeps its size.
typedef struct EnhancementsWetness
{
    uint32_t enabled;           // default 0
    float wetness;              // 0 (the default) follows the weather, which EnhancementsCamera.sky_color[3] carries; above 0
                                // it replaces the weather's: 1 is soaked; clamped to 0..1
    float darkening;            // how much a soaked surface's albedo darkens; default 0.35, clamped to 0..1
    float puddles;              // how much of the flat ground puddles cover when soaked, from none at 0 to all of it at 1;
                                // default 0.3, clamped to 0..1
} EnhancementsWetness;

// Light shafts: sun light scattered toward the camera by a ground mist, bright where the game's sun shadow atlas says the
// sun reaches the mist and dark where trunks, crowns or anything else that casts the game's sun shadows blocks it, on
// screen or off. At the bloom step, after the atmosphere pass, each pixel's view ray is marched through the mist up to
// the pixel or distance, and the HDR scene dims behind the mist and takes its light, before the game's bloom and tone map
// read it. The mist thins with height above the camera and thickens below it, and its patches stay put in the world. Light
// comes from EnhancementsCamera's sun and sky colors and sun direction; the atlas is copied whenever this pass is on.
// trace follows it in EnhancementsSettings, so this block keeps its size.
typedef struct EnhancementsLightShafts
{
    uint32_t enabled;           // default 0
    float strength;             // multiplies the sun light the mist scatters; default 3, clamped to 0..10
    float density;              // the mist's extinction per meter at the camera's height; default 0.006, which hides 26% of a
                                // pixel 50 m away level with the camera; clamped to 0..0.2
    float height;               // meters: the mist thins by e every height meters above the camera and thickens as fast
                                // below it, to at most 20 times; default 5, clamped to 0.5..500
    float anisotropy;           // Henyey-Greenstein g: 0 scatters sun light evenly, toward 1 into shafts that shine when
                                // the camera looks toward the sun; default 0.6, clamped to -0.95..0.95
    float distance;             // meters of mist along each pixel's ray, up to the pixel, and all of it for the sky;
                                // default 150, clamped to 5..900
    float patchiness;           // 0 an even mist, 1 banks and clear holes; default 1, clamped to 0..1
    float patch_size;           // meters across a patch; default 6, clamped to 0.5..100
    float ambient;              // multiplies the sky light the mist scatters, which keeps mist in shadow from going black;
                                // default 0.3, clamped to 0..4
    uint32_t steps;             // samples along each ray; default 48, clamped to 8..128
} EnhancementsLightShafts;

// What the trace pass writes into the frame, as bits of EnhancementsTrace.outputs.
enum
{
    ENHANCEMENTS_TRACE_AO = 1u << 0,   // traced ambient occlusion into the diffuse irradiance
    ENHANCEMENTS_TRACE_SUN = 1u << 1,  // traced sun visibility into the shadow mask
};

// What casts in the traced scene besides the world, as bits of EnhancementsTrace.casters. Bit 1 is kept for grass, which
// the traced scene leaves out.
enum
{
    ENHANCEMENTS_TRACE_CAST_CHARACTERS = 1u << 0,  // characters (stencil 133 and 165), whose own pixels keep the game's values
    ENHANCEMENTS_TRACE_CAST_ALPHA_CARDS = 1u << 2, // vegetation and foliage (136 and 137)
    ENHANCEMENTS_TRACE_CAST_WHOLE_CARDS = 1u << 3, // alpha-tested casters cast their whole triangles: the alpha tests off, as before
                                                // T1b, for comparison
};

// How the gathered light meets the game's sky light, values of EnhancementsGather.sky. With vis the share of a pixel's gather
// rays that met the sky, occ its traced occlusion within trace.ao_distance, B the light its rays met on surfaces and K
// the sky they met, the irradiance on world pixels becomes:
enum
{
    ENHANCEMENTS_GATHER_SKY_OCCLUSION = 0, // level x game x lerp(1, occ, trace.ao_strength) + strength x B: T1's occlusion with the
                                        // bounce on top, as screen-space GI does it
    ENHANCEMENTS_GATHER_SKY_VISIBILITY,    // level x game x lerp(1, vis, trace.ao_strength) + strength x B: each direction counts once
    ENHANCEMENTS_GATHER_SKY_WEIGHTED,      // as VISIBILITY, with vis weighted by how bright the sky it met is against the sky map's mean
    ENHANCEMENTS_GATHER_SKY_MAP,           // level x K + strength x B: the sky map replaces the game's irradiance
    ENHANCEMENTS_GATHER_SKY_COUNT,
};

// How a traced shot's bounce lights the surfaces its rays meet, values of EnhancementsShot.method.
enum
{
    ENHANCEMENTS_BOUNCE_HYBRID = 0,    // from the game's own pictures of them, where a face shows them, its ambient taken off
    ENHANCEMENTS_BOUNCE_PHYSICAL,      // a path tracer's: their albedo times the sun, the sky, the game's lamps and the light the next
                                       // ray brings; the pictures only for light sources, where they show more than that could
    ENHANCEMENTS_BOUNCE_COUNT,
};

// What of the traced scene's light came from the game and not from a fallback, as bits of EnhancementsStatus.trace_light.
enum
{
    ENHANCEMENTS_TRACE_LIGHT_ALBEDO = 1u << 0,     // a face's G-buffer gave triangles their albedo
    ENHANCEMENTS_TRACE_LIGHT_SKY = 1u << 1,        // the faces' sky made the sky map
    ENHANCEMENTS_TRACE_LIGHT_SUN = 1u << 2,        // the sun's color and shading direction are the game's combine constants
    ENHANCEMENTS_TRACE_LIGHT_AMBIENT = 1u << 3,    // the ambient light at a hit is a fit of the game's irradiance
    ENHANCEMENTS_TRACE_LIGHT_FACES = 1u << 4,      // a face's lit picture lights the gather's hits it shows
};

// The traced scene's state, values of EnhancementsStatus.trace_state.
enum
{
    ENHANCEMENTS_TRACE_STATE_NONE = 0,     // no traced scene
    ENHANCEMENTS_TRACE_STATE_BUILDING,     // an ENHANCEMENTS_SCENE_TRACE capture runs, or its BVH is being built
    ENHANCEMENTS_TRACE_STATE_UPLOADING,    // its buffers are being filled, a part each present
    ENHANCEMENTS_TRACE_STATE_READY,        // the trace pass can trace it
    ENHANCEMENTS_TRACE_STATE_STALE,        // the world moved under it: a world shift, or rays from the camera no longer meet the
                                        // depth buffer; the raster passes run, until another capture or a release
    ENHANCEMENTS_TRACE_STATE_FAILED,       // it could not be built, uploaded or traced; ReShade.log says why
};

// Why the trace's samples last started again, values of EnhancementsStatus.trace_restart_reason: the first of these that
// held on that frame. While one keeps holding, trace_restarts rises and trace_samples stays 0.
enum
{
    ENHANCEMENTS_TRACE_RESTART_NONE = 0,       // they have not started yet
    ENHANCEMENTS_TRACE_RESTART_SCENE,          // a new scene: its first samples
    ENHANCEMENTS_TRACE_RESTART_RENDER_SIZE,
    ENHANCEMENTS_TRACE_RESTART_SETTINGS,       // trace.ao_distance, sun_size or casters, gather.enabled or gather.hit_ambient
    ENHANCEMENTS_TRACE_RESTART_CAMERA,         // the pushed camera's view or projection
    ENHANCEMENTS_TRACE_RESTART_SUN_DIRECTION,  // the direction toward the sun, the game's shadows' or its shading's
    ENHANCEMENTS_TRACE_RESTART_LIGHT,          // the sun's color
    ENHANCEMENTS_TRACE_RESTART_COUNT,
};

// The trace pass: ambient occlusion and sun shadows traced against the scene an ENHANCEMENTS_SCENE_TRACE capture built, at the
// combine step before the game's combine pass reads them. Once every world pixel has a sample, it writes the traced sun
// visibility into the shadow mask and multiplies the diffuse irradiance by ambient.level and the traced occlusion, on world
// pixels, and sun_shadows, contact_shadows and ambient do not run (only those whose output it writes). Each frame it adds
// one sample per pixel to as many 64x64 tiles as budget_ms allows, until every pixel has its samples; a moved camera, a new
// render size, sun or scene, or a change to ao_distance, sun_size or casters starts the samples again.
// The last block of EnhancementsSettings, so a field added here goes at the end and size keeps older callers working.
typedef struct EnhancementsTrace
{
    uint32_t enabled;           // default 0
    uint32_t outputs;           // ENHANCEMENTS_TRACE_AO | ENHANCEMENTS_TRACE_SUN; 0 reads as both
    uint32_t casters;           // ENHANCEMENTS_TRACE_CAST_*; unknown bits are dropped. A caller without this block gets
                                // CHARACTERS | ALPHA_CARDS
    float ao_distance;          // meters an occlusion ray looks; a hit at distance t occludes 1 - (t / ao_distance)^2;
                                // default 2, clamped to 0.1..20
    float ao_strength;          // 0 no traced occlusion, 1 full; default 1, clamped to 0..1
    float sun_size;             // the sun's angular diameter in radians, which is the penumbra's width per meter between
                                // caster and shadow: 0.0093, the real sun's, by default; clamped to 0..0.2
    float sun_strength;         // 0 no traced sun shadow, 1 full; default 1, clamped to 0..1
    uint32_t ao_samples;        // occlusion rays per pixel, then it stops; default 64, clamped to 1..4096
    uint32_t sun_samples;       // sun rays per pixel; default 32, clamped to 1..4096
    float budget_ms;            // GPU time per frame for tracing, measured with timestamp queries; default 100, clamped to
                                // 2..200. Frames are that much longer until every pixel has its samples
} EnhancementsTrace;

// One bounce of diffuse light: each world pixel gathers the light of the surfaces and the sky its hemisphere sees, by rays
// to any distance, and from each hit that faces the sun one more ray toward it. Needs trace.enabled and a scene captured
// with ENHANCEMENTS_SCENE_LIGHT; over a scene without, the trace pass runs as without this block. While on, the gather's rays
// give the occlusion too, and trace.ao_samples is unused. depth_of_field follows it in EnhancementsSettings, so this block
// keeps its size.
typedef struct EnhancementsGather
{
    uint32_t enabled;           // default 0
    uint32_t samples;           // gather samples a pixel, then it stops; default 64, clamped to 1..4096
    uint32_t sky;               // ENHANCEMENTS_GATHER_SKY_*; default VISIBILITY; unknown values read as the default
    uint32_t filter;            // 0 none, 1 one edge-aware 5x5 pass of the far light, 2 two, 3 three, each twice as wide, and the light fitted to the surfaces' normals; default 2, clamped to 0..3
    float strength;             // multiplies the bounce; default 1, clamped to 0..4
    float hit_ambient;          // the share of the game's ambient light a hit surface gets; default 0.5, clamped to 0..1
} EnhancementsGather;

// Where the depth of field blurs the picture, values of EnhancementsDepthOfField.place.
enum
{
    ENHANCEMENTS_DOF_PLACE_SCENE = 0,  // in the HDR scene at the bloom step, before the game's bloom and tone map and ReShade's effects
    ENHANCEMENTS_DOF_PLACE_DISPLAY,    // on the back buffer ReShade's effects draw into, decoded to linear light: right after the last
                                    // enabled technique that reads the depth buffer, or before the first when none does, or at
                                    // present when ReShade drew no effects the frame before; from the frame's own depth at the bloom
                                    // step, where only the autofocus runs. While the accumulator adds, it does not blur at all. So
                                    // effects such as RTGI see the sharp frame, and a screenshot ReShade saves after its effects
                                    // has the blur. It blurs whatever the game drew over the scene too, its HUD among it
    ENHANCEMENTS_DOF_PLACE_COUNT,
};

// Depth of field from the depth buffer in one frame: at the bloom step, after the light shafts, each point of the HDR
// scene spreads into its circle of confusion, shaped like the aperture, with spherical aberration's light across it,
// before the game's bloom and tone map read the scene, so highlights become bright discs. The focal length comes from the
// pushed camera's projection and sensor_height_mm, so it follows the field of view. The last block of EnhancementsSettings.
typedef struct EnhancementsDepthOfField
{
    uint32_t enabled;           // default 0
    float f_number;             // default 2.8, clamped to 1..22
    float sensor_height_mm;     // default 24, full frame; clamped to 4..20000. N times taller blurs as a 1:N miniature of the
                                // scene would through the same lens: the focal length grows with it, and the whole optics with
                                // it, which images as every distance divided by N does
    float focus_distance;       // meters along the view axis, which the focus eases to as to the autofocus's; 0 (the default)
                                // focuses on focus_point; clamped to 0..10000
    float focus_point[2];       // the autofocus's point, 0 to 1 from the top left; default the center
    float focus_seconds;        // the focus's ease: the seconds it takes to cover 99% of the way; 0 jumps; default 2, clamped to 0..10
    float max_blur;             // the largest CoC radius as a share of the render height, which bounds the cost; default 0.03,
                                // clamped to 0.002..0.1
    uint32_t blades;            // 0 (the default) round, else 5 to 16; 1 to 4 read as 5
    float blade_roundness;      // 0 straight blades to 1 round; default 0.5
    float blade_rotation;       // degrees; default 0, a corner straight up; clamped to -360..360
    float spherical_aberration; // -1 to 1: above 0 discs behind focus have a bright rim and those in front a soft center (soap
                                // bubble), below 0 the reverse; default 0.6
    float cat_eye;              // 0 to 1: mechanical vignetting cuts discs toward the corners into cat's eyes; default 0
    float swirl;                // 0 to 1: discs squeezed along the line from the center toward the corners; default 0
    float anamorphic;           // the aperture's width over its height is 1 / anamorphic; default 1, clamped to 0.5..2
    float chromatic;            // axial chromatic aberration, 1 a typical achromat's: green fringes behind focus and purple in
                                // front; above 1 exaggerates it; default 0, clamped to 0..5
    uint32_t samples;           // gather samples a pixel on a spiral, rounded to 4k (k + 1) + 1; default 49, clamped to 9..1089
    float highlight_threshold;  // highlights start at this many times the frame's mean luminance (at least 0.25); default 2,
                                // clamped to 1..16
    float highlight_gain;       // how readily a small light that stands out of everything around it grows into a bright disc,
                                // as a real lamp's would; 0 keeps every light as bright as the game drew it; default 2, clamped
                                // to 0..8. Needs scatter
    uint32_t scatter;           // 1: highlights above the threshold that stand out of their surroundings, glints and small
                                // lamps, are drawn as sprites of their disc instead of gathered, so their edges stay smooth and
                                // their rims and colors show; 0 (the default) gathers them with the rest
    float bokeh_contrast;       // how much what stands out of its own surroundings, a grass tip or a leaf's glint, outweighs
                                // them behind focus, so it blurs into a disc as a real lens's would; each place keeps its
                                // light. 0 keeps every source's own light; default 0, clamped to 0..2
    uint32_t place;             // ENHANCEMENTS_DOF_PLACE_*; unknown values read as SCENE, the default
    float eye_distance;         // meters along the view axis to where the caller reckons the surface of an eye under focus_point,
                                // its iris, lies; while above 0 and focus_distance is 0, the autofocus takes the eye's own
                                // surface: the depths of a window eye_size wide around the point that lie from 2.5 cm in front
                                // of that distance to 1.5 cm behind it, the one with a quarter of them nearer; with none there,
                                // the distance itself. 0 (the default) takes the nearest depth around the point; clamped to 0..10000
    float eye_size;             // the window's width in meters at eye_distance; default 0.015, clamped to 0.005..0.1
} EnhancementsDepthOfField;

// Where the lens flare is drawn, values of EnhancementsLensFlare.place.
enum
{
    ENHANCEMENTS_FLARE_PLACE_SCENE = 0,    // on the tone map's output before the game's first draw that reads it, so the game's HUD and
                                        // the mod's own UI, drawn later, stay clear of it; ReShade's effects then see it
    ENHANCEMENTS_FLARE_PLACE_DISPLAY,      // on the back buffer after ReShade's effects and the depth of field's display place, so no
                                        // effect blurs or relights it; it covers whatever the game drew over the scene too
    ENHANCEMENTS_FLARE_PLACE_COUNT,
};

// Where the lens flare's source lies, values of EnhancementsLensFlare.source.
enum
{
    ENHANCEMENTS_FLARE_SOURCE_SUN = 0,     // the sun, from EnhancementsCamera's direction, dimmed where anything blocks it
    ENHANCEMENTS_FLARE_SOURCE_MANUAL,      // a light at position, always unblocked
    ENHANCEMENTS_FLARE_SOURCE_COUNT,
};

// A vintage lens's flare over the finished picture: thin orange-red arcs near the source, soft ghost discs with a bright
// spot on the line from the source through the picture's center, thin streaks along that line, and a warm glare toward
// the source, drawn where place says; when the scene place's step does not come, on the back buffer as in the display place. The sun's flare dims as the sun is hidden: on the picture,
// by the depth buffer around the sun; off it, by the game's sun shadow atlas at the camera. The last block of
// EnhancementsSettings.
typedef struct EnhancementsLensFlare
{
    uint32_t enabled;           // default 0
    uint32_t source;            // ENHANCEMENTS_FLARE_SOURCE_*; unknown values read as SUN, the default
    float position[2];          // the manual source, 0 to 1 from the top left of the picture, and beyond it to -2 and 3; default
                                // 0.8, 0.12
    float strength;             // multiplies the whole flare; default 1, clamped to 0..4
    float arcs;                 // each part's light, clamped to 0..4: arcs, ghosts and streaks default to 1, glare to 0.5
    float ghosts;
    float streaks;
    float glare;
    float size;                 // scales every part; default 1, clamped to 0.25..4
    float warmth;               // 0 cool, 0.5 (the default) the lens's own orange, 1 deeper orange
    float chromatic;            // the red fringe outside each arc and ghost; default 1, clamped to 0..4
    float visibility_seconds;   // how long the flare takes to follow the sun's visibility, 99% of the way; default 0.15,
                                // clamped to 0..5
    float filled_arcs;          // the light of the filled discs with a thick rim, some cut into a D; default 0.5, clamped to 0..4
    uint32_t place;             // ENHANCEMENTS_FLARE_PLACE_*; unknown values read as SCENE, the default
    float rainbow;              // the light of a rainbow band across each arc, violet inside to red outside; default 1, clamped
                                // to 0..4
    float texture;              // how textured the flare is, as a real lens's dust, scratches and coatings make it: striations and
                                // uneven light along the arcs, dust in the ghosts, rays in the glare; 0 smooth, default 1, clamped
                                // to 0..2
} EnhancementsLensFlare;

// The ambient pass's color, a block of its own because EnhancementsAmbient keeps its size: a gray of the same luminance
// in place of the game's irradiance color, which takes the sky's color cast out of the shade and keeps its light.
typedef struct EnhancementsAmbientColor
{
    float neutral;              // 0 (the default) keeps the game's color, 1 is gray; clamped to 0..1
} EnhancementsAmbientColor;

// The tonemap pass's shadows and highlights, a block of its own because EnhancementsTonemap keeps its size: before the
// curve, each pixel's stops move with its luminance, the shadows' fully at 4 stops below middle gray (0.18) and the
// highlights' fully at 4 above, fading to nothing at middle gray, so the midtones keep their exposure.
typedef struct EnhancementsTones
{
    float shadows;              // 1 brightens the shadows by 2 stops, -1 darkens them by 2; default 0, clamped to -1..1
    float highlights;           // the same for the highlights; default 0, clamped to -1..1
} EnhancementsTones;

// Lens softness: every pixel spread a little, the in-focus ones too, as a real lens and sensor never draw an edge on one
// pixel. It runs at the depth of field's place, first in its chain, so the depth of field blurs the softened scene, and
// alone while the depth of field is off. With the depth of field on, apertures past f/8 add their diffraction to it.
// Version 20 added it.
typedef struct EnhancementsLensSoftness
{
    float radius;               // the spread, a Gaussian's sigma in pixels of a picture 2160 pixels tall, scaled to the render
                                // height; 0 (the default) is off; clamped to 0..4
} EnhancementsLensSoftness;

// The diffusion filter on the lens, values of EnhancementsLensGlare.diffusion: a Black Pro-Mist of a grade, which spreads
// its share of the light into a tight glow with a faint tail.
enum
{
    ENHANCEMENTS_DIFFUSION_NONE = 0,
    ENHANCEMENTS_DIFFUSION_BLACK_MIST_EIGHTH,  // 1/8: 5% of the light
    ENHANCEMENTS_DIFFUSION_BLACK_MIST_QUARTER, // 1/4: 10%
    ENHANCEMENTS_DIFFUSION_BLACK_MIST_HALF,    // 1/2: 20%
    ENHANCEMENTS_DIFFUSION_COUNT,
};

// Lens glare and a diffusion filter: a share of every pixel's light spread far around it, as the scattering in every real
// lens puts a faint wide halo around a bright light and a diffusion filter a tighter, brighter glow. It spreads the HDR
// scene before the tone curve, so only light far brighter than white glows visibly, the sun and its glints, and white sand
// does not. It runs at the depth of field's place, last in its chain, and alone while the depth of field is off. The
// glare and the filter add. Version 65 added it.
typedef struct EnhancementsLensGlare
{
    float strength;             // the lens's glare: 1 spreads 2% of the light, as a clean modern lens; 2, 4%, as an older or
                                // hazier one; 0 (the default) is off; clamped to 0..2
    uint32_t diffusion;         // ENHANCEMENTS_DIFFUSION_*; unknown values read as NONE, the default
} EnhancementsLensGlare;

// Physical water's sparkles: the sun's and the moon's glints drawn as single bright points, where facets of the ripples
// mirror the light, or as their mean, a smooth sheen of the same light. Version 66 added it.
typedef struct EnhancementsWaterSparkles
{
    uint32_t smooth;            // 0 (the default) sparkles, 1 the smooth sheen
} EnhancementsWaterSparkles;

// The tonemap pass's auto exposure, a block of its own because EnhancementsTonemap keeps its size: the HDR scene is metered
// each frame by the mean of its log2 luminance, the sky left out, and the exposure moves toward the one that brings that mean
// to middle gray (0.18) by strength's share of the way, at most 2 stops down and 3 up from the game's, then exposure_ev on
// top. It eases there over about a second, and at once when the pass did not run the frame before. A DNG the pass's frame
// develops takes the same exposure. Version 29 added it.
typedef struct EnhancementsAutoExposure
{
    float strength;             // 0 (the default) keeps the game's exposure, 1 meters all the way; clamped to 0..1
} EnhancementsAutoExposure;

// The physical sky: a model of Earth's atmosphere lit by the sun and the moon of EnhancementsSetCelestial (core/sky.h)
// draws the sky, the sun's disc, the moon and the stars over the sky's pixels (depth 0) before the clouds, and its light
// replaces the game's sky light. Traced shots trace its sky map in place of the one the scene's faces gave, with the
// gather's sky mode ENHANCEMENTS_GATHER_SKY_MAP. The ambient pass keeps the game's irradiance's luminance with the model's
// color for the pixel's normal, the haze and the light shafts' mist take the model's horizon color at the luminance of the
// pushed sky color, and the clouds take the model's sunlight and moonlight at their height and its sky light. Version 30
// added it, version 32 the drawn sky.
typedef struct EnhancementsSky
{
    uint32_t physical;          // default 0, the game's sky light
    float haze;                 // the aerosols' optical depth straight up: 0.1 (the default) a clear day; clamped to 0..0.5
} EnhancementsSky;

// Aerial perspective under the physical sky: each scene pixel fades with its distance into the air's own light along its
// direction, the light the drawn sky has there, through the air's extinction from the viewer's height, so the horizon
// meets the sky. Genshin's world is smaller than the real one, so distance multiplies the scene's meters for the air.
// Version 34 added it.
typedef struct EnhancementsAerial
{
    float distance;             // 0 (the default) no aerial perspective, 1 real distances; clamped to 0..100
} EnhancementsAerial;

// Physical water: the game's rivers, lakes and sea drawn with a pixel shader of ours in place of its own, from the same
// geometry: the bed seen through the water's depth, fading into the water's own color, and the physical sky, the sun's
// and the moon's glints and the scene in front of the water mirrored on small waves, more at grazing angles. It runs only
// with the physical sky. Version 36 added it.
typedef struct EnhancementsWater
{
    uint32_t enabled;           // default 0
    float clarity;              // meters the eye sees into the water before its own color takes over; default 6, clamped to 0.5..20
    float waves;                // the waves' height, 1 the default, 0 a still mirror; clamped to 0..3
    float size;                 // the waves' length, 1 the default; clamped to 0.25..4. Version 37 added it.
} EnhancementsWater;

// The stylized sunset under the physical sky: light the air reddened turns toward pink, by how much its blue fell behind
// its red, so the low sun, the sky around it, the clouds, the haze and the land it lights turn pink and the sky above
// lavender, while the day's white sun keeps its color. Version 38 added it.
typedef struct EnhancementsSunset
{
    float strength;             // 0 (the default) the real atmosphere, 1 the most; clamped to 0..1
} EnhancementsSunset;

// The volume clouds' type, values of EnhancementsClouds.type: how dense a cloud is up its layer, how much the fine noise
// erodes it there, and how far it spreads at the top. Version 51 made the shape field the type; its old values 0 (heaps),
// 1 and 2 (sheet) read as the types they drew most like.
enum
{
    ENHANCEMENTS_CLOUD_TYPE_CUMULUS = 0,       // heaps with flat bases and billowing tops
    ENHANCEMENTS_CLOUD_TYPE_STRATOCUMULUS,     // low rolls and lumps packed into a layer
    ENHANCEMENTS_CLOUD_TYPE_STRATUS,           // a flat, smooth sheet
    ENHANCEMENTS_CLOUD_TYPE_CUMULONIMBUS,      // towers through the whole layer that spread into an anvil at the top
    ENHANCEMENTS_CLOUD_TYPE_TOWERING,          // towering cumulus (congestus): tall towers of round billows, solid inside; version 52
    // The RDR2 style (Bauer, SIGGRAPH 2019): each shaped by an evolving weather map and a height profile. The probe only, until
    // the style picker.
    ENHANCEMENTS_CLOUD_TYPE_RDR_CUMULUS,       // heaps on flat bases with rounded tops, small ones scattered between
    ENHANCEMENTS_CLOUD_TYPE_RDR_STRATOCUMULUS, // low rolls drawn out along the wind
    ENHANCEMENTS_CLOUD_TYPE_RDR_STRATUS,       // a dark overcast deck, open in gaps
    ENHANCEMENTS_CLOUD_TYPE_RDR_CUMULONIMBUS,  // lone storm towers on a wide shelf, spreading at the top
    ENHANCEMENTS_CLOUD_TYPE_RDR_ALTOCUMULUS,   // fields of small puffs, high and thin
    ENHANCEMENTS_CLOUD_TYPE_COUNT,
};

// Clouds: a layer of our own over the sky's pixels (depth 0), marched through a slab between two world heights and lit
// by the main light and the sky color. The caller hides the game's own clouds. Version 31 added it.
typedef struct EnhancementsClouds
{
    uint32_t enabled;           // default 0
    float coverage;             // share of the sky the layer covers, 0 to 1 (default 0.5)
    float base;                 // world height of the layer's base in meters (default 2500)
    float thickness;            // meters (default 400)
    float size;                 // meters across one cloud cell (default 380)
    float stretch;              // the cells' length along the wind over their width, 1 to 6 (default 1.5)
    float density;              // extinction per meter inside a cloud (default 0.06)
    float detail;               // how much the fine noise erodes the edges, 0 to 3, past 1 deeper (default 0.8)
    float wind_speed;           // meters per second (default 8)
    float wind_direction;       // degrees from world +x toward +z (default 30)
    float sun;                  // multiplies the main light on the clouds (default 1)
    float ambient;              // multiplies the sky light on the clouds (default 1)
    uint32_t steps;             // march samples per ray, 8 to 64 (default 16)
    uint32_t type;              // ENHANCEMENTS_CLOUD_TYPE_*; unknown values read as CUMULUS, the default. The painted
                                // patterns take no type.
} EnhancementsClouds;

// Where the clouds' cover comes from, values of EnhancementsCloudPattern.pattern: our noise, or a painted cloud texture of
// Azurite Weathers II (data/SOURCES.txt). A texture's alpha is the cover: the weather map of HEAPS, and where STREAKS and
// SHEET are; its painted gray is how thick a SHEET is. Coverage grows or thins the painted cover, as painted at 0.5.
enum
{
    ENHANCEMENTS_CLOUD_PATTERN_NOISE = 0,  // our noise, the default
    ENHANCEMENTS_CLOUD_PATTERN_HEAPS,      // skyrimcloudslower01: heaps with blue between them
    ENHANCEMENTS_CLOUD_PATTERN_BROKEN,     // skyrimcloudslower02: a layer broken by blue gaps
    ENHANCEMENTS_CLOUD_PATTERN_OVERCAST,   // skyrimclouds01: an overcast, thicker in darker patches
    ENHANCEMENTS_CLOUD_PATTERN_PUFFS,      // skyrimcloudsupper04: small puffs in rows
    ENHANCEMENTS_CLOUD_PATTERN_PATCHES,    // skyrimcloudsupper02: small patches and wisps
    ENHANCEMENTS_CLOUD_PATTERN_STREAKS,    // skyrimcloudsupper01: feathery cirrus streaks along the wind
    ENHANCEMENTS_CLOUD_PATTERN_COUNT,
};

// The clouds' pattern. Version 39 added it.
typedef struct EnhancementsCloudPattern
{
    uint32_t pattern;           // ENHANCEMENTS_CLOUD_PATTERN_*; unknown values read as NOISE
} EnhancementsCloudPattern;

// Rain: streaks of falling drops in layers around the camera, slanted by the clouds' wind, falling on the game's clock and
// lit by the sky's light, over the scene after the mist, with splashes on the ground and a thunderstorm's lightning.
// Version 40 added it, version 41 lightning.
typedef struct EnhancementsRain
{
    float amount;               // the share of the layers' cells that hold a drop: 0 (the default) none, 1 a downpour
    float lightning;            // 0 (the default) none, 1 a strike about every 7 seconds; clamped
} EnhancementsRain;

// The mist's banks: the atmosphere pass's haze, near the camera, thick in patches and thin between them, drifting with the
// clouds' wind; on average as dense as the haze without them. Version 42 added it.
typedef struct EnhancementsMist
{
    float patchiness;           // 0 (the default) an even haze, 1 banks with clear air between them; clamped
    float size;                 // meters across a bank; 0 or less the default, 40; clamped to 5 to 500
} EnhancementsMist;

// The scene's light: a lift of the tone-mapped picture, each channel x to x g / (1 + (g - 1) x) with g = 2 ^ exposure_ev,
// which keeps black and white, for a weather the game lights darker than it should look. A lift of the HDR scene would not
// hold: the game's eye adaptation meters it and takes it back. Version 43 added it.
// Light through leaves: the sun's light that grass and leaves let through, added to them in the finished picture,
// strongest where a leaf stands between the camera and the sun and none where the game's shadow map shades it. Version 44
// added it.
typedef struct EnhancementsTransmission
{
    float strength;             // 0 (the default) none, 1 a leaf's own share, up to 2; clamped
} EnhancementsTransmission;

// Grass depth: dense grass's self-shade in the finished picture. Root shade darkens each blade toward its foot by its
// height over the lowest grass or ground right around it, as blades shade each other's lower parts. Version 47 added it.
// Layers draws the game's grass up to twice more, each layer's blades a few decimeters off, turned and smaller, for denser
// grass. Version 48 added it.
typedef struct EnhancementsGrass
{
    float root_shade;           // 0 (the default) none, to 1; clamped
    float layers;               // 0 (the default) none, to 2 more layers; rounded and clamped
    // Port: 0 (the default) the game draws its grass; 1 the game's own grass mesh drawn copies times at each of its blades,
    // each copy turned, moved and smaller; 2 the grass port's clump (ReShade's Enhancements\grass-port\meadow.gpm and
    // meadow.dds) in its place, copies times. Version 49 added them.
    float port;
    float copies;               // 1 to 8; rounded and clamped, 1 by default
    float height;               // the port's clump's height, times; 0.5 to 3, 1 by default
} EnhancementsGrass;

// Leaf shading: the game's vegetation lighting lights almost every leaf of a bush or tree at one level whatever it faces,
// so they look flat and bright. Shading blends that toward a light by the leaf's facing, and dims the warm rim. Traced
// shots and live tracing keep the game's. Version 50 added it.
typedef struct EnhancementsLeaves
{
    float shading;              // 0 (the default) the game's, to 1; clamped
} EnhancementsLeaves;

// How Leaf shading colors the relit leaves: brightness and saturation as changes from 0 (the default), the leaves as the
// pass colors them, a darker, less saturated green the more saturated a leaf is. Brightness -0.75 is a quarter as bright,
// 4 five times, as bright as the game's leaf lighting gets; saturation -1 gray, 1 twice. Version 61 added it.
typedef struct EnhancementsLeafLook
{
    float brightness;           // clamped to -0.75 to 4
    float saturation;           // clamped to -1 to 1
} EnhancementsLeafLook;

// The drawn sky's light under an overcast: the clouds and the weather mist in front of them lit sky_ev stops brighter, by
// the share of the sky the clouds close (nothing at 60% coverage and below, all of it at 100%), while the world keeps its
// light. Our rain deck showed a quarter as bright as the light it sent onto the ground, where in a rainy-day photo the
// sky is some ten times as bright as wet road. Version 62 added it.
typedef struct EnhancementsOvercastLight
{
    float sky_ev;               // 0 (the default) as lit; clamped to 0 to 4
} EnhancementsOvercastLight;

typedef struct EnhancementsSceneLight
{
    float exposure_ev;          // 0 (the default) as the game lights it; clamped to -3 to 3
} EnhancementsSceneLight;

// One volume cloud layer, as EnhancementsClouds shapes the main one.
typedef struct EnhancementsCloudLayer
{
    float coverage;
    float base;
    float thickness;
    float size;
    float stretch;
    float density;
    float detail;
    uint32_t type;              // ENHANCEMENTS_CLOUD_TYPE_*
} EnhancementsCloudLayer;

// A layered sky: over the main layer (EnhancementsClouds, with its pattern noise) a middle volume layer and the painted
// cirrus far above, drawn behind both. Version 53 added it.
typedef struct EnhancementsCloudLayers
{
    uint32_t middle;            // 1: the middle layer is there; 0 (the default) none
    EnhancementsCloudLayer middle_layer;
    float cirrus;               // the painted cirrus's coverage, 0 (the default, none) to 1; clamped
} EnhancementsCloudLayers;

// The whole desired state. A later version appends one block per pass; size tells the add-on which fields the caller
// knows, and fields past it keep their defaults.
typedef struct EnhancementsSettings
{
    uint32_t size;      // sizeof(EnhancementsSettings) as the caller compiled it
    uint32_t enabled;   // the master switch: while 0 the add-on does nothing but one atomic check per event
    uint32_t view;      // ENHANCEMENTS_VIEW_*; unknown values read as off
    uint32_t flip;      // 1 (the default): game targets are stored upside down. Debug views and the ambient pass's
                        // view-space reconstruction both read it, so an upright debug view proves the passes right too
    EnhancementsAmbient ambient;
    EnhancementsContactShadows contact_shadows;
    EnhancementsAtmosphere atmosphere;
    EnhancementsTonemap tonemap;
    EnhancementsSunShadows sun_shadows;
    EnhancementsWetness wetness;
    EnhancementsLightShafts light_shafts;
    EnhancementsTrace trace;
    EnhancementsGather gather;
    EnhancementsDepthOfField depth_of_field;
    EnhancementsLensFlare lens_flare;
    EnhancementsAmbientColor ambient_color;
    EnhancementsTones tones;
    EnhancementsLensSoftness lens_softness;
    EnhancementsAutoExposure auto_exposure;
    EnhancementsSky sky;
    EnhancementsClouds clouds;
    EnhancementsAerial aerial;
    EnhancementsWater water;
    EnhancementsSunset sunset;
    EnhancementsCloudPattern cloud_pattern;
    EnhancementsRain rain;
    EnhancementsMist mist;
    EnhancementsSceneLight scene_light;
    EnhancementsTransmission transmission;
    EnhancementsGrass grass;
    EnhancementsLeaves leaves;
    EnhancementsCloudLayers cloud_layers;
    EnhancementsLeafLook leaf_look;
    EnhancementsOvercastLight overcast_light;
    EnhancementsLensGlare lens_glare;
    EnhancementsWaterSparkles water_sparkles;
} EnhancementsSettings;

// Lens-sampled depth of field: over several frames, the caller moves the camera to points of a virtual aperture and
// shears its projection so the focus plane stays put, and marks one frame of each point in the camera's lens_sample.
// The accumulator adds the HDR scene of each marked frame into a 32-bit float sum at the bloom step, after our passes
// and before the game's bloom and tone map, and then writes the sum's average over the HDR scene while the caller takes
// its screenshot, so bloom and the tone map run on the blurred image.
// Separate from EnhancementsSettings so a screenshot can accumulate without knowing the passes another caller set.
typedef struct EnhancementsAccumulate
{
    uint32_t size;              // sizeof(EnhancementsAccumulate) as the caller compiled it
    uint32_t mode;              // ENHANCEMENTS_ACCUMULATE_*; unknown values read as off
    uint32_t generation;        // the sum belongs to one generation: a new value, or a new render size, empties it at the
                                // next bloom step
    float cat_eye;              // optical vignetting: at each pixel, only lens points within 1 of a center that moves out
                                // to cat_eye at the picture's corners count, so bokeh turns to cat's eyes toward the edges
                                // and swirls; 0 (the default) is round everywhere, 0.3 to 0.6 is Helios-like; clamped to 0..1
    float cat_eye_falloff;      // the width of the cut's soft edge in aperture radii; default 0.1, clamped to 0.01..1
    float gain;                 // multiplies the sum's average where present mode writes it and where a DNG develops it,
                                // as a long exposure's ISO brightens it; 0, negative or not finite reads as the default 1,
                                // the rest clamp to 1/64..64. Version 21 added it.
    float chromatic[2];         // axial chromatic aberration of lens samples: red's and blue's pictures lie this many render
                                // pixels per unit of the lens sample further along it than green's, so each sample's red and
                                // blue are read there; 0 (the default) reads them under green; clamped to -256..256
    float swirl;                // swirl of lens samples: at each pixel, the lens points are stretched along the line from the
                                // picture's center, more toward its corners, and only those still within 1 count, as the
                                // depth of field's swirl squeezes a disc; 0 (the default) to 1. Version 55 added these.
    float lift;                 // the highlight lift of lens samples: before each sample's gap fill and the sum, its
                                // out-of-focus light is multiplied by how far it stands above its own surroundings, so a
                                // lantern or a gold ornament keeps its disc as a brighter real one would, and what is in focus
                                // stays as it was; the strength, 0 (the default) off to 8, the gain at most 1 + 2 strength
    float lift_threshold;       // how far above the brightest of its surroundings light starts to lift, as 1 + (threshold -
                                // 1) / 4 times it; default 2, clamped to 1..16. Version 59 added these.
    float lift_coc[2];          // the lens's CoC radius in render pixels per diopter, the aperture radius times the focal length
                                // in render pixels, and the focus's diopters, 1 / its meters: the lift fades in with the CoC
                                // they give each pixel's depth. Version 60 added it.
    float window;               // SHUTTER only: how many video frames each presented frame averages, the shutter time
                                // times the frame rate, so motion leaves trails past 1; a fraction weighs the oldest frame
                                // by it. Default 1, clamped to 1..64. Version 64 added it.
} EnhancementsAccumulate;

// A traced shot: while active, every frame runs the trace pass with the gather on over whatever settings are applied,
// also while their master switch is off, when nothing else of them runs. Separate from EnhancementsSettings for the reason
// EnhancementsAccumulate is: a screenshot must not overwrite what another caller applied.
typedef struct EnhancementsShot
{
    uint32_t size;              // sizeof(EnhancementsShot) as the caller compiled it
    uint32_t active;            // default 0
    uint32_t samples;           // gather.samples for the shot; 0 keeps the applied one; clamped to 1..4096
    float budget_ms;            // trace.budget_ms for the shot; 0 keeps the applied one; clamped to 2..2000, past the applied
                                // one's 200: a paused shot has no use for the frames, and every frame also costs the game's
                                // own, which at 4K on the Deck took most of a shot at 100
    float strength;             // gather.strength for the shot, which up to 1 scales the bounce and above it brightens what the
                                // traced surfaces reflect, up to an albedo of 0.9; not finite keeps the applied one; clamped to 0..4. A caller
                                // without it keeps the applied one. Version 22 added it.
    uint32_t outputs;           // trace.outputs for the shot: ENHANCEMENTS_TRACE_AO alone keeps the game's sun shadows; 0, and
                                // a caller without it, keep the applied ones. Version 23 added it.
    uint32_t reflections;       // 1: the shot traces its reflections in place of the game's probes; 0, and a caller without it,
                                // keep the game's. Version 26 added this and the two below.
    float gloss;                // how much smoother surfaces are than the game stores them: roughness times 1 - gloss; clamped to 0..1
    float reflected_light;      // how much brighter light sources are in reflections; clamped to 1..32
    uint32_t bounces;           // how many surfaces the gather's light may bounce between; clamped to 1..15; 0, and a caller
                                // without it, 1. Version 27 added it.
    uint32_t live;              // 1: the camera may move while it traces, and each move carries the samples over to the new view
                                // where it still shows the same surfaces instead of starting them again; reflections, which
                                // depend on the view, stay off, and characters, which move once the game runs, cast nothing.
                                // 0, and a caller without it, start again. Version 45 added it.
    uint32_t anchor;            // 1 with live: the samples the shot has when it rises become the anchor, and every move after
                                // takes its samples from the anchor's view, not the last one, so a lens-sampled shot's views
                                // reuse the lighting converged at the aperture's center without resampling it each move;
                                // reflections and characters' shadows stay as they were and carry over too. Version 56 added it.
    uint32_t method;            // ENHANCEMENTS_BOUNCE_*; unknown values, and a caller without it, HYBRID. The PHYSICAL bounce's
                                // strength multiplies the bounce. Version 63 added it.
    uint32_t materials;         // 1: the traced light's and reflections' hits take the albedo, normal, F0 and smoothness of the
                                // scene capture's face that shows them, where one does, in place of their triangle's one color;
                                // a scene captured without every face's G-buffer keeps the triangles'. 0, and a caller without
                                // it, keep the triangles'. Version 67 added it.
} EnhancementsShot;

// A light a traced shot traces: one of CameraTools' own, which the caller switches off in the game while the shot traces. The
// gather's hits that no face shows take its light behind a shadow ray, and the bloom step adds its light to the picture's
// world pixels behind traced shadows. Genshin lights a surface with a Unity Light as albedo x (color x intensity)^2.2 x
// max(n.l, 0) / (1 + 25 x^2) x saturate(5 (1 - x)), x the distance over the range, and for a spot a linear ramp in the
// cosine from the outer cone to the inner (measured on the Deck: the falloff within 1.4%, the power and the cone within
// 0.5%). Version 24 added it.
#define ENHANCEMENTS_MAX_SHOT_LIGHTS 4
#define ENHANCEMENTS_SHOT_LIGHT_SHADOWS 1u  // in reserved[0]: the game draws this light with shadows
typedef struct EnhancementsShotLight
{
    float position[3];          // in the world, the frame the camera's matrices use
    float range;                // meters; one not finite or at most 0 is left out
    float color[3];             // the light's color times its intensity, as a Unity Light holds them; negative or not finite reads as 0
    float cos_outer;            // a spot's cos(spot angle / 2); below -1 for a point light
    float direction[3];         // a spot's forward
    float cos_inner;            // a spot's cos(inner angle / 2), at least cos_outer
    uint32_t reserved[4];
} EnhancementsShotLight;

// Studio lighting for characters: while enabled, a pass at the bloom step keeps game_light of the game's light on every
// character pixel (stencil bit 0x04) and adds the lights' own, read from the G-buffer's normals and albedo: a toon step
// or a soft falloff across the normal behind a screen-space shadow, and a rim where a light stands behind the surface.
// The face (G-buffer material ids 22 and 21) shades as a rounded head around head. It runs whether or not the settings'
// master switch is on, like a traced shot; with it off, no other pass runs. Version 28 added it.
#define ENHANCEMENTS_MAX_CHARACTER_LIGHTS 4
enum
{
    ENHANCEMENTS_CHARACTER_SHADING_TOON = 0,   // the game's half-Lambert step: lit from n.l 0.1 to 0.3
    ENHANCEMENTS_CHARACTER_SHADING_SOFT,       // ((n.l + 0.2) / 1.2)^1.5, a lamp's gradual falloff
    ENHANCEMENTS_CHARACTER_SHADING_COUNT,
};
typedef struct EnhancementsCharacterLights
{
    uint32_t size;              // sizeof(EnhancementsCharacterLights) as the caller compiled it
    uint32_t enabled;
    uint32_t shading;           // ENHANCEMENTS_CHARACTER_SHADING_*; unknown values read as toon
    float game_light;           // the share of the game's light kept on characters; default 0.1, clamped to 0..1
    float rim;                  // the rim's strength; default 1.5, clamped to 0..3
    float head[3];              // the center of the active character's head in the world
    uint32_t head_known;        // 0: no head, and the face shades from its stored normals
    uint32_t count;             // lights, the first ENHANCEMENTS_MAX_CHARACTER_LIGHTS of them
    EnhancementsShotLight lights[ENHANCEMENTS_MAX_CHARACTER_LIGHTS];
    // The world's light on characters: while world is not 0, every character pixel's color is first scaled, channel by
    // channel, by (v world_sun + world_sky) / world_game, v the sun's visibility at the pixel from the game's sun shadow
    // atlas, looked up past the character's own body. game_light and the lights then apply to the scaled color. All three
    // are in the game's light units: world_game the game's whole light on a character in the open facing the sun (its
    // direct light, its ambient and its lamps), world_sun the direct light of our sun or moon, world_sky everything else.
    // Version 46 added it.
    uint32_t world;
    float world_sun[3];
    float world_sky[3];
    float world_game[3];
} EnhancementsCharacterLights;

// The directions a scene capture turns the camera to: world-axis cube faces in D3D cube-map order, each with its own up
// (+X, -X, +Z and -Z keep +Y up; +Y has -Z up and -Y has +Z up), at a 90-degree vertical field of view, and the view as
// the camera already is. Values of EnhancementsStatus.scene_face, and bits 1 << face of EnhancementsSceneRequest.faces.
enum
{
    ENHANCEMENTS_FACE_POS_X = 0,
    ENHANCEMENTS_FACE_NEG_X,
    ENHANCEMENTS_FACE_POS_Y,
    ENHANCEMENTS_FACE_NEG_Y,
    ENHANCEMENTS_FACE_POS_Z,
    ENHANCEMENTS_FACE_NEG_Z,
    ENHANCEMENTS_FACE_VIEW,
    ENHANCEMENTS_FACE_COUNT,
};
#define ENHANCEMENTS_FACE_NONE 0xFFFFFFFFu

// What a scene capture writes and keeps besides each face's OBJ, as bits of EnhancementsSceneRequest.flags.
enum
{
    ENHANCEMENTS_SCENE_RAW = 1u << 0,          // also face-N.so: the stream output's clip-space positions as captured
    ENHANCEMENTS_SCENE_PLY = 1u << 1,          // a binary PLY per face instead of the OBJ
    ENHANCEMENTS_SCENE_TRACE = 1u << 2,        // keep the faces' triangles, deduplicate them, build their BVH and upload it for the
                                            // trace pass, and write them as trace-scene.bin. With faces 0, capture nothing and
                                            // trace the 3-triangle self-test scene around the camera instead
    ENHANCEMENTS_SCENE_NO_MESHES = 1u << 3,    // write no OBJ or PLY; the TSVs, pictures and depth still
    ENHANCEMENTS_SCENE_GBUFFER = 1u << 4,      // the view face also writes its normals and stencil, and the game's shadow mask and
                                            // diffuse irradiance as the combine step found them, before any pass of ours
    ENHANCEMENTS_SCENE_RELEASE = 1u << 5,      // capture nothing, stop a scene capture that runs and free the traced scene; faces and
                                            // the other flags are ignored
    ENHANCEMENTS_SCENE_LIGHT = 1u << 6,        // with TRACE: each face also copies its G-buffer albedo, stencil and HDR scene, and the
                                            // traced scene gets its triangles' albedo, a sky map, the game's ambient light and
                                            // sun, for EnhancementsGather; with GBUFFER, each face writes those copies too
    ENHANCEMENTS_SCENE_NO_FILES = 1u << 7,     // write only the folder's tables: no pictures, depth, meshes, trace-scene.bin or the
                                            // light's files, for a shot that only traces, so its capture does not wait on the disk
};

// A scene capture: the geometry of every G-buffer draw, replayed with stream output, in world space, from each face.
typedef struct EnhancementsSceneRequest
{
    uint32_t size;              // sizeof(EnhancementsSceneRequest) as the caller compiled it
    uint32_t faces;             // bits 1 << ENHANCEMENTS_FACE_*; 0 reads as all seven (0x7F)
    uint32_t settle;            // presents each turned face is held before its frame is captured; 0 reads as 45, clamped
                                // to 2..600. The view face waits 2.
    uint32_t flags;             // ENHANCEMENTS_SCENE_*
    uint32_t max_triangles;     // per face; whole draws past it are left out of the file and counted; 0 reads as 5400000
} EnhancementsSceneRequest;

#define ENHANCEMENTS_COMPARE_MAX 16

// One settings variant of a comparison capture.
typedef struct EnhancementsVariant
{
    char name[32];                  // UTF-8, ended by a NUL or by the array; names the variant's PNG. Bytes other than
                                    // A-Z, a-z, 0-9, '.', '_' and '-' become '-'.
    EnhancementsSettings settings;     // size as for EnhancementsApply
} EnhancementsVariant;

// Unity's main camera for the frame being drawn, as Unity lays out Matrix4x4 in memory (column-major).
// view_to_clip is GL.GetGPUProjectionMatrix(projectionMatrix, false): D3D clip space with reversed Z, not flipped,
// because EnhancementsSettings.flip owns the vertical orientation.
typedef struct EnhancementsCamera
{
    float world_to_view[16];
    float view_to_clip[16];
    float sun_direction[4];     // xyz: the direction toward the sun in world space, such as minus the sun light's
                                // forward; any length. Zero or non-finite means no sun: contact shadows add nothing.
                                // w: the seconds this frame stands for, while a video renders frame by frame, which the
                                // passes that move over time step by in place of the time between presents; 0 for those.
                                // Version 64 added it.
    float sun_color[4];         // rgb: the sun light's color in linear RGB times its intensity; w: the sunlight the game
                                // shades with over the physical sky's sun that CameraTools drives the sun light at, 1 when
                                // it does not drive it (its Sunlight row's Bright gives about 2 by day); 0 is taken as 1,
                                // and more than 16 as 16
    float sky_color[4];         // rgb: the sky's ambient light in linear RGB; w: the weather's wetness, 0 dry to 1 soaked,
                                // clamped to 0..1, which the wetness pass follows while EnhancementsWetness.wetness is 0
    float lens_sample[4];       // xy: the point in the unit aperture disk the camera was moved to, x right and y up, clamped
                                // to -1..1; z: the sample's index, a whole number; w: 1 on the one frame of the sample the
                                // accumulator adds, 2 when the shutter also presents on it, else 0. All zero when no depth of
                                // field is being sampled.
    float sky_sun[4];           // xyz: the direction toward the sun disc the sky draws, which Genshin places apart from the sun
                                // light that casts the shadows; any length, and zero or non-finite means the sky draws it along
                                // sun_direction. Only the lens flare follows it. w is unused. Version 17 added it, so a binding
                                // of an earlier version must not call EnhancementsSetCamera.
} EnhancementsCamera;

// Where the DNG EnhancementsDevelopDng last accepted is, as EnhancementsStatus.dng_state. Version 18 added it.
enum
{
    ENHANCEMENTS_DNG_NONE = 0,          // none asked for since the add-on loaded
    ENHANCEMENTS_DNG_DEVELOPING,        // waiting for the next tone map draw, which develops it, and for its read back
    ENHANCEMENTS_DNG_READY,             // its image is held for EnhancementsWriteDng
    ENHANCEMENTS_DNG_WRITING,           // the add-on's worker thread writes the file
    ENHANCEMENTS_DNG_WRITTEN,
    ENHANCEMENTS_DNG_FAILED,            // dng_failure says why
};

// Why that DNG failed, as EnhancementsStatus.dng_failure. Version 18 added it.
enum
{
    ENHANCEMENTS_DNG_FAILED_NONE = 0,
    ENHANCEMENTS_DNG_FAILED_NO_TONEMAP,     // no tone map draw developed it within 300 presents
    ENHANCEMENTS_DNG_FAILED_DEVELOP,        // the tone map draw had no HDR scene, or a texture of ours failed
    ENHANCEMENTS_DNG_FAILED_READBACK,       // its image could not be read back from the GPU
    ENHANCEMENTS_DNG_FAILED_WRITE,          // the file could not be written; ReShade.log names it
    ENHANCEMENTS_DNG_FAILED_DROPPED,        // no write asked for it within 1800 presents of it being ready, so its image was freed
};

typedef struct EnhancementsStatus
{
    uint32_t size;              // set by the caller; the add-on writes at most this many bytes
    uint32_t armed;             // 1 while the add-on follows the game's frame: settings.enabled, an accumulation or a depth
                                // read reached the render thread, and no error disarmed it
    uint64_t frames;            // presents since the add-on loaded
    uint64_t settings_applied;  // the generation EnhancementsApply returned for the settings the last frame used
    uint32_t render_width;      // main depth size of the last frame, 0 when no G-buffer was found
    uint32_t render_height;
    uint32_t steps_found;       // ENHANCEMENTS_STEP_* matched last frame; a step whose passes ran at a later step's moment
                                // because it did not match is not in it
    uint32_t steps_wanted;      // steps the enabled passes and the view need
    uint32_t passes_ran;        // ENHANCEMENTS_PASS_*
    uint32_t passes_skipped;    // wanted, but an entry, the camera or a texture of ours was missing at their step
    uint32_t entries_missing;   // ENHANCEMENTS_ENTRY_* a wanted pass or the view needed and did not get
    uint32_t view_shown;        // ENHANCEMENTS_VIEW_* composited for the last frame, 0 when none or its entry was missing
    uint32_t camera_age;        // frames since the last EnhancementsSetCamera, UINT32_MAX when never
    uint32_t restarts;          // G-buffer binds that restarted the last frame (another camera drew first)
    uint32_t error;             // ENHANCEMENTS_ERROR_*
    uint32_t compare_remaining; // variants of the comparison capture not yet saved, 0 when none runs
    uint32_t accum_mode;        // ENHANCEMENTS_ACCUMULATE_* the last frame ran
    uint32_t accum_samples;     // frames added into the sum since it was last emptied
    uint32_t accum_generation;  // the generation the sum belongs to, 0 before the first bloom step with an accumulation
    uint32_t scene_face;        // ENHANCEMENTS_FACE_* a scene capture wants the camera to show now; ENHANCEMENTS_FACE_NONE when none
    uint32_t scene_remaining;   // faces of the scene capture not yet written, 0 when none runs
    uint32_t scene_support;     // 0 untried, 1 stream output wrote triangles, 2 CreateGeometryShaderWithStreamOutput failed with
                                // DXGI_ERROR_INVALID_CALL, which DXVK returns without transform feedback
    uint32_t trace_state;       // ENHANCEMENTS_TRACE_STATE_* of the traced scene
    uint32_t trace_triangles;   // triangles in its BVH, 0 while there is none
    uint32_t trace_samples;     // full passes since the samples last started: samples every traced pixel has
    uint32_t trace_mrays_x100;  // the last measured rays a second, in millions times 100
    uint32_t trace_generation;  // the scene's, one more for each scene uploaded since the add-on loaded
    uint32_t trace_target;      // the samples every traced pixel gets: with the gather, the larger of its samples and the sun's
    uint32_t trace_converged;   // 1 when every traced pixel has trace_target samples and the last frame was written from them, with a
                                // traced shot's caustics all in
    uint32_t trace_error_x10000;    // the gathered light's mean relative standard error at the last full pass, times 10000
    uint32_t trace_light;       // ENHANCEMENTS_TRACE_LIGHT_* of the traced scene
    uint32_t trace_restarts;    // times the trace's samples have started since the add-on's device was made, each scene's first
                                // start among them: while it rises and trace_samples stays 0, no sample accumulates
    uint32_t trace_restart_reason;  // ENHANCEMENTS_TRACE_RESTART_* of the last of them
    uint32_t shot_active;       // 1 when the last frame ran with an EnhancementsSetShot shot's settings, so trace_converged is that
                                // shot's
    uint32_t frames_saved;      // frames EnhancementsSaveFrame has saved since the add-on loaded; the status line names the last folder
    float dof_focus_meters;     // the depth of field's focus distance, read back a few frames late; 0 before the pass ran
    float flare_visibility;     // the lens flare's source's visibility, 0 to 1, read back a few frames late; 0 before the pass ran
    uint32_t dng_id;            // the id of the DNG EnhancementsDevelopDng last accepted, 0 before the first. Version 18 added
                                // the three dng fields, the first in the status's 4 bytes of padding, which makes it 168 bytes
    uint32_t dng_state;         // ENHANCEMENTS_DNG_* of that DNG
    uint32_t dng_failure;       // ENHANCEMENTS_DNG_FAILED_* while dng_state is FAILED, else 0
    uint32_t trace_lens_index;  // the camera's lens sample index on the last frame the trace pass wrote from its samples, every
                                // pixel with one, else 0xffffffff: after an anchored shot's move, the frame of that move once
                                // the pixels the anchor did not see are traced. Version 57 added it.
    uint32_t shutter_window;    // the video frames the shutter's last presented frame averaged, the partly weighted one
                                // among them, 0 before the first; 1 when the add-on could not hold the window's frames.
                                // Version 64 added it and shutter_presents, in place of 4 bytes of padding.
    uint64_t shutter_presents;  // frames the shutter has presented since the add-on loaded, EnhancementsShutterPresents' count
} EnhancementsStatus;

ENHANCEMENTS_EXPORT uint32_t EnhancementsVersion(void);

// Copies the settings and returns their generation, which EnhancementsStatus.settings_applied reaches once a frame has used
// them. Applying the same settings twice ends in the same state. A null pointer, or a size too small to hold enabled,
// changes nothing and returns the current generation.
ENHANCEMENTS_EXPORT uint64_t EnhancementsApply(const EnhancementsSettings *settings);

ENHANCEMENTS_EXPORT void EnhancementsSetCamera(const EnhancementsCamera *camera);

// The sky's bodies for the physical sky (EnhancementsSky.physical), in the world (Unity's axes, y up): the sun the sky draws,
// the moon, and the stars' axes. The sky's brightness in the game's units hangs on the game's day light, and toward dusk on
// a provisional exposure until the night has one of its own: core/sky.h, SkyExposure. Version 32 added it.
typedef struct EnhancementsCelestial
{
    uint32_t size;              // sizeof(EnhancementsCelestial) as the caller compiled it
    uint32_t stars;             // 1 when the moon and the stars' axes are known; 0 draws the sun and the sky alone
    float toward_sun[4];        // xyz: toward the sun's center, any length; zero or not finite takes the camera's sky_sun; w unused
    float toward_moon[4];       // xyz: toward the moon's center, any length; w: its phase angle in radians, 0 full to pi new
    float moon_north[4];        // xyz: the moon's north, which turns its face; w unused
    float stars_x[4];           // xyz: the J2000 equatorial axes in the world, x toward the March equinox and z toward the
    float stars_y[4];           // north celestial pole, so a star at right ascension a and declination d lies along
    float stars_z[4];           // cos d cos a x + cos d sin a y + sin d z; w unused
    float day_light;            // the luminance the game's day sun shows on a white surface facing it; default 1.5
    float twilight_power;       // SkyExposure's night_power, past the sun at 6 degrees down; default 0.85, clamped to 0..2
    float night_stops;          // SkyExposure's; default 17, clamped to 0..30
    float days;                 // the day count the moon follows, for the log
    float ambient_scale;        // multiplies the ambient pass's level and the traced ambient's, so the game's ambient light
                                // takes the physical sky's level (EnhancementsWorldLight.sky_share over the game's own);
                                // default 1, clamped to 0..4. Version 33 added it.
    float vegetation_scale;     // the share of the game's light vegetation keeps, which the game gives it whatever the sky:
                                // the rest goes, and the game's lamps (EnhancementsSetGameLights) give back their own on it;
                                // default 1, clamped to 0..1. Version 35 added it.
    float water_seconds;        // the game's own time in seconds, which moves physical water's waves and stands still
                                // while the game is paused; default 0. Version 37 added it.
} EnhancementsCelestial;

ENHANCEMENTS_EXPORT void EnhancementsSetCelestial(const EnhancementsCelestial *celestial);

// How the physical sky lights the world, in the game's units at the drawn sky's exposure, so the world and the sky agree:
// each body's direct light on a white surface facing it, and the sky's light on a level floor over its light with the sun
// overhead at a day's exposure. Version 33 added it.
typedef struct EnhancementsWorldLight
{
    uint32_t size;              // sizeof(EnhancementsWorldLight) as the caller compiled it
    float sun[3];               // linear rgb; 0 once the planet hides the sun
    float moon[3];              // linear rgb; 0 while the moon and the stars are unknown or the moon is down
    float sky_share;
} EnhancementsWorldLight;

// The world's light for the bodies of celestial (as EnhancementsSetCelestial takes them) and the aerosols' optical depth haze
// (EnhancementsSky.haze), into out. Computed on the caller's thread: the first call for a haze builds the atmosphere's
// tables, about 50 ms, and later ones take well under a millisecond. Leaves out untouched when either pointer is null, out
// is too short, or the sun is zero.
ENHANCEMENTS_EXPORT void EnhancementsGetWorldLight(const EnhancementsCelestial *celestial, float haze, EnhancementsWorldLight *out);

// Starts a comparison capture: from the next present, the render thread runs each variant's settings in turn, lets 4
// presents settle, copies the back buffer of the next 2 before ReShade's effects, saves the second as a PNG with the
// flicker between the two, and then restores the settings from before the capture. Files go to
// <ReShade base path>\Enhancements\compare-<YYYYMMDD-HHMMSS>\. Returns 1 when accepted, 0 when a capture is still running or
// saving, or the variants are invalid: null, none, more than ENHANCEMENTS_COMPARE_MAX, an empty name, or settings too short
// to hold enabled.
ENHANCEMENTS_EXPORT uint32_t EnhancementsCompare(const EnhancementsVariant *variants, uint32_t count);

// Starts a scene capture from the next present: for each requested face, the view first, EnhancementsStatus.scene_face asks
// the caller to turn the camera there, and once a frame whose own camera shows the face has rendered, every draw of its
// G-buffer is replayed with stream output, and its triangles are written in world space with the frame's picture and
// depth to <ReShade base path>\Enhancements\scene-<YYYYMMDD-HHMMSS>\. Returns 1 when accepted, and 0 while a scene capture
// is still running or saving, or when request is null, too short to hold faces, or names no known face. It works whether
// settings.enabled is on or not. An ENHANCEMENTS_SCENE_RELEASE request is always accepted: at the next present it stops a
// capture asked for before it, whose faces written so far stay, and frees the traced scene.
ENHANCEMENTS_EXPORT uint32_t EnhancementsCaptureScene(const EnhancementsSceneRequest *request);

ENHANCEMENTS_EXPORT void EnhancementsGetStatus(EnhancementsStatus *status);

// Saves the next frame the trace pass writes into <ReShade base path>\Enhancements\trace-<YYYYMMDD-HHMMSS>\: its history,
// depth, stencil and normals, the game's shadow mask and diffuse irradiance as the pass found them, the constants it
// traced with, the shadow-mask constants and trace.tsv, which names the scene folder holding trace-scene.bin, for the
// Mac's reference tracer; the view's G-buffer albedo, its HDR scene before our passes and the irradiance the pass wrote;
// and while it gathers, the gather's sums and constants. The constants are the last ones the trace uploaded, and trace.tsv says whether the scene was
// ready or stale, and why. While the scene is stale the save takes the next frame's images and the history as it was
// when it went stale. Returns 1 when accepted, and 0 while the scene is neither ready nor stale, before a ready scene's
// first full pass, or while a save waits; a save that sees no traced frame within 300 presents is given up, which
// ReShade.log says.
ENHANCEMENTS_EXPORT uint32_t EnhancementsSaveTrace(void);

// Saves the HDR scene and the main depth of the next frame's bloom step, before any pass of ours, with the camera, into
// <ReShade base path>\Enhancements\frame-<YYYYMMDD-HHMMSS>\: hdr.r11g11b10 and depth.r32 as stored, and frame.tsv, for the
// Mac's depth of field harness. It works whether settings.enabled is on or not. Returns 1 when accepted, 0 while a save
// waits; a save that sees no bloom step within 300 presents is given up, which ReShade.log says.
ENHANCEMENTS_EXPORT uint32_t EnhancementsSaveFrame(void);

// Develops a DNG of the next frame, beside a screenshot of it: at the game's tone map draw, the linear light before the tone
// curve, as the tonemap pass draws it. The source is the HDR scene, or while the accumulator presents, its sum's own average
// at full precision; the depth of field that frame defers to the back buffer runs on it in HDR with the frame's settings and
// focus; then the game's final bloom times its bloom intensity times tonemap.bloom_strength, the game's color matrix, and
// the game's exposure times 2^tonemap.exposure_ev, both 1 while the tonemap pass does not run that frame; and the lens flare
// that frame draws, added. Nothing the game, ReShade or the depth of field's focus see changes. The image is read back
// without stalling and held for EnhancementsWriteDng; EnhancementsStatus.dng_id and dng_state follow from the next present.
// Returns 1 when accepted, which drops a held image of an earlier id, and 0 for id 0 or while another is developing or
// being written. It works whether settings.enabled is on or not. Version 18 added it.
ENHANCEMENTS_EXPORT uint32_t EnhancementsDevelopDng(uint32_t id);

// The camera a DNG says it was taken with, in its EXIF. A value of 0, or a date_time that is empty, leaves its tag out.
// Version 19 added it.
typedef struct EnhancementsDngInfo
{
    uint32_t size;              // set by the caller to sizeof(EnhancementsDngInfo)
    float focal_length_mm;      // full-frame focal length; FocalLength and FocalLengthIn35mmFilm
    float f_number;             // the depth of field's, for a DNG it blurs; FNumber
    float subject_distance_m;   // the focus distance; SubjectDistance
    char date_time[20];         // DateTimeOriginal, "YYYY:MM:DD HH:MM:SS" with its NUL
    float exposure_time_s;      // a long exposure's shutter time; ExposureTime. Version 21 added it.
    uint32_t iso;               // a long exposure's ISO; ISOSpeedRatings. Version 21 added it.
} EnhancementsDngInfo;

// Writes the DNG of id (core/dng.h says what the file holds) to path, UTF-8, on the add-on's worker thread, replacing a file
// there, with info's camera in its EXIF; info may be null, for no camera, and a size that ends before a field leaves that
// field's tag out. dng_state goes to WRITING, then WRITTEN or FAILED. Returns 1 when accepted, and 0 unless dng_state is
// READY for id, or when path is null or empty. Version 18 added it, version 19 info, and version 21 its exposure.
ENHANCEMENTS_EXPORT uint32_t EnhancementsWriteDng(uint32_t id, const char *path, const EnhancementsDngInfo *info);

// The rectangle of the back buffer, as shares of its width and height from its top left, that the depth of field and the
// lens flare drawn on the back buffer leave as it was, so CameraTools' toast drawn over the frame stays sharp whatever size
// the frame is drawn at; an empty one keeps nothing. Version 54 added it.
ENHANCEMENTS_EXPORT void EnhancementsSetKeepRect(float left, float top, float right, float bottom);

// Copies the accumulation's state; it takes effect at the next frame boundary, like EnhancementsApply. A null pointer, or a
// size too small to hold mode, changes nothing. It works whether settings.enabled is on or not.
ENHANCEMENTS_EXPORT void EnhancementsSetAccumulate(const EnhancementsAccumulate *accumulate);

// The frames the shutter has presented since the add-on loaded. It rises at the bloom step of each frame the shutter
// presents, on the render thread, so a ReShade add-on reading it at that frame's present knows whether to keep the frame.
// Version 64 added it.
ENHANCEMENTS_EXPORT uint64_t EnhancementsShutterPresents(void);

// Copies the shot's state; it takes effect at the next frame boundary, like EnhancementsApply, and EnhancementsStatus.shot_active
// follows a frame later. A null pointer, a size too small to hold active, or active 0 ends the shot, and the applied
// settings run as before. It works whether settings.enabled is on or not.
ENHANCEMENTS_EXPORT void EnhancementsSetShot(const EnhancementsShot *shot);

// Copies the lights a traced shot traces, the first ENHANCEMENTS_MAX_SHOT_LIGHTS of count; they take effect at the next
// frame boundary, and a change starts the samples again. Null or 0 traces none.
ENHANCEMENTS_EXPORT void EnhancementsSetShotLights(const EnhancementsShotLight *lights, uint32_t count);

// Copies the game's own lights near the camera, the first ENHANCEMENTS_MAX_GAME_LIGHTS of count; the next scene capture with
// light bakes them into its triangles, for the gather's hits that no face shows (core/trace.h, bake_game_lights). They are
// left on in the game. A set shadow flag gives a light shadow rays in the bake. Version 25 added it.
#define ENHANCEMENTS_MAX_GAME_LIGHTS 256
ENHANCEMENTS_EXPORT void EnhancementsSetGameLights(const EnhancementsShotLight *lights, uint32_t count);

// A call into a plug-in the add-on loaded (plugin.h), by the plug-in's name and its function's: in and out are the
// function's own. Its return value, 0 when no such plug-in or function is loaded. A plug-in's own mod uses it, so it never
// holds a pointer into a plug-in that a reload unloads.
ENHANCEMENTS_EXPORT uint32_t EnhancementsPluginCall(const char *plugin, const char *function, const void *in, uint32_t in_size, void *out, uint32_t out_size);

// Sets studio lighting and the world's light for characters (EnhancementsCharacterLights); null or disabled turns both off.
// Version 28 added it.
ENHANCEMENTS_EXPORT void EnhancementsSetCharacterLights(const EnhancementsCharacterLights *lights);

// Asks for the view-space depth in meters (the distance along the camera's forward axis) at a point on the screen, u and
// v from 0 at the top left to 1, and returns the newest answer read from a frame that began after the point was first
// asked for, or -1 while there is none, or for a point off the screen. The render thread copies the depth at the bloom
// step and reads it back without waiting, so an answer comes a few presents later: call it once a frame until it is not
// negative. Asking for another point, or not asking for 60 presents, forgets the answer.
ENHANCEMENTS_EXPORT float EnhancementsDepthAt(float u, float v);

// Writes the last frame's report as one UTF-8 line with its terminator, such as
// "1152x720 found gbuffer quarter-shadow shadow-mask ambient-pair combine bloom tonemap; ran ambient@combine; view normals"
// or "found nothing; skipped ambient: missing normals depth ambient-diffuse". The line holds no frame counter, so it
// changes only when the frame map or the passes change, and a caller can log it on change. Returns the length without
// the terminator, 0 when the buffer is too small.
ENHANCEMENTS_EXPORT uint32_t EnhancementsDescribe(char *text, uint32_t size);

// CameraToolsEnhancements.addon64 is a stub that runs the add-on proper, CameraToolsEnhancementsImpl.dll beside it, and
// forwards every export above to it. These two are the stub's own. EnhancementsReload asks for the add-on to be loaded
// again from that file at the next present, so a rebuilt add-on runs without a game restart, and returns 1. The new copy
// knows nothing the old one was told: a caller sends everything again once EnhancementsLoads, which counts the loads
// since the game started, rises.
ENHANCEMENTS_EXPORT uint32_t EnhancementsReload(void);
ENHANCEMENTS_EXPORT uint32_t EnhancementsLoads(void);

#ifdef __cplusplus
}
#endif
