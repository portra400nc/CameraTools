// The game's clouds under the physical sky, drawn in place of their pixel shader (653aaf646d61ac97) with their geometry:
// the shape and the opacity are the game's, computed as its shader does, and the light is ours, as our painted layer
// takes it. The game's vertex shader colors each sprite from its artist's sky colors; here the cloud texture's red, how
// far a pixel faces the sun, sets how deep the sunlight has gone, and its green, the bright rim, lets more through, so
// the clouds take the physical sun or moon through the air at their height and the sky's light from above. Toward the
// horizon they fade into the physical sky behind them, where the game's faded into its fog color.
#include "common.hlsli"
#include "scatter.hlsli"
#include "sky.hlsli"
#include "cloud_light.hlsli"

Texture2D<float4> view_sun_rayleigh : register(t1);
Texture2D<float4> view_sun_mie : register(t3);
Texture2D<float4> view_moon_rayleigh : register(t4);
Texture2D<float4> view_moon_mie : register(t5);
Texture2D<float4> view_rest : register(t6);
Texture2D<float4> game_flow : register(t11);        // the game's t0: the distortion the cloud texture is read through
Texture2D<float4> game_cloud : register(t12);       // the game's t1: r faces the sun, g the rim, b the dissolve order, a the cover
SamplerState linear_wrap : register(s3);
cbuffer GameCloud : register(b9) { float4 game[148]; };    // the game's cb0

// The vertex shader's outputs in its registers (TEXCOORD0 is unused here).
struct Sprite
{
    float4 position : SV_Position;
    float4 t0 : TEXCOORD0;
    float4 uv : TEXCOORD1;          // xy the cloud texture, zw the distortion
    float4 toward : TEXCOORD2;      // xyz the world direction from the game's camera, w its height over the horizon, 0 to 1
    float4 edge : TEXCOORD3;        // y and z the dissolve's band, w the dissolve
};

struct Out
{
    float4 color : SV_Target0;
    float4 copy : SV_Target1;
};

float smooth01(float x) { x = saturate(x); return x * x * (3 - 2 * x); }

float3 air_light(float3 view)
{
    float2 uv = sky_view_uv(view);
    float cs = dot(view, sky_toward_sun), cm = dot(view, sky_toward_moon);
    return view_rest.SampleLevel(linear_wrap, uv, 0).rgb
        + view_sun_rayleigh.SampleLevel(linear_wrap, uv, 0).rgb * sky_rayleigh_phase(cs) + view_sun_mie.SampleLevel(linear_wrap, uv, 0).rgb * sky_mie_phase(cs)
        + view_moon_rayleigh.SampleLevel(linear_wrap, uv, 0).rgb * sky_rayleigh_phase(cm) + view_moon_mie.SampleLevel(linear_wrap, uv, 0).rgb * sky_mie_phase(cm);
}

// How high the game's clouds stand, for the air their light comes through, and how far out a sprite counts at most.
static const float kGameCloudHeight = 2000, kGameCloudReach = 30000;

Out main(Sprite s)
{
    float3 flow = game_flow.Sample(linear_wrap, s.uv.zw).xyz;
    float4 tex = game_cloud.Sample(linear_wrap, s.uv.xy + (flow.xy - 0.5) * flow.z * game[146].y);

    float low = max(s.edge.w - s.edge.y, 0);
    float2 high = min(s.edge.yz + s.edge.w, 1);
    float open = 1 - game[147].y;
    float dissolve = smooth01((tex.z - (open + low)) / (open + high.x - (open + low)));
    float alpha = tex.w * dissolve * smooth01((s.toward.w + 0.1) * 5) * smooth01(game[27].w * 10) * game[146].w;
    clip(alpha - 0.01);

    float3 dir = normalize(s.toward.xyz);
    float3x3 to_world = transpose((float3x3)world_to_view);
    float3 origin = mul(to_world, -float3(world_to_view[0].w, world_to_view[1].w, world_to_view[2].w));
    float3 at = origin + dir * min(kGameCloudHeight / max(dir.y, 0.05), kGameCloudReach);
    float3 sun = sunset_glow(physical_sunlight(origin, at));
    float3 sky = sky_color * cloud_ambient;

    // A sunlit face reflects as white matte would, the shaded side what the light scattered through the cloud brings,
    // the rim the forward scattering of the thin edges toward a viewer looking at the sun, and the sky's light from above
    // lights the tops more than the bases.
    // The texture's lit side faces the viewer most with the sun behind: toward the sun the viewer sees the shaded side.
    float facing = tex.x, rim = tex.y;
    float c = dot(dir, cloud_toward_sun);
    float through = lerp(0.08, 1, facing * lerp(0.3, 1, 0.5 - 0.5 * c)) / kPi + rim * rim * rim * 0.5 * henyey_greenstein(c, 0.8);
    float3 cloud = sun * through + sky * lerp(0.45, 0.9, facing);

    // The game's own fade into the horizon, but into the physical sky.
    float clear = smooth01(s.toward.w * 10);
    clear = lerp(clear, 1, smooth01((game[27].z - 0.4) * 3.333333));
    float3 color = lerp(air_light(dir) + sky_night_glow(dir), cloud, clear);

    Out o;
    o.color = float4(color, alpha);
    o.copy = o.color;
    return o;
}
