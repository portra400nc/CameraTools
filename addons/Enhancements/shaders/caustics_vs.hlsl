// The caustics' second step: each cell of caustics_cs.hlsl's grid, two triangles, landed on the bed and drawn there, added
// up in caustic_light. How much a triangle's patch of light shrinks or grows is measured on one level bed at its corners'
// mean depth, so it is the surface's doing alone and not the bed's; each corner lands at its own depth, so the patches
// meet. Instance 0 draws the light through the drawn
// surface: each triangle as bright as the patch it lands on is smaller than the patch flat water would light, by the ratio
// of their areas, so light the ripples gather into a line is brighter in that line, and where the light's paths cross past
// the ripples' focus each patch adds its own. Instance 1 draws the light through flat water, 1 wherever it lands.
// water_ps.hlsl takes the ratio of the two at the bed, so the light that comes from water off the frame or hidden from the
// camera, which neither draws, leaves the bed as flat water lights it. Each vertex reads its whole triangle, so the three
// agree: a triangle that lands nowhere collapses to a point and draws nothing.
#include "common.hlsli"
#include "sky_camera.hlsli"
#include "water_surface.hlsli"
#include "caustics.hlsli"

Texture2D<float4> landings : register(t0);

struct Corner
{
    float4 position : SV_Position;
    float light : LIGHT;
    float flat : FLAT;
};

// A patch more than this much brighter than through flat water is taken at this: the sun's disc and the bed's own
// roughness spread a focus over a few millimeters.
static const float kBrightest = 200;

// A cell whose corners' bed depths differ by more than this part of the deepest spans a step in the bed, where its patch
// through the waves would stretch down the step: it draws the light flat water lets through in both instances instead, so
// the bed by the step is lit as through flat water, and the cells beside it still meet it.
static const float kStep = 0.1;

float area_of(float2 a, float2 b, float2 c)
{
    float2 u = b - a, v = c - a;
    return abs(u.x * v.y - u.y * v.x) * 0.5;
}

Corner main(uint vertex : SV_VertexID, uint instance : SV_InstanceID)
{
    uint2 grid = caustic_grid();
    uint cell = vertex / 6, corner = vertex % 6;
    uint2 at = uint2(cell % (grid.x - 1), cell / (grid.x - 1));
    // The cell's two triangles: its top left, top right and bottom left corners, then top right, bottom right, bottom left.
    uint2 c0 = corner < 3 ? at : at + uint2(1, 0);
    uint2 c1 = corner < 3 ? at + uint2(1, 0) : at + uint2(1, 1);
    uint2 c2 = at + uint2(0, 1);
    float4 e0 = landings.Load(int3(c0.x * 2, c0.y, 0)), e1 = landings.Load(int3(c1.x * 2, c1.y, 0)), e2 = landings.Load(int3(c2.x * 2, c2.y, 0));
    float4 r0 = landings.Load(int3(c0.x * 2 + 1, c0.y, 0)), r1 = landings.Load(int3(c1.x * 2 + 1, c1.y, 0)), r2 = landings.Load(int3(c2.x * 2 + 1, c2.y, 0));
    // A corner something floats over holds its light back; its depth is stored negative.
    bool held = (corner % 3 == 0 ? e0.w : corner % 3 == 1 ? e1.w : e2.w) < 0;
    e0.w = abs(e0.w);
    e1.w = abs(e1.w);
    e2.w = abs(e2.w);
    uint mine = corner % 3;
    Corner o;
    o.position = float4(-2, -2, 0, 1);
    o.light = 0;
    o.flat = 0;
    float deepest = max(e0.w, max(e1.w, e2.w)), shallowest = min(e0.w, min(e1.w, e2.w));
    if (!(shallowest > 0))
        return o;
    bool step = deepest - shallowest > kStep * deepest;
    // How bright: the patch's area through flat water against through the surface, both on one level bed at the corners'
    // mean depth, so the bed's own slopes and steps change neither.
    float depth = (e0.w + e1.w + e2.w) / 3;
    float lit = area_of(e0.xz + r0.zw * depth, e1.xz + r1.zw * depth, e2.xz + r2.zw * depth);
    float shrunk = area_of(e0.xz + r0.xy * depth, e1.xz + r1.xy * depth, e2.xz + r2.xy * depth);
    // Where: each corner at its own depth, so the cells' patches meet without gaps.
    float4 e = mine == 0 ? e0 : mine == 1 ? e1 : e2;
    float4 r = mine == 0 ? r0 : mine == 1 ? r1 : r2;
    float2 lands;
    if (instance == 0 && !step)
    {
        o.light = held ? 0 : min(lit / max(shrunk, lit / kBrightest), kBrightest);
        lands = e.xz + r.xy * e.w;
    }
    else
    {
        o.light = instance == 0 && !held ? 1 : 0;
        o.flat = instance == 0 ? 0 : 1;
        lands = e.xz + r.zw * e.w;
    }
    float3 q = sky_view_from_world(float3(lands.x, e.y - e.w, lands.y));
    if (q.z > -0.05)
        return o;
    float2 uv = stored_of(q);
    o.position = float4(uv.x * 2 - 1, 1 - uv.y * 2, 0, 1);
    return o;
}
