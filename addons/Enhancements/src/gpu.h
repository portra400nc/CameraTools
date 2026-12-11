// The D3D11 side. Render thread only. Everything here works on the native immediate context, which bypasses ReShade's
// hooks, so our own calls never come back to us as events.
//
// The mirror rule: the add-on never creates a view on a resource it does not own. Game data comes in and goes out
// through CopyResource between the game's resource and a Mirror with the same description.
#pragma once

#include "../core/accumulate.h"
#include "../core/caustics.h"
#include "../core/character_light.h"
#include "../core/compare.h"
#include "../core/dng.h"
#include "../core/dof.h"
#include "../core/flare.h"
#include "../core/grade.h"
#include "../core/light.h"
#include "../core/night_lamps.h"
#include "../core/plan.h"
#include "../core/sky.h"
#include "../core/waves.h"

#include <unordered_map>
#include <d3d11_1.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <vector>

namespace enhancements
{
    using Microsoft::WRL::ComPtr;

    class TraceGpu;     // trace_gpu.h
    struct TraceFrame;
    struct TraceSave;   // core/trace_files.h

    // Our shaders declare registers only inside these ranges, and StateGuard saves and restores exactly these.
    constexpr UINT kSrvSlots = 15;      // t0..t14; the trace kernel uses t0..t6, the gather kernel t0..t8, the reflection kernel t0..t12, and all three t11
    constexpr UINT kSamplerSlots = 5;   // s0..s4
    constexpr UINT kCbSlots = 5;        // b0..b4
    constexpr UINT kUavSlots = 6;       // u0..u5, u5 the reflection kernel's sums; before it u0..u4, compute only: the trace kernels' history and counters, the gather's two buffers, and
                                        // the traced lights' visibility
    constexpr UINT kSoSlots = D3D11_SO_BUFFER_SLOT_COUNT;
    constexpr UINT kClassInstances = 256;

    // The physical sky to draw this frame: its air's tables, its lights, the moon's face and the stars' axes, at its scale.
    struct SkyDraw
    {
        std::shared_ptr<const Atmosphere> atmosphere;
        SkyRequest request;
        Vec3f scale {};             // sky_scale's
        bool stars = false;         // the moon and the stars' axes are known
        Vec3f moon_north {};
        std::array<Vec3f, 3> axes {};
        float moon_phase = 0;
        SkyLight cloud_light;       // cloud_light's at the clouds' base
        float aerial = 0;           // PhysicalSkySettings::aerial
        float vegetation = 1;       // Celestial::vegetation_scale
        float auto_share = 1;       // auto_exposure_share's
        float overcast = 0;         // how overcast the clouds make the sky, 0 to 1
    };

    // Captures, on construction, the pipeline state our work can change, nulls the stages we never use (GS, HS, DS and
    // stream output), and puts everything back on destruction: IA input layout and topology; VS/PS/GS/HS/DS/CS with
    // class instances; VS/PS/CS SRVs, samplers, and constant buffers through *GetConstantBuffers1 so first-constant
    // offsets survive; CS UAVs; stream-output targets; RTVs and DSV; all viewports and scissor rects; blend state,
    // factor, sample mask; depth-stencil state and stencil ref; rasterizer state.
    //
    // The tripwire: render target 0, the depth view, the pixel shader and the compute shader are sampled before the
    // capture and after the restore. If any differs, moved names it, and the shell disarms the add-on.
    class StateGuard
    {
    public:
        StateGuard(ID3D11DeviceContext1 *context, const char *&moved);
        ~StateGuard();
        StateGuard(const StateGuard &) = delete;
        StateGuard &operator=(const StateGuard &) = delete;

    private:
        struct Stage
        {
            ID3D11ShaderResourceView *srvs[kSrvSlots] = {};
            ID3D11SamplerState *samplers[kSamplerSlots] = {};
            ID3D11Buffer *cbs[kCbSlots] = {};
            UINT cb_first[kCbSlots] = {}, cb_count[kCbSlots] = {};
        };
        template <class Shader>
        struct Bound
        {
            Shader *shader = nullptr;
            ID3D11ClassInstance *instances[kClassInstances] = {};
            UINT count = kClassInstances;
        };

        ID3D11DeviceContext1 *context_;
        const char *&moved_;
        ID3D11RenderTargetView *tripwire_rtv_ = nullptr;
        ID3D11DepthStencilView *tripwire_dsv_ = nullptr;
        ID3D11PixelShader *tripwire_ps_ = nullptr;
        ID3D11ComputeShader *tripwire_cs_ = nullptr;

        ID3D11InputLayout *input_layout_ = nullptr;
        D3D11_PRIMITIVE_TOPOLOGY topology_ = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
        Bound<ID3D11VertexShader> vs_;
        Bound<ID3D11PixelShader> ps_;
        Bound<ID3D11GeometryShader> gs_;
        Bound<ID3D11HullShader> hs_;
        Bound<ID3D11DomainShader> ds_;
        Bound<ID3D11ComputeShader> cs_;
        Stage vs_stage_, ps_stage_, cs_stage_;
        ID3D11UnorderedAccessView *cs_uavs_[kUavSlots] = {};
        ID3D11Buffer *so_targets_[kSoSlots] = {};
        ID3D11RenderTargetView *rtvs_[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
        ID3D11DepthStencilView *dsv_ = nullptr;
        D3D11_VIEWPORT viewports_[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE] = {};
        UINT viewport_count_ = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
        D3D11_RECT scissors_[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE] = {};
        UINT scissor_count_ = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
        ID3D11BlendState *blend_ = nullptr;
        FLOAT blend_factor_[4] = {};
        UINT sample_mask_ = 0;
        ID3D11DepthStencilState *depth_stencil_ = nullptr;
        UINT stencil_ref_ = 0;
        ID3D11RasterizerState *rasterizer_ = nullptr;
    };

    // The bytes one of our textures holds, summed over all of them for the memory notes in ReShade.log. Moving one hands its
    // bytes over; the render thread alone makes and frees textures, so the sum needs no lock.
    class Footprint
    {
    public:
        Footprint() = default;
        Footprint(Footprint &&other) noexcept : bytes_(other.bytes_) { other.bytes_ = 0; }
        Footprint &operator=(Footprint &&other) noexcept
        {
            if (this != &other)
            {
                total_ -= bytes_;
                bytes_ = other.bytes_;
                other.bytes_ = 0;
            }
            return *this;
        }
        ~Footprint() { total_ -= bytes_; }
        void set(uint64_t bytes) { total_ += bytes - bytes_; bytes_ = bytes; }
        uint64_t bytes() const { return bytes_; }
        static uint64_t total() { return total_; }

    private:
        uint64_t bytes_ = 0;
        static inline uint64_t total_ = 0;
    };

    // Our texture with a game resource's description, in the typeless family of its format, plus the SRV (and for a
    // render target, RTV) bind flags we need. sync() recreates it when the description changed, which is how
    // render-size changes are followed.
    class Mirror
    {
    public:
        // view_format is the format the game viewed the resource with. false when creation failed; the caller skips its
        // pass and reports ENHANCEMENTS_ERROR_TEXTURE.
        bool sync(ID3D11Device *device, ID3D11Resource *like, DXGI_FORMAT view_format, bool render_target);
        void copy_from(ID3D11DeviceContext *context, ID3D11Resource *game) const { context->CopyResource(texture_.Get(), game); }
        void copy_to(ID3D11DeviceContext *context, ID3D11Resource *game) const { context->CopyResource(game, texture_.Get()); }
        // One texel into a texture of the same format family. The mirror is never a depth-stencil resource, so unlike the
        // game's depth it may be copied from in part.
        void copy_texel_to(ID3D11DeviceContext *context, ID3D11Resource *destination, Pixel at) const
        {
            const D3D11_BOX box = { at.x, at.y, 0, at.x + 1, at.y + 1, 1 };
            context->CopySubresourceRegion(destination, 0, 0, 0, 0, texture_.Get(), 0, &box);
        }

        ID3D11ShaderResourceView *srv() const { return srv_.Get(); }                 // depth: R32_FLOAT_X8X24_TYPELESS
        ID3D11ShaderResourceView *stencil_srv() const { return stencil_srv_.Get(); } // depth only: X32_TYPELESS_G8X24_UINT
        ID3D11RenderTargetView *rtv() const { return rtv_.Get(); }
        ID3D11Texture2D *texture() const { return texture_.Get(); }
        Size size() const { return { desc_.Width, desc_.Height }; }
        uint64_t bytes() const { return footprint_.bytes(); }
        // Frees the texture. The next sync makes it again.
        void release() { *this = Mirror {}; }

    private:
        D3D11_TEXTURE2D_DESC desc_ {};
        DXGI_FORMAT view_format_ = DXGI_FORMAT_UNKNOWN;
        Footprint footprint_;
        ComPtr<ID3D11Texture2D> texture_;
        ComPtr<ID3D11ShaderResourceView> srv_, stencil_srv_;
        ComPtr<ID3D11RenderTargetView> rtv_;
    };

    // The most layers a Scratch array holds: the depth of field's near bands, their radii and the splits between them.
    constexpr UINT kScratchLayers = 6;

    // Our texture with no game counterpart, at the render size or a fraction of it, for results passed between our own
    // draws. sync() recreates it when the size changed.
    class Scratch
    {
    public:
        // false when creation failed; the caller skips its pass and reports ENHANCEMENTS_ERROR_TEXTURE. With mips, the
        // texture has its whole mip chain for GenerateMips, its SRV all of it, and its RTV level 0. With uav, it also has a
        // UAV of level 0 for a compute shader. With more than one layer, it is an array of that many, its SRV a
        // Texture2DArray of all of them, and each layer has an RTV of its level 0.
        bool sync(ID3D11Device *device, Size size, DXGI_FORMAT format, bool mips = false, bool uav = false, UINT layers = 1);
        ID3D11ShaderResourceView *srv() const { return srv_.Get(); }
        ID3D11RenderTargetView *rtv() const { return rtv_.Get(); }
        ID3D11RenderTargetView *rtv(UINT layer) const { return layer == 0 ? rtv_.Get() : layer_rtvs_[layer - 1].Get(); }
        ID3D11UnorderedAccessView *uav() const { return uav_.Get(); }
        ID3D11Texture2D *texture() const { return texture_.Get(); }
        // Frees the texture. The next sync makes it again.
        void release() { *this = Scratch {}; }
        uint64_t bytes() const { return footprint_.bytes(); }

    private:
        Footprint footprint_;
        Size size_;
        DXGI_FORMAT format_ = DXGI_FORMAT_UNKNOWN;
        bool mips_ = false, uav_wanted_ = false;
        UINT layers_ = 1;
        ComPtr<ID3D11Texture2D> texture_;
        ComPtr<ID3D11ShaderResourceView> srv_;
        ComPtr<ID3D11RenderTargetView> rtv_;
        ComPtr<ID3D11RenderTargetView> layer_rtvs_[kScratchLayers - 1];
        ComPtr<ID3D11UnorderedAccessView> uav_;
    };

    // A texture with its whole mip chain that our shaders draw a level at a time: each level has an RTV, and an SRV of it
    // alone to read while the next is drawn; the whole SRV reads them all.
    class Pyramid
    {
    public:
        static constexpr UINT kMaxLevels = 16;
        // false when creation failed, as Scratch::sync.
        bool sync(ID3D11Device *device, Size size, DXGI_FORMAT format);
        ID3D11ShaderResourceView *srv() const { return srv_.Get(); }
        ID3D11ShaderResourceView *srv(UINT level) const { return level_srvs_[level].Get(); }
        ID3D11RenderTargetView *rtv(UINT level) const { return level_rtvs_[level].Get(); }
        UINT levels() const { return levels_; }
        // A level's size: each halves the one below, rounded down, as mips do.
        Size size(UINT level) const { return { std::max(1u, size_.width >> level), std::max(1u, size_.height >> level) }; }
        uint64_t bytes() const { return footprint_.bytes(); }
        // Frees the texture. The next sync makes it again.
        void release() { *this = Pyramid {}; }

    private:
        Footprint footprint_;
        Size size_;
        DXGI_FORMAT format_ = DXGI_FORMAT_UNKNOWN;
        UINT levels_ = 0;
        ComPtr<ID3D11Texture2D> texture_;
        ComPtr<ID3D11ShaderResourceView> srv_;
        ComPtr<ID3D11ShaderResourceView> level_srvs_[kMaxLevels];
        ComPtr<ID3D11RenderTargetView> level_rtvs_[kMaxLevels];
    };

    // A back buffer copy for the comparison capture in a CPU-readable texture, read presents later so the copy is done
    // and mapping it does not wait on the GPU.
    class Staging
    {
    public:
        // false when the back buffer is not 8-bit RGBA or BGRA, is multisampled, or the texture failed.
        bool copy_from(ID3D11Device *device, ID3D11DeviceContext *context, ID3D11Resource *back_buffer);
        // Empty when the map failed, or with D3D11_MAP_FLAG_DO_NOT_WAIT in flags while the GPU has not finished the copy.
        std::optional<RawFrame> read(ID3D11DeviceContext *context, UINT flags = 0) const;
        bool copied() const { return texture_ != nullptr; }

    private:
        D3D11_TEXTURE2D_DESC desc_ {};
        PixelOrder order_ = PixelOrder::rgba;
        ComPtr<ID3D11Texture2D> texture_;
    };

    // A texture of ours copied into a CPU-readable texture of its description, read presents later so the copy is done
    // and mapping it does not wait on the GPU. Its rows come back packed, top row first.
    class Readback
    {
    public:
        enum class Read : uint8_t { ok, not_ready, failed };

        // false when the format's texel size is unknown or the staging texture could not be made.
        bool copy_from(ID3D11Device *device, ID3D11DeviceContext *context, ID3D11Texture2D *source);
        // not_ready while the GPU has not finished the copy; failed when nothing was copied or the map failed. T is uint8_t,
        // or float for a float format, whose rows then come back as floats.
        template <class T>
        Read read(ID3D11DeviceContext *context, std::vector<T> &out) const;
        Size size() const { return { desc_.Width, desc_.Height }; }
        bool copied() const { return texture_ != nullptr; }
        void reset() { *this = Readback {}; }

    private:
        D3D11_TEXTURE2D_DESC desc_ {};
        uint32_t texel_bytes_ = 0;
        ComPtr<ID3D11Texture2D> texture_;
    };

    // Bytes a texel of a mirror's typeless format: 0 for a format Readback does not know.
    uint32_t texel_bytes(DXGI_FORMAT format);

    // "Call 0x887A0001", for logs.
    std::string hresult_text(const char *call, HRESULT hr);

    // A debug snapshot, decoded by its own view so a view change at a frame boundary cannot misread it.
    // Two exist: pending is filled during a frame, shown is what reshade_present draws. present swaps them, because
    // ReShade's present event (where the frame rolls) fires before reshade_present (where the composite runs).
    struct Snapshot
    {
        View view = View::off;      // off: nothing to show
        bool found = false;         // false with a view: the entry was missing, the composite shows the "missing" pattern
        std::string why;            // with found false: why, for the label, as the status line says it; empty for "missing"
        Mirror image;
    };

    // What the display place's bloom step leaves for the back buffer: the frame's settings and camera, how its main depth is
    // stored, and its count, which turns the gather's spiral.
    struct DofDisplayFrame
    {
        DepthOfFieldSettings settings;
        Camera camera {};
        bool flip = true;
        Size render;
        uint64_t frame = 0;
    };

    // What the lens flare's bloom step leaves for the back buffer: its settings and where its source falls on the picture.
    struct FlareDisplayFrame
    {
        FlareSettings settings;
        FlareSun sun;
        bool flip = true;       // the game's targets are stored upside down, as the tone map's output the scene place draws on is
    };

    // What a DNG develops from at the tone map draw (core/dng.h). The frames point into what the frame's bloom step left.
    struct DngDevelop
    {
        bool sum = false;                       // the accumulator presented this frame: the source is its sum's own average
        float gain = 1;                         // multiplies that average, as it did the present's
        const DofDisplayFrame *dof = nullptr;   // the depth of field the frame defers to the back buffer, to run on it in HDR
        DngGrade grade;
        bool game_grade = false;                // copy_game_grade copied this draw's grade
        bool bloom = true;                      // the draw's shader adds the bloom
        const FlareDisplayFrame *flare = nullptr;   // the lens flare the frame draws, to add
    };

    class Gpu
    {
    public:
        // Creates our shaders from the embedded DXBC, the samplers, the constant buffer and the fixed states.
        // false: ENHANCEMENTS_ERROR_SHADER.
        bool init(ID3D11Device *device, ID3D11DeviceContext *context);
        bool ready() const { return context_ != nullptr; }
        // " GPU memory in use: ..." of the adapter's local and shared memory, for a log line; empty where DXGI cannot say.
        std::string memory_note() const;
        // The gather's fit (shaders/gather_fit.hlsli): the noise of its averages, before the filter, then the fit from the two
        // targets of the filter's second pass into gather_fit_ and gather_refined_.
        void draw_gather_noise(Size render);
        void draw_gather_fit(Size render, const Scratch &bounce, const Scratch &sky);
        // Frees the targets a screenshot leaves at its size, which play may never make again: the supersampling sum, the
        // DNG's, the gather's, the trace's own, the traced albedo, the caustics' light and the depth of field's chain and
        // display copies (after a lens-sampled 4K shot about 1.7 GB with the trace's). Play makes again, at its size,
        // whichever it uses. The Deck's GPU shares the RAM that the game fills over a long session.
        void release_shot_targets();
        ID3D11Device *device() const { return device_.Get(); }
        ID3D11DeviceContext1 *context() const { return context_.Get(); }

        // The ambient pass: mirror in the irradiance, normals and depth; draw raw occlusion into ao_; draw
        // out = in * level * lerp(1, blurred ao, strength) on world pixels and in elsewhere, where strength is
        // ao_strength, times foliage_ao_strength on grass, vegetation and foliage; copy out over the game's irradiance.
        // With physical, in's color is the physical sky's for the pixel's normal at in's luminance. Empty when a texture of
        // ours failed. overcast, 0 to 1, grays the game's reflections on world pixels, whose probes see no clouds.
        std::optional<GameCall> run_ambient(const FrameMap &map, const AmbientSettings &settings, const Camera &camera, bool flip,
            const SkyMap *physical = nullptr, float reflection_scale = 1, float overcast = 0);

        // At the game's shadow-mask draw, before it runs: copies the draw's pixel shader constants b0 to b3 into our own
        // buffers for this frame's sun-shadow pass and into frame's staging buffer for sun_constants, and the atlas into
        // its mirror. false when the draw's buffers are not the sizes kSunCbufferBytes names; then nothing is copied.
        bool gather_sun(const Texture &atlas, uint64_t frame);

        // The newest constants staged one or two frames before frame whose copy the GPU has finished, read without
        // waiting. Empty when neither has finished.
        std::optional<SunCbuffers> sun_constants(uint64_t frame);

        // At the combine step's first draw, before it runs: copies row 0 of the draw's pixel shader constant buffers b0 and
        // b3, the sun's color and shading direction (core/light.h), into frame's staging buffer, and keeps the four
        // buffers' sizes. combine_constants reads the newest the GPU has finished, without waiting, as sun_constants does.
        void gather_combine(uint64_t frame);
        std::optional<CombineConstants> combine_constants(uint64_t frame);

        // The constants gather_sun staged at frame, read without waiting, for the scene capture, which reads its frame's two
        // presents later. Empty while the GPU has not finished the copy, or when frame's are no longer staged: the
        // shadow-mask draw did not match that frame, or a frame since took its stage. sun_staged says which.
        std::optional<SunCbuffers> sun_constants_of(uint64_t frame);
        bool sun_staged(uint64_t frame) const;

        // Our shared fixed states: a blend state that writes no render target and a depth-stencil state with depth and
        // stencil off.
        ID3D11BlendState *no_write() const { return no_write_.Get(); }
        ID3D11DepthStencilState *no_depth() const { return no_depth_.Get(); }

        // The sun-shadow pass: mirror in the shadow mask, normals and depth; draw raw sun visibility into sun_ from the
        // atlas and the constants gather_sun copied this frame, with a penumbra that widens with the distance to the
        // blockers; draw out = (blurred visibility, in.y) on world pixels and in elsewhere; copy out over the game's
        // shadow mask. sun gives the cascades in use and the atlas's grid. Empty when gather_sun copied nothing this frame
        // or a texture of ours failed.
        std::optional<GameCall> run_sun_shadows(const FrameMap &map, const SunShadowSettings &settings, const Camera &camera,
            const SunShadowConstants &sun, bool flip);

        // The contact-shadow pass: mirror in the shadow mask, normals and depth; draw raw sun visibility into contact_ by
        // marching each world pixel toward the sun through the depth buffer; draw out = (min(in.x, lerp(1, blurred
        // visibility, strength)), in.y) on world pixels and in elsewhere; copy out over the game's shadow mask.
        // Empty when a texture of ours failed.
        std::optional<GameCall> run_contact_shadows(const FrameMap &map, const ContactShadowSettings &settings, const Camera &camera, bool flip);

        // The wetness pass, at the first draw that reads the finished G-buffer: mirror in the albedo, specular, smoothness,
        // material id, normals and depth; draw them wet, by amount, into mirrors of the albedo, specular and smoothness on
        // world pixels and as they were elsewhere; copy those over the game's. Does nothing while amount is 0. Empty when a
        // texture of ours failed.
        std::optional<GameCall> run_wetness(const FrameMap &map, const WetnessSettings &settings, float amount, const Camera &camera, bool flip);

        // The light-shaft pass: mirror in the HDR scene and depth; march each half-size ray through the mist into shafts_
        // and shafts_meters_, with the sun's visibility at each step from the atlas and the constants gather_sun copied this
        // frame; draw out = in * T + in-scatter at full size from a 4x4 window of the march; copy out over the game's HDR
        // scene. sun gives the cascades in use and the atlas's grid. With view, the in-scatter alone also goes into
        // shafts_view_ for snapshot_light_shafts. Empty when gather_sun copied nothing this frame or a texture of ours failed.
        std::optional<GameCall> run_light_shafts(const FrameMap &map, const LightShaftSettings &settings, const Camera &camera,
            const SunShadowConstants &sun, bool flip, bool view);
        // The scene's light: lifts the tone map's output in place by 2 ^ exposure_ev, keeping black and white. Returns what
        // moved the game's state, if anything did; ran is whether it drew.
        const char *run_scene_light(const FrameMap &map, float exposure_ev, bool &ran);

        // Rain over the scene: mirror in the HDR scene and depth; draw splashes on near ground and the lightning's flash and
        // bolt into scene_out_, then blend the falling drops over it, one instance a cell of rain_layers.hlsli's layers,
        // amount the share of cells holding a drop, on seconds of the game's clock and slanted by the wind; copy out over the
        // game's HDR scene. The drops glow with camera's main light where sun, when given, lets this frame's atlas light them.
        std::optional<GameCall> run_rain(const FrameMap &map, float amount, const Lightning &lightning, const Camera &camera, bool flip, float seconds, float wind_radians,
            const SunShadowConstants *sun);

        // The atmosphere pass: mirror in the HDR scene and depth; draw out = in * T + (sky + sun * sun_scatter * phase) *
        // (1 - T) on pixels with depth, where T is the transmittance of the height-fading haze along the view ray, and in
        // on the sky; copy out over the game's HDR scene. The mist's banks have drifted drift_x and drift_z meters along world
        // x and z. Empty when a texture of ours failed.
        // The traced foliage pass: the HDR scene's grass and leaves times the shade the trace's apply draw wrote at this
        // frame's combine step, which the game's foliage lighting does not take from the irradiance and the mask. Keeps the
        // scene when the trace wrote none this frame. Empty when a texture of ours failed.
        std::optional<GameCall> run_traced_foliage(const FrameMap &map, float leaf_light, const Camera &camera, bool flip);
        // Light through leaves' copy at the combine step, after our passes: each grass and leaf pixel's albedo and its sun
        // visibility in the shadow mask into leaves_. false when an entry or a texture of ours is missing.
        bool capture_leaves(const FrameMap &map, std::string &why);
        // At the combine step: the grass pass's blades and ground, for run_grass at the bloom step.
        bool capture_grass(const FrameMap &map);
        // For the bound game grass draw, layers (1 or 2) sets of copies of its vertex shader's constants that move, turn
        // and shrink its blades; bind_grass_layer binds one set in their place, for draw_grass_layer or the scene capture's
        // replay. Call them inside a StateGuard. false when a buffer of ours failed or the draw binds too little.
        bool prepare_grass_layers(uint32_t layers);
        // The grass port: the bound game grass draw drawn again copies times at each blade by grass_port_vs.hlsl and
        // grass_port_ps.hlsl, with the game's own mesh or a clump in its vertex layout (tools/grass_port.py's .gpm) and BC7
        // or RGBA8 albedo. grass_bindings says whether the bound indexed indirect draw is the game's grass: a 44-byte
        // vertex buffer and its visible list and instances (structured, 8 and 32 bytes) at t4 and t5, or at t1 and t2
        // (low_slots). load_grass_clump makes the clump. bind_grass_port binds all for the draw, with grass_port_args() its
        // indirect arguments.
        bool grass_bindings(bool &low_slots);
        bool load_grass_clump(const std::string &mesh, const std::string &dds, std::string &why);
        bool grass_clump_ready() const { return grass_port_vb_ != nullptr; }
        bool bind_grass_port(ID3D11Buffer *args, UINT offset, bool low_slots, bool clump, uint32_t copies, float height = 1);
        // The bound game grass draw's own mesh copies times over (grass_copy_vertices_cs.hlsl and
        // grass_copy_indices_cs.hlsl), bound in its place for the game's own shaders to draw with grass_port_args(). false
        // when the draw's mesh is not one we copy: a 44-byte vertex buffer of at most kGrassSourceBytes and 16-bit indices.
        bool bind_grass_copies(ID3D11Buffer *args, UINT offset, uint32_t copies);
        ID3D11Buffer *grass_port_args() const { return grass_port_args_.Get(); }
        // The port's shaders and their bytecode, for the shader registry, so the scene capture streams the port's clumps.
        uint64_t grass_port_vs() const { return reinterpret_cast<uintptr_t>(grass_port_vs_.Get()); }
        uint64_t grass_port_ps() const { return reinterpret_cast<uintptr_t>(grass_port_ps_.Get()); }
        static const void *grass_port_vs_code(size_t &size);
        static const void *grass_port_ps_code(size_t &size);
        void bind_grass_layer(uint32_t layer);
        void draw_grass_layer(ID3D11Buffer *args, UINT offset) { context_->DrawIndexedInstancedIndirect(args, offset); }
        // Darker blade roots, from what capture_grass found this frame. Keeps the scene without that copy. Empty when a
        // texture of ours failed.
        std::optional<GameCall> run_grass(const FrameMap &map, float roots, const Camera &camera, bool flip);
        // Light through leaves: the sun's light grass and leaves let through, by strength, added to the HDR scene where
        // capture_leaves found them this frame. Keeps the scene without that copy. Empty when a texture of ours failed.
        std::optional<GameCall> run_transmission(const FrameMap &map, float strength, float leaf_light, float leaf_brightness, float leaf_saturation,
            const Camera &camera, bool flip);
        std::optional<GameCall> run_atmosphere(const FrameMap &map, const AtmosphereSettings &settings, const Camera &camera, bool flip, float drift_x, float drift_z);
        // The cloud layer: bake the cells around the camera into cloud_map_, march the slab at half size into cloud_rays_
        // with the game's camera constants gather_sun copied, and lay the result over the sky's pixels. wind is the meters
        // the clouds drifted. Empty when gather_sun copied nothing this frame or a texture of ours failed.
        // The volume clouds' two noise textures, generated once on the GPU. false when one could not be made.
        bool make_cloud_noise();
        // cloud_pattern_ made from the pattern's embedded texture when the pattern changed. false for noise, or when the
        // texture could not be made.
        bool sync_cloud_pattern(CloudPattern pattern);
        // The clouds' shadows over the world's sun visibility, from last frame's weather map; keeps the game's mask until the
        // clouds have drawn once.
        std::optional<GameCall> run_cloud_shadows(const FrameMap &map, const CloudSettings &settings, const Camera &camera, const float wind[2], bool flip);
        // Meters the wind has carried the clouds in all, which the RDR2 style's weather evolves by.
        void set_cloud_travel(float meters) { cloud_travel_ = meters; }
        // With physical, the clouds take its sunlight or moonlight at their height in place of the camera's sun. With
        // full, as while a screenshot accumulates, they march every pixel at the full size.
        std::optional<GameCall> run_clouds(const FrameMap &map, const CloudSettings &settings, const Camera &camera,
            const float wind[2], uint64_t frame, bool flip, const SkyDraw *physical, bool full);
        // The physical sky over the sky's pixels: the air's tables uploaded when the atmosphere is new, the view tables
        // drawn for this frame's lights, the sky, the sun and the moon drawn over the mirrored HDR scene, the stars added
        // where the sky shows, and the result copied over the game's. Empty when a texture of ours failed.
        // dome: draw_sky_dome drew the sky this frame, so the sky's pixels are kept.
        std::optional<GameCall> run_sky(const FrameMap &map, const SkyDraw &sky, const Camera &camera, bool flip,
            const std::vector<EnhancementsShotLight> &lamps, const SunShadowConstants *sun, bool dome);
        // A traced shot's lights added to the HDR scene behind their traced visibility; run_trace mirrored what it reads this frame.
        std::optional<GameCall> run_traced_lights(const FrameMap &map, const Camera &camera, bool flip, TraceGpu &trace);
        // The normals, albedo and material ids the character light pass reads at bloom, copied at the combine step while they
        // still hold the G-buffer.
        bool copy_character_gbuffer(const FrameMap &map);
        // Studio lighting for characters (enhancements.h, EnhancementsCharacterLights) over the HDR scene.
        // sun, this frame's sun constants, lets the world's light find the sun's shade on characters; null keeps them in the sun.
        // trace, with traced this frame's trace pass ran (and gathering its gather), lets the world's light take the traced
        // sun and sky at character pixels.
        std::optional<GameCall> run_character_light(const FrameMap &map, CharacterLightConstants light, const Camera &camera, bool flip,
            const SunShadowConstants *sun, const TraceGpu *trace, bool gathering);

        // The depth of field pass, last at the bloom step: mirror in the HDR scene and depth; draw the focus distance into
        // one of two 1x1 textures from the other, the setting's or the autofocus eased over seconds; the half-size source,
        // with scatter its highlights moved into the sprites' buffer by dof_scatter_cs.hlsl, and its mips, with the bokeh
        // contrast its lifted copy and that one's mips, its tiles and their dilation, the gather's far and near fields (the
        // far one's mips with the contrast), their post-filter, the sprites added into those, and the
        // composite at full size; copy it over the game's HDR scene. frame turns the gather's spiral. The focus is copied for
        // read_dof_focus when no copy waits. Empty when the projection has no focal length or a texture of ours failed.
        std::optional<GameCall> run_depth_of_field(const FrameMap &map, const DepthOfFieldSettings &settings, const Camera &camera, bool flip,
            float seconds, uint64_t frame);
        // The focus distance run_depth_of_field last copied, once the GPU has it, read without waiting.
        std::optional<float> read_dof_focus();
        // The auto exposure's metered stops, read back a few frames late; empty until a new value is ready.
        std::optional<float> read_auto_exposure();
        // The depth of field at the bloom step in the display place: the autofocus alone, from a mirror of the main depth that
        // run_depth_of_field_display reads later in the frame, its focus kept for it and copied for read_dof_focus. Empty
        // when the projection has no focal length or a texture of ours failed.
        std::optional<GameCall> run_dof_focus(const FrameMap &map, const DepthOfFieldSettings &settings, const Camera &camera, bool flip, float seconds,
            uint64_t frame);
        // The depth of field on the back buffer, after run_dof_focus in the same frame (shaders/dof_display.hlsli): mirror in the
        // back buffer; decode it into dof_display_ beside the main depth at its size, upright; the autofocus there at step 0,
        // which keeps the bloom step's focus and takes the back buffer's mean luminance; the passes run_depth_of_field runs,
        // at the back buffer's size; encode their composite into the mirror and copy it over the back buffer. ran says whether
        // it drew: not for a back buffer dof_display_transfer does not take, without run_dof_focus's depth of frame's size, or
        // when a texture of ours failed. Returns the state guard's finding, null when state came back intact.
        const char *run_depth_of_field_display(ID3D11Resource *back_buffer, const DofDisplayFrame &frame, bool &ran);

        // Copies the part of the back buffer within rect (left, top, right, bottom as shares of its size) aside, and
        // restore_keep copies it back, so what a pass draws over the whole back buffer leaves it as it was. false: nothing kept.
        bool save_keep(ID3D11Resource *back_buffer, const std::array<float, 4> &rect);
        void restore_keep(ID3D11Resource *back_buffer);

        // The lens flare at the bloom step: mirror in the main depth; draw its source's visibility into one of two 1x1 textures
        // from the other, eased over the setting's seconds of seconds, from the depth around the sun where it is on the picture
        // and, with atlas, the atlas and the constants gather_sun copied this frame around the camera; copy it for
        // read_flare_visibility when no copy waits. sun is where the sun falls, empty without one. Empty when a texture of
        // ours failed.
        std::optional<GameCall> run_flare_visibility(const FrameMap &map, const FlareSettings &settings, const Camera &camera,
            const std::optional<FlareSun> &sun, const SunShadowConstants *atlas, bool flip, float seconds);
        // The visibility run_flare_visibility last copied, once the GPU has it, read without waiting.
        std::optional<float> read_flare_visibility();
        // The lens flare on the back buffer, after run_flare_visibility in a frame (shaders/flare_ps.hlsl): mirror in the back
        // buffer; draw it with the flare screened over it into another mirror; copy that over the back buffer. ran says
        // whether it drew: not for a back buffer dof_display_transfer does not take, before any visibility, or when a texture
        // of ours failed. Returns the state guard's finding, null when state came back intact.
        const char *run_lens_flare(ID3D11Resource *back_buffer, const FlareDisplayFrame &frame, bool &ran);
        // The same on the tone map's output, at the tonemap-read step: before the game's first draw that reads it, so the HUD
        // and the mod's UI the game draws later stay clear of the flare.
        const char *run_lens_flare_scene(const FrameMap &map, const FlareDisplayFrame &frame, bool &ran);

        // A DNG's image at the game's tone map draw, into targets of ours that nothing else reads: dng_[0] the source,
        // present_ps.hlsl's average of the sum where it has weight, else the HDR scene; with develop.dof, the autofocus at
        // step 0 from the bloom step's focus into dng_focus_ and the depth of field's chain from the bloom step's depth into
        // dng_[1]; dng_ps.hlsl's bloom, matrix and exposure into the other; the flare added; and a copy for read_dng. false
        // when a copy still waits to be read, the map lacks the HDR scene, the depth of field has no depth of the frame's size
        // or a texture of ours failed. The game's resources, the back buffer and the depth of field's focus are only read.
        bool develop_dng(const FrameMap &map, const DngDevelop &develop);
        // That copy once the GPU has it, read without waiting: RGBA floats, rows as stored. not_ready until then.
        Readback::Read read_dng(std::vector<float> &rgba);

        // The pixel and the vertex shader bound now, as the handles ReShade's pipeline events name them by, or 0.
        uint64_t bound_pixel_shader() const;
        // Whether a domain shader is bound: the draw is tessellated.
        bool tessellated() const;
        // Whether the bound draw blends into resource as its first render target: a see-through draw into the scene.
        bool blends_into(uint64_t resource) const;
        uint64_t bound_vertex_shader() const;
        // The HDR scene physical water sees through and mirrors, and the shadow mask that lights its glints, copied at
        // the forward step of frame.
        void copy_water_scene(const FrameMap &map, uint64_t frame);
        // The physical sky's map (core/sky.h's physical_sky_map) that the clouds' sky map folds into the traced shot's, put
        // up again when version changed; no texels takes it down.
        void set_physical_sky(const std::vector<float> &texels, uint64_t version);
        // The traced shot's sky map with the clouds, kSkyMapSide square float4 texels as core/light.h's, while the volume
        // clouds drew in the last few frames over the physical sky's map; else null.
        ID3D11ShaderResourceView *traced_cloud_sky() const;
        // A draw of the game's, to draw again with a pixel shader of ours.
        struct GameDraw
        {
            bool indexed = false;   // DrawIndexedInstanced's arguments, else DrawInstanced's
            uint32_t count = 0, instances = 0, first = 0;
            int32_t vertex_offset = 0;
            uint32_t first_instance = 0;
            ID3D11Buffer *args = nullptr;   // an indirect draw's arguments, which then stand in for the counts above
            uint32_t args_offset = 0;
        };

        // One of the game's water draws, with its own geometry and state, drawn with our water pixel shader in place of
        // its own; the pixel shader's bindings are the game's again after. The first of a frame that has no copy of the
        // scene yet takes one. false, and nothing drawn, when no copy could be made or the sky's tables are not there. fine
        // for a traced shot's frames: the caustics on the water's own grid, not the live view's coarser one. sun: the shadow-mask
        // constants, so the glints take the light at the surface from the sun atlas; null leaves them the shadow mask's.
        bool draw_water(const GameDraw &draw, const FrameMap &map, const SkyDraw &sky, const PhysicalWaterSettings &water, const Camera &camera,
            bool flip, uint64_t frame, float seconds, float wind_radians, bool fine, const SunShadowConstants *sun);
        // The game's sky dome draw, drawn with our pixel shader in place of its own, so what the game draws over its sky
        // after it lands on the physical sky; the sky's tables are the last sky pass's. With game_direction, the dome's
        // vertex shader gives the direction (sky_dome_view_ps.hlsl), so the sky, sun and moon stay put as the camera
        // turns; else the pushed camera does (sky_dome_ps.hlsl). false, and nothing drawn, before the sky pass has made
        // the tables.
        bool draw_sky_dome(const GameDraw &draw, const FrameMap &map, const SkyDraw &sky, const Camera &camera, bool flip, bool game_direction);
        // One of the game's cloud draws after the dome, its sprites' (game_clouds_ps.hlsl) or, with layer, its painted
        // layer's (game_cloud_layer_ps.hlsl), drawn with our pixel shader in place of its own: the game's shape and cover in
        // the physical sky's light. camera's sky color is the sky's light from above. false, and nothing drawn, before the
        // sky pass has made the tables.
        bool draw_game_clouds(const GameDraw &draw, const FrameMap &map, const SkyDraw &sky, const Camera &camera, bool flip, bool layer);
        // The frame now starting: the sky camera (sky_camera_cs.hlsl) counts as known only in the frame it was found.
        void start_frame(uint64_t frame) { frame_ = frame; }
        // Copies the grade a tone map shader's layout names from the game's bound pixel shader constants at b0 into
        // game_grade_. Called at the game's tone map draw before any pass of ours draws, since a pass binds its own b0.
        // false when no constants are bound or they are too small for the layout.
        bool copy_game_grade(const GradeLayout &layout);
        // Asks for the grade copy_game_grade just copied, for the log; read_game_grade returns it some frames later.
        void request_game_grade();
        // The grade last asked for, once the GPU has it: the three rows of the color matrix, then exposure, bloom, gamma
        // and an unused float. Empty until then and after it was returned.
        std::optional<std::array<float, 16>> read_game_grade();
        // The tonemap pass, at the game's tone map draw: mirror in the HDR scene and the final bloom; draw the tone mapped,
        // encoded image into a mirror of the game's output; copy it over the output, and skip the game's draw. grade says
        // whether copy_game_grade copied this draw's grade; without it the shader uses its own. bloom says whether the
        // draw's shader adds the bloom. With the auto exposure on, it first meters the scene, the main depth's sky left out,
        // and eases the exposure's 1x1 target by frame_seconds' share, at once when frame is not the one after its last run.
        // Empty when a texture of ours failed, and the game's draw then runs.
        // hold_exposure keeps auto exposure at its last stops instead of metering this frame.
        std::optional<GameCall> run_tonemap(const FrameMap &map, const TonemapSettings &settings, bool grade, bool bloom, float frame_seconds,
            bool hold_exposure, uint64_t frame);

        // The accumulator at the bloom step, in tick's order: clear empties sum_; add mirrors in the HDR scene and draws it
        // times the cat's-eye weight of lens, with the weight in alpha, additively into sum_; present draws sum.rgb / sum.a
        // where sum.a > 0, and the scene elsewhere, and copies it over the game's HDR scene. Empty when a texture of ours
        // failed; then the sum is not to be trusted.
        // In shutter mode with a window above 1, present averages the window's video frames instead (present_trails).
        std::optional<GameCall> run_accumulate(const FrameMap &map, const AccumulateTick &tick, const AccumulateSettings &settings,
            const LensSample &lens, bool flip);
        // The video frames the shutter's last present averaged: below its window when the ring could not be made.
        uint32_t shutter_window() const { return shutter_window_; }
        // Frees the shutter's ring, up to 2 GB at 4K, once no shutter runs.
        void release_trails();
        // The highlight lift over a lens sample's HDR scene (shaders/lift.hlsli), before its gap fill and the sum.
        std::optional<GameCall> run_lift(const FrameMap &map, const AccumulateSettings &settings, const Camera &camera);

        // At the bloom step: copies the main depth's texel at into a CPU-readable texture for read_depth_texel. false when
        // a copy is still unread or a texture of ours failed.
        bool copy_depth_texel(const FrameMap &map, Pixel at);

        // The reversed depth copy_depth_texel copied, once the GPU has finished the copy, read without waiting. Empty while
        // it has not, or when nothing was copied.
        std::optional<float> read_depth_texel();

        // At present: shown = pending, and pending starts empty for next_view (found = false until its step copies it).
        void end_frame(View next_view);
        // At the pending view's snapshot step, when it has nothing to show: why, for its label (view_missing_why).
        void note_view_why(std::string why) { pending_.why = std::move(why); }

        // The trace pass, first at the combine step (trace_gpu.h): mirror in the normals, depth, shadow mask and diffuse
        // irradiance; dispatch frame's tiles of the trace kernel over trace's history; then, when frame.traced, draw
        // apply_trace_ps.hlsl's sun visibility into a mirror of the shadow mask (with settings.sun and a sun) and its
        // occlusion times level into a mirror of the irradiance (with settings.ao), and copy them over the game's. With
        // view, the history's averages also go into trace_view_ for snapshot_trace. With save, once the frame is traced, its
        // history, normals, depth and stencil, and the game's mask and irradiance as found, are copied for trace.read_save,
        // with save's other fields, and saved says whether they were. Empty when a texture of ours failed or the trace
        // failed, which then says why.
        // While frame gathers, the occlusion is the gather's: the apply draw writes only the sun, and the gather's draws
        // (gather_average_ps.hlsl, gather_filter_ps.hlsl and apply_gather_ps.hlsl) write the irradiance, and for a gather
        // view its picture into gather_view_. A save then also copies the view's albedo and what the draws wrote.
        std::optional<GameCall> run_trace(const FrameMap &map, const TraceFrame &frame, const TraceSettings &settings, const GatherSettings &gather, float leaf_light,
            const Camera &camera, bool flip, View view, const TraceSave *save, bool &saved, TraceGpu &trace);
        // A save while the trace pass does not run, its scene STALE: mirrors in this frame's normals, depth, shadow mask and
        // diffuse irradiance, and copies them with the history as it was for trace.read_save. Copies only; no pipeline
        // state changes. false when a mirror or a copy could not be made, or the map lacks an entry.
        bool save_trace(const FrameMap &map, const TraceSave &save, TraceGpu &trace);
        // At the bloom step, before any pass of ours: the HDR scene into the save the trace copied this frame.
        void save_trace_hdr(const FrameMap &map, TraceGpu &trace);

        // At the bloom step, before any pass of ours: mirrors in the HDR scene and the main depth and copies them for
        // read_frame. false when the map lacks one, a copy waits to be read, or a texture failed.
        bool copy_frame(const FrameMap &map);
        // The copies, once the GPU has them, read without waiting: R11G11B10_FLOAT and the depth's 8 bytes a texel, rows
        // packed, row 0 first. not_ready until then, failed when nothing was copied or a map failed; either way after ok
        // or failed the next copy_frame may copy again.
        Readback::Read read_frame(std::vector<uint8_t> &hdr, std::vector<uint8_t> &depth);

        // At the pending view's snapshot step: copies the entry into pending. false when the copy could not be made.
        bool snapshot(const Texture &entry);
        // The same for the light-shafts view, from what run_light_shafts drew for it this frame.
        bool snapshot_light_shafts();
        // The same for the trace pass's views, from what run_trace drew for view this frame.
        bool snapshot_trace(View view);

        // At reshade_present: draws shown over the back buffer through a mirror of it, with the view's name in the top-left
        // corner, then copies the mirror over it.
        // Returns the tripwire's finding, null when state came back intact.
        const char *composite(ID3D11Resource *back_buffer, bool flip);

        // The comparison capture's two copies, one per frame of a variant. slot is 0 or 1.
        bool copy_back_buffer(ID3D11Resource *back_buffer, uint32_t slot) { return copies_[slot].copy_from(device_.Get(), context_.Get(), back_buffer); }
        std::optional<RawFrame> read_back_buffer(uint32_t slot) const { return copies_[slot].read(context_.Get()); }
        // The view the frame that just ended snapshot, drawn as the composite draws it into a texture of size of our own,
        // and copied for read_view: a comparison variant's view, which the capture's back buffer copies do not show.
        // false, with moved null, when there is no view or a texture failed; moved names a binding the restore missed.
        bool copy_view(Size size, bool flip, const char *&moved);
        std::optional<RawFrame> read_view() const { return copies_[2].read(context_.Get()); }

    private:
        // The pixel shader resource slots a draw of the game's binds, which draw_in_place saves and puts back.
        static constexpr UINT kGameSlots = 35;
        // The stops the last tone map added, or null when it metered none.
        ID3D11ShaderResourceView *last_auto_exposure() const { return exposure_kept_ ? exposure_[exposure_at_ ^ 1].srv() : nullptr; }
        // Draws the game's draw with ps and srvs (kGameSlots of them) and our samplers and constants, at blend, or at the
        // game's own blend when null, and binds the game's pixel shader, its resources, samplers and b0 again after.
        void draw_in_place(const GameDraw &draw, ID3D11PixelShader *ps, ID3D11ShaderResourceView *const *srvs, ID3D11BlendState *blend);
        void draw_fullscreen(ID3D11PixelShader *shader, ID3D11ShaderResourceView *const *srvs, UINT srv_count, ID3D11RenderTargetView *target, Size size,
            ID3D11BlendState *blend = nullptr);
        void draw_fullscreen(ID3D11PixelShader *shader, ID3D11ShaderResourceView *const *srvs, UINT srv_count, ID3D11RenderTargetView *const *targets,
            UINT target_count, Size size, ID3D11BlendState *blend = nullptr);
        void upload(const struct Constants &constants);
        // The shutter's trails: the sum's average of video frame `frame` of the generation goes into the ring of the last
        // whole + 1, the window's running sum takes it in and lets the frame whole before it out, and the sum's average,
        // with that frame at the window's fraction, is drawn into scene_out_. false when a texture failed: the ring is freed.
        bool present_trails(const FrameMap &map, struct Constants &constants, uint32_t frame, float window);
        // Copies the normals and depth into their mirrors and syncs scratch, the pass's raw result, to the render size.
        // false when a texture of ours failed.
        bool mirror_gbuffer(const FrameMap &map, Scratch &scratch);
        bool mirror_gbuffer(const FrameMap &map);
        // The depth of field's targets for dof's sizes, its constants uploaded at b1, and its passes into out at size, over scene
        // and depth with focus's 1x1: the lens softness, the blur from the prefilter to the composite, and the glare, each when on.
        bool sync_dof_chain(const DofConstants &dof);
        bool upload_dof(const DofConstants &dof);
        bool upload_flare(const FlareConstants &flare);
        // The flare screened over target through mirrors of it, view_format as the target is viewed; flip when its rows run up
        // the screen.
        const char *draw_flare(ID3D11Resource *target, DXGI_FORMAT view_format, const FlareDisplayFrame &frame, bool flip, bool &ran);
        // After the autofocus drew into dof_focus_at_'s: copies it for read_dof_focus when no copy waits, keeps it for the
        // display place, and turns to the other for the next frame.
        void keep_dof_focus();
        void draw_dof_chain(const DofConstants &dof, ID3D11ShaderResourceView *scene, ID3D11ShaderResourceView *depth, const Scratch &focus,
            ID3D11RenderTargetView *out, Size size);
        void draw_dof_blur(const DofConstants &dof, ID3D11ShaderResourceView *scene, ID3D11ShaderResourceView *depth, const Scratch &focus,
            ID3D11RenderTargetView *out, Size size);

        ComPtr<ID3D11Device> device_;
        ComPtr<ID3D11DeviceContext1> context_;
        ComPtr<ID3D11VertexShader> fullscreen_vs_, dof_sprite_vs_, stars_vs_, rain_drops_vs_;
        ComPtr<ID3D11PixelShader> sky_view_ps_, sky_ps_, sky_dome_ps_, stars_ps_, aerial_lit_ps_, water_ps_, rain_ps_, rain_drops_ps_, scene_light_ps_, traced_foliage_ps_, leaf_capture_ps_, transmission_ps_;
        ComPtr<ID3D11BlendState> water_blend_;  // target 0: the color added; the others untouched
        ComPtr<ID3D11Buffer> night_lamps_constants_;  // core/night_lamps.h NightLamps at b4
        // The physical sky's air tables, R32G32B32A32_FLOAT, uploaded from sky_air_; the moon's face, R8G8B8A8_UNORM 512 a side;
        // the stars, two R32G32B32A32_FLOAT elements each.
        ComPtr<ID3D11Texture2D> sky_transmittance_, sky_multiple_, moon_face_;
        ComPtr<ID3D11ShaderResourceView> sky_transmittance_srv_, sky_multiple_srv_, moon_face_srv_, stars_srv_;
        ComPtr<ID3D11Buffer> stars_;
        uint32_t star_count_ = 0;
        std::shared_ptr<const Atmosphere> sky_air_;
        Scratch sky_view_[5];       // sky_view_ps.hlsl's tables, kSkyViewSize, R32G32B32A32_FLOAT
        // The physical sky's tables from atmosphere when it is not the one uploaded. false when a texture failed.
        bool sync_sky_tables(const std::shared_ptr<const Atmosphere> &atmosphere);
        ComPtr<ID3D11ComputeShader> dof_scatter_cs_, cloud_shape_cs_, cloud_sky_cs_, waves_rows_cs_, waves_columns_cs_;
        ComPtr<ID3D11PixelShader> ao_ps_, ambient_ps_, ambient_specular_ps_, contact_ps_, contact_shadows_ps_, sun_ps_, sun_shadows_ps_, atmosphere_ps_, cloud_map_ps_, clouds_ps_, cloud_sky_ps_, cloud_shadows_ps_, clouds_apply_ps_, clouds_resolve_ps_, clouds_painted_ps_,
            tonemap_ps_, view_ps_, accumulate_ps_, present_ps_, trails_delta_ps_, trails_ps_, lift_ps_, wetness_ps_, shafts_ps_, light_shafts_ps_, traced_lights_ps_, character_light_ps_, character_pool_ps_, character_pool_coarse_ps_, character_shadow_ps_, character_sun_ps_, grass_capture_ps_, grass_ps_, grass_apply_ps_, character_balance_ps_, character_balance_adapt_ps_, sky_dome_view_ps_, game_clouds_ps_, game_cloud_layer_ps_, sky_direction_ps_, apply_trace_ps_, gather_average_ps_, gather_filter_ps_, gather_noise_ps_, gather_fit_ps_, gather_refine_ps_,
            apply_gather_ps_, reflect_apply_ps_, dof_focus_ps_, dof_prefilter_ps_, dof_tiles_ps_, dof_dilate_ps_, dof_gather_ps_, dof_post_ps_, dof_composite_ps_, dof_soften_ps_, dof_glare_down_ps_, dof_glare_mip_ps_, dof_glare_ps_, dof_behind_ps_,
            dof_sprite_ps_, dof_lift_ps_, dof_display_in_ps_, dof_display_out_ps_, dof_near_ps_, dof_near_mask_ps_, dof_near_fill_ps_, flare_visibility_ps_, flare_ps_,
            dng_ps_, dng_flare_ps_, exposure_meter_ps_, exposure_adapt_ps_;
        ComPtr<ID3D11SamplerState> point_, linear_, lit_compare_, wrap_, anisotropic_wrap_;
        ComPtr<ID3D11Texture3D> lattice_;                   // noise_lattice(), R8_UNORM
        ComPtr<ID3D11ShaderResourceView> lattice_srv_;
        ComPtr<ID3D11Buffer> constants_;
        ComPtr<ID3D11Buffer> gather_apply_;    // core/trace.h's GatherApplyConstants, at b2 for the gather's draws
        ComPtr<ID3D11Buffer> dof_constants_;   // core/dof.h's DofConstants, at b1 for the depth of field's draws
        ComPtr<ID3D11Buffer> flare_constants_; // core/flare.h's FlareConstants, at b1 for the lens flare's draw
        ComPtr<ID3D11Buffer> sky_color_constants_;  // the physical sky's harmonics, at b2 for the ambient pass
        ComPtr<ID3D11Buffer> character_light_constants_; // core/character_light.h's CharacterLightConstants, at b1 for its pass
        Mirror character_normals_, character_albedo_, character_material_;
        Scratch character_shadow_;          // R8G8B8A8_UNORM: each light's raw visibility at character pixels
        Scratch character_sun_;             // R8_UNORM: the sun's raw visibility at character pixels
        Scratch character_pool_[3], character_pool_coarse_[3];  // R16G16B16A16_FLOAT: character_pool.hlsli's grids
        Scratch character_balance_meter_;   // 64x32 R32G32B32A32_FLOAT with mips: the world's and the characters' light around them
        Scratch character_balance_[2];      // 1x1 R32_FLOAT: the stops the characters' world light is scaled by, this frame's and the last's
        UINT character_balance_at_ = 0;
        bool character_gbuffer_ = false;    // the copies hold this frame's G-buffer
        ComPtr<ID3D11Buffer> game_grade_;      // shaders/tonemap_ps.hlsl's GameGrade, filled by copy_game_grade
        ComPtr<ID3D11Buffer> grade_stage_;     // game_grade_ for the CPU to read
        bool grade_staged_ = false;
        ComPtr<ID3D11Buffer> game_sun_[4];     // the game's b0 to b3 at its shadow-mask draw, bound at b1 to b4
        // Three, so a frame reads one of the two before it while it writes its own.
        struct SunStage
        {
            ComPtr<ID3D11Buffer> buffer;        // b0 to b3 back to back, CPU-readable
            uint64_t frame = 0;
            bool pending = false;               // copied and not yet read
        };
        std::array<SunStage, 3> sun_stages_;
        // The combine draw's row 0 of b0 and b3, 32 bytes, likewise, with the buffers' sizes.
        struct CombineStage
        {
            ComPtr<ID3D11Buffer> buffer;        // CPU-readable
            uint64_t frame = 0;
            bool pending = false;
            std::array<uint32_t, 4> bytes {};
        };
        std::array<CombineStage, 3> combine_stages_;
        std::optional<CombineConstants> combine_;   // the newest read
        bool sun_ready_ = false;
        uint64_t water_frame_ = ~0ull;          // the frame whose HDR scene copy_water_scene copied
        uint64_t marks_frame_ = ~0ull;          // the frame whose water marks draw_water cleared
        Mirror water_scene_;
        Mirror water_mask_;
        bool water_mask_copied_ = false;        // water_mask_ holds water_frame_'s shadow mask
        Mirror water_albedo_, water_irradiance_;
        Mirror water_depth_;                    // water_frame_'s depth as the first water draw found it, for its stencil's characters
        bool water_depth_copied_ = false;
        bool water_bed_copied_ = false;         // water_albedo_ and water_irradiance_ hold water_frame_'s albedo and diffuse irradiance
        Scratch water_marks_;
        Scratch water_mirror_;                  // R32G32_UINT: the ray each water pixel mirrors (reflect_common.hlsli) and, in a
                                                // traced shot, its bed's light (refract_common.hlsli), beside its mark
        ComPtr<ID3D11ShaderResourceView> mirror_sums_;  // the trace's reflect_sum while it traces the water's mirrored rays
        ComPtr<ID3D11ShaderResourceView> refract_sums_; // and its refract_sum, the light through the water
        // The trace's band under the frame (shaders/band_cs.hlsl) and its generation, which the caustics light too, into
        // caustic_band_seen_, for the refraction kernel; caustic_band_generation_ is the band the caustics' tiles were listed for.
        ComPtr<ID3D11ShaderResourceView> band_depth_srv_, band_marks_srv_;
        uint64_t band_generation_ = 0, caustic_band_generation_ = UINT64_MAX;
        Scratch caustic_band_seen_;
        uint64_t mirror_frame_ = UINT64_MAX;    // the frame whose trace set mirror_sums_
        // A traced shot's caustics (caustics.hlsli), drawn in run_sky after the frame's last water draw, over some frames:
        // the need map of the tiles the frame's pixels need, read back, then a few tiles a frame, each caustic_runs_ps.hlsl's
        // runs (a texel a grid point), caustics_vs.hlsl's light at four depths (R16G16B16A16_FLOAT, two texels a grid
        // step, with mips) and caustic_resolve_ps.hlsl's sum into caustic_seen_ (R16G16_FLOAT, the frame's size), which
        // the water reads once every tile is in. None live.
        enum class CausticStep : uint8_t { idle, need, reading, tiles, done };
        Scratch caustic_runs_, caustic_map_, caustic_need_, caustic_seen_;
        Readback caustic_need_back_;
        std::shared_ptr<struct Constants> caustic_constants_;  // the water's constants of water_frame_, for run_sky's caustics
        bool caustics_fine_ = false;
        bool caustic_lens_ = false;             // water_frame_'s camera is a lens sample's
        CausticStep caustic_step_ = CausticStep::idle;
        CausticView caustic_view_;              // what the caustics under way or drawn are for
        std::array<float, 2> caustic_anchor_ {};
        float caustic_time_ = 0;                // the water's time they are drawn at
        std::vector<CausticTile> caustic_tiles_;    // the tiles still to draw, the last first
        // The waves (waves_cs.hlsli): the spectrum's noise, the row pass's output (R32G32B32A32_FLOAT, the tiles one above the
        // other) and each tile's slopes (R16G16B16A16_FLOAT, with mips), made again by sync_waves for any other clock or
        // settings than the last's.
        ComPtr<ID3D11Buffer> wave_noise_, wave_constants_;
        ComPtr<ID3D11ShaderResourceView> wave_noise_srv_, wave_rows_srv_;
        ComPtr<ID3D11Texture2D> wave_rows_;
        ComPtr<ID3D11UnorderedAccessView> wave_rows_uav_;
        ComPtr<ID3D11Texture2D> wave_slopes_[kWaveTiles];
        ComPtr<ID3D11ShaderResourceView> wave_slopes_srv_[kWaveTiles];
        ComPtr<ID3D11UnorderedAccessView> wave_slopes_uav_[kWaveTiles];
        std::array<float, 4> waves_made_ {};    // the Wave height, Wave size, wind and clock of the slopes made
        bool waves_ready_ = false;
        float wave_hidden_ = 0, wave_crest_ = 0;
        // The waves' slopes for the settings and clock of the water's constants k, made unless the last ones are theirs,
        // and k's water_wave_hidden and water_wave_shape. false when a resource could not be made.
        bool sync_waves(struct Constants &k);
        size_t caustic_tile_count_ = 0;
        ComPtr<ID3D11PixelShader> caustic_runs_ps_;
        ComPtr<ID3D11VertexShader> caustics_vs_;
        ComPtr<ID3D11PixelShader> caustics_ps_;
        ComPtr<ID3D11VertexShader> caustic_need_vs_;
        ComPtr<ID3D11PixelShader> caustic_need_ps_, caustic_resolve_ps_;
        void draw_caustics(const struct Constants &water, bool fine);
        void draw_caustic_tile(const struct Constants &water, const CausticTile &tile);
    public:
        // false while a traced shot's caustics are still being drawn: its picture is not final until they are in.
        bool caustics_settled() const { return caustic_step_ == CausticStep::idle || caustic_step_ == CausticStep::done; }
    private:
        uint64_t leaves_missed_ = 0;                // leaf passes that found no leaves of their frame
    public:
        uint64_t leaves_missed() const { return leaves_missed_; }
    private:
        ComPtr<ID3D11Texture2D> keep_;              // save_keep's copy, its size and format the last kept part's
        D3D11_TEXTURE2D_DESC keep_desc_ {};
        UINT keep_x_ = 0, keep_y_ = 0;
        bool kept_ = false;               // water_ps.hlsl's marks: the frame and depth of the water each pixel took                // gather_sun copied the constants and the atlas this frame
        ComPtr<ID3D11BlendState> opaque_, additive_, no_write_, over_;
        ComPtr<ID3D11DepthStencilState> no_depth_;
        ComPtr<ID3D11RasterizerState> no_cull_;
        Mirror irradiance_in_, irradiance_out_, shadow_mask_in_, shadow_mask_out_, scene_in_, scene_out_, bloom_in_, tonemap_out_, normals_, depth_,
            back_buffer_, sun_atlas_, albedo_, material_id_, albedo_out_, specular_in_, specular_out_, reflection_in_, reflection_out_, smoothness_in_, smoothness_out_;
        Scratch ao_;                // R8_UNORM raw occlusion, 1 = open
        Scratch traced_foliage_;    // R8_UNORM the trace's shade on grass and leaves, 1 elsewhere
        Scratch traced_sky_;        // R8_UNORM the trace's occlusion, the share of the sky each pixel sees, for the water
        Scratch leaves_;            // RGBA8 the leaves' copy: a leaf's albedo as stored and its sunlight, zero elsewhere
        Scratch leaf_normals_;      // RGBA8 the leaves' world normals, and a mark for trees' and bushes' leaves
        Scratch leaf_light_;        // RGBA16F the diffuse irradiance on the leaves
        Mirror leaf_albedo_;        // the G-buffer's albedo at the combine step, for capture_leaves
        Scratch grass_;             // R8_UNORM: grass_capture_ps.hlsl's blades and ground
        Scratch grass_factor_;      // R16G16B16A16_FLOAT: grass_ps.hlsl's factor for the HDR scene
        // Grass layers, one set each: R32_UINT copies of a grass draw's cb0 and cb1 for grass_layer_cs.hlsl, the constant
        // buffers they go back into, and the layer's own constants.
        static constexpr UINT kGrassLayers = 2, kGrassMaterialBytes = 2048, kGrassFrameBytes = 256;
        ComPtr<ID3D11Buffer> grass_raw_[kGrassLayers][2], grass_cb_[kGrassLayers][2], grass_layer_constants_[kGrassLayers];
        ComPtr<ID3D11UnorderedAccessView> grass_raw_uav_[kGrassLayers][2];
        ComPtr<ID3D11ComputeShader> grass_layer_cs_;
        bool grass_layers_made_ = false, grass_layers_failed_ = false;
        bool make_grass_port();
        ComPtr<ID3D11Buffer> grass_port_vb_, grass_port_ib_, grass_port_args_, grass_args_constants_, grass_copies_;
        ComPtr<ID3D11UnorderedAccessView> grass_port_args_uav_;
        ComPtr<ID3D11ShaderResourceView> grass_port_albedo_, grass_plain_;
        ComPtr<ID3D11VertexShader> grass_port_vs_;
        ComPtr<ID3D11PixelShader> grass_port_ps_;
        ComPtr<ID3D11ComputeShader> grass_args_cs_;
        ComPtr<ID3D11SamplerState> grass_port_sampler_;
        UINT grass_port_indices_ = 0;
        bool grass_port_made_ = false, grass_port_failed_ = false;
        // The camera's turn found from the game's sky dome (sky_camera.hlsli), bound at b7 for the clouds and the stars.
        Scratch sky_direction_;                         // RGBA16F the dome's direction at each pixel, w 1 where it drew
        ComPtr<ID3D11Buffer> sky_camera_buffer_, sky_camera_cb_, sky_camera_unknown_cb_, sky_camera_frame_cb_;
        ComPtr<ID3D11UnorderedAccessView> sky_camera_uav_;
        ComPtr<ID3D11ComputeShader> sky_camera_cs_;
        bool sky_camera_made_ = false, sky_camera_failed_ = false;
        uint64_t frame_ = 0, sky_camera_frame_ = UINT64_MAX;
        void find_sky_camera(const GameDraw &draw, const FrameMap &map);
        ID3D11Buffer *sky_camera() const { return sky_camera_frame_ == frame_ ? sky_camera_cb_.Get() : sky_camera_unknown_cb_.Get(); }
        static constexpr UINT kGrassSourceBytes = 64 << 10, kGrassMaxCopies = 8;
        ComPtr<ID3D11Buffer> grass_source_vb_, grass_source_ib_, grass_source_args_, grass_copy_vb_, grass_copy_ib_, grass_copy_constants_;
        ComPtr<ID3D11ShaderResourceView> grass_source_vb_srv_, grass_source_ib_srv_, grass_source_args_srv_;
        ComPtr<ID3D11UnorderedAccessView> grass_copy_vb_uav_, grass_copy_ib_uav_;
        ComPtr<ID3D11ComputeShader> grass_copy_vertices_cs_, grass_copy_indices_cs_;
        bool grass_fresh_ = false;  // capture_grass wrote grass_ this frame and the grass pass has not used it
        bool leaves_fresh_ = false; // capture_leaves wrote leaves_ this frame and the transmission pass has not used it
        uint64_t traced_sky_frame_ = UINT64_MAX;   // the frame whose trace apply draw wrote traced_sky_
        uint64_t gathered_frame_ = UINT64_MAX;     // the frame whose irradiance the gather wrote, for the water's bed
        bool traced_foliage_fresh_ = false; // the trace's apply draw wrote traced_foliage_ this frame and bloom has not used it
        Scratch contact_;           // R8_UNORM raw sun visibility, 1 = lit
        Scratch sun_;               // R8_UNORM raw soft sun visibility, 1 = lit
        Scratch sum_;               // R32G32B32A32_FLOAT: rgb the weighted HDR sum, a the weight sum
        std::vector<Scratch> trails_ring_;  // R11G11B10_FLOAT: the shutter's last video frames' averages, by frame number
        Scratch trails_window_;     // R32G32B32A32_FLOAT: rgb the sum of the window's whole frames' averages, a their count
        uint32_t shutter_window_ = 0;
        Scratch aerial_lit_;        // half size, R16_FLOAT: aerial_lit_ps.hlsl's share of lit air
        Scratch shafts_;            // half size, R16G16B16A16_FLOAT: rgb the mist's raw in-scatter, a its transmittance
        Scratch shafts_meters_;     // half size, R16_FLOAT: the meters each ray marched
        Scratch shafts_view_;       // R16G16B16A16_FLOAT: the mist's in-scatter at full size, for the light-shafts view
        ComPtr<ID3D11Texture3D> cloud_shape_;       // 128 a side, R8_UNORM
        ComPtr<ID3D11ShaderResourceView> cloud_shape_srv_;
        bool cloud_noise_ready_ = false;
        bool clouds_drawn_ = false;     // the volume clouds drew into their history since the flare last read it
        ComPtr<ID3D11ShaderResourceView> cloud_pattern_srv_;    // BC7 with its mips, as the pattern's DDS file holds it, for clouds_painted_ps_
        CloudPattern cloud_pattern_ = CloudPattern::noise;      // the one cloud_pattern_srv_ holds
        Scratch cloud_map_;         // kCloudMapSize square, R16G16_FLOAT: the weather around the camera
        Scratch cloud_shadow_map_;  // kCloudShadowMapSide square, R16G16_FLOAT: the light through the clouds toward the sun
        // The map's place as run_cloud_shadows last filled it, for the water's light at its surface (draw_water): center x
        // and z, span and the lowest layer's base, the sun it looks toward, and frame_ then.
        float cloud_shadow_place_[4] = {};
        float cloud_shadow_toward_[3] = {};
        uint64_t cloud_shadow_frame_ = 0;
        // What cloud_map_ was last baked for; the bake runs again only when any of it changes.
        struct CloudMapKey
        {
            ID3D11Texture2D *texture = nullptr;
            float center[2] = {};
            float extent = 0, coverage = 0, size = 0, stretch = 0, wind_direction = 0, pattern = 0, type = 0;
            std::optional<CloudLayer> middle;
            float evolve = 0;
            bool operator==(const CloudMapKey &o) const
            {
                return texture == o.texture && center[0] == o.center[0] && center[1] == o.center[1] && extent == o.extent && coverage == o.coverage
                    && size == o.size && stretch == o.stretch && wind_direction == o.wind_direction && pattern == o.pattern && type == o.type && middle == o.middle && evolve == o.evolve;
            }
        } cloud_map_key_;
        float cloud_travel_ = 0;
        // The travel the RDR2 style's weather map is baked at: in steps of a fiftieth of a cloud size, so the 2048 square map
        // is baked again a couple of times a second in a strong wind, not every frame; 0 for the other types.
        float cloud_evolve(const CloudSettings &settings) const;
        Scratch cloud_rays_;        // half size, R16G16B16A16_FLOAT: rgb the clouds' in-scatter, a their transmittance
        Scratch cloud_history_[2];  // the same averaged over frames, last frame's and this frame's in turn
        uint32_t cloud_history_at_ = 0;     // the one holding last frame's
        uint64_t cloud_frame_ = 0;          // the frame the history was last written
        uint32_t cloud_still_ = 0;          // frames in a row that the camera and the clouds held still
        float cloud_prev_wind_[2] = {};
        float cloud_prev_world_to_view_[16] = {}, cloud_prev_view_to_clip_[16] = {};
        // What the clouds look like, apart from the drift: a change starts the history again.
        struct CloudLook
        {
            float coverage = 0, base = 0, thickness = 0, size = 0, stretch = 0, density = 0, detail = 0, sun = 0, ambient = 0, wind_direction = 0;
            uint32_t steps = 0, type = 0, pattern = 0;
            ID3D11Texture2D *texture = nullptr;
            std::optional<CloudLayer> middle;
            float cirrus = 0;
            bool operator==(const CloudLook &o) const
            {
                return coverage == o.coverage && base == o.base && thickness == o.thickness && size == o.size && stretch == o.stretch && density == o.density
                    && detail == o.detail && sun == o.sun && ambient == o.ambient && wind_direction == o.wind_direction && steps == o.steps && type == o.type
                    && pattern == o.pattern && texture == o.texture && middle == o.middle && cirrus == o.cirrus;
            }
        } cloud_look_;
        // The clouds in every direction (cloud_sky_ps.hlsl), 256 square, R16G16B16A16_FLOAT: rgb their light, a their
        // opacity. An eighth of it is marched again a frame, all of it when the clouds' look changed.
        Scratch cloud_sky_;
        std::optional<CloudLook> cloud_sky_look_;
        uint64_t cloud_sky_frame_ = 0;      // the frame the volume clouds last marched the map, 0 before
        // The physical sky's map and its version; the traced shot's sky map folded from it and cloud_sky_.
        ComPtr<ID3D11ShaderResourceView> physical_sky_srv_;
        uint64_t physical_sky_version_ = 0;
        ComPtr<ID3D11Buffer> traced_cloud_sky_;
        ComPtr<ID3D11UnorderedAccessView> traced_cloud_sky_uav_;
        ComPtr<ID3D11ShaderResourceView> traced_cloud_sky_srv_;
        uint64_t traced_cloud_sky_frame_ = 0;   // the frame the traced shot's sky map was last folded, 0 before
        void draw_cloud_sky(const struct Constants &constants, ID3D11ShaderResourceView *const *march, bool whole);
        void fold_cloud_sky();
        Scratch trace_view_;        // R8G8B8A8_UNORM: the trace's averages, for the trace view
        // R16G16B16A16_FLOAT: the gather's averages (the bounce and the far term; the sky met and the occlusion), the
        // filter's other pair, and the gather views' picture.
        Scratch gather_bounce_, gather_sky_, gather_bounce_filtered_, gather_sky_filtered_, gather_view_;
        // R16G16B16A16_FLOAT on gather_fit_grid: the fit's mean normals and noise, its seven targets (shaders/gather_fit.hlsli),
        // and its first two refined.
        Scratch gather_noise_[2], gather_fit_[7], gather_refined_[2];
        bool gather_drawn_ = false;     // run_trace drew a gather view into gather_view_ this frame
        ComPtr<ID3D11Texture2D> depth_texel_;   // 1x1 R32G8X24_TYPELESS, CPU-readable
        bool depth_texel_pending_ = false;      // copied and not yet read
        Snapshot pending_, shown_;
        Scratch rain_glow_;         // the HDR scene before the rain, with mips: the light around each drop that it scatters forward
        Scratch exposure_meter_;    // 64x32 R32G32_FLOAT with mips: the auto exposure's log2 luminance sums and counts
        Scratch exposure_[2];       // 1x1 R32_FLOAT: the auto exposure's stops, this frame's and the last's in turn
        uint32_t exposure_at_ = 0;  // the one this frame writes
        uint64_t exposure_frame_ = 0;   // the frame after the auto exposure last ran, 0 before it did
        bool exposure_kept_ = false;    // exposure_[exposure_at_ ^ 1] holds this frame's stops, for a DNG
        Readback exposure_read_;        // the stops for the log
        bool exposure_read_pending_ = false;
        Scratch dof_focus_[2];      // 1x1 R32G32_FLOAT: the focus distance in meters and the frame's mean luminance, this frame's and the last's in turn
        // The highlight lift's block means (R32_FLOAT), and its blocks' gains and surroundings' brightest, then spread
        // (R32G32_FLOAT; shaders/lift_ps.hlsl).
        Scratch lift_small_, lift_around_, lift_spread_;
        uint32_t dof_focus_at_ = 0; // the one this frame writes
        uint32_t dof_focus_kept_ = 0;   // the one the last bloom step wrote, which the display place reads
        Readback dof_focus_read_;   // the focus for the status
        bool dof_focus_pending_ = false;
        Scratch dof_prefilter_;     // half size, R16G16B16A16_FLOAT: the scene and the green CoC before the scatter
        Scratch dof_source_;        // the same with mips and a UAV of level 0: what the gather reads
        Scratch dof_lifted_;        // half size with mips, R16G16B16A16_FLOAT: the bokeh contrast's lifted source and its luminance
        Scratch dof_behind_;        // half size with mips, R16G16B16A16_FLOAT: the sources behind focus with weight 1, the rest none
        // core/dof.h's kDofSpriteCap DofSprites of the far field, then as many of the near field, with an SRV of each half;
        // and their two DrawInstancedIndirect argument sets, R32_UINT, which the scatter counts the sprites into.
        ComPtr<ID3D11Buffer> dof_sprites_, dof_args_;
        ComPtr<ID3D11UnorderedAccessView> dof_sprites_uav_, dof_args_uav_;
        ComPtr<ID3D11ShaderResourceView> dof_sprites_srv_[2];
        Scratch dof_tiles_, dof_dilated_;   // R16G16_FLOAT, one texel per 8x8 half-size pixels: far and near CoC maxima
        Scratch dof_far_, dof_near_, dof_far_post_, dof_near_post_;     // half size, R16G16B16A16_FLOAT: the gather's fields, the
                                                                        // far one with mips under the bokeh contrast
        Scratch dof_cover_, dof_cover_post_;    // half size, R16G16_FLOAT: the near field's red and blue coverage
        // Half size, R16G16B16A16_FLOAT arrays with mips: dof_near_mask_ps's depth bands in front of focus, their radii and
        // the splits between them, and dof_near_fill_ps's, each band continued behind the nearer ones.
        Scratch dof_near_bands_, dof_near_filled_;
        Scratch dof_near_cover_;    // half size, R16G16_FLOAT: dof_near_ps's red and blue coverage
        Scratch dof_near_layer_;    // half size, R16G16B16A16_FLOAT: dof_near_ps's near plane, premultiplied, and its alpha
        Scratch dof_soft_;          // full size, R16G16B16A16_FLOAT: the lens softness's scene, which the blur reads
        Scratch dof_unglared_;      // full size, R16G16B16A16_FLOAT: the chain's picture before the glare
        Pyramid dof_glare_;         // half size, R16G16B16A16_FLOAT: the glare's pyramid
        // The display place: the main depth at the bloom step; at the back buffer's size, its decoded color (R16G16B16A16_FLOAT,
        // with its alpha), the main depth resampled (R32_FLOAT) and the composite (R16G16B16A16_FLOAT); and the autofocus there.
        Mirror dof_depth_;
        Scratch dof_display_, dof_display_depth_, dof_blurred_, dof_display_focus_;
        // The lens flare: the main depth at the bloom step, its source's visibility (1x1 R32_FLOAT, this frame's and the last's in
        // turn), and the back buffer with the flare.
        Mirror flare_depth_, flare_in_, flare_out_;
        Scratch flare_visibility_[2];
        uint32_t flare_at_ = 0;     // the one this frame writes
        uint32_t flare_kept_ = 0;   // the one the last bloom step wrote, which the back buffer's draw reads
        bool flare_drawn_ = false;  // a bloom step has written one
        Readback flare_read_;
        bool flare_pending_ = false;
        // A DNG's two R32G32B32A32_FLOAT targets at the render size and its autofocus (R32G32_FLOAT, 1x1), freed once its copy
        // is queued, and the copy.
        Scratch dng_[2], dng_focus_;
        Readback dng_read_;
        bool dng_pending_ = false;
        Readback frame_hdr_, frame_depth_;  // EnhancementsSaveFrame's copies
        bool frame_pending_ = false;        // copied and not yet read
        Staging copies_[3];         // the comparison capture's two frames, and its variant's view
        Scratch view_copy_;         // R8G8B8A8_UNORM at the back buffer's size: a comparison variant's view
    };
}
