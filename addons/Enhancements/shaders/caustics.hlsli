// The caustics' grid over the frame, which caustics_cs.hlsl fills and caustics_vs.hlsl draws: a point every
// caustic_step render pixels, and one more along each edge. A traced shot's step is water_grid_pixels(), the drawn
// surface's own; the live view's is four times that.
cbuffer Caustics : register(b1)
{
    uint caustic_step;
};

uint2 caustic_grid() { return uint2(ceil(render_size.xy / float(caustic_step))) + 1; }
