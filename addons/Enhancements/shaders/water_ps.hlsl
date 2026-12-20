// Physical water, drawn in place of the game's water pixel shaders with their geometry, so only the water's light is
// ours, added to the target as the change it makes to the opaque scene: the bed, dimmed by the water's depth and filled
// with the water's own color as Clarity sets it,
// and, by Fresnel's law, what the surface mirrors on small waves: the scene in front of it where the frame shows it,
// else the physical sky and the clouds in it, and the sun's and the moon's glints. The frame lights the bed as if no
// water lay over it, so the bed's light is put back as the water passes it on: the light's share focused by the surface
// into caustics (caustics.hlsli) and absorbed on the way down, and the sky's share absorbed too; a traced shot's shadows on the bed
// already follow the light bent through the surface. The glints and the light in the water's own color take the shadow at the
// surface. In a traced shot the sky's light in the water's own color takes the share of the sky the bed under the pixel
// sees, so water under a deck or a bridge darkens with it instead of glowing as open water. A traced shot traces the
// mirrored ray (reflect.hlsli), blurred by the ripples too small to draw, and shows the mean of what it meets and the sky;
// without one, where the frame does not show what the surface mirrors, the sky darkened by that share. Everything is in the physical sky's units, so the water darkens with the night as
// the sky does.
#include "sun.hlsli"
#include "sky.hlsli"
#include "sky_octahedron.hlsli"
#include "sky_camera.hlsli"
#include "water_surface.hlsli"
#include "caustics.hlsli"
#include "refract_common.hlsli"
#include "water_fresnel.hlsli"

Texture2D<float> game_depth : register(t0);         // the game's own copy of the opaque scene's depth, which its water reads
Texture2D<float3> scene : register(t16);            // the HDR scene as the first water draw found it
Texture2D<float4> view_sun_rayleigh : register(t17);
Texture2D<float4> view_sun_mie : register(t18);
Texture2D<float4> view_moon_rayleigh : register(t19);
Texture2D<float4> view_moon_mie : register(t20);
Texture2D<float4> view_rest : register(t21);
Texture2D<float4> cloud_sky : register(t22);        // cloud_sky_ps.hlsl's: the clouds' light and opacity by direction
Texture2D<float2> shadow_mask : register(t23);      // the game's shadow mask as the first water draw found it: .x the light
Texture2D<float> traced_sky : register(t24);        // apply_trace_ps.hlsl's share of the sky each pixel sees, in a traced shot
Texture2D<float2> caustics_seen : register(t25);    // caustic_resolve_ps.hlsl's light by bed pixel, a traced shot's
Texture2D<float4> bed_albedo : register(t26);       // the game's albedo as the first water draw found it, as stored
Texture2D<float3> bed_irradiance : register(t27);   // the game's diffuse irradiance as the first water draw found it
StructuredBuffer<float4> mirror_sums : register(t28); // the reflection kernel's reflect_sum, water_mirror_traced set
StructuredBuffer<float4> refract_sums : register(t34); // the refraction kernel's refract_sum (refract_cs.hlsl), with them
Texture2D<uint2> scene_stencil : register(t29);     // the game's stencil as the first water draw found it, in .g
SamplerState linear_wrap : register(s3);
Texture2D<float2> cloud_shadow : register(t33);  // cloud_shadows_ps.hlsl's map, where water_cloud_map.z is not 0
Texture2D<float> atlas : register(t5);              // mirror of the game's sun atlas, copied at its shadow-mask draw
SamplerComparisonState lit_compare : register(s2);  // bilinear, GREATER_EQUAL: lit where the receiver is at least as
                                                    // near the sun as what the atlas holds

static const uint kReflectSteps = 48;

float3 air_light(float3 view)
{
    float2 uv = sky_view_uv(view);
    float cs = dot(view, sky_toward_sun), cm = dot(view, sky_toward_moon);
    return view_rest.SampleLevel(linear_wrap, uv, 0).rgb
        + view_sun_rayleigh.SampleLevel(linear_wrap, uv, 0).rgb * sky_rayleigh_phase(cs) + view_sun_mie.SampleLevel(linear_wrap, uv, 0).rgb * sky_mie_phase(cs)
        + view_moon_rayleigh.SampleLevel(linear_wrap, uv, 0).rgb * sky_rayleigh_phase(cm) + view_moon_mie.SampleLevel(linear_wrap, uv, 0).rgb * sky_mie_phase(cm);
}

// The side of the smallest cells the sparkles are scattered over, in meters.
static const float kGlintCell = 0.01;
// The most sparkles a cell holds one by one; a cell holds an eighth of that on average where its side is the footprint's
// length, and up to four times that in the larger cells the levels round up to.
static const uint kGlintMost = 16;
// The octaves of brightness between the brightest sparkles and the faintest. A sparkle is the sun's disc mirrored by a
// curved facet, as bright as the sun and as large as the facet's radii of curvature make it, so its light goes as one
// over its Gaussian curvature. Facets of a curvature near none are rarest, so sparkles twice as bright are half as many
// and each octave of brightness carries the same light, a Pareto law of index 1: a few bright sparkles stand out of
// many faint ones however many a pixel holds.
static const float kGlintOctaves = 8;
// How often a facet's tilt toward a light changes, a second: the sparkles twinkle as the ripples run.
static const float kGlintTwinkle = 6;

uint glint_hash(int2 cell, uint level, uint salt)
{
    uint h = uint(cell.x) * 0x8DA6B343u ^ uint(cell.y) * 0xD8163841u ^ level * 0xCB1AB31Fu ^ salt;
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    return h ^ (h >> 16);
}

float unit_of(uint h) { return (float(h & 0xFFFFFFu) + 0.5) / 16777216.0; }

// A Poisson count of mean m from two uniforms: by its sum up to a mean of six, past it by the normal it nears.
float poisson_of(float m, float u, float w)
{
    if (m > 6)
        return max(round(m + sqrt(m) * sqrt(-2 * log(u)) * cos(6.2831853 * w)), 0);
    float p = exp(-m), cdf = p, k = 0;
    [loop] for (uint i = 0; i < 3 * kGlintMost && u > cdf; i++)
    {
        k += 1;
        p *= m / k;
        cdf += p;
    }
    return k;
}

// The sparkles of one cell of sides cell along x and z at level, mean of them on average, that lie in the pixel: the cell o from cell c,
// where the pixel lies at inside, in cells. Each is a point at its own place in the cell, and lights the one pixel whose
// patch of the surface holds it: to_pixel takes meters on the surface to the pixel's steps, and the patch is the half
// step around the pixel either way. An ellipse of the pixel's area around it lit a sparkle in two pixels where the
// ellipses overlap and in none where they leave a gap, so as a lens sample moved the pixels over the waves, a sparkle
// came and went. Each has its own brightness, as facets curve more or less: by kGlintOctaves' law over octaves octaves
// from 1, divided by its mean so the sparkles average 1. A cell draws again kGlintTwinkle times a second at its own moments.
float glint_cell(float2 inside, int2 c, int2 o, float2 cell, uint level, float mean, float octaves, float2x2 to_pixel, uint salt)
{
    float faint = exp2(-octaves), average = octaves > 1e-3 ? octaves * 0.6931472 / (1 - faint) : 1;
    c += o;
    uint h = glint_hash(c, level, salt);
    uint slot = uint(floor(water_time * kGlintTwinkle + unit_of(h)));
    uint seed = glint_hash(c, level ^ (slot << 8), salt ^ 0x68E31DA4u);
    float count = min(poisson_of(mean, unit_of(seed), unit_of(glint_hash(c, level, seed))), float(kGlintMost)), lit = 0;
    [loop] for (uint i = 0; i < uint(count); i++)
    {
        uint r = glint_hash(c, level ^ (slot << 8) ^ ((i + 1) << 24), salt);
        // Measured from the pixel within the cell: the cell's world corner less the pixel's world place cancelled two
        // large numbers, and no sparkle ever landed in a footprint, so the glint was its mean everywhere.
        float2 at = (float2(o) + float2(unit_of(r), unit_of(glint_hash(int2(r, i), 1u, salt))) - inside) * cell;
        float2 e = mul(to_pixel, at);
        if (all(abs(e) <= 0.5))
            lit += 1 / ((1 - unit_of(glint_hash(int2(r, i), 2u, salt)) * (1 - faint)) * average);
    }
    return lit;
}

// The mean glint of a light of irradiance light off waves of normal n and slope variance hidden (see glint), and the
// density of its sparkles on a square meter, D (n.h)^4 curved.
float glint_lobe(float3 n, float3 v, float3 l, float3 light, float hidden, float curved, out float3 mean_glint)
{
    float nv = max(dot(n, v), 0.05);
    float3 h = normalize(l + v);
    float a2 = 1e-4 + hidden, nh = max(dot(n, h), 1e-3), nh2 = nh * nh;
    float d = exp(-(1 - nh2) / (nh2 * a2)) / (kSkyPi * a2 * nh2 * nh2);
    mean_glint = light * d * water_fresnel_of(dot(v, h)) / (4 * nv);
    return d * nh2 * nh2 * curved;
}

// The share of the glint's octaves drawn as points where the sparkles have density on a square meter, and how many of
// them a square meter holds. The brightest octaves are drawn as points, as many as an eighth of kGlintMost in a square
// as wide as the footprint is long (budget); the fainter ones, too many to draw, are their mean. Averaging every sparkle
// where a pixel held more than eight drew a smooth white sheen over near water, where real glitter keeps its brightest
// points. The budget follows the footprint, not the cell, so the share of points does not jump where the cells change level.
float2 glint_drawn(float density, float budget, out float octaves)
{
    float brightest = max(density, 1e-20) / (exp2(kGlintOctaves) - 1);
    octaves = min(log2(0.125 * float(kGlintMost) / (brightest * budget * budget) + 1), kGlintOctaves);
    return float2(octaves / kGlintOctaves, brightest * (exp2(octaves) - 1));
}

// A light's glint off the waves: Beckmann's Gaussian slopes of the variance hidden, the ripples too small to draw, and
// Fresnel at the half vector, as the many ripples under a pixel give it on average: E D F / (4 n.v) for a light of
// irradiance E across its way. GGX's long tail lit points on water whose slopes never reach the light, and an n.l too
// many dimmed the glitter 0.6 stops under a sun 41 degrees up (2026-12-09, against the real waves' slopes). Where few of them mirror the light
// it sparkles, as real water glitters where the mean drew a dull sheen. Each sparkle is a specular point, where a
// ripple's slope is the one that mirrors the light's disc into the eye: by Longuet-Higgins their number on a square
// meter is the density of that slope, D (n.h)^4, times the ripples' curvature, curved its variance. A made-up
// facet of a centimeter and a half left some 26 sparkles a square meter where real water shows tens of thousands. They
// are scattered as points over cells in a Poisson count on the surface the pixel sees (xz), and the pixel shows those in
// its own patch of it, the half steps dx and dy around it, at the mean's radiance over the sparkles a pixel holds on
// average, so their mean is the glint's: a sparkle lights a single pixel as a point does. The cells' sides are the
// smallest of kGlintCell times a power of two no narrower than the patch along x and along z, each its own, and the
// pixel looks in the four of them it can reach.
float3 glint(float3 n, float3 v, float3 l, float3 light, float hidden, float curved, float2 xz, float2 dx, float2 dy,
    float pixel_m, float stretch, uint salt)
{
    // The sparkles are drawn wherever the light is up, whatever the pixel's own slope: a pixel on the back of a wave,
    // turned from a low sun, or one too far from the light's lobe to sparkle, dropped the sparkles of its cells, which
    // follow their own slopes, and they came and went as the lens samples moved the pixels over the waves.
    [branch] if (water_sparkles == 0 || l.y <= 0)
    {
        float3 mean_glint = 0;
        if (dot(n, l) > 0)
            glint_lobe(n, v, l, light, hidden, curved, mean_glint);
        return mean_glint;
    }
    float2 radii = float2(1, stretch) * (pixel_m * 0.5641896);
    // The cells are no narrower than the pixel's patch spans along x and along z, so the four the pixel looks in hold it,
    // and no wider either way than they need: square, as wide as the patch is long, the low view's long patches made the
    // cells many pixels across, and the glitter between the sparkles, blended between their middles, smeared sideways.
    float2 span = abs(dx) + abs(dy);
    uint2 levels = uint2(max(ceil(log2(span / kGlintCell)), 0));
    float2 cell = kGlintCell * exp2(float2(levels));
    uint level = levels.x | (levels.y << 4);
    float budget = max(2 * radii.y, kGlintCell);
    float2 cells = xz / cell, inside = frac(cells);
    int2 c = int2(floor(cells)), o = int2(inside > 0.5) * 2 - 1;
    float patch = dx.x * dy.y - dy.x * dx.y;
    float2x2 to_pixel = float2x2(dy.y, -dy.x, -dx.y, dx.x) / (abs(patch) > 1e-12 ? patch : 1e-12);
    // Each cell's sparkles, how many and how bright, follow the waves at the cell's own middle. Taken from the slope at
    // the middle of the pixel that saw them, a sparkle came and went as the pixel's middle moved over the ripples, as the
    // sun's narrow lobe made a small change of slope a large one of light: the lens samples of a screenshot each saw the
    // sun's path through other pixels and glittered differently, and averaged it into a blotchy smear where each sparkle
    // should spread into its own disc. The share of the glint too faint to draw as points is the cells' too, each cell's
    // mean taken at its middle and blended between the four middles around the pixel: taken at the pixel's own middle,
    // the sun's narrow lobe over the ripples a pixel wide broke it into specks of a pixel, which every lens sample drew
    // anew as it moved the pixels over the waves, so the glitter between the sparkles changed with each.
    float3 points = 0, unresolved = 0;
    float2 toward = abs(inside - 0.5);
    [unroll] for (uint k = 0; k < 4; k++)
    {
        int2 at = k == 0 ? int2(0, 0) : k == 1 ? int2(o.x, 0) : k == 2 ? int2(0, o.y) : o;
        float2 weights = at != 0 ? toward : 1 - toward;
        float cell_hidden, cell_curved;
        float2 slope = surface_slope((float2(c + at) + 0.5) * cell, dx, dy, cell_hidden, cell_curved);
        float3 cell_n = normalize(float3(-slope.x, 1, -slope.y)), cell_mean = 0;
        float cell_density = dot(cell_n, l) > 0 ? glint_lobe(cell_n, v, l, light, cell_hidden, cell_curved, cell_mean) : 0;
        float cell_octaves;
        float2 drawn = glint_drawn(cell_density, budget, cell_octaves);
        float lit = glint_cell(inside, c, at, cell, level, drawn.y * cell.x * cell.y, cell_octaves, to_pixel, salt);
        points += cell_mean * (drawn.x * lit / max(drawn.y * abs(patch), 1e-12));
        unresolved += cell_mean * ((1 - drawn.x) * weights.x * weights.y);
    }
    return unresolved + points;
}

// How far behind the frame's surface view space point q lies, in meters, and that surface's pixel: below 0 in front of
// it, and in front of nothing over the sky. off: q is off the frame or behind the camera.
float behind_frame(float3 q, out int2 pixel, out bool off)
{
    float2 uv = stored_of(q);
    pixel = int2(uv * render_size.xy);
    off = q.z > -0.05 || any(uv < 0) || any(uv > 1);
    float d = off ? 0 : game_depth.Load(int3(pixel, 0));
    return d > 0 ? view_position(uv, d).z - q.z : -1e30;
}

// What lit the scene at a pixel apart from the sun: albedo times the diffuse irradiance times the occlusion, the light a
// face turned from the sun takes. 0 without the game's albedo.
float3 unlit_scene(int2 pixel)
{
    uint2 size;
    bed_albedo.GetDimensions(size.x, size.y);
    if (size.x == 0)
        return 0;
    float3 albedo = bed_albedo.Load(int3(pixel, 0)).rgb;
    albedo = albedo <= 0.04045 ? albedo / 12.92 : pow((albedo + 0.055) / 1.055, 2.4);
    uint2 mask_size;
    shadow_mask.GetDimensions(mask_size.x, mask_size.y);
    float occlusion = mask_size.x > 0 ? shadow_mask.Load(int3(pixel, 0)).y : 1;
    return min(albedo * bed_irradiance.Load(int3(pixel, 0)) * occlusion, scene.Load(int3(pixel, 0)));
}

// Something no more than kFloating meters above the water's level and no more than kSunk under it floats on it: a petal
// lies a little under the drawn level. A band of 10 cm under it took the top of a slab under 5 to 10 cm of water for a
// petal and filled it in streaks from the bed around.
static const float kFloating = 0.1, kSunk = 0.03;

// Whether the frame shows a character at pixel (the stencil's 0x04). A character's body under the water is no bed: the
// bed's relight took its colors apart as the sand's and drew it as a flat pale copy, and the bent rays of the bed around
// met it and drew it a second time beside itself.
bool character_at(int2 pixel)
{
    uint2 size;
    scene_stencil.GetDimensions(size.x, size.y);
    return size.x > 0 && (scene_stencil.Load(int3(pixel, 0)).g & 0x04u) != 0;
}

// The scene the reflected ray meets in the frame, in view space from p along r, or a = 0 where it leaves the frame in
// the open or meets the sky. Where it crosses behind a surface, the crossing is found by halving the step and taken
// when the ray passed close to the surface there. Where it passed far behind it, the ray went under something the
// frame shows only from in front or above, as a bridge's deck: if it never comes out in front again, it met that thing's
// side the frame cannot see, taken as lit by all but the sun. It is not the sky behind it, which drew the water under a
// deck white. What lies under the water at world height level is not
// met: the mirrored ray rises from the surface, and the legs of a character swimming showed upside down above its head.
static const float kSolid = 1.5; // meters: how thick a thing the frame shows is taken to be behind its face

float4 reflected_scene(float3 p, float3 r, float level)
{
    float t = 0.1, last = 0;
    int2 pixel, under = 0;
    bool off, hidden = false, was_behind = false;
    [loop] for (uint i = 0; i < kReflectSteps; i++)
    {
        last = t;
        t *= 1.13;
        float behind = behind_frame(p + r * t, pixel, off);
        if (off)
            break;
        if (behind <= 0)
        {
            hidden = false;
            was_behind = false;
            continue;
        }
        // A character is a thin thing in front of the water, never a deck: a ray far behind one passes behind it. Taken
        // as meeting its unseen side, the water behind a character standing near the camera mirrored its clothes in
        // dark streaks, which moved with every lens sample as the near character shifted against the far water.
        if (behind > kSolid && character_at(pixel))
        {
            was_behind = false;
            continue;
        }
        if (was_behind)
            continue;
        was_behind = true;
        float lo = last, hi = t;
        [unroll] for (uint k = 0; k < 5; k++)
        {
            float mid = 0.5 * (lo + hi);
            if (behind_frame(p + r * mid, pixel, off) > 0)
                hi = mid;
            else
                lo = mid;
        }
        // How sure the crossing is: fully where the ray met the surface within a tolerance, fading over a second one.
        float tolerance = max(0.3, 0.04 * hi), miss = behind_frame(p + r * hi, pixel, off);
        float sure = saturate(2 - miss / tolerance);
        float met_at = game_depth.Load(int3(pixel, 0));
        if (met_at > 0 && sky_world_from_view(view_position((float2(pixel) + 0.5) * render_size.zw, met_at)).y < level - kSunk)
        {
            was_behind = false;
            continue;
        }
        if (sure > 0)
        {
            float2 uv = stored_of(p + r * hi);
            float2 edge = saturate(min(uv, 1 - uv) * 12);
            return float4(scene.Load(int3(pixel, 0)), edge.x * edge.y * sure);
        }
        // A ray that crossed less than a solid's thickness behind the surface went into the thing the frame shows, under
        // a boat's hull from the water at its side: it met that thing's underside. Taken as passing behind it, it came
        // out in front of the boat's floor and showed the sky in a white band along the hull's waterline.
        if (miss < kSolid)
            return float4(unlit_scene(pixel), 1);
        hidden = true;
        under = pixel;
    }
    return hidden ? float4(unlit_scene(under), 1) : 0;
}

// The shadow mask's light at the bed point offset world meters from the surface point at (view space), where the frame
// shows that bed; fallback where the point is off the frame or something in front of it, such as a deck seen from
// above, hides it, or where the offset reaches too far to trust a flat bed.
float mask_at(float3 at, float3 offset, float tolerance, float fallback)
{
    float3 q = at + sky_view_from_world(offset);
    float2 q_uv = stored_of(q);
    if (length(offset.xz) > 4 || q.z > -0.05 || any(q_uv <= 0) || any(q_uv >= 1))
        return fallback;
    int2 q_pixel = int2(q_uv * render_size.xy);
    float d = game_depth.Load(int3(q_pixel, 0));
    if (d <= 0 || length(view_position(q_uv, d)) < length(q) - tolerance)
        return fallback;
    return shadow_mask.Load(int3(q_pixel, 0)).x;
}

// The part of the light's share of a bed the game's shade keeps, against that share in full light (see the bed's relight).
static const float kGameShade = 0.1;

// Whether something floating on the water, as a petal or a leaf, lies on the light's way down to the bed point bed
// (world meters from the camera), down the light's direction through flat water, below the water's level at world height
// level. Each bed pixel follows its own ray up, so a petal's shadow has the petal's shape.
bool floater_over(float3 bed, float level, float3 down)
{
    float rise = level - bed.y;
    if (rise < 0.05)
        return false;
    float3 entry = bed - down * (rise / max(-down.y, 0.05));
    float3 q = sky_view_from_world(entry);
    float2 q_uv = stored_of(q);
    if (q.z > -0.05 || any(q_uv <= 0) || any(q_uv >= 1))
        return false;
    float d = game_depth.Load(int3(int2(q_uv * render_size.xy), 0));
    if (!(d > 0))
        return false;
    float3 hider = sky_world_from_view(view_position(q_uv, d));
    return hider.y > level - kSunk && hider.y < level + kFloating && length(hider) > length(entry) - 2 * kFloating;
}

// The frame's point at pixel in world meters from the camera, and whether it is bed under water at world height level:
// deeper than a floater sinks.
float3 frame_point(int2 pixel, out bool bed, float level)
{
    float d = game_depth.Load(int3(pixel, 0));
    float3 f = sky_world_from_view(view_position((float2(pixel) + 0.5) * render_size.zw, d));
    bed = d > 0 && f.y < level - kSunk && !character_at(pixel);
    return f;
}

// Whether the frame's point f (world meters from the camera) at the water's level lies on something thin floating on it,
// as a petal: the frame shows nothing as near a quarter meter above it. A rock or a bank standing out of the water there
// was taken for one, and the sand around was filled in over the rock's face.
bool afloat(float3 f)
{
    float3 above = sky_view_from_world(f + float3(0, 0.25, 0));
    float2 a_uv = stored_of(above);
    if (above.z > -0.05 || any(a_uv <= 0) || any(a_uv >= 1))
        return true;
    float d = game_depth.Load(int3(int2(a_uv * render_size.xy), 0));
    return !(d > 0) || length(view_position(a_uv, d)) > length(above) + 0.15;
}

// The frame's pixel at view point q, seen from the water pixel at uv. Off the frame the bent ray's bed is not drawn:
// within four times its reach of the frame's edge the shift from uv shrinks to a quarter of the room left, so the bed
// there is drawn stretched by a third and meets the straight view at the edge. Deep water lifts the bed a quarter of the
// frame: stretched by two over twice that, the lower half of the view looked pulled down and a brace across it bent.
// Falling back to a less bent ray jumped from one bend to the
// next in rows near the edge, which drew the bed's shade in stair steps, and holding the read at the edge smeared its
// last row down.
int2 squeezed_pixel(float2 uv, float3 q)
{
    float2 off = stored_of(q) - uv, edge = 0.5 * render_size.zw;
    float room = 1;
    if (off.x > 0) room = min(room, (1 - edge.x - uv.x) / off.x);
    if (off.x < 0) room = min(room, (uv.x - edge.x) / -off.x);
    if (off.y > 0) room = min(room, (1 - edge.y - uv.y) / off.y);
    if (off.y < 0) room = min(room, (uv.y - edge.y) / -off.y);
    return clamp(int2((uv + off * saturate(0.25 * room)) * render_size.xy), int2(0, 0), int2(render_size.xy) - 1);
}

static const uint kMetNothing = 0, kMetSolid = 1, kMetFloater = 2, kMetHidden = 3, kMetBody = 4;

// What the ray from the surface point at (view space) along dv (view space, per meter) has met t meters in, the frame's
// pixel there in pixel: nothing while the frame's surface there lies beyond the ray's point; hidden where it lies more
// than thick meters before it, as a leg standing in the water the ray passes behind, which the ray took for a hit and
// drew smeared around the leg; a character's body, which it passes by; else a solid, or something floating on the water
// at world height level that the ray passes under.
uint bent_meets(float3 at, float3 dv, float t, float thick, float2 uv, float level, out int2 pixel)
{
    float3 q = at + dv * t;
    pixel = squeezed_pixel(uv, q);
    float d = game_depth.Load(int3(pixel, 0));
    if (!(d > 0))
        return kMetNothing;
    float3 s = view_position((float2(pixel) + 0.5) * render_size.zw, d);
    if (length(s) > length(q))
        return kMetNothing;
    // A character in the water is passed by: the bed it hides is the last one the ray saw.
    if (character_at(pixel))
        return kMetBody;
    if (length(s) < length(q) - thick)
        return kMetHidden;
    // Under the water the ray meets nothing above it: a character's body standing in the water at the depth of the
    // ray's point behind it showed a second time above the character's head.
    float3 f = sky_world_from_view(s);
    if (f.y > level + kFloating)
        return kMetHidden;
    return f.y >= level - kSunk && afloat(f) ? kMetFloater : kMetSolid;
}

// The bed the frame hides behind something floating on the water at world height level or standing in it, around pixel:
// filled from the nearest bed the frame shows to its four sides, up to 64 pixels off, each by the inverse of its distance. The scene's
// color and its light apart from the sun (unlit_scene) are filled alike; nearest is the closest of them. False where no
// side shows bed.
bool hidden_bed(int2 pixel, float level, out float3 color, out float3 unlit, out int2 nearest)
{
    color = 0;
    unlit = 0;
    nearest = pixel;
    float weights = 0, closest = 1e9;
    static const int2 kSides[4] = { int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1) };
    [unroll] for (uint side = 0; side < 4; side++)
    {
        [loop] for (uint k = 1; k <= 32; k++)
        {
            int2 q = pixel + kSides[side] * int(2 * k);
            if (any(q < 0) || any(q >= int2(render_size.xy)))
                break;
            bool bed;
            float3 f = frame_point(q, bed, level);
            if (bed)
            {
                float w = 1.0 / (2 * k);
                color += scene.Load(int3(q, 0)) * w;
                unlit += unlit_scene(q) * w;
                weights += w;
                if (2 * k < closest)
                {
                    closest = 2 * k;
                    nearest = q;
                }
                break;
            }
        }
    }
    if (weights == 0)
        return false;
    color /= weights;
    unlit /= weights;
    return true;
}

RWTexture2D<uint2> water_mirror : register(u6); // for the trace: the ray each pixel's water mirrors, as mirror_bits_of packs
                                                // it, and in a traced shot its bed's light under the water, as bed_bits_of does
RWTexture2D<uint> water_marks : register(u7);  // the frame (top 8 bits) and depth (low 24) of the water each pixel took

// The main light at the surface itself, from the game's sun atlas, where the surface at the device depth z over uv lies
// in a cascade: four bilinear taps two texels apart, as soft as the shadow mask. The mask holds the light on the bed under
// the water, which rocks and weed under the surface shade as well, and the glints over them went dark in the rocks'
// shapes though the sun reaches the surface there. -1 where the atlas cannot say: draw_water bound none (no cascades),
// or the surface lies outside the cascades or past the shadow distance.
float atlas_sun(float3 p)
{
    float edge;
    int c = cascade_of(p, 0, edge);
    if (c < 0)
        return -1;
    CascadeTransform t = cascade_transform(c);
    float4 tile = cascade_tile(c);
    float3 q = p - t.origin;
    float4 a = q.x * t.m0 + q.y * t.m1 + q.z * t.m2 + t.m3;
    float2 texel = game_b0[0].xy * 2;
    float lit = 0;
    [unroll] for (int i = 0; i < 4; i++)
    {
        float2 offset = float2(i & 1, i >> 1) - 0.5;
        // Raised by the atlas's 16-bit step toward lit, as rain_drops_vs.hlsl's sun_visibility is.
        lit += atlas.SampleCmpLevelZero(lit_compare, clamp(a.xy / a.w + offset * texel, tile.xy, tile.zw), a.z / a.w + 2e-5);
    }
    return lit / 4;
}

float surface_sun(float2 uv, float z)
{
    if (sun_cascades == 0)
        return -1;
    float3 view = game_view_at(uv, z);
    if (-view.z > game_b0[10].x)
        return -1;
    return atlas_sun(game_world(view));
}

// The frame lights the bed with no water over it, as a path tracer does when water lets its shadow rays through:
// its light is taken apart into the light's share and the rest, and each put back as the water passes it on. The
// rest is what the game's combine pass lit the bed with apart from the light: its albedo times the diffuse
// irradiance times the occlusion (the shadow mask's .y), the sky's and the bounce's light, which a traced shot
// writes there too. The light's share is all the bed shows besides, so a bed the frame shaded keeps the game's
// shade. The waves and ripples focus the light into caustics (caustics.hlsli), it loses what Fresnel reflects as
// it enters, and the water absorbs it on the way down as on the way up; the rest comes from every side through the
// surface, about 1.15 depths of water on average, and loses some 7% to Fresnel. A traced shot's shadows already
// follow the light bent through the surface. Without the game's albedo and irradiance, the light's share is the
// sun's and the sky's model.
float3 relit_bed(int2 bed_pixel, float3 bed, bool filled, float3 filled_unlit, float depth_m, float level, float3 absorb, float3 toward_light,
    float3 flat, float3 light, float sky_seen)
{
    uint2 mask_size;
    shadow_mask.GetDimensions(mask_size.x, mask_size.y);
    float2 bed_mask = mask_size.x > 0 ? shadow_mask.Load(int3(bed_pixel, 0)) : 1;
    float3 rest_factor = exp(-absorb * depth_m * 1.15) * 0.934;
    float light_factor = 0;
    if (toward_light.y > 0.05)
    {
        // The caustics at the bed pixel (caustics.hlsli): a traced shot's, which hold the sum of their weights in .y;
        // without them, as through flat water.
        float bed_at = game_depth.Load(int3(bed_pixel, 0));
        float3 bed_view = view_position((float2(bed_pixel) + 0.5) * render_size.zw, bed_at);
        float3 bed_rel = sky_world_from_view(bed_view);
        float2 seen = caustics_seen.Load(int3(bed_pixel, 0));
        float focus = seen.y > 0.5 ? seen.x / seen.y : 1;
        float enter = 1 - water_fresnel_of(toward_light.y);
        // What floats overhead holds the light back, tested at four points over the pixel's patch of bed, so a shadow's
        // edge takes the share of the patch it covers instead of a staircase of whole pixels.
        float held = 0;
        if (bed_at > 0)
        {
            float quarter = 0.25 * length(bed_rel) / max(projection_scale, 1);
            [unroll] for (uint h = 0; h < 4; h++)
            {
                float2 o = float2(h & 1 ? quarter : -quarter, h & 2 ? quarter : -quarter);
                held += floater_over(bed_rel + float3(o.x, 0, o.y), level, flat) ? 0.25 : 0;
            }
        }
        light_factor = (1 - held) * focus * enter;
    }
    float3 light_through = light_factor * exp(-absorb * depth_m / max(-flat.y, 0.05));
    uint2 albedo_size;
    bed_albedo.GetDimensions(albedo_size.x, albedo_size.y);
    if (albedo_size.x > 0)
    {
        // The game's shade keeps a share of the light's: on the shrine pond's sand in the morning the bed in
        // shade showed some 0.45 times its rest besides the rest, the sunlit bed some 4 times, and at dusk, with
        // the sun low, neither showed any. That share is all a bed under a floater keeps, as under a cliff: cut
        // too, a petal's shadow came out darker than the cliff's shade and darkened that shade again. It reaches
        // the bed like the rest, from every side.
        float3 rest = min(filled ? filled_unlit : unlit_scene(bed_pixel), bed);
        float3 shade = (bed - rest) * kGameShade / lerp(kGameShade, 1, bed_mask.x);
        // A traced shot's gather carried the rest through the water already, path by path (gather.hlsli).
        float3 rest_through = water_bed_traced > 0.5 ? 1 : rest_factor;
        bed = rest * rest_through + shade * rest_factor + (bed - rest - shade) * light_through;
    }
    else
    {
        float3 sky_light = air_light(float3(0, 1, 0)) * kSkyPi * sky_seen;
        float3 direct = light * max(toward_light.y, 0) * bed_mask.x;
        bed *= (direct * light_through + sky_light * rest_factor) / max(direct + sky_light, 1e-9);
    }
    return bed;
}

// The water a view ray crosses to the bed past which the bed is not drawn: even clear water passes under a tenth of its
// blue there.
static const float kBentReach = 60;

// What the water scatters: its particles, 0.12 / clarity per meter (clear water's 0.03 at clarity 4) with
// Henyey-Greenstein's phase at g 0.9, and its molecules, Morel's 0.00288 (wavelength / 500 nm)^-4.32 per meter at 610,
// 550 and 465 nm with Rayleigh's phase. tests/blender_water_reference.py gives Cycles' water the same.
static const float3 kWaterMolecules = float3(0.0012, 0.0019, 0.0039);
static const float kParticleG = 0.9;

// The light a beam in the water scatters back up the view's way over run meters of it, single scattering: e is the
// beam's irradiance across it in the water, d its way, down the cosine of its way under the vertical, v the view's
// way in the water. Each point of the run is lit through the water above it and seen through the water above it.
float3 scattered_up(float3 e, float3 d, float down, float3 v, float run, float particles, float3 extinction)
{
    float c = dot(d, -v);
    float hg = 1 + kParticleG * kParticleG - 2 * kParticleG * c;
    float3 per_sr = particles * (1 - kParticleG * kParticleG) / (4 * kSkyPi * hg * sqrt(hg)) + kWaterMolecules * 3 * (1 + c * c) / (16 * kSkyPi);
    float3 k = extinction * (1 + max(-v.y, 0.05) / max(down, 0.05));
    return per_sr * e * (1 - exp(-k * run)) / k;
}

// Early depth, so a mesh's water hidden behind the scene leaves no mark.
[earlydepthstencil]
float4 main(float4 position : SV_Position) : SV_Target0
{
    int2 pixel = int2(position.xy);
    // The game draws its water without the depth test and fades it out in its own shader where the scene stands in
    // front, so the water covered a slab above it, showing it as if sunk. No water lies in front of the opaque scene.
    float2 uv = position.xy * render_size.zw;
    float3 at = view_position(uv, position.z);
    float3 world = water_world_of(at);
    // The world patch the pixel covers, for the waves: taken before any pixel is discarded, which would leave its
    // neighbors none to difference with.
    float2 world_dx = ddx(world.xz), world_dy = ddy(world.xz);
    float scene_depth = game_depth.Load(int3(pixel, 0));
    if (scene_depth > 0 && length(view_position(uv, scene_depth)) < length(at) - 0.01)
        discard;
    // A pixel takes a surface's water once a frame: where two of the game's water meshes overlap, the second one's would
    // add the change again. Another surface, one at another depth, still takes its own.
    uint depth_bits = uint(saturate(position.z) * 16777215.0);
    uint before;
    InterlockedExchange(water_marks[pixel], (water_stamp << 24) | depth_bits, before);
    float before_depth = float(before & 0xFFFFFF);
    if ((before >> 24) == water_stamp && abs(before_depth - float(depth_bits)) <= max(0.01 * float(depth_bits), 16.0))
        discard;
    float3 v = -normalize(at);
    float3 v_world = sky_world_from_view(v);
    // The meters a pixel covers on the water here, across the view, and along it on the level surface.
    float pixel_m = length(at) / max(projection_scale, 1);
    // One surface for the reflections, the glints, the bed through it and, in caustics.hlsli, the caustics.
    float hidden, curved;
    float stretch = 1 / max(abs(v_world.y), 0.15);
    float2 seen_xz = surface_seen(world, water_world_of(float3(0, 0, 0)), world_dx, world_dy);
    float2 slope = surface_slope(seen_xz, world_dx, world_dy, hidden, curved);
    float3 n_world = normalize(float3(-slope.x, 1, -slope.y));
    float3 n = normalize(sky_view_from_world(n_world));
    float nv = saturate(dot(n, v));
    float fresnel = water_fresnel_of(nv);

    // What the surface mirrors: the frame, else the sky. At a low view a long wave tilts the mirrored ray down into the
    // water, where it met the bed through the frame and flickered as the wave passed; a slope that steep hides behind
    // the next wave, so the ray rises at least half as steeply as off still water. The next wave mirrors it again, at
    // the Fresnel of its grazing angle, and lets the rest into the water: the share of the pixel's lobe that dips under
    // keeps only that much of its light. Sent to the open sky in full, it drew the low water 0.2 to 0.8 stops brighter
    // than real waves do (2026-12-09, tests/water_optics_reference.py).
    float3 r_world = sky_world_from_view(reflect(-v, n));
    float rise = 0.5 * max(v_world.y, 0);
    float dips = 1 / (1 + exp(-1.702 * (rise - r_world.y) / (sqrt(2 * hidden) + 1e-3)));
    float mirror_kept = 1 - dips * (1 - water_fresnel_of(abs(r_world.y)));
    // The trace takes the ray as the waves mirror it, dips and all: each of its samples does its own.
    uint mirror_bits = mirror_bits_of(r_world, hidden);
    r_world.y = max(r_world.y, rise);
    r_world = normalize(r_world);
    float3 r = sky_view_from_world(r_world);
    float3 toward_sky = normalize(float3(r_world.x, max(r_world.y, 0.01), r_world.z));
    float4 clouds = cloud_sky.SampleLevel(linear_wrap, octahedron_uv(toward_sky), 0);
    // The share of the sky the bed under the pixel sees; 1 outside a traced shot.
    uint2 sky_size;
    traced_sky.GetDimensions(sky_size.x, sky_size.y);
    float sky_seen = sky_size.x > 0 ? traced_sky.Load(int3(pixel, 0)) : 1;
    float3 open_sky = air_light(toward_sky) * sky_scale * (1 - saturate(clouds.a)) + max(clouds.rgb, 0);
    // The traced mirrored rays, where they have samples, each turned by the ripples too small to draw: the mean of what
    // they met, the scene's pictures, and of the open sky. They replace the frame's single sharp ray, whose pixels are
    // sharper than the pictures but drew every reflection as sharp-edged patches.
    // Their sums are pooled over the water pixels 2 around: a wide lobe that takes in the sky and the trees left a grain
    // on 128 rays a pixel, and the pool blurs the reflection by under 3 pixels at 4K, far less than the lobe does.
    float3 traced_light = 0;
    float samples = 0;
    if (water_mirror_traced > 0.5)
    {
        [loop] for (int y = -2; y <= 2; y++)
        {
            [loop] for (int x = -2; x <= 2; x++)
            {
                int2 q = clamp(int2(pixel) + int2(x, y), 0, int2(render_size.xy) - 1);
                float4 t = mirror_sums[uint(q.y) * uint(render_size.x) + uint(q.x)];
                if (reflect_water_of(t.w))
                {
                    traced_light += t.rgb;
                    samples += reflect_count_of(t.w);
                }
            }
        }
    }
    bool has_traced = samples > 0;
    float level = sky_world_from_view(at).y;
    // The traced samples hold their own Fresnel (reflect.hlsli); the frame's ray takes the mean normal's.
    float3 mirrored;
    if (has_traced)
        mirrored = traced_light / samples;
    else
    {
        float4 met = reflected_scene(at, r, level);
        mirrored = fresnel * mirror_kept * lerp(open_sky * sky_seen, met.rgb, met.a);
    }

    // The bed through the water: the opaque scene behind, dimmed by the water between.
    float bed_depth = game_depth.Load(int3(pixel, 0));
    float path = bed_depth > 0 ? max(length(view_position(uv, bed_depth)) - length(at), 0) : 100;
    // Far out the depth buffer cannot part the bed from the surface, and the water read a few centimeters deep in bands,
    // showing the sunlit bed through it; past a hundred meters the water is taken to be at least a twentieth as deep as
    // it is far, which a sea's floor is at such a slant anyway.
    path = max(path, max(length(at) - 100, 0) * 0.05);
    // Near the end of the seabed the game draws, the water deepens over some 120 m of the surface instead of at once: past
    // it the depth buffer holds no bed, and the shallows' sunlit sand ended at a hard line against deep water.
    float drawn = 0;
    if (bed_depth > 0)
    {
        float reach = clamp(120 / max(pixel_m, 1e-3), 4, 160);
        float bedded = 0;
        [unroll] for (uint k = 0; k < 18; k++)
        {
            float angle = k * 2.3999632, radius = reach * (k % 3 + 1) / 3;
            int2 q = clamp(pixel + int2(float2(cos(angle), sin(angle)) * radius), int2(0, 0), int2(render_size.xy) - 1);
            bedded += game_depth.Load(int3(q, 0)) > 0 ? 1 : 0;
        }
        drawn = smoothstep(0.3, 1, bedded / 18);
        path = lerp(max(path, 100), path, drawn);
    }
    float3 absorb = float3(0.45, 0.07, 0.035) * (6 / water_clarity) + 0.01;
    // The view ray bends toward the vertical as it enters, so it crosses less water to the bed than the straight ray
    // through the depth buffer's bed: at a low view about a quarter. Deep water whose bed is not drawn keeps the straight
    // path: its depth is a stand-in that hides the missing seabed. A drawn bed kept it too past 10 m of path, and past
    // 30 m lost its relight and its bent ray, so a low camera saw an 8 m bed through three times the water it lies under,
    // in a dark patch that grew as the camera came down.
    float3 v_down = -v_world;
    float depth_m = path * max(-v_down.y, 0.05);
    float3 view_in = refract(v_down, float3(0, 1, 0), 1 / kWaterIor);
    float bend = lerp(1, max(-v_down.y, 0.05) / max(-view_in.y, 0.05), drawn);
    float3 through = exp(-absorb * path * bend);
    bool seen_bed = bed_depth > 0 && path * bend < kBentReach;
    // The sun's or the moon's light here, whichever the game's shadows follow, from the mask; 1 without one.
    uint2 mask_size;
    shadow_mask.GetDimensions(mask_size.x, mask_size.y);
    float lit = mask_size.x > 0 ? shadow_mask.Load(int3(pixel, 0)).x : 1;
    bool sun_casts = sky_toward_sun.y > 0;
    float3 toward_light = sun_casts ? sky_toward_sun : sky_toward_moon;
    // The sun lights the water as the game lights the scene around it, so the glints, the water's glow and the bed match
    // the land: under the Sunlight row's Bright, some twice as bright as the physical sky's. Left at the physical sky's,
    // the glints and the glow showed a stop darker than Cycles' render of the same scene and sun.
    float3 light = sun_casts ? sky_light_at(sky_viewer_radius(), sky_toward_sun.y) * water_sun_gain
        : sky_light_at(sky_viewer_radius(), sky_toward_moon.y) * sky_moon_illuminance;
    bool shallow = seen_bed;
    // The light bent into the water: its way down from a point of the surface.
    float3 flat = refract(-toward_light, float3(0, 1, 0), 1 / kWaterIor);
    // The light at the surface: the mask's at the bed point the light reaches through it, as a traced shot's mask
    // follows the light bent into the water (trace_common.hlsli's water_entry_of). The mask at the pixel is the bed's
    // straight under the view, so a deck's shadow on the bed darkened the glints and the water's glow beside the
    // shadow's edge on the surface.
    float tolerance = max(0.15, 0.3 * depth_m);
    float lit_surface = shallow && mask_size.x > 0 && toward_light.y > 0.05 ? mask_at(at, flat * (depth_m / max(-flat.y, 0.05)), tolerance, lit) : lit;
    // The atlas at the surface where it can say, since the mask's light is the bed's. The atlas has no clouds, which the
    // mask has (cloud_shadows_ps.hlsl), so the glints and the sunlit bed under a cloud's shadow shone as in full sun: the
    // clouds' map, read where the surface's ray toward the sun enters their lowest base, as the mask's pixels read it.
    float atlas_lit = surface_sun(uv, position.z);
    float clouded = 1;
    if (atlas_lit >= 0)
    {
        float3 l = cloud_toward_sun;
        if (sun_casts && water_cloud_map.z > 0 && l.y >= 0.02 && world.y < water_cloud_map.w)
        {
            float2 cloud_uv = (world.xz + l.xz * ((water_cloud_map.w - world.y) / l.y) - water_cloud_map.xy) / water_cloud_map.z + 0.5;
            if (all(cloud_uv > 0) && all(cloud_uv < 1))
                clouded = cloud_shadow.SampleLevel(linear_clamp, cloud_uv, 0).x;
        }
        lit_surface = atlas_lit * clouded;
    }

    // The bed is seen along the view ray bent by the surface, so ripples wobble it and still water lifts it. The bent ray
    // is marched through the frame (bent_meets) to the first surface it passes behind, bed, a bank's slope or a rock's
    // face, and the crossing found by halving the last step. A solve that took only the bed under the water's level and
    // fell back to less bent rays elsewhere drew the rocks along the bank in blocks of sand. A ray passing under
    // something floating keeps going; where it meets the bed just past one, the bed it met lay under it, which the frame
    // does not hold: it is filled from the bed around (hidden_bed), as the bed's image beside the floater showed again in
    // its shape.
    int2 bed_pixel = pixel;
    // A character's body under the water is seen straight through it, as the game lit it: no bent ray, no relight.
    bool character_body = bed_depth > 0 && character_at(pixel);
    bool filled = false;
    float3 filled_color = 0, filled_unlit = 0;
    if (seen_bed && !character_body)
    {
        float3 bent = refract(v_down, n_world, 1 / kWaterIor);
        float3 dv = sky_view_from_world(bent);
        float reach = min(3 * max(depth_m, 0.1) / max(-bent.y, 0.05), kBentReach);
        // A surface the ray crossed in a step lies no nearer than the ray's distance from the eye at the step's start.
        float t0 = 0, t1 = 0, thick = 0.05;
        bool met = false, under = false, hidden = false;
        int2 floater_pixel = pixel;
        // A ray that meets nothing over its reach goes on in 12 more steps to kBentReach: the straight view's depth under a boat
        // is the few centimeters to its hull, and the ray, passing under the hull to the bed meters down, stopped a meter
        // in and took a few centimeters of water, a pale band along the waterline.
        [loop] for (uint k = 1; k <= 24 && !met; k++)
        {
            if (k > 12 && (hidden || reach >= kBentReach))
                break;
            float t = k <= 12 ? reach * k / 12 : reach + (kBentReach - reach) * (k - 12) / 12;
            float before = k <= 12 ? reach * (k - 1) / 12 : reach + (kBentReach - reach) * (k - 13) / 12;
            if ((at + dv * t).z > -0.05)
                break;
            thick = max(length(at + dv * t) - length(at + dv * before), 0) + 0.05;
            int2 q;
            uint m = bent_meets(at, dv, t, thick, uv, level, q);
            // A ray that meets nothing ends at the last bed the frame shows it: one that passed behind a character
            // standing in the water to its end drew the character's body there, a second one above its head.
            if (m == kMetNothing || m == kMetSolid)
                bed_pixel = q;
            // One that ends behind a character's body under the water meets a bed the frame hides as well: kept at the
            // last bed it saw, the water there took another bed and another depth than the bent rays around and drew a
            // pale copy of the swimmer's head and arms above it.
            hidden = m == kMetHidden || m == kMetBody;
            if (m == kMetSolid)
            {
                met = true;
                t1 = t;
            }
            else
            {
                t0 = t;
                under = m == kMetFloater;
                if (under)
                    floater_pixel = q;
            }
        }
        if (met)
        {
            [unroll] for (uint b = 0; b < 4; b++)
            {
                float t = 0.5 * (t0 + t1);
                int2 q;
                uint m = bent_meets(at, dv, t, thick, uv, level, q);
                if (m == kMetSolid)
                {
                    t1 = t;
                    bed_pixel = q;
                }
                else
                {
                    t0 = t;
                    under = m == kMetFloater;
                    if (under)
                        floater_pixel = q;
                }
            }
            if (under)
                filled = hidden_bed(floater_pixel, level, filled_color, filled_unlit, bed_pixel);
        }
        // A ray that ends behind something standing in the water, as a character, meets a bed the frame does not hold
        // there: it is filled around the bed under the straight view's depth. The last bed the frame showed the ray,
        // drawn over the rest of its way, streaked the water behind the character in a column.
        else if (hidden)
            filled = hidden_bed(squeezed_pixel(uv, at + dv * (depth_m / max(-bent.y, 0.05))), level, filled_color, filled_unlit, bed_pixel);
        // The water down to the bed is the bent ray's to the bed's depth. The distance to the frame's point there is
        // not: near the frame's edge squeezed_pixel reads the frame off the ray, at a point farther than the ray's, and
        // the water the rays met took more than the water a fill took, which drew a pale copy of a swimmer above it.
        float end_at = game_depth.Load(int3(bed_pixel, 0));
        float3 f = sky_world_from_view(view_position((float2(bed_pixel) + 0.5) * render_size.zw, max(end_at, 1e-7)));
        float down = 1 / max(-bent.y, 0.05);
        // A ray that met a bed, or one filled from the beds around, lies as deep as that bed.
        if (met || (filled && end_at > 0 && f.y < level))
        {
            depth_m = max(level - f.y, 0);
            through = exp(-absorb * depth_m * down);
        }
        // A ray that met nothing keeps the straight view's water where it is the deeper: the bed it ends at can lie
        // nearer than the one it would meet, and the water behind a character standing in it drew a pale column. Where the
        // straight view ends at something just under the surface, as a boat's hull, the ray passes under it to a bed
        // meters down, which took the few centimeters of water over the hull and drew a white band along the waterline.
        else if (!filled && end_at > 0 && f.y < level)
        {
            depth_m = max(depth_m, level - f.y);
            through = min(through, exp(-absorb * (level - f.y) * down));
        }
    }
    float3 here = scene.Load(int3(pixel, 0));
    float3 bed = filled ? filled_color : scene.Load(int3(bed_pixel, 0));
    if (shallow && !character_body)
        bed = relit_bed(bed_pixel, bed, filled, filled_unlit, depth_m, level, absorb, toward_light, flat, light, sky_seen);
    // A traced shot's refraction kernel reads the light of the bed straight under each pixel, relit as deep as it lies,
    // where its rays bent by the waves meet that bed. A character's body keeps the game's light.
    uint bed_bits = 0;
    if (water_bed_traced > 0.5 && bed_depth > 0)
    {
        float3 own = scene.Load(int3(pixel, 0));
        if (!character_body)
        {
            float own_depth = max(level - sky_world_from_view(view_position(uv, bed_depth)).y, 0);
            own = relit_bed(pixel, own, false, 0, own_depth, level, absorb, toward_light, flat, light, sky_seen);
        }
        bed_bits = bed_bits_of(own);
    }
    water_mirror[pixel] = uint2(mirror_bits, bed_bits);
    // The water's own color: the sky's and the light's scattered back by the water it lies in. The light's is scattered
    // back by the whole column the view crosses, each point of it lit along the light's bent way up to the surface: taken
    // at the view's own point on the surface, a deck's shadow cut the glow at the shadow's sharp edge on the surface,
    // where the column shifts it down that way and spreads it over the water's depth. The points are drawn by the share
    // of the glow each depth gives, the light's way down and the view's way up both absorbed, from the frame's number
    // too, so a shot's frames average them.
    float lit_body = lit_surface;
    if (atlas_lit >= 0 && toward_light.y > 0.05)
    {
        float3 entry = game_world(game_view_at(uv, position.z));
        float a = 0.5 * (absorb.g + absorb.b);
        float rate = a * (1 + max(-view_in.y, 0.05) / max(-flat.y, 0.05));
        float run = depth_m / max(-view_in.y, 0.05);
        float kept = 1 - exp(-rate * run);
        float2 noise_at = float2(pixel) + 5.588238 * float(water_stamp % 64u);
        float noise = frac(52.9829189 * frac(dot(noise_at, float2(0.06711056, 0.00583715))));
        float sum = 0;
        [unroll] for (uint k = 0; k < 6; k++)
        {
            float s = -log(1 - kept * (k + noise) / 6) / rate;
            float3 p = entry + view_in * s - flat * (s * -view_in.y / max(-flat.y, 0.05));
            float seen = atlas_sun(p);
            sum += seen >= 0 ? seen : atlas_lit;
        }
        lit_body = sum / 6 * clouded;
    }
    // The light's beam narrows as it bends into the water, its irradiance across it cos(air) / cos(water) of the air's.
    // The sky's light comes down within the cone the surface bends it into, some 0.83 its mean cosine there, past 7%
    // that Fresnel reflects. The water's glow leaves into the wider cone above, 1 / n^2 of its radiance under the water.
    // An eye-tuned share of the light of 0.4-1.4% in place of this drew the boat view's glow six times as bright as
    // Cycles' render of the same water, and red; this comes to half of Cycles', which adds the light scattered more than once.
    float particles = 0.12 / water_clarity;
    float3 extinction = absorb + kWaterMolecules + particles * (1 - kParticleG);
    float run = depth_m / max(-view_in.y, 0.05);
    float3 beam = toward_light.y > 0 ? light * lit_body * (1 - water_fresnel_of(toward_light.y)) * toward_light.y / max(-flat.y, 0.05) : 0;
    float3 sky_down = air_light(float3(0, 1, 0)) * kSkyPi * sky_seen * 0.934 / 0.83;
    float3 body = (scattered_up(beam, flat, -flat.y, view_in, run, particles, extinction)
        + scattered_up(sky_down, float3(0, -1, 0), 0.83, view_in, run, particles, extinction)) * sky_scale / (kWaterIor * kWaterIor);

    float3 sun = sky_light_at(sky_viewer_radius(), sky_toward_sun.y) * sky_scale * water_sun_gain;
    float3 moon = sky_light_at(sky_viewer_radius(), sky_toward_moon.y) * sky_moon_illuminance * sky_scale;
    float3 glints = lit_surface * (glint(n_world, v_world, sky_toward_sun, sun, hidden, curved, world.xz, world_dx, world_dy, pixel_m, stretch, 0x2C1B3C6Du)
        + glint(n_world, v_world, sky_toward_moon, moon, hidden, curved, world.xz, world_dx, world_dy, pixel_m, stretch, 0x297A2D39u));
    // The blend adds the change the water makes to the opaque scene, so what the game drew over that scene first, such as
    // ice it sorts before the water in some frames and after it in others, stays as it was.
    // The bed's light leaves the water into the wider cone above it, its radiance 1 / n^2 of what it was under the
    // water. Left out, the bed showed 0.8 stops brighter than Cycles'.
    float3 transmitted = (1 - fresnel) * bed * through / (kWaterIor * kWaterIor);
    // A traced shot's refracted rays, pooled over the water pixels 1 around as the mirrored rays are. The share of
    // their samples that met a bed the frame hides keeps the bent ray's light.
    if (water_mirror_traced > 0.5)
    {
        float3 pooled = 0;
        float count = 0, seen = 0;
        [unroll] for (int y = -1; y <= 1; y++)
        {
            [unroll] for (int x = -1; x <= 1; x++)
            {
                int2 q = clamp(int2(pixel) + int2(x, y), 0, int2(render_size.xy) - 1);
                float4 t = refract_sums[uint(q.y) * uint(render_size.x) + uint(q.x)];
                pooled += t.rgb;
                count += refract_count_of(t.w);
                seen += refract_seen_of(t.w);
            }
        }
        if (count > 0)
            transmitted = pooled / count + (1 - seen / count) * transmitted;
    }
    float3 water = min(mirrored + glints + (1 - fresnel) * body + transmitted, 60000);
    return float4(water - here, 0);
}
