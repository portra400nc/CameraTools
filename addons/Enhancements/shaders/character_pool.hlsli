// The grids a traced shot's character samples pool into, which character_light_ps.hlsl reads: the trace's sums over every
// character pixel of a cell, weighted by how near the cell's nearest character they stand. Taps a fixed step apart over the
// noisy pixels themselves left neighbors with no sample in common and repeated whatever was smaller than the step, a lit
// fingertip, every step across the body: grain and a weave on smooth skin and hair (2026-12-02, a 4K portrait).
//
// Three targets each: the sun's sum, its count, the mean view distance, the cell's share of character pixels; the
// gathered light, the occlusion's sum; the open sky's light, the gather's count. All but the distance are means over the
// cell, so a wider read adds them up by their shares.
struct Pooled
{
    float4 sun : SV_Target0;
    float4 light : SV_Target1;
    float4 open_sky : SV_Target2;
};

// core/character_light.h's kCharacterPoolCell and kCharacterPoolCoarse.
static const float kPoolCell = 4;           // the fine cell's side in pixels at 720 lines
static const int kPoolCoarse = 5;           // the coarse cell's side in fine cells
static const float kSunTolerance = 0.4;     // the depth, over the distance, at which a sample counts for nothing
static const float kSkyTolerance = 1.6;

int pool_cell() { return max(1, int(kPoolCell * render_size.y / 720 + 0.5)); }
