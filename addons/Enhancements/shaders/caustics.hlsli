// The caustics: the light the drawn surface (water_surface.hlsli) focuses onto the bed, in a traced shot only, exact over
// all the water the frame shows. The live view draws none: its grid could follow the ripples over a few meters only.
//
// The bed a pixel shows under the water takes its light from where that light entered flat water, its entry point. Square
// tiles of the world, at eight levels of detail, each 1024 grid points a side, a level's step twice the last's (1 cm at
// level 0, core/caustics.h), carry the
// light: caustic_runs_ps.hlsl refracts it at a tile's grid points and caustics_vs.hlsl lands each grid cell's two
// triangles on a level bed at four depths, as bright as the patch shrank. caustic_need_vs.hlsl lists the tiles the frame's
// pixels need, each at the level whose map texel is about the pixel's footprint and the next one up, and
// caustic_resolve_ps.hlsl adds each tile's light into a frame-sized texture at the pixels it owns, which water_ps.hlsl
// reads. A level's grid follows only waves three or more of its steps long; the shorter ones a pixel there cannot show
// apart, so they leave its mean, which is 1.
#ifndef CAUSTICS_HLSLI
#define CAUSTICS_HLSLI

// The light's sideways run per meter down through flat water, in world x and z.
float2 flat_run(float3 toward_light)
{
    float3 flat = refract(-toward_light, float3(0, 1, 0), 1 / kWaterIor);
    return flat.xz / max(-flat.y, 0.05);
}

// The light toward which the caustics form: the sun, or the moon while the sun is down, whichever the game's shadows
// follow.
float3 caustic_light_direction() { return sky_toward_sun.y > 0 ? sky_toward_sun : sky_toward_moon; }

static const uint kCausticPoints = 1024;    // a tile's grid points a side
static const uint kCausticMargin = 64;      // grid points around a tile's own square whose light lands in it
static const uint kCausticLevels = 8;
// The depths a tile's map lands the light at, in meters under the water, four to a set, one set to each drawing of a
// tile: the map has four channels. A bed takes the set whose depths span its own and its light between the two nearest,
// past the deepest the deepest's. With one set of 0.15 to 2 m, an 8 m bed took the 2 m light, focused by the short
// ripples, where at 8 m only the long waves still focus and the light comes down about twice as even (photon trace of the
// shot's waves, 2026-12-09).
static const uint kCausticSets = 2;         // kCausticSets in core/caustics.h
static const float4 kCausticDepths[kCausticSets] = { float4(0.15, 0.4, 0.9, 2.0), float4(2.0, 4.0, 8.0, 16.0) };

uint caustic_set_of(float depth_m) { return depth_m < kCausticDepths[1].x ? 0u : 1u; }
static const uint kCausticWindow = 64;      // tiles a side of a level's window around the anchor
// A tile owns the entry points of its square, and those this share of its side past its edges, which may also lie in
// its neighbor's: caustic_need_vs.hlsl lists both, and the frame-sized texture keeps the weights' sum to divide by.
static const float kCausticOverlap = 0.02;

// The meters a level's own square spans: its grid points but the margins, times its step.
float caustic_owned_side(uint level)
{
    return float(kCausticPoints - 2 * kCausticMargin) * water_caustic_tile.z * float(1u << level);
}

// What a pixel's bed needs of the caustics: where its light entered flat water, how deep it lies, and its levels of detail,
// the lower one and the next one's weight. false where the pixel shows no bed under this frame's water, or no light
// comes down through it. marks: water_ps.hlsl's.
struct CausticPixel
{
    float2 entry;
    float depth_m;
    float blur_m;       // the meters the pixel's footprint and the sun's disc spread the light over
    uint set;           // the depth set its depth lies in (kCausticDepths)
    uint level;
    float upper;        // level + 1's weight; level's is 1 - upper
};

//
// With water_caustic_set.y at 1, depth and marks are band_cs.hlsl's band under the frame's bottom edge instead, its
// pixel's row counted down from that edge, its marks stamped 255.
bool caustic_pixel(Texture2D<float> depth, Texture2D<uint> marks, int2 pixel, out CausticPixel o)
{
    o = (CausticPixel)0;
    uint mark = marks.Load(int3(pixel, 0));
    float bed_at = depth.Load(int3(pixel, 0));
    float3 toward = caustic_light_direction();
    bool band = water_caustic_set.y > 0.5;
    uint stamp = band ? 255u : water_stamp;
    if (stamp == 0 || (mark >> 24) != stamp || !(bed_at > 0) || toward.y <= 0.05)
        return false;
    float2 uv = (float2(pixel) + 0.5) * render_size.zw;
    if (band)
        uv.y = flip > 0.5 ? -uv.y : 1 + uv.y;
    float3 bed = view_position(uv, bed_at);
    float level = water_world_of(view_position(uv, float(mark & 0xFFFFFF) / 16777215.0)).y;
    float3 bed_world = water_world_of(bed);
    o.depth_m = level - bed_world.y;
    if (!(o.depth_m > 0))
        return false;
    o.entry = bed_world.xz - flat_run(toward) * o.depth_m;
    o.set = caustic_set_of(o.depth_m);
    // The sun's disc, half a degree across, spreads its focus over 0.0035 m a meter of water under the surface.
    float footprint = water_footprint(bed, sky_world_from_view(-normalize(bed)));
    o.blur_m = max(footprint, 0.0035 * o.depth_m);
    // Level 0's map texel is half its step; each level up doubles it.
    float x = clamp(log2(footprint / (0.5 * water_caustic_tile.z)), 0, float(kCausticLevels - 1));
    o.level = min(uint(x), kCausticLevels - 1);
    o.upper = o.level + 1 < kCausticLevels ? x - float(o.level) : 0;
    return true;
}

// The tile of level level whose square holds world (x, z) at, as its column and row in the level's window around the
// anchor (water_caustic_tile.xy); outside the window when either is past kCausticWindow.
int2 caustic_tile_of(float2 at, uint level)
{
    return int2(floor((at - water_caustic_tile.xy) / caustic_owned_side(level))) + int(kCausticWindow / 2);
}

#endif
