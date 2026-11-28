// This frame's camera turn, from the directions the game's sky dome gave (sky_direction_ps.hlsl): the turn that takes
// what two pixels of the picture's middle row see through the pushed projection to what the dome says they see, so the
// clouds' and the stars' directions, built with that projection, land where the dome's sky does, whatever lag the
// pushed camera has. A lens sample's projection looks off center: the two pixels' directions then no longer lie
// symmetric about the view, and reading them as such turned the camera by the lens's shift, which the projection added
// again, so the clouds jumped twice as far as the sky between samples. It
// keeps the last frame's as well, for the clouds' history. Layout of camera: rows 0 to 2 this frame's right, up and back
// (the rows of world_to_view's turn), 3 to 5 the last frame's, 6.x 1 when this frame's are known and 6.y when the last
// frame's are.
#include "common.hlsli"

Texture2D<float4> directions : register(t0);
RWBuffer<float4> camera : register(u0);

cbuffer SkyCameraFrame : register(b1)
{
    uint last_known;    // 1 when the last frame computed its turn too
    uint3 pad;
};

[numthreads(1, 1, 1)]
void main()
{
    uint2 size;
    directions.GetDimensions(size.x, size.y);
    float4 rows[3] = { camera[0], camera[1], camera[2] };
    bool was = camera[6].x > 0.5 && last_known != 0;
    camera[3] = rows[0];
    camera[4] = rows[1];
    camera[5] = rows[2];
    int y = size.y / 2;
    int2 at_left = int2(size.x / 4, y), at_right = int2(size.x - 1 - size.x / 4, y);
    float4 left = directions.Load(int3(at_left, 0)), right = directions.Load(int3(at_right, 0));
    bool known = left.w > 0.5 && right.w > 0.5;
    if (known)
    {
        // The same frame built from both pairs, one in view space and one in the world: the turn takes the one to the other.
        float3 vl = normalize(view_position((at_left + 0.5) * render_size.zw, 1)), vr = normalize(view_position((at_right + 0.5) * render_size.zw, 1));
        float3 va = normalize(vr - vl), vf = normalize(vr + vl);
        vf = normalize(vf - dot(vf, va) * va);
        float3 vn = cross(va, vf);
        float3 wa = normalize(right.xyz - left.xyz), wf = normalize(right.xyz + left.xyz);
        wf = normalize(wf - dot(wf, wa) * wa);
        // Unity's view space is right-handed and its world left-handed, so the third axis flips between them.
        float3 wn = cross(wf, wa);
        // Each row is the world direction of a view axis.
        [unroll] for (uint i = 0; i < 3; i++)
            camera[i] = float4(wa * va[i] + wf * vf[i] + wn * vn[i], 0);
    }
    camera[6] = float4(known ? 1 : 0, known && was ? 1 : 0, 0, 0);
}
