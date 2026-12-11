// The trace pass's D3D11 side. Render thread only, on the native immediate context like gpu.h.
//
// It holds the traced scene's BVH in two raw buffers and its alpha buffer (core/alpha.h) in a third, filled a part each
// present after the writer thread built them, and for a scene with light its sky map (core/light.h) in a fourth, its
// faces' lit pictures in a texture array filled a part each present after the buffers, and their cameras; the
// per-pixel history (a structured buffer of float4 at the render size: occlusion sum, sun sum and their counts), and
// while the trace gathers the gather's two (the hits' light and the sun-lit hits; the sky met and the misses); the
// kernels' counters; the Morton list of tiles; and per dispatch a set of timestamp queries and a CPU-readable copy of the
// counters, read presents later without waiting, which set the next frame's tiles from the time budget. Every D3D11 call
// that returns an HRESULT is checked: a failure puts the scene in FAILED with the call and its code, which the shell logs,
// and the raster passes run as before.
#pragma once

#include "../core/trace.h"
#include "../core/trace_files.h"
#include "gpu.h"

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace enhancements
{
    // What one frame's trace does, from TraceGpu::preview at the combine step, before plan(), which reads traced, and
    // Gpu::run_trace, which does it.
    struct TraceFrame
    {
        TraceKey key;
        TraceSchedule schedule;                 // after this frame's tiles
        std::optional<TraceDispatch> dispatch;  // none on the frame the samples start again, and once every pixel has them
        bool reset = false;                     // the samples start again: the history is cleared first
        bool reproject = false;                 // a live shot's camera moved: the samples are carried to its new view first
        bool live = false;                      // a live shot's: the depth the samples are traced over is kept for a move
        bool anchor = false;                    // an anchored live shot's: moves take the anchor's samples
        TraceRestart restart = TraceRestart::none;  // and why
        bool traced = false;                    // every traced pixel has a sample after this frame's tiles
        TraceConstants constants {};            // tiles left 0; dispatch sets them
        // While it gathers: the gather kernel runs over the frame's tiles after the trace kernel, which runs only while
        // trace_kernel; the trace kernel's constants then ask for no occlusion ray.
        bool gathering = false;
        bool trace_kernel = true;
        GatherConstants gather {};
        GatherLights lights {};                 // the traced lights, in the scene's frame
        // While it gathers with reflections on: the reflection kernel runs over the frame's tiles after the gather kernel.
        bool reflecting = false;
        ReflectConstants reflect;
        // Surface detail on and the scene's faces' materials up: the gather and reflection kernels' materials variants run.
        bool materials = false;
        uint32_t target = 0;                    // the samples every traced pixel gets
    };

    // Bytes of the scene uploaded at each present.
    constexpr uint64_t kTraceUploadBytes = 128ull << 20;

    class TraceGpu
    {
    public:
        // The device and context, from Gpu::init. Creates nothing.
        void init(ID3D11Device *device, ID3D11DeviceContext1 *context);

        // The scene's life, as ENHANCEMENTS_TRACE_STATE_* reads it.
        void building();                        // BUILDING: a scene is coming; frees the old one
        void fail(const std::string &why);      // FAILED: frees the scene and keeps why
        void release();                         // NONE: frees the scene, history and copies
        void stale(const std::string &why);     // STALE: stops tracing, keeps the buffers until the next scene or a release

        // Starts uploading a built scene as generation: makes the compute shader the first time, the node, triangle and
        // alpha buffers (16 bytes of zeros for a scene without alpha tests), and moves to UPLOADING. false, in FAILED with
        // why, when one could not be made; buffer says whether it was a buffer, which a smaller scene may fit.
        // light, for a scene captured with ENHANCEMENTS_SCENE_LIGHT, gives its sky map a buffer of its own, its faces' lit
        // pictures a texture array, and their cameras a constant buffer. materials, every face's surfaces when the capture
        // kept them, go up as a texture array too, and their words are freed once they are up: nothing reads them on the CPU
        // after, and the writer thread's mailbox keeps its own reference to them.
        bool begin_upload(std::shared_ptr<const Bvh> bvh, std::shared_ptr<const std::vector<uint32_t>> alpha, std::shared_ptr<const SceneLight> light,
            std::shared_ptr<FaceMaterials> materials, uint64_t generation, bool &buffer);
        // The faces' materials on the GPU: their size and slices; none without them.
        std::optional<std::pair<Size, uint32_t>> materials() const;
        // Whether rays from the camera must meet the scene where the depth buffer does; off for the self-test scene, which
        // no frame shows and which would go stale after its first pass.
        void check_consistency(bool on) { check_consistency_ = on; }
        // While a traced shot holds the world: shot_consistency_stale in place of consistency_stale.
        void shot_consistency(bool on) { shot_consistency_ = on; }
        // At present while UPLOADING: the next kTraceUploadBytes. true when the scene became READY at this present.
        bool upload_step();
        uint32_t upload_presents() const { return upload_presents_; }

        TraceState state() const { return state_; }
        const std::string &why() const { return why_; }
        uint64_t generation() const { return generation_; }
        uint32_t triangles() const { return triangles_; }
        uint64_t alpha_bytes() const { return alpha_bytes_; }
        uint32_t nodes() const { return node_count_; }
        uint64_t hash() const { return hash_; }
        uint32_t passes() const { return trace_passes(schedule_); }
        // An anchored shot's views carry the anchor's converged samples, whatever passes their own moves have traced.
        bool anchored() const { return anchored_; }
        // The scene's light, empty for a scene captured without it.
        const SceneLight *light() const { return light_.get(); }
        // Puts sky's texels in place of the sky map the scene's faces gave, for the gather's rays that meet the sky, and
        // remembers version; false without a scene's sky map, or when the buffer failed, which keeps the one before.
        bool set_sky(const SkyMap &sky, uint64_t version);
        // The version set_sky last put up, 0 while the scene's own sky map is up.
        uint64_t sky_version() const { return sky_version_; }
        double error() const { return error_; }
        // The samples the last dispatched frame asked every traced pixel to get, and whether it gathered.
        uint32_t target() const { return target_; }
        bool gathering() const { return gathering_; }
        uint32_t batch() const { return schedule_.batch; }
        double mrays() const { return mrays_; }
        // The starts of the samples since the device was made, a scene's first among them, the last one's reason, and what
        // the samples in the history started with, empty before a scene's first.
        uint64_t starts() const { return epoch_; }
        TraceRestart restart() const { return restart_; }
        const TraceKey *started_key() const { return key_ ? &*key_ : nullptr; }
        const TraceCounts &totals() const { return totals_; }

        // What this frame's trace would do with key, settings and constants: changes nothing. The samples start again when
        // key differs from the key they started with; that frame dispatches no tiles, so a moving camera costs none. A
        // frame that goes on traces with the start's camera, sun and light (core/trace.h's held_constants). With gather,
        // the frame gathers with its constants, and the trace kernel's constants ask for no occlusion ray.
        TraceFrame preview(const TraceKey &key, const TraceSettings &settings, const TraceConstants &constants, const GatherSettings &gather_settings,
            const GatherConstants *gather, const GatherLights &lights = {}, const ReflectConstants &reflect = {}) const;

        // When the trace pass runs, after the shell mirrored the G-buffer: makes the history, counters and tile list for
        // the render size when needed, clears the history when frame.reset, uploads the constants (also for the apply
        // draw, at b1), and dispatches frame's tiles with the timestamp queries around them; then frame's schedule is this
        // one's. false, in FAILED with why, when a resource or call failed.
        // water_marks: water_ps.hlsl's marks of the frame water_stamp stamps (1 to 255), which start rays under water at its
        // surface; 0 for none.
        bool dispatch(const TraceFrame &frame, Size render, ID3D11ShaderResourceView *normals, ID3D11ShaderResourceView *depth,
            ID3D11ShaderResourceView *stencil, ID3D11ShaderResourceView *smoothness = nullptr, ID3D11ShaderResourceView *material = nullptr,
            ID3D11ShaderResourceView *water_marks = nullptr, uint32_t water_stamp = 0, ID3D11ShaderResourceView *water_mirror = nullptr,
            ID3D11ShaderResourceView *band_caustics = nullptr);
        ID3D11ShaderResourceView *reflect_sum_srv() const { return reflect_sum_srv_.Get(); }
        // The light through the physical water, refract_cs.hlsl's sums, while the reflections trace the water's.
        ID3D11ShaderResourceView *refract_sum_srv() const { return refract_sum_srv_.Get(); }
        // The band of rows under the frame (band_cs.hlsl) for the caustics, which the shot's start makes again with a new
        // generation; null until the refraction kernel first runs.
        ID3D11ShaderResourceView *band_depth_srv() const { return band_made_ ? band_depth_.srv() : nullptr; }
        ID3D11ShaderResourceView *band_marks_srv() const { return band_made_ ? band_marks_.srv() : nullptr; }
        uint64_t band_generation() const { return band_generation_; }
        ID3D11Buffer *reflect_constants() const { return reflect_constants_.Get(); }

        ID3D11ShaderResourceView *history_srv() const { return history_srv_.Get(); }
        ID3D11ShaderResourceView *light_history_srv() const { return light_history_srv_.Get(); }
        ID3D11Buffer *lights_constants() const { return lights_constants_.Get(); }
        ID3D11ShaderResourceView *gather_hit_srv() const { return gather_hit_srv_.Get(); }
        ID3D11ShaderResourceView *gather_sky_srv() const { return gather_sky_srv_.Get(); }
        // The sky map the gather's rays meet: the clouds' over the physical sky's (Gpu::traced_cloud_sky) while the physical
        // sky's is up and the clouds gave one, else the one set last.
        ID3D11ShaderResourceView *sky_srv() const { return cloud_sky_ && sky_version_ != 0 ? cloud_sky_.Get() : sky_srv_.Get(); }
        // The clouds' sky map for this frame's rays, or null for none.
        void set_cloud_sky(ID3D11ShaderResourceView *srv) { cloud_sky_ = srv; }
        ID3D11Buffer *constants() const { return constants_.Get(); }

        // At present: what the finished dispatches measured, read without waiting. The next frame's tiles follow
        // settings.budget_ms; their counters add up since the samples last started; and at each completed pass the
        // consistency grid of that pass may make the scene STALE. log holds lines for ReShade.log: each logged pass says
        // how long the passes since the last one took, over how many frames, and each kernel's GPU time a tile.
        struct Poll
        {
            std::vector<std::string> log;
            bool went_stale = false;
            std::vector<std::pair<std::string, std::string>> files;    // debug dumps to write: name, bytes
        };
        Poll poll(const TraceSettings &settings);
        // While on, an anchored shot's moves kHoleDumpMoves write each pixel's class in the reprojection, whether the anchor
        // saw it and why not, and its distance (trace_reproject_cs.hlsl), as Poll's files.
        void set_dump_holes(bool on) { dump_holes_ = on; }

        // A save of this frame: copies the history, the normals, the depth with its stencil, and the game's shadow mask and
        // irradiance mirrors (as the trace pass found them) into CPU-readable copies, keeping save's other fields but the
        // constants, which become the last ones a dispatch uploaded, and the state, why, passes and counters, which become the
        // trace's. Works while READY and while STALE, whose history stays as it was. false when there is no history or
        // constants yet, or a copy could not be made.
        // While it gathers, its two buffers and the gather's constants too; and albedo, the view's G-buffer albedo, and
        // irradiance_out, what the frame's draw wrote, when given.
        bool copy_for_save(const TraceSave &save, ID3D11Texture2D *normals, ID3D11Texture2D *depth, ID3D11Texture2D *mask, ID3D11Texture2D *irradiance,
            ID3D11Texture2D *albedo = nullptr, ID3D11Texture2D *irradiance_out = nullptr);
        bool saving() const { return save_ != nullptr; }
        // At the bloom step of the frame a save copied, before any pass of ours: its HDR scene. Once per save.
        void copy_hdr_for_save(ID3D11Texture2D *hdr);
        // The game's reflection inputs of the frame a pending save copied, any of them left out when null.
        void copy_gloss_for_save(ID3D11Texture2D *specular, ID3D11Texture2D *smoothness, ID3D11Texture2D *material, ID3D11Texture2D *ambient_specular);
        // The physical water's marks and mirrored rays the pending save's dispatch read, either left out when null.
        void copy_water_for_save(ID3D11Texture2D *marks, ID3D11Texture2D *mirror);
        // At present: the save once the GPU has finished its copies, else empty; failed when a map failed, and the save is
        // dropped. Throws std::bad_alloc when its images cannot be held, and the save is dropped too.
        std::optional<TraceSave> read_save(bool &failed);

    private:
        void free_scene();
        bool make_shader();
        // A live shot's move: the samples carried from the view they were traced from to frame's, over the depth kept for
        // them and the new depth; reflections cleared. false when a buffer could not be made.
        bool reproject(const TraceFrame &frame, ID3D11ShaderResourceView *depth);
        // The depth the samples are traced over, copied from depth for the next move.
        bool keep_depth(ID3D11ShaderResourceView *depth);
        bool copy_depth(ID3D11ShaderResourceView *depth, ComPtr<ID3D11Texture2D> &to, ComPtr<ID3D11ShaderResourceView> &to_srv);
        // Frees a move's copies and the kept depth, which follow the history's size.
        void free_moves();
        bool sync(Size render, bool gathering, bool lit, bool reflecting, bool refracting);

        // One dispatch's measurements in flight.
        struct Flight
        {
            ComPtr<ID3D11Query> disjoint, begin, middle, end;    // middle: between the trace kernel's dispatch and the gather's
            ComPtr<ID3D11Buffer> counters;      // CPU-readable copy of counters_
            bool pending = false;
            uint32_t tiles = 0;                 // the frame's
            uint32_t measured = 0;              // the first submission's, which the timestamps bracket
            bool holes = false;                 // an anchored move's pass over its listed pixels, which paces nothing
            uint32_t passes_before = 0, passes_after = 0;
            uint64_t epoch = 0;                 // the samples' start it belongs to
        };

        struct PendingSave
        {
            TraceSave save;
            ComPtr<ID3D11Buffer> history, gather_hit, gather_sky, light_history, reflect, sky_map;   // CPU-readable
            Readback normals, depth, mask, irradiance, albedo, irradiance_out, hdr, specular, smoothness, material, ambient_specular, water_marks, water_mirror;
            bool hdr_copied = false;
        };

        ComPtr<ID3D11Device> device_;
        ComPtr<ID3D11DeviceContext1> context_;
        ComPtr<ID3D11ComputeShader> cs_, gather_cs_, reflect_cs_, refract_cs_, band_cs_, gather_material_cs_, reflect_material_cs_;
        Scratch band_depth_, band_marks_;
        bool band_made_ = false;
        uint64_t band_generation_ = 0;
        ComPtr<ID3D11Buffer> reflect_sum_, reflect_constants_, refract_sum_;
        ComPtr<ID3D11UnorderedAccessView> reflect_sum_uav_, refract_sum_uav_;
        ComPtr<ID3D11ShaderResourceView> reflect_sum_srv_, refract_sum_srv_;
        ReflectConstants uploaded_reflect_;
        ComPtr<ID3D11Buffer> constants_, gather_constants_, lights_constants_;
        ComPtr<ID3D11Buffer> node_buffer_, triangle_buffer_, alpha_buffer_;
        ComPtr<ID3D11ShaderResourceView> node_srv_, triangle_srv_, alpha_srv_;
        std::shared_ptr<const Bvh> uploading_;
        std::shared_ptr<const std::vector<uint32_t>> uploading_alpha_;
        std::shared_ptr<FaceMaterials> uploading_materials_;
        uint64_t alpha_bytes_ = 0;
        uint64_t uploaded_ = 0;
        uint32_t upload_presents_ = 0;
        ComPtr<ID3D11Buffer> tiles_;
        ComPtr<ID3D11ShaderResourceView> tiles_srv_;
        ComPtr<ID3D11Buffer> history_;
        ComPtr<ID3D11UnorderedAccessView> history_uav_;
        ComPtr<ID3D11ShaderResourceView> history_srv_;
        ComPtr<ID3D11Buffer> counters_;
        ComPtr<ID3D11UnorderedAccessView> counters_uav_;
        // The gather's, made at the first frame that gathers at a render size and kept with the history.
        ComPtr<ID3D11Buffer> gather_hit_, gather_sky_;
        ComPtr<ID3D11UnorderedAccessView> gather_hit_uav_, gather_sky_uav_;
        // The traced lights' visibility sums, four halves a pixel, made the first time a frame traces lights at this size.
        ComPtr<ID3D11Buffer> light_history_;
        ComPtr<ID3D11UnorderedAccessView> light_history_uav_;
        ComPtr<ID3D11ShaderResourceView> light_history_srv_;
        ComPtr<ID3D11ShaderResourceView> gather_hit_srv_, gather_sky_srv_;
        // The scene's light, its sky map's buffer, its faces' pictures, a slice a face, and their cameras (GatherFaces).
        std::shared_ptr<const SceneLight> light_;
        ComPtr<ID3D11Buffer> sky_buffer_;
        ComPtr<ID3D11ShaderResourceView> sky_srv_;
        uint64_t sky_version_ = 0;
        ComPtr<ID3D11ShaderResourceView> cloud_sky_;
        ComPtr<ID3D11Texture2D> faces_;
        ComPtr<ID3D11ShaderResourceView> faces_srv_;
        ComPtr<ID3D11Buffer> faces_constants_;
        // The faces' materials (FaceMaterials), four words a pixel, a slice a face; none when a face lacks its G-buffer.
        ComPtr<ID3D11Texture2D> materials_;
        ComPtr<ID3D11ShaderResourceView> materials_srv_;
        Size size_;                             // of the history and tile list
        uint32_t tile_count_ = 0;
        std::array<Flight, 4> flights_;
        uint32_t next_flight_ = 0;

        TraceState state_ = TraceState::none;
        std::string why_;
        uint64_t generation_ = 0;
        uint32_t triangles_ = 0, node_count_ = 0;
        uint64_t hash_ = 0;
        ComPtr<ID3D11ComputeShader> reproject_cs_;
        ComPtr<ID3D11Buffer> reproject_constants_;
        ComPtr<ID3D11Buffer> old_history_, old_hit_, old_sky_, old_lights_;     // a move's copies of the sums it carries
        ComPtr<ID3D11UnorderedAccessView> old_history_uav_, old_hit_uav_, old_sky_uav_, old_lights_uav_;
        ComPtr<ID3D11ShaderResourceView> old_history_srv_, old_hit_srv_, old_sky_srv_, old_lights_srv_;
        ComPtr<ID3D11Texture2D> kept_depth_;    // the depth the samples are traced over
        ComPtr<ID3D11ShaderResourceView> kept_depth_srv_;
        // An anchored live shot's anchor: the old_* copies hold its samples, and these its depth and camera, until the
        // shot stops anchoring or its samples start again.
        bool anchored_ = false;
        ComPtr<ID3D11Texture2D> anchor_depth_;
        ComPtr<ID3D11ShaderResourceView> anchor_depth_srv_;
        std::optional<TraceConstants> anchor_constants_;
        // An anchored shot's move traces only the pixels its anchor did not see: their count and list, and the indirect
        // dispatch's arguments (64 groups, a row for each 4096 pixels, 1), which the move's reprojection writes.
        ComPtr<ID3D11Buffer> hole_list_, hole_args_;
        ComPtr<ID3D11UnorderedAccessView> hole_list_uav_, hole_args_uav_;
        ComPtr<ID3D11ShaderResourceView> hole_list_srv_;
        ComPtr<ID3D11Buffer> old_reflect_;
        ComPtr<ID3D11UnorderedAccessView> old_reflect_uav_;
        ComPtr<ID3D11ShaderResourceView> old_reflect_srv_;
        // An anchored move's copies of the view before it, whose samples fill what the anchor did not see.
        ComPtr<ID3D11Buffer> last_history_, last_hit_, last_sky_, last_lights_, last_reflect_;
        ComPtr<ID3D11UnorderedAccessView> last_history_uav_, last_hit_uav_, last_sky_uav_, last_lights_uav_, last_reflect_uav_;
        ComPtr<ID3D11ShaderResourceView> last_history_srv_, last_hit_srv_, last_sky_srv_, last_lights_srv_, last_reflect_srv_;
        bool anchor(ID3D11ShaderResourceView *depth);
        std::optional<TraceKey> key_;           // what the samples started with
        std::optional<TraceConstants> started_constants_;   // the constants of the frame that started them, and its gather's,
        GatherConstants started_gather_ {};                 // which every later frame's camera, sun and light are
        std::optional<TraceConstants> uploaded_constants_;  // what the last dispatch put in the constant buffer, tiles and all
        GatherLights uploaded_lights_ {};       // what the last gathering dispatch put in the lights'
        GatherConstants uploaded_gather_ {};    // what the last gathering dispatch put in the gather's
        TraceSchedule schedule_;
        uint64_t epoch_ = 0;
        uint64_t moves_ = 0;                    // a live shot's moves that carried the samples over
        uint32_t anchor_moves_ = 0;             // the anchored moves since the anchor
        bool dump_holes_ = false;
        ComPtr<ID3D11Buffer> hole_debug_, hole_debug_read_;
        ComPtr<ID3D11UnorderedAccessView> hole_debug_uav_;
        std::vector<std::pair<std::string, std::string>> dumps_;
        TraceRestart restart_ = TraceRestart::none;
        TraceCounts totals_ {};
        TraceCounts window_ {};                 // since the last pass the consistency grid judged
        bool check_consistency_ = true;
        bool shot_consistency_ = false;
        uint32_t window_pass_ = 0, logged_pass_ = 0;
        uint32_t measures_logged_ = 0;         // measurements of these samples logged, before any pass
        double mrays_ = 0;
        bool gathering_ = false;                // the last dispatched frame's
        uint32_t target_ = 0;
        // The gather's noise sums since the last full pass, and the error they gave at it.
        uint64_t noise_deviation_ = 0, noise_mean_ = 0;
        uint32_t noise_pass_ = 0;
        double error_ = 0;
        std::unique_ptr<PendingSave> save_;

        // Where the time goes, for the log. Since the last logged pass: the presents whose frame traced tiles and those
        // that traced none, with their wall time; the tiles that went out; and the first submissions' tiles with each
        // kernel's GPU time. After the last pass, the first kSettledFrames frames' time is logged once: the game's frame
        // with the trace's draws and without its rays.
        struct Pace
        {
            double traced_ms = 0, idle_ms = 0;
            uint32_t traced = 0, idle = 0;
            uint64_t tiles = 0, measured_tiles = 0;
            double trace_ms = 0, gather_ms = 0;
        };
        static constexpr uint32_t kSettledFrames = 30;
        std::string pace_text(uint32_t from_pass, uint32_t to_pass) const;
        Pace pace_;
        // An anchored shot's moves, logged each kHoleMoves: the unseen pixels they traced, the kernels' GPU time on them,
        // and the wall time of every frame while anchored.
        struct HolePace
        {
            uint32_t moves = 0, frames = 0;
            uint64_t pixels = 0;
            double trace_ms = 0, rest_ms = 0, frame_ms = 0;
        };
        static constexpr uint32_t kHoleMoves = 64;
        HolePace holes_;
        std::chrono::steady_clock::time_point polled_at_ {};
        bool polled_ = false;
        bool dispatched_ = false;               // tiles went out since the last present
        bool settled_logged_ = false;
        double settled_ms_ = 0;
        uint32_t settled_frames_ = 0;
    };
}
