// The game's painted cloud layer under the physical sky, drawn in place of its pixel shader (43b9644b3bce821b) with its
// dome mesh: the density, the cover and the overcast that closes the whole dome in rain are the game's, computed as its
// shader does, and the light is ours. Thin cloud takes the sun as the sprites do (game_clouds_ps.hlsl); as the weather's
// overcast thickens the deck, the sun's direct light gives way to the dim, even light a thick deck lets through.
#include "common.hlsli"
#include "scatter.hlsli"
#include "sky.hlsli"
#include "cloud_light.hlsli"

Texture2D<float4> game_base : register(t11);        // the game's t0: x the density's weight, y the flow's strength, z the edge's softness
Texture2D<float4> game_flow : register(t12);        // the game's t1: xy the distortion
Texture2D<float4> game_detail : register(t13);      // the game's t2: the density's detail
Texture2D<float4> game_normal : register(t14);      // the game's t3: the layer's normal map
Texture2D<float4> game_patches : register(t15);     // the game's t4: w the dark patches
SamplerState linear_wrap : register(s3);
cbuffer GameLayer : register(b9) { float4 game[76]; };      // the game's cb0

// The vertex shader's outputs in its registers.
struct Layer
{
    float4 position : SV_Position;
    float4 t0 : TEXCOORD0;
    float4 detail : TEXCOORD1;      // two detail coordinates
    float4 uv : TEXCOORD2;          // xy the layer, zw the parallax's offset
    float4 flow : TEXCOORD3;        // xy the distortion, zw the dark patches
    float4 base : TEXCOORD4;        // xy the density's weight
    float4 weather : TEXCOORD5;     // x the overcast, y the density's threshold
    float4 toward : TEXCOORD6;      // xyz the world direction from the game's camera, w its height over the horizon, 0 to 1
    float3 light : TEXCOORD7;       // the light in the normal map's space
};

struct Out
{
    float4 color : SV_Target0;
    float4 copy : SV_Target1;
};

float smooth01(float x) { x = saturate(x); return x * x * (3 - 2 * x); }

static const float kGameCloudHeight = 2000, kGameCloudReach = 30000;

Out main(Layer l)
{
    float horizon = min(smooth01(l.toward.w * 10), 1);
    float3 base = game_base.Sample(linear_wrap, l.base.xy).xyz;
    float2 offset = (game_flow.Sample(linear_wrap, l.flow.xy).xy - 0.5) * (base.y * game[72].w * 0.8 + game[72].w * 0.2);
    float3 a = game_detail.Sample(linear_wrap, l.detail.xy + offset).xyz;
    float4 b = game_detail.Sample(linear_wrap, l.detail.zw + offset);
    float3 c = game_detail.Sample(linear_wrap, l.uv.zw * (0.03 - a.y * 0.01) + l.uv.xy + offset * 0.5).xyz;
    float3 n = game_normal.Sample(linear_wrap, l.uv.xy + offset).xyz * 2 - 1;
    n.y *= game[73].y;
    float lit = saturate(saturate(2 * c.y * c.z) + c.x - 0.5);
    float facing = (1 - smooth01(dot(normalize(n), l.light) * 0.5 + 0.5)) * lit * lit;

    float density = (1 - horizon) * 0.2 + base.x * (b.z * a.z + (a.x - 0.5) * 0.15);
    float rim = saturate(2 * b.x * b.y);
    rim *= rim;
    float cover = horizon * saturate((density - l.weather.y) / (rim * lerp(game[28].y, game[28].z, base.z) + 0.05)) * game[28].x;
    float alpha = lerp(cover, 1, smooth01((game[27].z - 0.5) * 5));
    float patches = saturate((game_patches.Sample(linear_wrap, l.flow.zw).w - (1 - game[29].z)) / game[29].z) * game[29].w * game[75].z;

    float3 dir = normalize(l.toward.xyz);
    float3x3 to_world = transpose((float3x3)world_to_view);
    float3 origin = mul(to_world, -float3(world_to_view[0].w, world_to_view[1].w, world_to_view[2].w));
    float3 at = origin + dir * min(kGameCloudHeight / max(dir.y, 0.05), kGameCloudReach);
    float3 sun = sunset_glow(physical_sunlight(origin, at));
    float3 sky = sky_color * cloud_ambient;
    float cs = dot(dir, cloud_toward_sun);
    float3 thin = sun * (lerp(0.08, 1, facing * lerp(0.3, 1, 0.5 - 0.5 * cs)) / kPi + rim * 0.5 * henyey_greenstein(cs, 0.8))
        + sky * lerp(0.45, 0.9, facing);
    // A thick deck: the light on the ground, the sun's and the sky's, through a fifth to a third of the deck.
    float3 thick = lerp(0.15, 0.35, facing) * (sun * max(cloud_toward_sun.y, 0) / kPi + sky);
    float3 cloud = lerp(thin, thick, smooth01((l.weather.x - 0.3) * 2));
    float3 dark = cloud * 0.5;

    Out o;
    o.color = float4(alpha * (cloud - dark * patches) + dark * patches, alpha);
    o.copy = o.color;
    return o;
}
