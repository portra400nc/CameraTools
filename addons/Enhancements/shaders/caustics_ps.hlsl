// caustics_vs.hlsl's patches of light on the bed, added up: .x through the drawn surface, .y through flat water.
float2 main(float4 position : SV_Position, float light : LIGHT, float flat : FLAT) : SV_Target0
{
    return float2(light, flat);
}
