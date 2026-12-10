// The band of rows under the frame's bottom edge (band_cs.hlsl) in the trace kernels' terms: the scene point of its pixel
// p, row p.y under the last of the frame's, at reversed depth depth, as scene_position takes the frame's. Rows are counted
// down the image, whichever way the frame is stored.
#ifndef BAND_HLSLI
#define BAND_HLSLI

float3 band_position(int2 p, float depth)
{
    float u = (float(p.x) + 0.5f) / float(trace_render.x);
    float v = 1.0f + (float(p.y) + 0.5f) / float(trace_render.y);
    float4 clip = float4(u * 2.0f - 1.0f, 1.0f - v * 2.0f, depth, 1.0f);
    float w = dot(clip_rows[3], clip);
    return float3(dot(clip_rows[0], clip), dot(clip_rows[1], clip), dot(clip_rows[2], clip)) / w;
}

#endif
