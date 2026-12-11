// gather_cs.hlsl whose hits take the faces' surfaces (gather.hlsli's face_material_of): the kernel a traced shot runs when its
// Surface detail is Textured. gather_cs.hlsl itself stays the kernel it was.
#define ENHANCEMENTS_FACE_MATERIALS 1
#include "gather_cs.hlsl"
