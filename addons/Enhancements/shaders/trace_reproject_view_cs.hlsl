// trace_reproject_cs.hlsl moving only the sums bound in the reflections' slots: the physical water's refracted rays
// (refract_cs.hlsl), which depend on the view as the mirrored rays do. Without it, a lens-sampled shot kept the anchor's
// refracted light on the same pixels in every lens view, and the bed seen through the water stayed sharp out of focus.
#define ENHANCEMENTS_REPROJECT_VIEW_ONLY 1
#include "trace_reproject_cs.hlsl"
