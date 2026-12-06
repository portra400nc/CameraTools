// caustics_vs.hlsl's patches of light, added up in their depth's channel of the caustics' map.
float4 main(float4 position : SV_Position, float light : LIGHT, nointerpolation uint layer : LAYER) : SV_Target0
{
    return float4(layer == 0 ? light : 0, layer == 1 ? light : 0, layer == 2 ? light : 0, layer == 3 ? light : 0);
}
