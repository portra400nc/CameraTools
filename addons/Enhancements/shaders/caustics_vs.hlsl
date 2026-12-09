// The caustics' second step (caustics.hlsli): each grid cell's two triangles, landed on a level bed at one of the tile's
// depth set's four depths (the instance) and drawn into that depth's channel as bright as the patch shrank: the ratio of the
// patch's area where the light entered to its area where it lands, so light the waves gather into a line is brighter
// in that line, and where the light's paths cross past the focus each patch adds its own. Each triangle is placed by
// where flat water would have landed the same light, so through flat water every patch lands on itself at 1. Each
// vertex reads its whole triangle, so the three agree.
#include "common.hlsli"
#include "sky_camera.hlsli"
#include "water_surface.hlsli"
#include "caustics.hlsli"

Texture2D<float4> runs : register(t0);  // caustic_runs_ps.hlsl's: the run per meter down, and the point's place in meters

struct Corner
{
    float4 position : SV_Position;
    float light : LIGHT;
    nointerpolation uint layer : LAYER;
};

// A patch more than this much brighter than through flat water is taken at this: the sun's half-degree disc and the
// bed's own roughness spread a focus over a few millimeters.
static const float kBrightest = 200;

float area_of(float2 a, float2 b, float2 c)
{
    float2 u = b - a, v = c - a;
    return abs(u.x * v.y - u.y * v.x) * 0.5;
}

Corner main(uint vertex : SV_VertexID, uint instance : SV_InstanceID)
{
    uint size, unused;
    runs.GetDimensions(size, unused);
    uint cells = size - 1;
    uint cell = vertex / 6, corner = vertex % 6;
    uint2 at = uint2(cell % cells, cell / cells);
    // The cell's two triangles: its top left, top right and bottom left corners, then top right, bottom right, bottom left.
    uint2 c0 = corner < 3 ? at : at + uint2(1, 0);
    uint2 c1 = corner < 3 ? at + uint2(1, 0) : at + uint2(1, 1);
    uint2 c2 = at + uint2(0, 1);
    float4 r0 = runs.Load(int3(c0, 0)), r1 = runs.Load(int3(c1, 0)), r2 = runs.Load(int3(c2, 0));
    float depth = kCausticDepths[uint(water_caustic_set.x)][instance];
    float2 flat = flat_run(caustic_light_direction());
    // Each point lands its run's lead over flat water's, times the depth, away from where flat water lands it.
    float2 l0 = r0.zw + (r0.xy - flat) * depth, l1 = r1.zw + (r1.xy - flat) * depth, l2 = r2.zw + (r2.xy - flat) * depth;
    float entered = area_of(r0.zw, r1.zw, r2.zw), landed = area_of(l0, l1, l2);
    uint mine = corner % 3;
    float2 lands = mine == 0 ? l0 : mine == 1 ? l1 : l2;
    float2 uv = lands / (water_caustic_area.z * water_caustic_area.w);
    Corner o;
    o.position = float4(uv.x * 2 - 1, 1 - uv.y * 2, 0, 1);
    o.light = min(entered / max(landed, entered / kBrightest), kBrightest);
    o.layer = instance;
    return o;
}
