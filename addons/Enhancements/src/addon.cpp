// The shell: ReShade events in, FrameEvents to the tracker, plans to the GPU, reports to the status mailbox.
// Everything that decides lives in core/; everything that draws lives in gpu.cpp.
#include "../include/enhancements.h"
#include "../core/dxbc.h"
#include "../core/alpha_bake.h"
#include "../core/compare.h"
#include "../core/dng.h"
#include "../core/dof.h"
#include "../core/light.h"
#include "../core/plan.h"
#include "../core/png.h"
#include "../core/scene_files.h"
#include "../core/shaders.h"
#include "../core/sky.h"
#include "../core/trace_files.h"
#include "gpu.h"
#include "plugins.h"
#include "host.h"
#include "scene_gpu.h"
#include "trace_gpu.h"

#include <reshade.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace reshade::api;
namespace fs = std::filesystem;

namespace enhancements
{
    namespace
    {
        // What the physical sky is built for from EnhancementsSetCelestial's bodies; the sun stays zero when they have none.
        // The sunset's strength the add-on runs, for EnhancementsGetWorldLight, which its caller asks without the settings.
        std::atomic<float> running_sunset { 0.0f };

        SkyRequest sky_request(const Celestial &bodies, float haze, float sunset)
        {
            SkyRequest r;
            r.sunset = std::clamp(sunset, 0.0f, 1.0f);
            r.sun = { bodies.toward_sun, 1 };
            if (bodies.stars)
                r.moon = { bodies.toward_moon, moon_illuminance(bodies.moon_phase) };
            r.exposure = { bodies.day_light, bodies.twilight_power, bodies.night_stops };
            r.haze = std::isfinite(haze) ? std::clamp(haze, 0.0f, 0.5f) : 0.1f;
            return r;
        }

        // One writer each: the C# thread writes settings and camera, the render thread writes status and armed.
        // A mailbox is a value behind a mutex plus a generation the reader polls without the lock.
        template <class T>
        struct Mailbox
        {
            std::mutex mutex;
            T value {};
            std::atomic<uint64_t> generation { 0 };

            uint64_t put(const T &v)
            {
                std::lock_guard lock(mutex);
                value = v;
                return ++generation;
            }

            // Copies the value only when the generation moved since seen; returns whether it did.
            bool take(T &out, uint64_t &seen)
            {
                if (generation.load(std::memory_order_acquire) == seen)
                    return false;
                std::lock_guard lock(mutex);
                out = value;
                seen = generation.load(std::memory_order_relaxed);
                return true;
            }
        };

        struct Published
        {
            // No scene face until the first present says otherwise: a binding that read 0 would turn the camera to +X.
            EnhancementsStatus status = [] {
                EnhancementsStatus s {};
                s.scene_face = ENHANCEMENTS_FACE_NONE;
                return s;
            }();
            std::string line = "off";
        };

        Mailbox<Settings> settings_box;
        std::mutex keep_mutex;
        std::array<float, 4> keep {};
        Mailbox<Camera> camera_box;
        Mailbox<std::optional<Celestial>> celestial_box;
        Mailbox<Published> status_box;
        Mailbox<std::vector<Variant>> compare_box;
        Mailbox<AccumulateSettings> accumulate_box;
        Mailbox<SceneRequest> scene_box;
        Mailbox<ShotSettings> shot_box;
        Mailbox<std::vector<TraceLight>> lights_box;
        Mailbox<CharacterLightSettings> character_light_box;
        Mailbox<std::vector<::EnhancementsShotLight>> game_lights_box;
        std::vector<::EnhancementsShotLight> game_lights;   // the render thread's newest of the box
        uint64_t game_lights_seen = 0;

        // The point EnhancementsDepthAt asks about and its answer, shared by the C# thread and the render thread.
        struct DepthAsk
        {
            bool active = false;
            float u = 0, v = 0;
            uint64_t asked = 0;         // presents when this point was first asked for
            uint64_t last = 0;          // presents at the newest call
            float meters = -1;          // the newest answer for this point, -1 while none
            uint64_t answered = 0;      // presents when the answer's depth was copied
        };
        // Presents without a call after which the point is forgotten and the add-on stops reading it.
        constexpr uint64_t kDepthForget = 60;
        // Shadow-mask constants older than this many frames are a scene's that no longer draws a shadow mask.
        constexpr uint64_t kFreshSunFrames = 30;
        std::mutex depth_mutex;
        DepthAsk depth_ask;
        // presents since the add-on loaded, for the C# thread's calls.
        std::atomic<uint64_t> presents { 0 };
        // video frames the shutter presented since the add-on loaded, for EnhancementsShutterPresents.
        std::atomic<uint64_t> shutter_presents { 0 };

        // Variants of the comparison capture not yet saved. EnhancementsCompare raises it from 0, and the worker lowers it
        // as it saves each variant's files, or to 0 when a stopped capture's note is written, so while it is not 0 no
        // second capture is accepted.
        std::atomic<uint32_t> compare_remaining { 0 };

        // Faces of the scene capture not yet written, which EnhancementsCaptureScene raises from 0 and the worker lowers like
        // compare_remaining, and faces handed to the worker and not yet written, at which the schedule holds its next
        // capture.
        std::atomic<uint32_t> scene_remaining { 0 };
        std::atomic<uint32_t> scene_backlog { 0 };
        // An ENHANCEMENTS_SCENE_RELEASE request: 0 while there is none, else one more than scene_box's generation when it came, so
        // the render thread stops what was asked for up to then and leaves a capture asked for after it alone.
        std::atomic<uint64_t> scene_release { 0 };

        // The stub that loaded the add-on (host.h), from EnhancementsStart to EnhancementsStop.
        const Host *host = nullptr;

        // The plug-ins (plugin.h) and what the add-on hands them.
        Plugins plugins;
        bool plugins_tried = false;
        plugin::Host plugin_host {};

        // Every vertex, domain and pixel shader's bytecode, from the events of their creation on the game's threads. The
        // stub keeps them, as a reloaded add-on never sees the game's shaders created.
        class HostShaders
        {
        public:
            void add(uint64_t handle, ShaderStage stage, const void *code, size_t size) const
            {
                if (host != nullptr)
                    host->add_shader(handle, stage, code, size);
            }
            void remove(uint64_t handle) const
            {
                if (host != nullptr)
                    host->remove_shader(handle);
            }
            std::optional<ShaderCode> find(uint64_t handle) const
            {
                ShaderCode code;
                if (host == nullptr || !host->find_shader(handle, &code))
                    return std::nullopt;
                return code;
            }
        };
        HostShaders shaders;

        // The hot path's only check. Written by the render thread at present, so tracking never starts mid-frame.
        std::atomic<bool> armed { false };

        // Render-thread state.
        command_list *immediate = nullptr;
        Gpu gpu;
        SceneGpu scene_gpu;
        FrameTracker tracker;
        FrameReport report;
        Settings settings;                  // this frame's, set at present: the applied ones under the shot
        Settings applied;                   // EnhancementsApply's newest
        ShotSettings shot;                  // EnhancementsSetShot's newest
        std::vector<TraceLight> shot_lights;    // EnhancementsSetShotLights' newest
        CharacterLightSettings character_light; // EnhancementsSetCharacterLights' newest
        uint64_t character_light_seen = 0;
        bool shot_frame = false;            // this frame runs with the shot
        uint64_t settings_seen = 0, camera_seen = 0, compare_seen = 0, accumulate_seen = 0, scene_seen = 0, shot_seen = 0, lights_seen = 0;
        AccumulateSettings accumulate;      // this frame's, taken at present
        uint32_t lift_generation = 0xffffffffu;    // the sum generation whose highlight lift the log last named
        uint32_t accumulate_notes = 0;              // the accumulator's passes and skips the log named this sum
        uint32_t accumulate_first = 0;              // the sum's first sample added
        uint32_t presented_generation = 0xffffffffu;   // the sum generation whose presenting the log last named
        Accumulator accumulator;
        // The depth texel in flight: the point it answers, and the frame and camera it was copied with.
        struct DepthCopy
        {
            float u, v;
            uint64_t frame;
            Camera camera;
        };
        std::optional<DepthCopy> depth_copy;
        Camera camera {};
        uint32_t camera_age = UINT32_MAX;
        bool camera_taken = false;          // this frame's camera push was taken, at its first step
        bool scene_frame = false;           // the scene capture replays this frame's G-buffer draws
        bool scene_gbuffer = false;         // and copies its G-buffer at the combine step: the view face of a GBUFFER request
        bool scene_light = false;           // and its normals, surface, stencil and HDR: every face of a LIGHT request
        bool scene_first = false;           // the face is the capture's first, whose normals and irradiance the ambient fit takes
        // The combine step's first draw's constants, the sun's color and shading direction: copied at that draw while the
        // gather or a LIGHT capture wants them, and the newest read back.
        bool combine_copied = false;
        std::optional<CombineConstants> combine_read;
        bool capture_light = false;         // a LIGHT scene capture runs
        SunParse sun_parse;                 // the newest constants read back, from one or two frames before
        SunCheck sun_frame = SunCheck::unread;  // this frame's verdict on them
        uint64_t frames = 0;
        uint32_t sticky_error = ENHANCEMENTS_ERROR_NONE;   // NOT_D3D11, SHADER or STATE: the add-on stays disarmed
        uint32_t frame_error = ENHANCEMENTS_ERROR_NONE;    // TEXTURE: this frame only
        HMODULE addon_module = nullptr;

        // The trace pass's scene on the render thread; the writer thread builds it. trace_scene describes the scene being
        // uploaded or traced.
        TraceGpu trace_gpu;
        struct TraceScene
        {
            std::string folder;                     // the scene folder's name, which holds trace-scene.bin
            Vec3d reference {};                     // the frame its triangles are relative to
            std::optional<Vec3> floating_origin;    // b1 row 10 when it was captured, or when it was first traced
            SceneBuilder::Counts counts;
            AlphaBakeCounts bake;                   // how its alpha programs baked into masks
            double bake_seconds = 0;
            double seconds = 0;                     // its BVH's build
            bool self_test = false;                 // the self-test scene, which the depth buffer never shows
            std::shared_ptr<const SceneLight> light;    // an ENHANCEMENTS_SCENE_LIGHT capture's
            std::shared_ptr<FaceMaterials> materials; // its faces' surfaces, until the upload frees them
            double light_seconds = 0;               // its bake
            GameLightCounts game_lights;            // what its game lights' bake did
            size_t game_light_count = 0;
            double game_light_seconds = 0;
            uint64_t asked = 0;                     // trace_asked when its capture began
        };
        TraceScene trace_scene;
        TraceState trace_logged = TraceState::none; // the state the log last said
        // The physical sky: its map, built on a thread of its own from EnhancementsSetCelestial's bodies and what it was last
        // asked for, and this frame's drawing, which waits for the first map and its atmosphere. The traced scene takes the
        // live map, as a traced shot holds the hour.
        std::optional<SkyBuilder> live_sky_builder;
        std::optional<SkyRequest> live_sky_asked;
        std::shared_ptr<const SkyResult> live_sky;
        std::optional<Celestial> celestial;     // EnhancementsSetCelestial's newest
        uint64_t celestial_seen = 0;
        std::optional<SkyDraw> sky_draw;
        uint64_t dome_frame = UINT64_MAX;   // the frame whose dome draw drew the physical sky
        float logged_rain = 0;              // the rain the log last named
        bool logged_lift = false;           // whether the log last said the scene's light ran
        bool water_scene_stale = false;     // whether the game drew since physical water's copy of the scene
        bool after_dome = false;
        std::set<std::pair<uint64_t, uint32_t>> after_dome_logged;   // the draws after the dome the log named, by shader and count
        std::string leaves_why;         // why the last leaf capture failed, empty when it did not
        bool leaves_none_said = false;  // the log said the leaf pass found no leaves        // the dome drew the physical sky and no targets were bound since
        bool ambient_physical_said = false;     // the log said the ambient pass took the physical sky's color

        // How overcast the physical sky's clouds make it, 0 to 1: nothing at 60% coverage and below, all of it at 100%, by
        // the more covering of a layered sky's two volume layers.
        float overcast()
        {
            if (!settings.sky.enabled || !settings.clouds.enabled)
                return 0;
            const float cover = std::max(settings.clouds.coverage, settings.clouds.middle ? settings.clouds.middle->coverage : 0.0f);
            const float t = std::clamp((cover - 0.6f) / 0.4f, 0.0f, 1.0f);
            return t * t * (3 - 2 * t);
        }

        // How much brighter the drawn clouds and the weather mist show than lit, by how overcast the sky is.
        float overcast_sky() { return std::exp2(settings.overcast_sky_ev * overcast()); }

        // The camera's sun and sky light as an overcast lets them light the mist: a tenth of the sun under a whole one, and
        // the physical horizon's own light, at the drawn sky's exposure, grayed and at 0.8, so a thick weather mist fades
        // into the sky it stands against rather than into the game's sky color, which no overcast dims.
        Camera overcast_camera(Camera c)
        {
            const float o = overcast();
            if (o <= 0 || !live_sky)
                return c;
            const Vec3f &h = live_sky->horizon;
            // As bright as the deck's base near the horizon, as in a rainy-day photo, where at half it was darker than the sky.
            const float gray = (0.2126f * h[0] + 0.7152f * h[1] + 0.0722f * h[2]) * 0.8f * overcast_sky();
            for (int k = 0; k < 3; k++)
            {
                c.sun_color[k] *= 1 - 0.9f * o;
                c.sky_color[k] += (gray - c.sky_color[k]) * o;
            }
            return c;
        }

        // The ambient pass's and the traced ambient's level: with the physical sky, at its share of a day's sky light.
        float ambient_level()
        {
            return settings.ambient.level * (settings.sky.enabled && celestial ? celestial->ambient_scale : 1.0f);
        }

        AmbientSettings scaled_ambient()
        {
            AmbientSettings a = settings.ambient;
            a.level = ambient_level();
            return a;
        }

        // An ENHANCEMENTS_SCENE_TRACE capture's triangles as the writer thread writes its faces.
        struct TraceBuild
        {
            SceneBuilder builder;
            Vec3d reference {};
            std::optional<Vec3> floating_origin;    // b1 row 10 of the first face with shadow-mask constants
            bool light = false;                     // ENHANCEMENTS_SCENE_LIGHT: the faces' images, kept until the scene is built
            LightInputs inputs;
        };

        // What the writer thread built, for the render thread to upload.
        struct TraceBuilt
        {
            std::shared_ptr<const Bvh> bvh;         // empty when error says why
            std::shared_ptr<const std::vector<uint32_t>> alpha;  // its alpha buffer, empty without alpha tests
            std::string error;
            TraceScene scene;
        };
        Mailbox<TraceBuilt> trace_box;
        uint64_t trace_seen = 0;
        // scene_box's generation of the newest request that began a traced scene. A scene built for an older one, whose
        // capture was released or followed by another while the writer thread still built it, is dropped.
        uint64_t trace_asked = 0;
        uint64_t trace_generations = 0;
        // A scene of more triangles than this is cut to its nearest; halved each time a scene's buffers could not be made.
        // The nearest triangles a traced scene keeps: at 48 bytes each, under the 256 MB a buffer may take (25% of the
        // Deck's dedicated video memory). Halved after a failed upload.
        uint64_t trace_max_triangles = 5400000;
        std::optional<TraceFrame> trace_frame;      // this frame's, from the combine step
        RestartBurst restart_burst;                 // the samples' starts since a full pass, for the log
        uint64_t restart_burst_frame = 0;           // the frame of the burst's first
        bool trace_traced = false;                  // the trace pass writes this frame
        bool trace_wrote = false;                   // the trace pass wrote the last frame from its samples
        uint32_t trace_lens_index = 0xffffffffu;    // the lens sample of the camera it wrote that frame with
        bool gather_without_light = false;          // the gather is on over a scene captured without light
        std::string gather_sun_source;              // where the gather's sun came from at the last frame, for the log
        std::string trace_sun_source = "none";      // where the trace's sun came from at the last frame, for the log
        std::optional<SunCbuffers> sun_bytes;       // the newest shadow-mask constants read back
        uint64_t sun_bytes_frame = 0;               // the frame they were read back at
        std::optional<Vec3> logged_origin;          // b1 row 10 as the log last said it

        // EnhancementsSaveTrace's request: set by the C# thread, cleared by the render thread once the frame is copied.
        std::atomic<bool> trace_save_wanted { false };
        std::atomic<uint64_t> trace_save_asked { 0 };   // presents at the request
        // Presents a save waits for a traced frame before it is given up.
        constexpr uint64_t kTraceSaveWait = 300;

        // EnhancementsSaveFrame's request: set by the C# thread, cleared by the render thread once the frame is copied.
        std::atomic<bool> frame_save_wanted { false };
        std::atomic<uint64_t> frame_save_asked { 0 };   // presents at the request
        // Presents a frame save waits for a bloom step before it is given up.
        constexpr uint64_t kFrameSaveWait = 300;
        // The frame whose images are being read back, without them yet; render thread only.
        std::optional<FrameSave> frame_copy;
        uint32_t frames_saved = 0;
        std::string frame_saved;                    // the last saved folder's name, for the status line

        // The DNG asked for last, shared by the exports, the render thread and the worker, and its image once read back, held for
        // EnhancementsWriteDng.
        struct DngHeld
        {
            std::vector<float> rgba;    // rows as stored
            Size size;
            bool flip = true;
        };
        std::mutex dng_mutex;
        DngJob dng;
        DngHeld dng_held;
        // Render thread only: the id this frame develops at its tone map draw, taken at present, and the copy on its way back.
        std::optional<uint32_t> dng_develop_id;
        struct DngCopy
        {
            uint32_t id = 0;
            Size size;
            bool flip = true;
        };
        std::optional<DngCopy> dng_copy;
        bool accum_presented = false;       // the accumulator wrote its sum's average over this frame's HDR scene

        // Real seconds between the last two presents, which the autofocus eases over, and the newest focus read back.
        std::chrono::steady_clock::time_point last_present;
        float frame_seconds = 0;
        float dof_focus = 0;
        // Meters the clouds drifted along world x and z, wrapped well inside float precision.
        float cloud_wind[2] = { 0, 0 };
        // Meters the wind has carried the clouds in all, wrapped at a thousand kilometers: the RDR2 style's weather evolves by it.
        float cloud_travel = 0;
        // The auto exposure's stops ReShade.log last named, and when; it names them again once they move half a stop, at
        // most every 5 seconds.
        std::optional<float> logged_exposure;
        std::chrono::steady_clock::time_point logged_exposure_at;
        float flare_visibility = 0;

        // The depth of field's display place. Its bloom step leaves dof_display for the back buffer, which runs it within the
        // frame's present: in ReShade's effects when they began for the back buffer the frame before, else at present before
        // them. What is left at reshade_present is dropped, so a frame never takes another's depth.
        std::optional<DofDisplayFrame> dof_display;
        bool effects_began = false;         // reshade_begin_effects came for the back buffer since the last present
        bool in_effects = false;            // between that and reshade_finish_effects
        // This frame's enabled techniques in ReShade's order, and where among them it runs.
        std::vector<uint64_t> dof_techniques;
        DofEffectsPoint dof_point;
        std::string dof_where;              // where it last ran, for the log
        std::string dof_where_planned;      // where this frame plans it, for the log
        // The lens flare's bloom step leaves flare_display for the back buffer, which draws it after ReShade's effects, or at
        // present when they drew nothing the frame before, after the depth of field either way.
        std::optional<FlareDisplayFrame> flare_display;
        bool flare_failed_logged = false;   // the log said once that it could not draw
        void run_flare(ID3D11Resource *back_buffer, const FrameMap *map = nullptr);

        void log(reshade::log::level level, const std::string &message)
        {
            reshade::log::message(level, ("CameraTools Enhancements: " + message).c_str());
        }

        // Why the game's bloom sometimes does not match is unknown, so a frame whose bloom step fell back turns on the
        // tracker's trace for the frames after it, and the next such frame's draws go to ReShade.log, at most kBloomTraces
        // times a session. The trace stops kBloomTraceFrames presents after the last fall-back, because it asks every draw
        // for its inputs.
        constexpr uint32_t kBloomTraces = 3;
        constexpr uint64_t kBloomTraceFrames = 3600;
        bool bloom_noted = false;
        uint32_t bloom_traces = 0;
        uint64_t bloom_trace_until = 0;

        // A frame recorded on request: a file named record-frame in output_root() records the next frame's draws from the
        // combine step to the tone map, as diagnose_bloom does, with the copies into the HDR scene among them and the draws
        // the steps matched at, and is removed.
        bool record_frame = false;
        std::vector<uint64_t> debug_skip;   // the skip-shaders file's pixel shaders
        std::vector<std::string> debug_passes;  // the skip-passes file's pass names
        std::vector<std::string> record_notes;
        fs::path output_root();

        void note_record(const std::string &note)
        {
            if (record_frame && record_notes.size() < 600)
                record_notes.push_back("after draw " + std::to_string(tracker.traced().size()) + ": " + note);
        }

        // At present: the recorded frame to the log, then whether the next one is asked for.
        void record_present()
        {
            if (record_frame)
            {
                record_frame = false;
                log(reshade::log::level::info, "the recorded frame " + std::to_string(frames) + ": its " + std::to_string(tracker.traced().size())
                    + " draws from the combine step to the tonemap draw, with render targets (rt), depth (ds) and pixel shader inputs (t):");
                for (const std::string &line : describe_trace(tracker))
                    log(reshade::log::level::info, "  " + line);
                for (const std::string &note : record_notes)
                    log(reshade::log::level::info, "  " + note);
                record_notes.clear();
            }
            if (frames % 30 != 0)
                return;
            std::error_code error;
            // A debug file skip-shaders, of pixel shader hashes in hex one a line, leaves those draws out after the combine
            // step, to find which of the game's draws draws something.
            {
                std::vector<uint64_t> skip;
                std::ifstream in(output_root() / "skip-shaders");
                std::string line;
                while (std::getline(in, line))
                    if (!line.empty())
                        skip.push_back(std::strtoull(line.c_str(), nullptr, 16));
                debug_skip = std::move(skip);
            }
            // A debug file skip-passes, of pass names one a line as the status line writes them, leaves those passes out,
            // to measure what each costs in a frame.
            {
                std::vector<std::string> passes;
                std::ifstream in(output_root() / "skip-passes");
                std::string line;
                while (std::getline(in, line))
                    if (!line.empty())
                        passes.push_back(line);
                debug_passes = std::move(passes);
            }

            const fs::path ask = output_root() / "record-frame";
            if (fs::exists(ask, error))
            {
                fs::remove(ask, error);
                record_frame = true;
            }
        }

        // At present, for a frame whose bloom step fell back.
        void diagnose_bloom()
        {
            if (bloom_traces == kBloomTraces)
                return;
            bloom_trace_until = frames + kBloomTraceFrames;
            if (!tracker.tracing())
            {
                if (!bloom_noted)
                    log(reshade::log::level::info, "the game's bloom did not match in frame " + std::to_string(frames)
                        + ", so the bloom step's passes ran at the tonemap draw. The next such frame's draws go to this log.");
                bloom_noted = true;
                return;
            }
            const std::vector<std::string> lines = describe_trace(tracker);
            log(reshade::log::level::info, "the game's bloom did not match in frame " + std::to_string(frames) + ". Its "
                + std::to_string(tracker.traced().size()) + " draws from the combine step to the tonemap draw, with render targets (rt), depth (ds) "
                "and pixel shader inputs (t), each texture by frame-map entry or as #number DXGI_FORMAT:size:");
            for (const std::string &line : lines)
                log(reshade::log::level::info, "  " + line);
            bloom_traces++;
        }

        std::string hdr_copy_note(resource source, resource dest, const char *how)
        {
            const std::optional<Texture> &hdr = tracker.map()[Entry::hdr_scene];
            if (!hdr)
                return {};
            const uint64_t id = static_cast<uint64_t>(hdr->id);
            if (dest.handle != id && source.handle != id)
                return {};
            char text[160];
            std::snprintf(text, sizeof text, "%s %s the HDR scene (%s #%llx)", how, dest.handle == id ? "into" : "out of", dest.handle == id ? "from" : "to",
                static_cast<unsigned long long>(dest.handle == id ? source.handle : dest.handle));
            return text;
        }

        // A restore that left the game's bindings different would corrupt the rest of every frame, so the add-on stops
        // for good.
        void trip(const char *moved)
        {
            sticky_error = ENHANCEMENTS_ERROR_STATE;
            armed.store(false, std::memory_order_relaxed);
            log(reshade::log::level::error, std::string("the game's ") + moved + " differed after restoring state. Enhancements are off until the game restarts.");
        }

        // Runs jobs on its own thread in the order they came. The thread ends when it runs out of work.
        class Worker
        {
        public:
            // Left running at the process's exit, where joining it in the CRT's teardown could wait on the loader lock.
            ~Worker()
            {
                if (thread_.joinable())
                    thread_.detach();
            }

            void push(std::function<void()> job)
            {
                std::lock_guard lock(mutex_);
                jobs_.push_back(std::move(job));
                if (!running_)
                {
                    running_ = true;
                    // The last thread has taken its last job and only returns.
                    if (thread_.joinable())
                        thread_.join();
                    thread_ = std::thread([this] { run(); });
                }
            }

            // Waits for every job and for the thread's end, so no code of the add-on runs on it once it is unloaded.
            void finish()
            {
                for (;;)
                {
                    {
                        std::lock_guard lock(mutex_);
                        if (!running_)
                        {
                            if (thread_.joinable())
                                thread_.join();
                            return;
                        }
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
            }

        private:
            void run()
            {
                for (;;)
                {
                    std::function<void()> job;
                    {
                        std::lock_guard lock(mutex_);
                        if (jobs_.empty())
                        {
                            running_ = false;
                            return;
                        }
                        job = std::move(jobs_.front());
                        jobs_.pop_front();
                    }
                    job();
                }
            }

            std::mutex mutex_;
            std::deque<std::function<void()>> jobs_;
            bool running_ = false;
            std::thread thread_;
        };

        Worker worker;

        void write_file(const fs::path &path, const std::string &bytes)
        {
            std::error_code error;
            fs::create_directories(path.parent_path(), error);
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            if (!out)
                log(reshade::log::level::warning, "could not write " + path.u8string() + ".");
        }

        // ReShade's base path, which RESHADE_BASE_PATH_OVERRIDE sets to C:\ReShade on the Deck, as FrameCensus finds it.
        fs::path output_root()
        {
            fs::path base;
            using GetBasePath = bool (*)(char *, size_t *);
            const auto get_base_path = reinterpret_cast<GetBasePath>(GetProcAddress(reshade::internal::get_reshade_module_handle(), "ReShadeGetBasePath"));
            if (get_base_path != nullptr)
            {
                size_t size = 0;
                get_base_path(nullptr, &size);
                std::string path(size, '\0');
                get_base_path(path.data(), &size);
                path.resize(std::strlen(path.c_str()));
                base = fs::u8path(path);
            }
            if (base.empty())
            {
                wchar_t module_path[MAX_PATH] = {};
                GetModuleFileNameW(addon_module, module_path, MAX_PATH);
                base = fs::path(module_path).parent_path().parent_path();
            }
            return base / "Enhancements";
        }

        // The game's grade at one tone map draw, for the tonemap pass.
        struct GameGrade
        {
            bool copied = false;    // the draw's own grade is in the pass's constants
            bool bloom = true;      // the draw's shader adds the bloom
        };

        // By the hash of a pixel shader the game drew its tone map with: where its code keeps the grade, or none for a
        // shader that is not the tone map the add-on knows. Render thread only.
        std::unordered_map<uint64_t, std::optional<GradeLayout>> grade_layouts;
        // The shader of the last tone map draw, named in the log when it changes, at most kGradeNotes times.
        constexpr uint32_t kGradeNotes = 16;
        uint64_t grade_shader = 0;
        uint32_t grade_notes = 0;

        std::string shader_name(uint64_t hash)
        {
            char name[17];
            std::snprintf(name, sizeof name, "%016llx", static_cast<unsigned long long>(hash));
            return name;
        }

        std::string place(const GradeValue &value) { return std::to_string(value.row) + "." + "xyzw"[value.component]; }

        // At the game's tone map draw, before any pass of ours draws there: a pass binds its own shader and constants, and
        // the grade is in the draw's. Finds where the draw's shader keeps the grade and copies it for the tonemap pass.
        // The rows differ between the shader's variants (the game's Bloom setting picks another), so each shader is read
        // once, and the log names each one the game changes to, with the values it held.
        GameGrade take_game_grade()
        {
            if (const std::optional<std::array<float, 16>> g = gpu.read_game_grade())
            {
                char text[320];
                std::snprintf(text, sizeof text, "red becomes (%.4f, %.4f, %.4f), green (%.4f, %.4f, %.4f) and blue (%.4f, %.4f, %.4f); "
                    "exposure %.4f, bloom %.4f, gamma %.4f", (*g)[0], (*g)[1], (*g)[2], (*g)[4], (*g)[5], (*g)[6], (*g)[8], (*g)[9], (*g)[10],
                    (*g)[12], (*g)[13], (*g)[14]);
                log(reshade::log::level::info, std::string("the game's grade at that tone map draw: ") + text + ".");
            }
            const std::optional<ShaderCode> code = shaders.find(gpu.bound_pixel_shader());
            const uint64_t hash = code ? code->hash : 0;
            auto known = grade_layouts.find(hash);
            const bool first = known == grade_layouts.end();
            if (first)
            {
                std::optional<GradeLayout> layout;
                if (code)
                    if (const std::optional<Shex> shex = decode_shex(reinterpret_cast<const uint8_t *>(code->code->data()), code->code->size()))
                        layout = find_grade(*shex);
                known = grade_layouts.emplace(hash, layout).first;
            }
            const std::optional<GradeLayout> &layout = known->second;
            const bool copied = layout && gpu.copy_game_grade(*layout);
            if (hash != grade_shader && grade_notes < kGradeNotes)
            {
                grade_notes++;
                std::string note = "the game's tone map draw of frame " + std::to_string(frames) + " uses pixel shader " + shader_name(hash);
                if (layout)
                {
                    note += ", which keeps its color matrix in rows " + std::to_string(layout->color_row) + " to " + std::to_string(layout->color_row + 2)
                        + " of its constants, its exposure at " + place(layout->exposure) + ", its gamma at " + place(layout->gamma)
                        + (layout->bloom ? " and its bloom at " + place(*layout->bloom) + "." : " and adds no bloom.");
                    if (copied)
                        gpu.request_game_grade();
                    else
                        note += " Its constants could not be copied, so the tonemap pass uses exposure 1, no color matrix and gamma 1.";
                }
                else
                {
                    note += code ? ", which is not the tone map the add-on knows" : ", whose code the add-on never saw";
                    if (code && first)
                    {
                        const fs::path path = output_root() / ("tonemap-" + shader_name(hash) + ".ps.dxbc");
                        note += " and is saved as " + path.u8string();
                        worker.push([path, bytes = code->code] { write_file(path, *bytes); });
                    }
                    note += ". The tonemap pass uses exposure 1, no color matrix and gamma 1 in place of the game's.";
                }
                log(reshade::log::level::info, note);
            }
            grade_shader = hash;
            return { copied, !layout || layout->bloom.has_value() };
        }

        std::string timestamp()
        {
            SYSTEMTIME time;
            GetLocalTime(&time);
            char text[32];
            std::snprintf(text, sizeof text, "%04u%02u%02u-%02u%02u%02u", time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond);
            return text;
        }

        // What the worker writes into: touched only by worker jobs once the capture starts.
        struct CompareFiles
        {
            fs::path folder;
            std::vector<CompareRow> rows;
        };

        // A comparison capture in progress, on the render thread. compare_tick() says what each present does.
        struct Capture
        {
            std::vector<Variant> variants;
            Settings before;
            uint32_t present = 0;
            std::optional<Size> render;         // the first armed frame's, which every later armed frame must match
            std::vector<std::string> lines;     // describe() at each variant's second copy
            uint32_t read = 0;                  // variants read back and handed to the worker
            std::shared_ptr<CompareFiles> files;
            uint32_t waited = 0;                // presents the variant about to be copied waited for its trace's samples
            // The trace's passes when that wait began, its passes at the last present, and the presents waited when the
            // newest of them came in: the pace trace_wait_limit sets the wait's limit by.
            std::optional<uint32_t> wait_first;
            uint32_t wait_passes = 0, wait_pass_presents = 0;
            std::vector<CompareRow> trace;      // each copied variant's trace fields, at its second copy
            std::vector<bool> views;            // whether each copied variant's view was copied too
        };

        std::optional<Capture> capture;
        uint32_t compare_count = 0;  // the last capture's variants, for describe's progress until all are saved

        Texture resolve(device *dev, resource_view view)
        {
            if (view.handle == 0)
                return {};
            const resource res = dev->get_resource_from_view(view);
            const resource_desc desc = dev->get_resource_desc(res);
            if (desc.type != resource_type::texture_2d)
                return { static_cast<ResourceId>(res.handle), Format::unknown, {} };
            return { static_cast<ResourceId>(res.handle), static_cast<Format>(dev->get_resource_view_desc(view).format), { desc.texture.width, desc.texture.height } };
        }

        std::array<Texture, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT> draw_inputs;

        // Answers DrawQueries from the native context on first call. Matchers ask only when the targets fit a step.
        class NativeDraw final : public DrawQueries
        {
        public:
            explicit NativeDraw(ID3D11DeviceContext *context) : context_(context) {}

            const Texture *ps_inputs(uint32_t *count) override
            {
                if (!read_)
                {
                    ID3D11ShaderResourceView *srvs[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT] = {};
                    context_->PSGetShaderResources(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT, srvs);
                    for (uint32_t slot = 0; slot < D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT; slot++)
                    {
                        ID3D11ShaderResourceView *srv = srvs[slot];
                        Texture &t = draw_inputs[slot];
                        t = {};
                        if (srv == nullptr)
                            continue;
                        count_ = slot + 1;
                        ID3D11Resource *resource = nullptr;
                        srv->GetResource(&resource);
                        t.id = static_cast<ResourceId>(reinterpret_cast<uintptr_t>(resource));
                        D3D11_RESOURCE_DIMENSION dimension;
                        resource->GetType(&dimension);
                        if (dimension == D3D11_RESOURCE_DIMENSION_TEXTURE2D)
                        {
                            D3D11_TEXTURE2D_DESC desc;
                            static_cast<ID3D11Texture2D *>(resource)->GetDesc(&desc);
                            t.format = static_cast<Format>(desc.Format);
                            t.size = { desc.Width, desc.Height };
                        }
                        resource->Release();
                        srv->Release();
                    }
                    read_ = true;
                }
                *count = count_;
                return draw_inputs.data();
            }

        private:
            ID3D11DeviceContext *context_;
            bool read_ = false;
            uint32_t count_ = 0;
        };

        bool camera_known() { return camera_age != UINT32_MAX; }

        // The shadow-mask constants while the game still draws its shadow mask. At night it draws none, and constants
        // from the day would give the night a day's sun and floating origin.
        const std::optional<SunCbuffers> &fresh_sun()
        {
            static const std::optional<SunCbuffers> none;
            return sun_bytes && frames - sun_bytes_frame <= kFreshSunFrames ? sun_bytes : none;
        }

        Inputs inputs() { return { camera_known(), sun_frame, trace_gpu.state(), trace_traced }; }

        // The trace pass reads the game's sun direction and floating origin from the shadow-mask constants while it traces.
        bool trace_tracing() { return settings.enabled && settings.trace.enabled && trace_gpu.state() == TraceState::ready; }

        // At the shadow-mask draw, before it runs: parse the newest finished readback of an earlier frame's constants,
        // then copy this draw's. The passes draw with this frame's copies on the GPU, so they stay exact while the camera
        // moves. The readback only decides whether they use them and gives the cascade layout, which changes only with
        // the graphics settings, and with it the atlas's size, which sun_check compares. A frame the scene capture replays
        // copies them too, so the capture can place its geometry with that frame's own camera.
        void gather_sun(const FrameMap &map)
        {
            if (!(wants_sun(settings) || scene_frame || trace_tracing()) || !map[Entry::sun_atlas])
                return;
            if (const std::optional<SunCbuffers> bytes = gpu.sun_constants(frames))
            {
                sun_parse = parse_sun_shadows(*bytes);
                sun_bytes = bytes;
                sun_bytes_frame = frames;
            }
            sun_frame = sun_check(sun_parse, gpu.gather_sun(*map[Entry::sun_atlas], frames), map[Entry::sun_atlas]->size);
        }

        // At the bloom step, before our passes and the lens sample's gap fill among them: the highlight lift over the HDR scene.
        void lift_at_bloom(const FrameMap &map)
        {
            if (accumulate.generation != lift_generation)
            {
                lift_generation = accumulate.generation;
                log(reshade::log::level::info, "the highlight lift of generation " + std::to_string(accumulate.generation) + ": out-of-focus light "
                    + std::to_string(accumulate.lift_threshold) + " times its surroundings and above, at strength " + std::to_string(accumulate.lift)
                    + ", CoC " + std::to_string(accumulate.lift_coc[0]) + " px a diopter from focus at " + std::to_string(accumulate.lift_coc[1]) + " diopters.");
            }
            const char *moved = nullptr;
            std::optional<GameCall> call;
            {
                StateGuard guard(gpu.context(), moved);
                call = gpu.run_lift(map, accumulate, camera);
            }
            if (moved)
                trip(moved);
            else if (!call)
                frame_error = ENHANCEMENTS_ERROR_TEXTURE;
        }

        // At the bloom step, after our passes: the accumulator, so each sample's scene includes their effects.
        void accumulate_at_bloom(const FrameMap &map)
        {
            if (accumulate.mode == AccumulateMode::off || !map[Entry::hdr_scene])
                return;
            // An anchored traced shot's view is added only from a frame the trace wrote whole under its lens sample: before
            // that, the pixels its anchor lacked would show the game's light. Only while the shot asks for its anchor: the
            // trace keeps the last traced shot's anchor while it does not run, as in an untraced shot after it.
            const bool anchored = settings.trace.anchor && trace_gpu.anchored();
            const bool traced_view = !anchored || (trace_wrote && trace_lens_index == camera.lens.index);
            const AccumulateTick tick = accumulate_tick(accumulator, accumulate, camera.lens, camera_age == 0 && traced_view, map.render);
            // Which marked frames a sum passes by, and which samples it skips, for a shot that adds fewer samples than it shows.
            const bool adds = accumulate.mode == AccumulateMode::add || accumulate.mode == AccumulateMode::shutter;
            if (adds && camera.lens.mark && !tick.add && tick.next.last_index != camera.lens.index && accumulate_notes < 12)
            {
                accumulate_notes++;
                log(reshade::log::level::info, "the accumulator passes by sample " + std::to_string(camera.lens.index) + "'s marked frame: its camera is "
                    + std::to_string(camera_age) + " frames old" + (traced_view ? std::string() : ", not traced whole under it") + ".");
            }
            if (tick.add && tick.next.samples > 1 && accumulator.last_index && camera.lens.index != *accumulator.last_index + 1 && accumulate_notes < 12)
            {
                accumulate_notes++;
                log(reshade::log::level::info, "the accumulator adds sample " + std::to_string(camera.lens.index) + " after sample "
                    + std::to_string(*accumulator.last_index) + ".");
            }
            // A shutter's sum empties every video frame, so its notes count for the whole video.
            if (tick.clear && accumulate.mode != AccumulateMode::shutter)
                accumulate_notes = 0;
            if (tick.add && tick.next.samples == 1)
                accumulate_first = camera.lens.index;
            if (tick.present && presented_generation != accumulate.generation && (presented_generation = accumulate.generation, true))
                log(reshade::log::level::info, "the accumulator presents " + std::to_string(accumulator.samples) + " samples, the first sample "
                    + std::to_string(accumulate_first) + " and the last " + (accumulator.last_index ? std::to_string(*accumulator.last_index) : std::string("none")) + ".");
            if (!tick.clear && !tick.add && !tick.present)
                return;
            const char *moved = nullptr;
            std::optional<GameCall> call;
            {
                StateGuard guard(gpu.context(), moved);
                call = gpu.run_accumulate(map, tick, accumulate, camera.lens, settings.flip);
            }
            if (moved)
                trip(moved);
            else if (!call)
            {
                frame_error = ENHANCEMENTS_ERROR_TEXTURE;
                accumulator = {};
            }
            else
            {
                accumulator = tick.next;
                accum_presented = tick.present;
                if (tick.present && accumulate.mode == AccumulateMode::shutter)
                    shutter_presents++;
            }
        }

        // At the bloom step: copies the asked point's depth while no copy is in flight. Needs a camera to turn it into
        // meters when it is read.
        void copy_depth_at_bloom(const FrameMap &map)
        {
            if (depth_copy || !camera_known() || !map[Entry::depth])
                return;
            float u, v;
            {
                std::lock_guard lock(depth_mutex);
                if (!depth_ask.active)
                    return;
                u = depth_ask.u;
                v = depth_ask.v;
            }
            const std::optional<Pixel> at = depth_pixel(map.render, u, v, settings.flip);
            if (at && gpu.copy_depth_texel(map, *at))
                depth_copy = DepthCopy { u, v, frames, camera };
        }

        // At present: reads the texel in flight once the GPU is done with it, and answers the point it was copied for.
        void read_depth()
        {
            if (!depth_copy)
                return;
            const std::optional<float> raw = gpu.read_depth_texel();
            if (!raw)
                return;
            const DepthCopy copy = *depth_copy;
            depth_copy.reset();
            const std::optional<float> meters = view_depth(copy.camera, copy.u, copy.v, *raw);
            std::lock_guard lock(depth_mutex);
            if (meters && depth_ask.active && depth_ask.u == copy.u && depth_ask.v == copy.v)
            {
                depth_ask.meters = *meters;
                depth_ask.answered = copy.frame;
            }
        }

        std::string vec_text(const Vec3 &v)
        {
            char text[96];
            std::snprintf(text, sizeof text, "(%.3f, %.3f, %.3f)", v[0], v[1], v[2]);
            return text;
        }

        // A change of b1 row 10, the game's floating origin, is a world shift under the traced scene, which has no way to
        // follow it yet: the scene goes stale. Every change is logged.
        void check_world_shift(const Vec3 &now)
        {
            if (!logged_origin || origin_moved(*logged_origin, now))
                log(reshade::log::level::info, "b1 row 10, the game's floating origin, is " + vec_text(now) + " in frame " + std::to_string(frames) + ".");
            logged_origin = now;
            // While the game runs, the row reads all zero: it then holds no origin. A real shift moves it to another place,
            // and the consistency grid still finds a scene that no longer matches the depth.
            if (now[0] == 0 && now[1] == 0 && now[2] == 0)
                return;
            if (!trace_scene.floating_origin)
                trace_scene.floating_origin = now;
            else if (origin_moved(*trace_scene.floating_origin, now))
                trace_gpu.stale("the world shifted: b1 row 10 moved from " + vec_text(*trace_scene.floating_origin) + " to " + vec_text(now));
        }

        // At the combine step, before the plan: what the trace pass does this frame, which says whether it writes the
        // frame. The sun comes from the game's cascade 0 when its constants were read back, else from the pushed camera.
        void prepare_trace(const FrameMap &map)
        {
            trace_frame.reset();
            trace_traced = false;
            if (!trace_tracing() || !camera_known() || map.render.width == 0)
                return;
            Vec3 toward = { camera.toward_sun[0], camera.toward_sun[1], camera.toward_sun[2] };
            std::string source = toward == Vec3 {} ? "none" : "pushed";
            if (const std::optional<SunCbuffers> &sun = fresh_sun())
            {
                const SunFacts facts = sun_facts(*sun);
                if (facts.toward_sun)
                {
                    toward = *facts.toward_sun;
                    source = "game";
                }
                if (facts.floating_origin)
                    check_world_shift(*facts.floating_origin);
                if (trace_gpu.state() != TraceState::ready)
                    return;
            }
            if (source != trace_sun_source)
            {
                // Cascade 0 is what the game's own sun shadows follow: on build 202's capture, sun rays along it agreed with
                // the game's shadow mask on 94.7% of the world pixels within 60 m, and along the pushed camera's, 5.4
                // degrees off, on 74.8% (README, "Tracing").
                const Vec3 pushed = { camera.toward_sun[0], camera.toward_sun[1], camera.toward_sun[2] };
                const double cosine = double(toward[0]) * pushed[0] + double(toward[1]) * pushed[1] + double(toward[2]) * pushed[2];
                char apart[64];
                std::snprintf(apart, sizeof apart, ", %.2f degrees apart", std::acos(std::clamp(cosine, -1.0, 1.0)) * 57.29577951308232);
                log(reshade::log::level::info, "the trace's sun comes from " + (source == "game" ? "the game's cascade 0, which the game's own sun shadows follow: " + vec_text(toward)
                    : source == "pushed" ? "the pushed camera, as the game's shadow-mask constants were not read: " + vec_text(toward)
                    : std::string("nowhere: there is no sun")) + "; the pushed camera's is " + vec_text(pushed) + (source == "game" && pushed != Vec3 {} ? apart : "") + ".");
                trace_sun_source = source;
            }
            std::optional<TraceConstants> constants = trace_constants(settings.trace, ambient_level(), camera, settings.flip, map.render,
                trace_scene.reference, toward, static_cast<uint32_t>(trace_gpu.generation()));
            if (!constants)
                return;
            if (trace_scene.counts.past_max > 0)
                constants->eye_position[3] = static_cast<float>(trace_scene.counts.kept_reach);
            // The physical water's waves bend the light down to its beds each a little differently (trace_common.hlsli's
            // water_entry_of), as gather.hlsli's sun off them takes it.
            if (settings.water.enabled)
                constants->trace_water[0] = kWaterSlopes * settings.water.waves * settings.water.waves;
            // The gather over a scene with light: the sun as the game shades with it now, and the ambient light the scene
            // was built with.
            gather_without_light = settings.gather.enabled && !trace_gpu.light();
            std::optional<GatherConstants> gather;
            if (settings.gather.enabled && trace_gpu.light())
            {
                const Vec3 pushed_color = { camera.sun_color[0], camera.sun_color[1], camera.sun_color[2] };
                const Vec3 pushed_direction = { camera.toward_sun[0], camera.toward_sun[1], camera.toward_sun[2] };
                const SunLight sun = sun_light(combine_read, source == "game" ? std::optional<Vec3>(toward) : std::nullopt, pushed_color, pushed_direction);
                const std::string said = std::string(kLightSourceNames[static_cast<size_t>(sun.color_source)]) + kLightSourceNames[static_cast<size_t>(sun.shade_source)]
                    + sun.why;
                if (said != gather_sun_source)
                {
                    const double cosine = double(sun.shade[0]) * toward[0] + double(sun.shade[1]) * toward[1] + double(sun.shade[2]) * toward[2];
                    char apart[64];
                    std::snprintf(apart, sizeof apart, "%.2f degrees", std::acos(std::clamp(cosine, -1.0, 1.0)) * 57.29577951308232);
                    log(reshade::log::level::info, "the gather's sun: its color " + vec_text(sun.color) + " from the " + (sun.color_source == LightSource::game
                        ? std::string("game's combine constants") : "pushed camera") + ", its shading direction " + vec_text(sun.shade) + " from the "
                        + (sun.shade_source == LightSource::game ? std::string("game's combine constants") : "pushed camera") + (sun.why.empty() ? "" : " (" + sun.why + ")")
                        + ", " + apart + " from the shadows' " + vec_text(toward) + "; the pushed camera's color " + vec_text(pushed_color) + " and direction "
                        + vec_text(pushed_direction) + ".");
                    gather_sun_source = said;
                }
                gather = gather_constants(settings.gather, sun, trace_gpu.light()->ambient, settings.ambient.level);
                gather->sun[3] = kSourceOverMean * trace_gpu.light()->view_mean;
                // The physical water's clarity, for the light the gather carries under water.
                if (settings.water.enabled)
                {
                    std::memcpy(&gather->counts[3], &settings.water.clarity, sizeof(float));
                    // Its ripples' mean square slope, which the sun's light off it spreads by: Cox and Munk's for a breeze of
                    // 2 m/s over open water, 0.003 + 0.00512 x 2, its slopes scaled by Waves as water_surface.hlsli's are.
                    gather->shade[3] = kWaterSlopes * settings.water.waves * settings.water.waves;
                }
            }
            const GatherConstants *gathered = gather ? &*gather : nullptr;
            // A shot's traced lights, in the scene's frame; none outside a shot.
            const GatherLights lights = gathered && shot_frame ? gather_lights(shot_lights, trace_scene.reference) : GatherLights {};
            ReflectConstants reflect = gathered ? reflect_constants(settings.reflect) : ReflectConstants {};
            // The physical water's reflections, traced over all its pixels, eight runs of the kernel a pass: their lobe, the
            // ripples too small to draw, is wide, and one run left a 4K shot of 16 samples grainy.
            if (gathered && settings.water.enabled)
            {
                reflect.params[2] = 1;
                reflect.params[3] = std::max(reflect.params[3], 8.0f);
            }
            trace_frame = trace_gpu.preview(trace_key(trace_gpu.generation(), map.render, camera, toward, settings.trace, gathered, lights, reflect,
                trace_gpu.sky_version()), settings.trace,
                *constants, settings.gather, gathered, lights, reflect);
            trace_traced = trace_frame->traced;
        }

        // At present: asks for the physical skies this frame wants, and puts a traced scene's up once it is built for the
        // light the scene has now. With the physical sky off, puts the scene's own sky map back.
        void tick_sky()
        {
            sky_draw.reset();
            if (!settings.sky.enabled)
            {
                if (trace_gpu.sky_version() != 0 && trace_gpu.light() && trace_gpu.set_sky(trace_gpu.light()->sky, 0))
                    log(reshade::log::level::info, "the traced scene's sky is its own again.");
                live_sky.reset();
                gpu.set_physical_sky({}, 0);
                trace_gpu.set_cloud_sky(nullptr);
                return;
            }
            // The sky's sun from the bodies, or from the camera's sky sun before any came.
            const Celestial bodies = celestial.value_or(Celestial {});
            running_sunset = settings.sky.sunset;
            SkyRequest live = sky_request(bodies, settings.sky.haze, settings.sky.sunset);
            if (live.sun.toward == Vec3f {})
                live.sun.toward = { camera.toward_sky_sun[0], camera.toward_sky_sun[1], camera.toward_sky_sun[2] };
            if (live.sun.toward != Vec3f {} && (!live_sky_asked || sky_request_differs(*live_sky_asked, live)))
            {
                // A new sky map starts a trace's samples again, so the log says what changed while one runs.
                if (live_sky_asked && trace_gpu.state() != TraceState::none)
                    log(reshade::log::level::info, "the live sky is built again, as its " + sky_request_change(*live_sky_asked, live) + " changed.");
                if (!live_sky_builder)
                    live_sky_builder.emplace();
                live_sky_builder->request(live);
                live_sky_asked = live;
            }
            const uint64_t had = live_sky ? live_sky->version : 0;
            live_sky = live_sky_builder ? live_sky_builder->latest() : nullptr;
            if (!live_sky)
                return;
            if (had == 0)
            {
                const Vec3f &h = live_sky->horizon, up = sky_irradiance(live_sky->map, { 0, 1, 0 });
                char text[260];
                std::snprintf(text, sizeof text, "the live view's sky is the physical one: haze %.2f, day %.2f, the moon %s, its light on a floor (%.4g, %.4g, %.4g), its horizon (%.4g, %.4g, %.4g).",
                    live_sky->request.haze, bodies.days, bodies.stars ? "and the stars drawn" : "and the stars unknown", up[0], up[1], up[2], h[0], h[1], h[2]);
                log(reshade::log::level::info, text);
            }
            // This frame's lights over the newest atmosphere, at this frame's scale.
            SkyDraw draw;
            draw.atmosphere = live_sky->atmosphere;
            draw.request = live;
            draw.scale = sky_scale(*draw.atmosphere, live.sun, live.moon, live.exposure);
            draw.stars = bodies.stars;
            draw.moon_north = bodies.moon_north;
            draw.axes = bodies.axes;
            draw.moon_phase = bodies.moon_phase;
            draw.cloud_light = cloud_light(*draw.atmosphere, live, settings.clouds.base * 0.001f);
            draw.aerial = settings.sky.aerial;
            draw.vegetation = bodies.vegetation_scale;
            draw.auto_share = auto_exposure_share(live.sun);
            draw.overcast = overcast();
            game_lights_box.take(game_lights, game_lights_seen);
            sky_draw = draw;
            // The traced shot's rays meet the clouds over the physical sky.
            gpu.set_physical_sky(live_sky->map.texels, live_sky->version);
            trace_gpu.set_cloud_sky(gpu.traced_cloud_sky());
            if (live_sky->version != trace_gpu.sky_version() && trace_gpu.set_sky(live_sky->map, live_sky->version))
            {
                const Vec3f &h = live_sky->horizon;
                char text[200];
                std::snprintf(text, sizeof text, "the traced scene's sky is the physical one, version %llu: haze %.2f, its horizon (%.4g, %.4g, %.4g).",
                    static_cast<unsigned long long>(live_sky->version), live_sky->request.haze, h[0], h[1], h[2]);
                log(reshade::log::level::info, text);
            }
        }

        // The live view's physical sky map, while the physical sky is on and one is built.
        const SkyMap *live_physical_sky() { return settings.sky.enabled && live_sky ? &live_sky->map : nullptr; }

        // The camera the haze and the light shafts read: with the physical sky, its sky color is the physical horizon's at
        // the pushed sky color's luminance.
        Camera sky_camera()
        {
            Camera c = camera;
            const SkyMap *physical = live_physical_sky();
            if (!physical)
                return c;
            const auto luma = [](const float *v) { return 0.2126f * v[0] + 0.7152f * v[1] + 0.0722f * v[2]; };
            const Vec3f &h = live_sky->horizon;
            const float from = luma(h.data()), to = luma(camera.sky_color);
            if (from > 1e-9f)
                for (int k = 0; k < 3; k++)
                    c.sky_color[k] = h[size_t(k)] * to / from;
            return c;
        }

        // The camera the clouds read: with the physical sky, the sky light from above in it, which shines on the clouds as
        // on a level floor.
        Camera cloud_camera()
        {
            Camera c = sky_camera();
            if (const SkyMap *physical = live_physical_sky())
            {
                const Vec3f up = sky_irradiance(*physical, { 0, 1, 0 });
                for (int k = 0; k < 3; k++)
                    c.sky_color[k] = up[size_t(k)];
            }
            return c;
        }

        // What a save holds besides the frame's images, as the trace pass has it now; TraceGpu::copy_for_save adds the
        // constants it last uploaded, its state, passes and counters.
        TraceSave trace_save_meta()
        {
            TraceSave s;
            s.settings = settings.trace;
            s.level = settings.ambient.level;
            s.camera = camera;
            s.reference = trace_scene.reference;
            s.sun = fresh_sun();
            s.sun_source = trace_sun_source;
            s.floating_origin = trace_scene.floating_origin;
            s.scene = trace_scene.folder;
            s.generation = trace_gpu.generation();
            s.bvh_hash = trace_gpu.hash();
            s.triangles = trace_gpu.triangles();
            s.nodes = trace_gpu.nodes();
            s.mrays = trace_gpu.mrays();
            s.frame = frames;
            s.gather = settings.gather;
            // Whether the kernels took the faces' materials, which also needs a scene that kept them.
            s.gather.materials = trace_frame && trace_frame->materials;
            if (settings.water.enabled && celestial)
                s.water = { settings.water.waves, settings.water.size, settings.clouds.wind_direction * 0.01745329f, celestial->water_seconds };
            return s;
        }

        // At the tone map draw of the frame after EnhancementsDevelopDng: the DNG's image from what this frame's bloom step left,
        // copied for tick_dng to read back.
        void develop_dng(const FrameMap &map, uint32_t id, const GameGrade &grade, bool tonemapped)
        {
            dng_develop_id.reset();
            const DngDevelop develop { accum_presented, accumulate.gain, dof_display ? &*dof_display : nullptr, dng_grade(settings.tonemap, tonemapped), grade.copied, grade.bloom,
                flare_display ? &*flare_display : nullptr };
            if (gpu.develop_dng(map, develop))
            {
                dng_copy = DngCopy { id, map.render, settings.flip };
                return;
            }
            log(reshade::log::level::warning, "DNG " + std::to_string(id) + " could not be developed at frame " + std::to_string(frames)
                + "'s tone map draw: it had no HDR scene, or a texture of ours failed.");
            std::lock_guard lock(dng_mutex);
            dng_developed(dng, id, DngFailure::develop, frames);
        }

        // At present: the DNG's read back once the GPU has it, its give-ups, and the id the next frame develops.
        void tick_dng()
        {
            if (dng_copy && gpu.ready())
            {
                std::vector<float> rgba;
                if (const Readback::Read read = gpu.read_dng(rgba); read != Readback::Read::not_ready)
                {
                    const DngCopy copy = *dng_copy;
                    dng_copy.reset();
                    const bool ok = read == Readback::Read::ok && rgba.size() == size_t(copy.size.width) * copy.size.height * 4;
                    if (!ok)
                        log(reshade::log::level::warning, "DNG " + std::to_string(copy.id) + "'s image could not be read back.");
                    std::lock_guard lock(dng_mutex);
                    if (dng_developed(dng, copy.id, ok ? DngFailure::none : DngFailure::readback, frames))
                        dng_held = { std::move(rgba), copy.size, copy.flip };
                }
            }
            std::lock_guard lock(dng_mutex);
            if (dng_expire(dng, frames))
            {
                dng_held = {};
                log(reshade::log::level::warning, "DNG " + std::to_string(dng.id) + " was given up: " + (dng.failure == DngFailure::dropped
                    ? "no write asked for it within " + std::to_string(kDngHold) + " presents of it being ready."
                    : "no tone map draw developed it within " + std::to_string(kDngDevelopWait) + " presents."));
            }
            dng_develop_id = dng.state == DngState::developing && !dng_copy ? std::optional(dng.id) : std::nullopt;
        }

        void run_plugins_gbuffer(uint32_t step, const FrameMap &map);

        // The work at one moment. Returns the event's return value: true skips the game's call.
        bool on_step(Step step)
        {
            if (!camera_taken)
            {
                camera_taken = true;
                if (camera_box.take(camera, camera_seen))
                    camera_age = 0;
                // A video renders frame by frame, so what moves over time steps by the time each frame stands for.
                if (camera_age == 0 && camera.frame_seconds > 0)
                    frame_seconds = camera.frame_seconds;
            }
            const FrameMap &map = tracker.map();
            // The plug-ins draw into the G-buffer when its pass ends, before anything reads it, and read it whole once the
            // lighting begins.
            if ((step == Step::gbuffer_done || step == Step::combine) && plugins.loaded() && gpu.ready())
                run_plugins_gbuffer(step == Step::gbuffer_done ? plugin::kGBufferDone : plugin::kGBufferLit, map);
            if (step == Step::shadow_mask)
                gather_sun(map);
            if (step == Step::combine)
            {
                // The game reuses the G-buffer's targets after its combine, so the character light pass at bloom reads copies.
                if (settings.enabled && settings.character_light.enabled && !gpu.copy_character_gbuffer(map))
                    log(reshade::log::level::warning, "studio lighting: the G-buffer could not be copied at the combine step.");
                // Before any pass of ours writes the shadow mask or the irradiance.
                if (scene_gbuffer || scene_light)
                    scene_gpu.copy_gbuffer(map, { scene_gbuffer || scene_light, scene_gbuffer || (scene_light && scene_first), scene_gbuffer, scene_light });
                prepare_trace(map);
                // A save while the scene is stale, which the trace pass no longer runs for: this frame's images with the
                // history as it was when the scene went stale.
                if (trace_save_wanted.load() && !trace_gpu.saving() && trace_gpu.state() == TraceState::stale && gpu.save_trace(map, trace_save_meta(), trace_gpu))
                    trace_save_wanted = false;
            }
            // The lit opaque scene before the game draws anything see-through over it, which it sorts anew each frame: what
            // physical water sees through and mirrors.
            if (step == Step::forward && settings.enabled && settings.sky.enabled && settings.water.enabled)
            {
                gpu.copy_water_scene(map, frames);
                water_scene_stale = false;
            }
            // The HDR scene before any pass of ours: a LIGHT capture's face's, and a trace save's. Then a lens sample's highlight
            // lift, before the passes and the gap fill among them.
            if (step == Step::bloom)
            {
                if (scene_light)
                    scene_gpu.copy_hdr(map);
                gpu.save_trace_hdr(map, trace_gpu);
                if (frame_save_wanted.load() && !frame_copy && gpu.copy_frame(map))
                {
                    frame_copy = FrameSave { map.render, settings.flip, frames, camera, {}, {} };
                    frame_save_wanted = false;
                }
                if (accumulate.mode == AccumulateMode::add && accumulate.lift > 0 && map[Entry::hdr_scene])
                    lift_at_bloom(map);
            }
            const Plan p = plan(step, map, settings, inputs());
            report.note(p);
            bool skip = false;
            const char *moved = nullptr;
            bool tonemapped = false;
            for (uint8_t i = 0; i < p.count; i++)
                tonemapped |= p.items[i].kind == Decision::Kind::run && p.items[i].pass == PassId::tonemap;
            const std::optional<uint32_t> develop = step == Step::tonemap ? dng_develop_id : std::nullopt;
            GameGrade grade;
            if (tonemapped || develop)
                grade = take_game_grade();
            {
                // Captured once, before the first pass that draws, restored at the end of this block. Copies (the debug
                // snapshot) change no pipeline state, so a step with no running pass never pays for it.
                std::optional<StateGuard> guard;
                for (uint8_t i = 0; i < p.count; i++)
                {
                    const Decision &d = p.items[i];
                    if (d.kind != Decision::Kind::run)
                        continue;
                    if (!debug_passes.empty() && std::find(debug_passes.begin(), debug_passes.end(), pass_name(d.pass)) != debug_passes.end())
                        continue;
                    if (!guard)
                        guard.emplace(gpu.context(), moved);
                    std::optional<GameCall> call;
                    switch (d.pass)  // exhaustive: a new PassId warns here until it has a run function
                    {
                    case PassId::ambient:
                        call = gpu.run_ambient(map, scaled_ambient(), camera, settings.flip, live_physical_sky(), settings.sky.enabled && celestial ? celestial->ambient_scale : 1.0f,
                            overcast());
                        if (call && live_physical_sky() && !ambient_physical_said)
                        {
                            log(reshade::log::level::info, "the ambient pass takes its light's color from the physical sky.");
                            ambient_physical_said = true;
                        }
                        break;
                    case PassId::sun_shadows:
                        call = gpu.run_sun_shadows(map, settings.sun_shadows, camera, sun_parse.constants, settings.flip);
                        break;
                    case PassId::contact_shadows:
                        call = gpu.run_contact_shadows(map, settings.contact_shadows, camera, settings.flip);
                        break;
                    case PassId::cloud_shadows:
                        call = gpu.run_cloud_shadows(map, settings.clouds, camera, cloud_wind, settings.flip);
                        break;
                    case PassId::wetness:
                        call = gpu.run_wetness(map, settings.wetness, wetness_amount(settings.wetness, camera), camera, settings.flip);
                        break;
                    case PassId::traced_foliage:
                        call = gpu.run_traced_foliage(map, settings.leaf_shading, sky_camera(), settings.flip);
                        break;
                    case PassId::transmission:
                    {
                        const uint64_t missed = gpu.leaves_missed();
                        call = gpu.run_transmission(map, settings.transmission, settings.leaf_shading, settings.leaf_brightness, settings.leaf_saturation,
                            sky_camera(), settings.flip);
                        // A leaf pass with no leaves of its frame does nothing; the log says when that starts and stops.
                        const bool none = gpu.leaves_missed() != missed;
                        if (none != leaves_none_said)
                            log(none ? reshade::log::level::warning : reshade::log::level::info, none
                                ? "the leaf pass found no leaves captured this frame, so Leaf shading and Light through leaves do nothing."
                                : "the leaf pass has its frame's leaves again.");
                        leaves_none_said = none;
                    }
                        break;
                    case PassId::grass:
                        call = gpu.run_grass(map, settings.grass_roots, sky_camera(), settings.flip);
                        break;
                    case PassId::rain:
                        if (std::fabs(settings.rain - logged_rain) > 0.1f)
                        {
                            logged_rain = settings.rain;
                            log(reshade::log::level::info, "rain at " + std::to_string(static_cast<int>(settings.rain * 100)) + "%.");
                        }
                        call = gpu.run_rain(map, settings.rain, lightning_at(celestial ? celestial->water_seconds : 0.0, settings.lightning), overcast_camera(sky_camera()), settings.flip, celestial ? celestial->water_seconds : 0.0f,
                            settings.clouds.wind_direction * 0.01745329f, d.uses_sun ? &sun_parse.constants : nullptr);
                        break;
                    case PassId::atmosphere:
                    {
                        // The mist's banks drift a meter and a half a second on the clouds' wind, on the game's clock.
                        const float drift = 1.5f * (celestial ? celestial->water_seconds : 0.0f), wind = settings.clouds.wind_direction * 0.01745329f;
                        call = gpu.run_atmosphere(map, settings.atmosphere, overcast_camera(sky_camera()), settings.flip, drift * std::cos(wind), drift * std::sin(wind));
                    }
                        break;
                    case PassId::clouds:
                    {
                        const float radians = settings.clouds.wind_direction * 0.01745329f, step = settings.clouds.wind_speed * frame_seconds;
                        cloud_wind[0] = std::fmod(cloud_wind[0] + std::cos(radians) * step, 1.0e5f);
                        cloud_wind[1] = std::fmod(cloud_wind[1] + std::sin(radians) * step, 1.0e5f);
                        cloud_travel = std::fmod(cloud_travel + step, 1.0e6f);
                        gpu.set_cloud_travel(cloud_travel);
                        // A screenshot's frames, summed for its supersampling, march the clouds at the full size.
                        CloudSettings lit = settings.clouds;
                        lit.sun *= overcast_sky();
                        lit.ambient *= overcast_sky();
                        call = gpu.run_clouds(map, lit, cloud_camera(), cloud_wind, frames, settings.flip,
                            sky_draw ? &*sky_draw : nullptr, accumulate.mode != AccumulateMode::off);
                        break;
                    }
                    case PassId::sky:
                        // Nothing to draw before the first map's atmosphere: the game's sky shows.
                        call = sky_draw ? gpu.run_sky(map, *sky_draw, camera, settings.flip, game_lights, d.uses_sun ? &sun_parse.constants : nullptr, dome_frame == frames) : std::optional<GameCall>(GameCall::keep);
                        break;
                    case PassId::traced_lights:
                        // Nothing to add before the trace has a sample at every pixel.
                        call = trace_traced && trace_frame && trace_frame->lights.info[0] != 0 ? gpu.run_traced_lights(map, camera, settings.flip, trace_gpu)
                            : std::optional<GameCall>(GameCall::keep);
                        break;
                    case PassId::character_light:
                        call = gpu.run_character_light(map, character_light_constants(settings.character_light, camera), camera, settings.flip,
                            d.uses_sun ? &sun_parse.constants : nullptr, trace_frame && trace_frame->traced ? &trace_gpu : nullptr,
                            trace_frame && trace_frame->gathering);
                        break;
                    case PassId::light_shafts:
                        call = gpu.run_light_shafts(map, settings.light_shafts, sky_camera(), sun_parse.constants, settings.flip,
                            report.view == View::light_shafts);
                        break;
                    case PassId::tonemap:
                    {
                        // Auto exposure fades out at night, where Night brightness alone sets how bright it is.
                        TonemapSettings tonemap = settings.tonemap;
                        tonemap.auto_exposure *= sky_draw ? sky_draw->auto_share : 1.0f;
                        // A still traced shot holds the exposure the view had when it began; a live one keeps metering as the camera moves.
                        call = gpu.run_tonemap(map, tonemap, grade.copied, grade.bloom, frame_seconds, shot_frame && !shot.live, frames);
                    }
                        break;
                    case PassId::depth_of_field:
                        switch (dof_at_bloom(settings.depth_of_field.place, accumulate.mode, camera_age == 0 && camera.lens.present))
                        {
                        case DofAtBloom::blur:
                            call = gpu.run_depth_of_field(map, settings.depth_of_field, camera, settings.flip, frame_seconds, frames);
                            break;
                        case DofAtBloom::focus:
                            call = gpu.run_dof_focus(map, settings.depth_of_field, camera, settings.flip, frame_seconds, frames);
                            break;
                        case DofAtBloom::defer:
                            call = gpu.run_dof_focus(map, settings.depth_of_field, camera, settings.flip, frame_seconds, frames);
                            if (call)
                                dof_display = DofDisplayFrame { settings.depth_of_field, camera, settings.flip, map.render, frames };
                            break;
                        }
                        break;
                    case PassId::lens_flare:
                    {
                        const std::optional<FlareSun> sun = settings.flare.source == FlareSource::manual
                            ? std::optional(flare_point(settings.flare.position[0], settings.flare.position[1],
                                static_cast<float>(map.render.width) / static_cast<float>(map.render.height)))
                            : flare_sun(camera);
                        call = gpu.run_flare_visibility(map, settings.flare, camera, sun, d.uses_sun ? &sun_parse.constants : nullptr, settings.flip,
                            frame_seconds);
                        if (call && sun)
                            flare_display = FlareDisplayFrame { settings.flare, *sun, settings.flip };
                        break;
                    }
                    case PassId::trace:
                    {
                        // A save waits for a frame the trace writes; run_trace copies it then.
                        const std::optional<TraceSave> save = trace_save_wanted.load() && !trace_gpu.saving() ? std::optional(trace_save_meta()) : std::nullopt;
                        bool saved = false;
                        // Why this frame's samples start again, when the log names it: read before the start replaces what
                        // the samples began with.
                        std::string restart;
                        if (trace_frame && trace_frame->reset)
                        {
                            if (restart_burst.count == 0)
                                restart_burst_frame = frames;
                            if (restart_logged(restart_burst, trace_frame->restart))
                                restart = restart_text(trace_frame->restart, trace_gpu.started_key(), trace_frame->key);
                        }
                        if (trace_frame)
                            call = gpu.run_trace(map, *trace_frame, settings.trace, settings.gather, settings.leaf_shading, camera, settings.flip, report.view, save ? &*save : nullptr,
                                saved, trace_gpu);
                        if (!restart.empty())
                            log(reshade::log::level::info, "the trace's samples start again (" + std::string(kTraceRestartNames[static_cast<size_t>(trace_frame->restart)])
                                + ", start " + std::to_string(trace_gpu.starts()) + (restart_burst.count > 1 ? ", " + std::to_string(restart_burst.count)
                                + " starts now without a full pass" : std::string()) + "): " + restart + ".");
                        if (saved)
                            trace_save_wanted = false;
                        trace_wrote = call && trace_frame && trace_frame->traced;
                        trace_lens_index = trace_wrote ? camera.lens.index : 0xffffffffu;
                        const bool gathering = trace_frame && trace_frame->gathering;
                        report.trace_ao = gathering ? 0 : std::min(trace_gpu.passes(), settings.trace.ao_samples);
                        report.trace_gather = gathering ? std::min(trace_gpu.passes(), settings.gather.samples) : 0;
                        report.trace_sun = std::min(trace_gpu.passes(), settings.trace.sun_samples);
                        report.gather_without_light = gather_without_light;
                        break;
                    }
                    case PassId::count:
                        break;
                    }
                    if (!call)
                    {
                        report.note_failed(d.pass);
                        frame_error = ENHANCEMENTS_ERROR_TEXTURE;
                    }
                    skip |= call == GameCall::skip;
                }
                if (develop)
                {
                    if (!guard)
                        guard.emplace(gpu.context(), moved);
                    develop_dng(map, *develop, grade, tonemapped);
                }
                // Light through leaves copies its leaves after our passes at the combine step, so their sunlight takes our shadows.
                if (step == Step::combine && settings.enabled && (settings.transmission > 0 || settings.leaf_shading > 0))
                {
                    if (!guard)
                        guard.emplace(gpu.context(), moved);
                    std::string why;
                    gpu.capture_leaves(map, why);
                    // Without its leaves the leaf pass does nothing, so the log says when the capture stops and starts again.
                    if (why != leaves_why)
                        log(why.empty() ? reshade::log::level::info : reshade::log::level::warning,
                            why.empty() ? "the leaves are captured at the combine step again." : "the leaves could not be captured at the combine step: " + why + ".");
                    leaves_why = why;
                }
                // So does the grass pass copy its blades and ground.
                if (step == Step::combine && settings.enabled && settings.grass_roots > 0)
                {
                    if (!guard)
                        guard.emplace(gpu.context(), moved);
                    gpu.capture_grass(map);
                }
            }
            if (moved)
            {
                trip(moved);
                return false;
            }
            if (step == Step::bloom)
            {
                accumulate_at_bloom(map);
                copy_depth_at_bloom(map);
            }
            if (step == Step::tonemap_read && settings.scene_light != 0)
            {
                bool lifted = false;
                if (const char *moved = gpu.run_scene_light(map, settings.scene_light, lifted))
                {
                    trip(moved);
                    return false;
                }
                if (lifted != logged_lift)
                {
                    logged_lift = lifted;
                    log(reshade::log::level::info, lifted ? "the scene's light lifts the tone map's output." : "the scene's light cannot lift the tone map's output, of format "
                        + std::to_string(static_cast<unsigned>(map[Entry::tonemap_out]->format)) + ".");
                }
            }
            if (step == Step::tonemap_read && flare_display && flare_display->settings.place == FlarePlace::scene)
                run_flare(nullptr, &map);
            const ViewSpec &view = kViews[static_cast<size_t>(report.view)];
            // A gather view shows only while the trace gathers.
            const bool gather_shown = gather_view(report.view) == GatherView::none || (trace_frame && trace_frame->gathering);
            if (report.note_view(step, map) && !gather_shown)
            {
                report.view_found = false;
                gpu.note_view_why(gather_without_light ? "scene without light" : "gather off");
            }
            else if (report.view_found && view.snapshot_at == step
                && !(view.from == PassId::light_shafts ? gpu.snapshot_light_shafts() : view.from == PassId::trace ? gpu.snapshot_trace(report.view) : gpu.snapshot(*map[view.entry])))
            {
                report.view_found = false;
                frame_error = ENHANCEMENTS_ERROR_TEXTURE;
            }
            else if (report.view != View::off && view.snapshot_at == step && !report.view_found)
                gpu.note_view_why(view_missing_why(report));
            return skip;
        }

        // The gather's sun comes from the combine step's first draw, and a LIGHT capture's scene keeps the newest.
        bool wants_combine() { return (trace_tracing() && settings.gather.enabled) || capture_light; }

        bool feed(command_list *cmd_list, const FrameEvent &event)
        {
            if (cmd_list != immediate)
                return false;
            const StepSet moments = tracker.feed(event);
            // Before the draw runs, with its own constants bound: the first draw after the combine step's clear.
            if (!combine_copied && std::holds_alternative<Draw>(event) && tracker.matched().has(Step::combine) && wants_combine() && gpu.ready())
            {
                gpu.gather_combine(frames);
                combine_copied = true;
            }
            if (moments.empty())
                return false;
            bool skip = false;
            for (const StepSpec &spec : kRecipe)
                if (moments.has(spec.step))
                {
                    note_record(std::string("the ") + spec.name + " step " + (tracker.fell_back().has(spec.step) ? "fell back here" : "matched at the next draw"));
                    skip |= on_step(spec.step);
                }
            return skip;
        }

        // The G-buffer is bound now, in a frame the scene capture replays.
        bool in_gbuffer = false;
        // The main camera's scene and depth are bound after the combine step, in a frame the scene capture replays: its water
        // draws, which the gather's rays meet in a traced shot, are replayed then.
        bool in_scene_forward = false;
        // The G-buffer is bound now, in any frame.
        bool in_game_gbuffer = false;

        // A scene capture in progress, on the render thread. scene_tick() says what each present does.
        struct SceneRun
        {
            SceneSchedule schedule;
            std::shared_ptr<SceneFolder> folder;    // touched only by worker jobs
            std::optional<Vec3d> reference;         // the first saved face's camera position, which every mesh is relative to
            // The frame copy_at_present copied last.
            uint64_t frame = 0;
            std::string status;                     // describe() of it
            bool gbuffer = false;                   // it found the gbuffer step
            std::optional<Camera> pushed;           // the camera CameraTools pushed for it
            std::optional<SunCbuffers> sun;         // its shadow-mask draw's constants, once read
            std::optional<std::string> stop;        // a replay's reason to stop, taken at the next present
            std::shared_ptr<TraceBuild> trace;      // an ENHANCEMENTS_SCENE_TRACE capture's triangles, touched only by worker jobs
        };

        // How a traced scene's alpha programs baked into masks, for the log.
        static std::string bake_summary(const TraceScene &scene)
        {
            const AlphaBakeCounts &b = scene.bake;
            char seconds[32];
            std::snprintf(seconds, sizeof seconds, "%.2f", scene.bake_seconds);
            return "their programs baked into " + std::to_string(b.records) + " mask records and " + std::to_string(b.masks) + " masks in " + seconds + " s: "
                + std::to_string(b.triangles[0]) + " exact, " + std::to_string(b.triangles[1]) + " approximate, " + std::to_string(b.triangles[2])
                + " whole as they cannot be baked" + (b.why.empty() ? std::string() : " (first: " + b.why + ")") + ", " + std::to_string(b.always)
                + " whole as their test keeps every point, " + std::to_string(b.never) + " discarded everywhere, " + std::to_string(b.past_max)
                + " whole past the records' cap; draws " + std::to_string(b.draws[0]) + " exact, " + std::to_string(b.draws[1]) + " approximate, "
                + std::to_string(b.draws[2]) + " with a whole triangle";
        }

        // On the writer thread, after a traced scene's last face: writes its triangles and alpha programs to
        // trace-scene.bin in its folder, bakes the programs into the masks the trace kernel fetches (core/alpha_bake.h),
        // builds the triangles' BVH, and hands both to the render thread through trace_box. Never throws.
        void build_trace(std::vector<TraceTriangle> triangles, std::vector<uint32_t> alpha, TraceScene scene, const fs::path &folder,
            const std::vector<EnhancementsShotLight> &game_lights = {}, bool files = true)
        {
            TraceBuilt built;
            try
            {
                if (files)
                    write_file(folder / "trace-scene.bin", trace_scene_bytes(triangles, scene.reference, alpha));
                if (!alpha.empty())
                {
                    const auto baking = std::chrono::steady_clock::now();
                    AlphaMasks masks = bake_alpha(alpha, triangles, BvhOptions {}.tasks);
                    scene.bake = masks.counts;
                    scene.bake_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - baking).count();
                    if (!masks.words.empty())
                        built.alpha = std::make_shared<const std::vector<uint32_t>>(std::move(masks.words));
                }
                const auto start = std::chrono::steady_clock::now();
                Bvh bvh = build_bvh(triangles, BvhOptions {});
                scene.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                if (!game_lights.empty() && !bvh.nodes.empty())
                {
                    const auto baking = std::chrono::steady_clock::now();
                    if (files)
                        write_file(folder / "game-lights.bin", std::string(reinterpret_cast<const char *>(game_lights.data()), game_lights.size() * sizeof game_lights[0]));
                    const std::vector<TraceLight> lights = parse_trace_lights(game_lights.data(), static_cast<uint32_t>(game_lights.size()), ENHANCEMENTS_MAX_GAME_LIGHTS);
                    scene.game_lights = bake_game_lights(bvh, lights, scene.reference, built.alpha.get(), BvhOptions {}.tasks);
                    scene.game_light_count = lights.size();
                    scene.game_light_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - baking).count();
                }
                if (bvh.nodes.empty())
                    built.error = "the scene holds no triangles to trace";
                else
                    built.bvh = std::make_shared<const Bvh>(std::move(bvh));
            }
            catch (const std::exception &e)
            {
                built.error = std::string("its BVH could not be built: ") + e.what();
            }
            built.scene = std::move(scene);
            trace_box.put(built);
        }

        // ENHANCEMENTS_SCENE_TRACE with no faces: the self-test scene around the pushed camera, horizontal toward its forward,
        // traced like a captured one, with its trace-scene.bin in a scene folder of its own.
        void begin_self_test(bool light)
        {
            if (!camera_known())
            {
                trace_gpu.fail("the self-test scene needs a camera from EnhancementsSetCamera");
                return;
            }
            const fs::path folder = output_root() / ("scene-" + timestamp() + "-self-test");
            TraceScene scene;
            scene.folder = folder.filename().u8string();
            scene.reference = camera_position(camera);
            scene.self_test = true;
            scene.asked = trace_asked;
            // world_to_view's third row is minus the camera's forward; Unity's matrices are column-major.
            Vec3d forward = { -camera.world_to_view[2], 0, -camera.world_to_view[10] };
            const double length = std::sqrt(forward[0] * forward[0] + forward[2] * forward[2]);
            forward = length > 1e-6 ? Vec3d { forward[0] / length, 0, forward[2] / length } : Vec3d { 0, 0, 1 };
            trace_gpu.building();
            log(reshade::log::level::info, "tracing the self-test scene around the camera" + std::string(light ? ", with its light," : "") + "; its triangles go to "
                + folder.u8string() + ".");
            LightInputs inputs;
            inputs.combine = combine_read;
            if (const std::optional<SunCbuffers> &sun = fresh_sun())
                inputs.cascade = sun_facts(*sun).toward_sun;
            inputs.pushed_sun_color = { camera.sun_color[0], camera.sun_color[1], camera.sun_color[2] };
            inputs.pushed_sun_direction = { camera.toward_sun[0], camera.toward_sun[1], camera.toward_sun[2] };
            worker.push([folder, scene, forward, light, inputs]() mutable {
                std::error_code error;
                fs::create_directories(folder, error);
                std::vector<TraceTriangle> triangles = self_test_scene(forward);
                if (light)
                {
                    scene.light = std::make_shared<SceneLight>(self_test_light(triangles, inputs));
                    write_file(folder / "trace-light.bin", light_bytes(triangles, std::vector<uint32_t>(triangles.size(), 0), *scene.light, {}));
                }
                build_trace(std::move(triangles), {}, scene, folder);
            });
        }

        std::optional<SceneRun> scene;
        uint32_t scene_count = 0;           // the last scene capture's faces, for describe's progress until all are written
        std::string scene_stopped;          // why the last scene capture stopped, for describe until the next one starts
        uint32_t scene_face = ENHANCEMENTS_FACE_NONE;  // the face the last present published

        // Before the game's draw, in a replayed frame while the G-buffer is bound. A trip or a reason to stop ends the
        // frame's replays.
        void replay_scene(const ReplayCall &call)
        {
            const char *moved = nullptr;
            std::optional<std::string> stop = scene_gpu.replay(call, [](uint64_t handle) { return shaders.find(handle); }, moved);
            if (moved)
            {
                scene_frame = false;
                trip(moved);
            }
            if (stop)
            {
                scene_frame = false;
                if (scene && !scene->stop)
                    scene->stop = std::move(stop);
            }
        }

        void on_bind_render_targets(command_list *cmd_list, uint32_t count, const resource_view *rtvs, resource_view dsv)
        {
            if (cmd_list == immediate)
                after_dome = false;
            if (!armed.load(std::memory_order_relaxed))
                return;
            device *const dev = cmd_list->get_device();
            BindTargets bind;
            count = std::min<uint32_t>(count, kMaxTargets);
            while (count > 0 && rtvs[count - 1].handle == 0)
                count--;
            for (uint32_t i = 0; i < count; i++)
                bind.targets.color[i] = resolve(dev, rtvs[i]);
            bind.targets.count = static_cast<uint8_t>(count);
            if (dsv.handle != 0)
                bind.targets.depth = resolve(dev, dsv);
            const uint32_t restarts = tracker.restarts();
            feed(cmd_list, bind);
            // Grass depth's layers draw in the game's G-buffer pass, every frame.
            if (cmd_list == immediate)
                in_game_gbuffer = bind.targets.count == 6 && bind.targets.depth;
            if (!scene_frame || cmd_list != immediate)
                return;
            // A restart drops another camera's G-buffer: only the frame's last one, which the passes use too, is captured.
            if (tracker.restarts() != restarts)
                scene_gpu.begin_frame();
            const FrameMap &map = tracker.map();
            in_gbuffer = tracker.matched().has(Step::gbuffer) && !tracker.matched().has(Step::combine) && bind.targets.count == 6 && bind.targets.depth
                && bind.targets.color[0].id == map[Entry::normals]->id && bind.targets.depth->id == map[Entry::depth]->id;
            in_scene_forward = tracker.matched().has(Step::combine) && bind.targets.depth && bind.targets.depth->id == map[Entry::depth]->id;
        }

        bool on_clear_rtv(command_list *cmd_list, resource_view rtv, const float color[4], uint32_t, const rect *)
        {
            if (!armed.load(std::memory_order_relaxed))
                return false;
            return feed(cmd_list, ClearTarget { resolve(cmd_list->get_device(), rtv), { color[0], color[1], color[2], color[3] } });
        }

        bool on_draw_any(command_list *cmd_list)
        {
            if (!armed.load(std::memory_order_relaxed))
                return false;
            NativeDraw native(reinterpret_cast<ID3D11DeviceContext *>(cmd_list->get_native()));
            return feed(cmd_list, Draw { native });
        }

        // The game's water pixel shaders, as FrameCensus captures of 2026-11-15 and 16 found them drawing rivers, lakes and
        // the sea after the deferred lighting: each reads the scene's depth and a reflection cubemap. Their vertex shaders
        // drew nothing else in any capture, so a variant of the pixel shaders not seen yet is known by them.
        static constexpr uint64_t kWaterShaders[] = { 0xd0cbb44c71ad2188ull, 0x9a78a24d5649b66aull, 0xbf3f16de3240e952ull, 0xa90d4039bf47bcdeull,
            0x7d0d356e359a7d33ull };
        static constexpr uint64_t kWaterVertexShaders[] = { 0xf33198578260cbc6ull, 0x4f8bfd2796105d86ull, 0x65aaa919ea82fe42ull };
        // The game's sky dome. The sky objects, its sun, moon and stars, are the draws after it until the game binds other
        // targets; the see-through things it draws later, such as the giant tree over Snezhnaya, are drawn over the sky at
        // depth 0 too and stay. The game draws it with either pixel shader, the second in the free camera on 2026-11-21.
        static constexpr uint64_t kSkyDomes[] = { 0x7b771d2354311b7bull, 0x4755b11bd415cd81ull };
        // The see-through layer the game draws under each water surface, before its water, which lightens the shallows: under
        // physical water, which draws the depth itself, it lit the shallows up to where the seabed ends, at a hard line
        // against the deep sea (2026-11-25, Inazuma's coast).
        static constexpr uint64_t kWaterOverlays[] = { 0x306f4fc9af6030d4ull, 0x94780db220b8eb05ull };
        // The game's clouds, drawn after the dome: the emitters' sprites and the painted layer, a dome mesh whose overcast
        // closes the sky in rain. CameraTools disables their renderers while its own clouds run; under the physical sky alone
        // they draw in its light (game_clouds_ps.hlsl, game_cloud_layer_ps.hlsl; 2026-12-01, Inazuma, Cloudy to Thunderstorm).
        // The log names every other draw left out after the dome.
        static constexpr uint64_t kGameClouds[] = { 0x653aaf646d61ac97ull };
        static constexpr uint64_t kGameCloudLayers[] = { 0x43b9644b3bce821bull };
        enum class GameShader : uint8_t { other, water, dome, water_overlay, cloud, cloud_layer };
        uint64_t shader_checked = 0;    // the pixel shader object last looked up, its code's hash, and what it draws
        uint64_t shader_hash = 0;
        GameShader shader_kind = GameShader::other;
        uint64_t vertex_checked = 0;    // the vertex shader object last looked up, and whether it is water's
        bool vertex_water = false;

        GameShader bound_shader()
        {
            const uint64_t bound = gpu.bound_pixel_shader();
            if (bound != shader_checked)
            {
                shader_checked = bound;
                const std::optional<ShaderCode> code = shaders.find(bound);
                const uint64_t hash = code ? code->hash : 0;
                shader_hash = hash;
                shader_kind = std::find(std::begin(kWaterShaders), std::end(kWaterShaders), hash) != std::end(kWaterShaders) ? GameShader::water
                    : std::find(std::begin(kSkyDomes), std::end(kSkyDomes), hash) != std::end(kSkyDomes) ? GameShader::dome
                    : std::find(std::begin(kWaterOverlays), std::end(kWaterOverlays), hash) != std::end(kWaterOverlays) ? GameShader::water_overlay
                    : std::find(std::begin(kGameClouds), std::end(kGameClouds), hash) != std::end(kGameClouds) ? GameShader::cloud
                    : std::find(std::begin(kGameCloudLayers), std::end(kGameCloudLayers), hash) != std::end(kGameCloudLayers) ? GameShader::cloud_layer
                    : GameShader::other;
            }
            if (shader_kind != GameShader::other)
                return shader_kind;
            const uint64_t vertex = gpu.bound_vertex_shader();
            if (vertex != vertex_checked)
            {
                vertex_checked = vertex;
                const std::optional<ShaderCode> code = shaders.find(vertex);
                vertex_water = code && std::find(std::begin(kWaterVertexShaders), std::end(kWaterVertexShaders), code->hash) != std::end(kWaterVertexShaders);
            }
            return vertex_water ? GameShader::water : GameShader::other;
        }

        // A water draw of the main camera's, in a frame the scene capture replays, with Physical water on.
        bool scene_water()
        {
            return scene_frame && in_scene_forward && settings.water.enabled && bound_shader() == GameShader::water;
        }

        // Whether the bound vertex shader is the game's sky dome's with the direction in TEXCOORD8 (core/dxbc.h), by object.
        std::unordered_map<uint64_t, bool> dome_directions;

        bool dome_gives_direction()
        {
            const uint64_t vertex = gpu.bound_vertex_shader();
            const auto known = dome_directions.find(vertex);
            if (known != dome_directions.end())
                return known->second;
            const std::optional<ShaderCode> code = shaders.find(vertex);
            const std::optional<OutputSignature> outputs = code && code->code
                ? parse_output_signature(reinterpret_cast<const uint8_t *>(code->code->data()), code->code->size()) : std::nullopt;
            const bool gives = outputs && sky_direction_layout(*outputs);
            char hash[24];
            std::snprintf(hash, sizeof hash, "%016llx", static_cast<unsigned long long>(code ? code->hash : 0));
            log(reshade::log::level::info, std::string("the sky dome's vertex shader ") + hash + (gives ? " gives its direction: the sky takes it."
                : " gives no direction the sky can read: it takes the pushed camera's."));
            return dome_directions[vertex] = gives;
        }

        // A draw of the game's sky or water, past the combine step with the physical sky on: its dome drawn with the
        // physical sky, its sun, moon and stars left out after that but its clouds kept, and with physical water on, its water
        // drawn with ours. true when the game's draw is to be skipped.
        bool draw_physical(command_list *cmd_list, bool indexed, uint32_t count, uint32_t instances, uint32_t first, int32_t vertex_offset,
            uint32_t first_instance)
        {
            if (!armed.load(std::memory_order_relaxed) || cmd_list != immediate || !settings.enabled || !settings.sky.enabled
                || !tracker.matched().has(Step::combine) || !gpu.ready() || !sky_draw)
                return false;
            if (after_dome)
            {
                const GameShader kind = bound_shader();
                if (kind == GameShader::cloud || kind == GameShader::cloud_layer)
                    return gpu.draw_game_clouds({ indexed, count, instances, first, vertex_offset, first_instance }, tracker.map(), *sky_draw,
                        cloud_camera(), settings.flip, kind == GameShader::cloud_layer);
                if (after_dome_logged.size() < 64 && after_dome_logged.insert({ shader_hash, count }).second)
                {
                    char hash[17];
                    std::snprintf(hash, sizeof hash, "%016llx", static_cast<unsigned long long>(shader_hash));
                    log(reshade::log::level::info, std::string("after the dome, a draw left out: pixel shader ") + hash + ", " + std::to_string(count)
                        + (indexed ? " indices" : " vertices") + ", " + std::to_string(instances) + " instances.");
                }
                return true;
            }
            if (!debug_skip.empty())
            {
                bound_shader();
                if (std::find(debug_skip.begin(), debug_skip.end(), shader_hash) != debug_skip.end())
                    return true;
            }
            const Gpu::GameDraw draw { indexed, count, instances, first, vertex_offset, first_instance };
            switch (bound_shader())
            {
            case GameShader::dome:
                if (!gpu.draw_sky_dome(draw, tracker.map(), *sky_draw, camera, settings.flip, dome_gives_direction()))
                    return false;
                dome_frame = frames;
                after_dome = true;
                return true;
            case GameShader::water_overlay:
                return settings.water.enabled;
            case GameShader::water:
            {
                if (!settings.water.enabled)
                    return false;
                // A water draw after other draws sees what they drew under it, such as the far sea a map's edge draws before
                // its water: our water adds its change to the copy, which would otherwise subtract a sky the scene no longer
                // shows there.
                if (water_scene_stale && tracker.matched().has(Step::forward))
                {
                    gpu.copy_water_scene(tracker.map(), frames);
                    water_scene_stale = false;
                }
                // The game's own time, so the waves stand still while it is paused.
                const float seconds = celestial ? celestial->water_seconds : 0.0f;
                return gpu.draw_water(draw, tracker.map(), *sky_draw, settings.water, camera, settings.flip, frames, seconds,
                    settings.clouds.wind_direction * 0.01745329f, shot_frame, sun_frame == SunCheck::ok ? &sun_parse.constants : nullptr);
            }
            default:
                water_scene_stale = true;
                return false;
            }
        }


        void load_plugins()
        {
            plugins_tried = true;
            wchar_t stub_path[MAX_PATH] = {};
            GetModuleFileNameW(static_cast<HMODULE>(host->addon_module), stub_path, MAX_PATH);
            plugin_host = plugin::Host { ENHANCEMENTS_PLUGIN_VERSION, gpu.device(), gpu.context(), nullptr,
                [](int level, const char *message) { log(static_cast<reshade::log::level>(level), std::string("plug-in: ") + message); },
                [](uint64_t handle, ShaderCode *code) { return host != nullptr && host->find_shader(handle, code); },
                [](uint64_t resource, uint64_t *hash) { return host != nullptr && host->find_texture(resource, hash); },
                []() -> uint64_t { return frames; },
                [](void (*work)(void *), void *context) {
                    const char *moved = nullptr;
                    {
                        StateGuard guard(gpu.context(), moved);
                        work(context);
                    }
                    if (moved)
                        trip(moved);
                    return moved == nullptr;
                } };
            // output_root() is ReShade\Enhancements: each plug-in's folder is ReShade\<Name> beside it.
            plugins.load(fs::path(stub_path).parent_path(), output_root() / "loaded", output_root().parent_path(), plugin_host,
                [](const std::string &line) { log(reshade::log::level::info, line); });
        }

        void run_plugins_gbuffer(uint32_t step, const FrameMap &map)
        {
            if (!map[Entry::albedo] || !map[Entry::normals] || !map[Entry::depth])
                return;
            const Texture &albedo = *map[Entry::albedo], &normals = *map[Entry::normals], &depth = *map[Entry::depth];
            const auto native = [](const Texture &t) { return reinterpret_cast<ID3D11Resource *>(static_cast<uint64_t>(t.id)); };
            const plugin::GBuffer gbuffer { step, native(normals), native(albedo), native(depth), static_cast<DXGI_FORMAT>(normals.format),
                static_cast<DXGI_FORMAT>(albedo.format), static_cast<DXGI_FORMAT>(depth.format), map.render.width, map.render.height, settings.flip, settings.enabled };
            plugins.gbuffer(gbuffer);
        }

        // A G-buffer draw, offered to the plug-ins: true when one drew it, so the game's is skipped.
        bool draw_surface(command_list *cmd_list, const Gpu::GameDraw &draw)
        {
            if (!armed.load(std::memory_order_relaxed) || cmd_list != immediate || !in_game_gbuffer || !plugins.loaded())
                return false;
            const plugin::Draw offered { draw.indexed, draw.count, draw.instances, draw.first, draw.vertex_offset, draw.first_instance, draw.args, draw.args_offset };
            return plugins.draw(offered);
        }

        // In a frame whose HDR scene becomes a picture the gather takes the game's light from (a LIGHT capture's face): the
        // game's see-through draws after its lit opaque scene are left out, but its water, so the picture holds the lit
        // surfaces alone. Snow, sparks and effects in the air were taken as light on the surfaces behind them, and every
        // traced reflection or bounce that met one drew it as a bright square. Light sprites are not surfaces either; the
        // game's lamps and Skill light's lights light the bounce. These frames are never shown in a shot.
        //
        // The dome is one big mesh: a small draw with a dome's shader, of a particle that shares it, is left out too, as the
        // squares came back on 2026-11-22 with the dome's second shader (f1f96f0). elements is the draw's vertices or
        // indices times its instances, 0 for an indirect draw, whose size the CPU does not know.
        static constexpr uint64_t kDomeElements = 600;
        std::set<std::pair<uint64_t, uint64_t>> dome_draws_logged;

        bool skip_see_through(command_list *cmd_list, uint64_t elements)
        {
            if (!scene_light || cmd_list != immediate || !armed.load(std::memory_order_relaxed) || !tracker.matched().has(Step::forward)
                || tracker.matched().has(Step::bloom))
                return false;
            const std::optional<Texture> &scene = tracker.map()[Entry::hdr_scene];
            if (!scene || !gpu.blends_into(static_cast<uint64_t>(scene->id)))
                return false;
            const GameShader kind = bound_shader();
            if (kind == GameShader::dome)
            {
                const bool kept = elements >= kDomeElements;
                if (dome_draws_logged.size() < 32 && dome_draws_logged.insert({ shader_hash, elements }).second)
                {
                    char hash[17];
                    std::snprintf(hash, sizeof hash, "%016llx", static_cast<unsigned long long>(shader_hash));
                    log(reshade::log::level::info, std::string("a face picture's frame met a see-through draw with a dome's shader ") + hash + ", "
                        + std::to_string(elements) + " elements: " + (kept ? "kept as the dome." : "left out."));
                }
                return !kept;
            }
            return kind != GameShader::water;
        }

        // The scene capture's checks cost one branch while it does not run. DrawAuto comes as a draw of 0 vertices, which
        // draws nothing to replay.
        bool on_draw(command_list *cmd_list, uint32_t vertices, uint32_t instances, uint32_t first_vertex, uint32_t first_instance)
        {
            if (armed.load(std::memory_order_relaxed) && cmd_list == immediate && scene_frame && vertices != 0 && (in_gbuffer || scene_water()))
                replay_scene({ ReplayKind::draw, vertices, instances, first_vertex, 0, first_instance, nullptr, 0, !in_gbuffer });
            const bool skip = on_draw_any(cmd_list);
            if (!skip && skip_see_through(cmd_list, uint64_t { vertices } * instances))
                return true;
            if (!skip && draw_surface(cmd_list, { false, vertices, instances, first_vertex, 0, first_instance }))
                return true;
            return draw_physical(cmd_list, false, vertices, instances, first_vertex, 0, first_instance) || skip;
        }

        // In a recorded frame, each draw into the HDR scene after the forward step, by its shaders' hashes and its kind as
        // the add-on reads it, so a see-through surface the add-on does not know can be found.
        void note_record_shaders(uint64_t elements)
        {
            if (!record_frame || !tracker.matched().has(Step::forward) || tracker.matched().has(Step::tonemap))
                return;
            const GameShader kind = bound_shader();
            const std::optional<ShaderCode> vs = shaders.find(gpu.bound_vertex_shader());
            char text[160];
            std::snprintf(text, sizeof text, "a draw of %llu elements, pixel shader %016llx, vertex shader %016llx, read as %s",
                static_cast<unsigned long long>(elements), static_cast<unsigned long long>(shader_hash), static_cast<unsigned long long>(vs ? vs->hash : 0),
                kind == GameShader::water ? "water" : kind == GameShader::dome ? "the dome" : kind == GameShader::water_overlay ? "water's under layer"
                    : kind == GameShader::cloud ? "the game's clouds" : kind == GameShader::cloud_layer ? "the game's cloud layer" : "other");
            note_record(text);
        }

        bool on_draw_indexed(command_list *cmd_list, uint32_t indices, uint32_t instances, uint32_t first_index, int32_t vertex_offset, uint32_t first_instance)
        {
            if (cmd_list == immediate)
                note_record_shaders(uint64_t { indices } * instances);
            if (armed.load(std::memory_order_relaxed) && cmd_list == immediate && scene_frame && (in_gbuffer || scene_water()))
                replay_scene({ ReplayKind::indexed, indices, instances, first_index, vertex_offset, first_instance, nullptr, 0, !in_gbuffer });
            const bool skip = on_draw_any(cmd_list);
            if (!skip && skip_see_through(cmd_list, uint64_t { indices } * instances))
                return true;
            if (!skip && draw_surface(cmd_list, { true, indices, instances, first_index, vertex_offset, first_instance }))
                return true;
            return draw_physical(cmd_list, true, indices, instances, first_index, vertex_offset, first_instance) || skip;
        }


        bool grass_replaced = false;    // the port drew the last grass draw in the game's place
        bool port_registered = false;   // the port's shaders are in the registry
        uint64_t grass_layered = 0, grass_unlayered = 0, grass_logged_at = 0;    // grass draws Grass depth's layers drew again, or could not


        // The grass port's clump, loaded from ReShade's Enhancements\grass-port the first time the settings ask for it.
        enum class PortState : uint8_t { unloaded, loaded, failed };
        PortState grass_port_state = PortState::unloaded;

        bool grass_port_loaded()
        {
            if (grass_port_state == PortState::unloaded && gpu.ready())
            {
                const fs::path folder = output_root() / "grass-port";
                const auto read = [](const fs::path &path) {
                    std::ifstream in(path, std::ios::binary);
                    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                };
                std::string why;
                const bool ok = gpu.load_grass_clump(read(folder / "meadow.gpm"), read(folder / "meadow.dds"), why);
                grass_port_state = ok ? PortState::loaded : PortState::failed;
                log(ok ? reshade::log::level::info : reshade::log::level::warning,
                    ok ? "the grass port's clump is loaded from " + folder.u8string() + "." : "the grass port's clump in " + folder.u8string() + " did not load: " + why + ".");
            }
            return grass_port_state == PortState::loaded;
        }



        // Indirect draws go to the scene capture, and the game's grass, known by its bindings (Gpu::grass_bindings), to
        // the grass port and Grass depth's layers: the frame recipe never matched them, so it still sees only direct draws.
        bool on_draw_or_dispatch_indirect(command_list *cmd_list, indirect_command type, resource buffer, uint64_t offset, uint32_t draw_count, uint32_t)
        {
            // GPU particles, such as falling snow, draw this way too.
            if (type != indirect_command::dispatch && skip_see_through(cmd_list, 0))
                return true;
            bool low_slots = false;
            // Without the custom clump's files, the game's own grass is multiplied as Density asks.
            const uint8_t mode = settings.grass_port == 2 && !grass_port_loaded() ? (settings.grass_copies > 1 ? 1 : 0) : settings.grass_port;
            const bool port = mode != 0;
            if (armed.load(std::memory_order_relaxed) && cmd_list == immediate && settings.enabled && (settings.grass_layers > 0 || port) && in_game_gbuffer
                && type == indirect_command::draw_indexed && draw_count == 1 && gpu.ready() && gpu.grass_bindings(low_slots))
            {
                if (port && !port_registered)
                {
                    // Known to the registry, the port's draws stream into a traced shot's scene and cast its shadows.
                    size_t size = 0;
                    const void *code = Gpu::grass_port_vs_code(size);
                    shaders.add(gpu.grass_port_vs(), ShaderStage::vertex, code, size);
                    code = Gpu::grass_port_ps_code(size);
                    shaders.add(gpu.grass_port_ps(), ShaderStage::pixel, code, size);
                    port_registered = gpu.grass_port_vs() != 0;
                }
                const char *moved = nullptr;
                bool drawn = true;
                ID3D11Buffer *args = reinterpret_cast<ID3D11Buffer *>(buffer.handle);
                UINT at = static_cast<UINT>(offset);
                {
                    StateGuard guard(gpu.context(), moved);
                    // The grass port draws its clump at the game's blades, with the game's constants, in place of the game's draw.
                    bool replaced = false;
                    // The game's own grass: its mesh copied, drawn by its own shaders, which sway, bend and cull the copies as
                    // they do its blades. The port's clump: our shaders, with the game's placement.
                    if (port && (mode == 1 ? gpu.bind_grass_copies(args, at, settings.grass_copies)
                                                         : gpu.bind_grass_port(args, at, low_slots, true, settings.grass_copies, settings.grass_height)))
                    {
                        args = gpu.grass_port_args();
                        at = 0;
                        gpu.draw_grass_layer(args, at);
                        if (scene_frame && in_gbuffer)
                            replay_scene({ ReplayKind::indirect_indexed, 0, 0, 0, 0, 0, args, at });
                        replaced = true;
                    }
                    grass_replaced = replaced;
                    if (settings.grass_layers > 0)
                        drawn = gpu.prepare_grass_layers(settings.grass_layers);
                    for (uint32_t k = 0; drawn && k < settings.grass_layers; k++)
                    {
                        gpu.bind_grass_layer(k);
                        gpu.draw_grass_layer(args, at);
                        // A traced shot's scene takes each layer's blades too, so they cast its shadows.
                        if (scene_frame && in_gbuffer)
                            replay_scene({ ReplayKind::indirect_indexed, 0, 0, 0, 0, 0, args, at });
                    }
                }
                if (moved)
                    trip(moved);
                grass_layered += drawn ? 1 : 0;
                grass_unlayered += drawn ? 0 : 1;
                if (grass_replaced && !moved)
                    return true;
            }
            if (!armed.load(std::memory_order_relaxed) || cmd_list != immediate || type == indirect_command::dispatch || draw_count != 1)
                return false;
            if (scene_frame && in_gbuffer)
                replay_scene({ type == indirect_command::draw_indexed ? ReplayKind::indirect_indexed : ReplayKind::indirect, 0, 0, 0, 0, 0,
                    reinterpret_cast<ID3D11Buffer *>(buffer.handle), static_cast<uint32_t>(offset) });
            // Many rock draws, and maybe the near terrain's, are indirect.
            Gpu::GameDraw draw;
            draw.indexed = type == indirect_command::draw_indexed;
            draw.args = reinterpret_cast<ID3D11Buffer *>(buffer.handle);
            draw.args_offset = static_cast<uint32_t>(offset);
            return draw_surface(cmd_list, draw);
        }

        void start_capture(std::vector<Variant> variants)
        {
            auto files = std::make_shared<CompareFiles>();
            files->folder = output_root() / ("compare-" + timestamp());
            for (int i = 2; fs::exists(files->folder); i++)
                files->folder = output_root() / ("compare-" + timestamp() + "-" + std::to_string(i));
            log(reshade::log::level::info, "comparing " + std::to_string(variants.size()) + " settings variants into " + files->folder.u8string() + ".");
            worker.push([files, text = settings_tsv(variants)] { write_file(files->folder / "settings.tsv", text); });
            compare_count = static_cast<uint32_t>(variants.size());
            capture = Capture { std::move(variants), settings, 0, std::nullopt, {}, 0, files, 0, std::nullopt, 0, 0, {}, {} };
        }

        // Reads the next variant's two copies and hands them to the worker, which saves the PNG and rewrites
        // compare.tsv. false when a map failed or the two frames differ in size.
        bool read_variant()
        {
            Capture &c = *capture;
            std::optional<RawFrame> first = gpu.read_back_buffer(0), second = gpu.read_back_buffer(1);
            if (!first || !second || first->size != second->size)
                return false;
            const uint32_t index = c.read++;
            // A variant with a view: the view's own picture, which the copies of the back buffer, taken before the composite, lack.
            std::optional<RawFrame> view = index < c.views.size() && c.views[index] ? gpu.read_view() : std::nullopt;
            worker.push([files = c.files, index, name = c.variants[index].name, line = c.lines[index], trace = c.trace[index], first = std::move(*first),
                            second = std::move(*second), view = std::move(view)] {
                if (view)
                {
                    std::string file = png_name(index, name);
                    file.replace(file.size() - 4, 4, ".view.png");
                    const std::vector<uint8_t> rgb = to_rgb(*view);
                    write_file(files->folder / file, encode_png(rgb.data(), view->size.width, view->size.height));
                }
                const std::vector<uint8_t> a = to_rgb(first), b = to_rgb(second);
                CompareRow row = trace;
                row.index = index;
                row.name = name;
                row.line = line;
                row.flicker = flicker(a, b);
                row.size = second.size;
                files->rows.push_back(row);
                write_file(files->folder / png_name(index, name), encode_png(b.data(), second.size.width, second.size.height));
                write_file(files->folder / "compare.tsv", compare_tsv(files->rows));
                compare_remaining--;
            });
            return true;
        }

        // Saves what was captured, a variant copied but not yet read too while the device allows, and puts the settings
        // from before the capture back.
        void stop_capture(const std::string &why)
        {
            Capture &c = *capture;
            if (gpu.ready() && c.read < c.lines.size())
                read_variant();
            const std::string note = "stopped after " + std::to_string(c.read) + " of " + std::to_string(c.variants.size()) + " variants: " + why + ".";
            log(reshade::log::level::warning, "the comparison capture " + note);
            worker.push([files = c.files, note] {
                write_file(files->folder / "stopped.txt", note + "\n");
                compare_remaining = 0;
            });
            settings = c.before;
            capture.reset();
        }

        // One present of the capture, after the frame's report is finished. Returns why it must stop, or empty.
        std::string tick_capture(swapchain *chain)
        {
            Capture &c = *capture;
            if (sticky_error != ENHANCEMENTS_ERROR_NONE)
                return "the add-on is off after an error";
            if (!gpu.ready())
                return "there is no D3D11 device";
            if (c.present > 0 && report.armed)
            {
                // Optional steps come and go between paused frames (the Deck showed bloom missing for single frames), so
                // only a new render size or a frame without the G-buffer and combine steps stops the capture.
                if (!c.render)
                    c.render = report.render;
                else if (report.render != *c.render)
                    return "the render size changed";
                if (!report.found.has(Step::gbuffer) || !report.found.has(Step::combine))
                    return "the frame had no G-buffer or combine step";
            }
            const uint32_t count = static_cast<uint32_t>(c.variants.size());
            // A variant that traces is copied once its trace has every sample it asks for, or after kTraceWaitPresents.
            const std::optional<CompareTick::Copy> next = compare_tick(c.present, count).copy;
            const Settings *variant = next ? &c.variants[next->variant].settings : nullptr;
            const bool traces = variant && variant->enabled && variant->trace.enabled && trace_gpu.state() == TraceState::ready;
            const uint32_t target = variant ? trace_target(variant->trace, variant->gather, variant->gather.enabled && trace_gpu.light() != nullptr) : 0;
            // The wait's limit follows the pace of the trace's passes, so a slow trace is waited for while it advances. A
            // variant whose samples start again during the wait starts its pace again too.
            const uint32_t passes = trace_gpu.passes();
            if (!c.wait_first || passes < c.wait_passes)
            {
                c.wait_first = passes;
                c.wait_pass_presents = c.waited;
            }
            else if (passes > c.wait_passes)
                c.wait_pass_presents = c.waited;
            c.wait_passes = passes;
            const uint32_t limit = trace_wait_limit(*c.wait_first, passes, c.wait_pass_presents, target);
            if (compare_waits(c.present, count, c.waited, traces && passes < target, limit))
            {
                c.waited++;
                return {};
            }
            const CompareTick tick = compare_tick(c.present++, count);
            if (tick.copy)
            {
                const resource back_buffer = chain->get_current_back_buffer();
                if (!gpu.copy_back_buffer(reinterpret_cast<ID3D11Resource *>(back_buffer.handle), tick.copy->frame))
                    return "the back buffer is not 8-bit RGBA or BGRA, or its copy failed";
                if (tick.copy->frame == 1)
                {
                    const char *moved = nullptr;
                    const resource_desc desc = chain->get_device()->get_resource_desc(back_buffer);
                    c.views.push_back(c.variants[tick.copy->variant].settings.view != View::off
                        && gpu.copy_view({ desc.texture.width, desc.texture.height }, settings.flip, moved));
                    if (moved)
                    {
                        trip(moved);
                        return "the state did not come back after the view's copy";
                    }
                    c.lines.push_back(describe(report));
                    CompareRow &row = c.trace.emplace_back();
                    if (traces)
                    {
                        row.trace_samples = trace_gpu.passes();
                        row.trace_target = target;
                    }
                    row.trace_wait = c.waited;
                    row.trace_timeout = traces && c.waited >= limit && passes < target;
                    c.waited = 0;
                    c.wait_first.reset();
                }
            }
            if (tick.read && !read_variant())
                return "the back buffer copies could not be read, or changed size";
            if (tick.apply)
                settings = c.variants[*tick.apply].settings;
            if (tick.restore)
                settings = c.before;
            if (tick.done)
                capture.reset();
            return {};
        }

        void log_unwritten(const std::vector<std::string> &files)
        {
            for (const std::string &file : files)
                log(reshade::log::level::warning, "could not write " + file + ".");
        }

        void begin_scene_capture(const SceneRequest &request)
        {
            if (request.trace)
                trace_asked = scene_seen;
            if (request.self_test())
            {
                begin_self_test(request.light);
                return;
            }
            auto folder = std::make_shared<SceneFolder>();
            folder->path = output_root() / ("scene-" + timestamp());
            for (int i = 2; fs::exists(folder->path); i++)
                folder->path = output_root() / ("scene-" + timestamp() + "-" + std::to_string(i));
            SceneRun run;
            run.schedule = start_scene(request);
            run.folder = folder;
            scene_count = static_cast<uint32_t>(run.schedule.order.size());
            scene_stopped.clear();
            log(reshade::log::level::info, "capturing the scene from " + std::to_string(scene_count) + " faces into " + folder->path.u8string() + ".");
            worker.push([folder, shot = request.trace && !request.gbuffer] {
                if (shot)
                    if (const uint32_t removed = remove_old_shot_scenes(output_root(), folder->path))
                        log(reshade::log::level::info, "removed " + std::to_string(removed) + " older traced shots' scene folders.");
                log_unwritten(begin_scene_folder(*folder));
            });
            if (request.trace)
            {
                run.trace = std::make_shared<TraceBuild>();
                run.trace->light = request.light;
                capture_light = request.light;
                trace_gpu.building();
            }
            scene = std::move(run);
            if (gpu.ready())
                if (const std::optional<std::string> why = scene_gpu.begin())
                    scene->stop = why;
        }

        // Ends the scene capture: what was handed to the worker is still written, then stopped.txt with why, when there
        // is a reason.
        void end_scene_capture(const std::optional<std::string> &why)
        {
            scene_light = scene_first = capture_light = false;
            SceneRun &run = *scene;
            if (why)
            {
                const std::string note = "stopped after " + std::to_string(run.schedule.saved) + " of " + std::to_string(run.schedule.order.size())
                    + " faces: " + *why + ".";
                log(reshade::log::level::warning, "the scene capture " + note);
                worker.push([folder = run.folder, note] {
                    log_unwritten(write_scene_stopped(*folder, note));
                    scene_remaining = 0;
                });
                scene_stopped = *why;
            }
            else
                log(reshade::log::level::info, "the scene capture's " + std::to_string(run.schedule.saved) + " faces go to " + run.folder->path.u8string()
                    + ".");
            if (run.trace && why)
                trace_gpu.fail("the scene capture stopped: " + *why);
            else if (run.trace)
            {
                // After the faces' jobs, so every face is in the builder. The light's inputs the render thread has: the
                // newest combine constants, cascade 0's direction and the pushed camera's sun and sky.
                const uint64_t cap = std::min<uint64_t>(run.schedule.request.max_triangles, trace_max_triangles);
                LightInputs light;
                light.combine = combine_read;
                if (const std::optional<SunCbuffers> &sun = fresh_sun())
                    light.cascade = sun_facts(*sun).toward_sun;
                light.pushed_sun_color = { camera.sun_color[0], camera.sun_color[1], camera.sun_color[2] };
                light.pushed_sun_direction = { camera.toward_sun[0], camera.toward_sun[1], camera.toward_sun[2] };
                light.pushed_sky = { camera.sky_color[0], camera.sky_color[1], camera.sky_color[2] };
                game_lights_box.take(game_lights, game_lights_seen);
                worker.push([this_build = run.trace, folder = run.folder->path, cap, light, asked = trace_asked, game_lights = game_lights, files = !run.schedule.request.no_files] {
                    TraceScene scene;
                    scene.asked = asked;
                    scene.folder = folder.filename().u8string();
                    scene.reference = this_build->reference;
                    scene.floating_origin = this_build->floating_origin;
                    std::vector<TraceTriangle> triangles;
                    std::vector<uint32_t> alpha, materials;
                    try
                    {
                        triangles = this_build->builder.take(cap, &alpha, &materials);
                        if (this_build->light)
                        {
                            // Before the alpha bake, which needs none of it; the faces' images go once the light is built.
                            LightInputs inputs = std::move(this_build->inputs);
                            inputs.combine = light.combine;
                            inputs.cascade = light.cascade;
                            inputs.pushed_sun_color = light.pushed_sun_color;
                            inputs.pushed_sun_direction = light.pushed_sun_direction;
                            inputs.pushed_sky = light.pushed_sky;
                            // Whatever the shot's Surface detail: a kept scene serves the shots after it, which may switch it on.
                            inputs.materials = true;
                            const auto start = std::chrono::steady_clock::now();
                            auto built = std::make_shared<SceneLight>(build_light(triangles, materials, inputs, scene.reference, BvhOptions {}.tasks));
                            scene.light_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                            if (files)
                                write_file(folder / "trace-light.bin", light_bytes(triangles, materials, *built, inputs.faces));
                            scene.materials = std::make_shared<FaceMaterials>(std::move(built->materials));
                            built->materials = {};
                            scene.light = std::move(built);
                        }
                    }
                    catch (const std::exception &e)
                    {
                        TraceBuilt failed;
                        failed.scene.asked = asked;
                        failed.error = std::string("its triangles or their light could not be gathered: ") + e.what();
                        trace_box.put(failed);
                        return;
                    }
                    scene.counts = this_build->builder.counts();
                    build_trace(std::move(triangles), std::move(alpha), std::move(scene), folder, game_lights, files);
                });
            }
            scene_gpu.end();
            scene.reset();
            scene_frame = false;
            scene_gbuffer = false;
            scene_face = ENHANCEMENTS_FACE_NONE;
        }

        // At the read present: the captured frame's camera, stream output, depth and picture, judged, and on ok handed to
        // the worker. Sets facts.read, or facts.stop when a read failed.
        void read_scene_face(SceneRun &run, SceneFacts &facts)
        {
            // Their stage still holds the captured frame's constants at the first read, two presents after it.
            if (!run.sun && gpu.sun_staged(run.frame))
            {
                run.sun = gpu.sun_constants_of(run.frame);
                if (!run.sun)
                {
                    facts.read = Judgement { FaceVerdict::not_ready, {} };
                    return;
                }
            }
            SceneRead got = scene_gpu.read();
            if (got.state == SceneRead::State::not_ready)
            {
                facts.read = Judgement { FaceVerdict::not_ready, {} };
                return;
            }
            if (got.state == SceneRead::State::failed)
            {
                facts.stop = got.why;
                return;
            }
            // The game's own camera of the frame when its shadow-mask constants hold one, else the pushed one. Only b1 and
            // b2 are checked: the cascades in b3 are the sun-shadow pass's business, not the camera's.
            std::optional<SceneCamera> camera;
            std::string note = "no shadow-mask constants";
            if (run.sun)
            {
                std::string why;
                camera = scene_camera(*run.sun, why);
                note = "shadow-mask camera " + why;
            }
            if (!camera && run.pushed)
                camera = scene_camera(*run.pushed, settings.flip);
            if (camera && camera->source == SceneCamera::Source::game)
                note.clear();
            // The buffer grows before the verdict, which captures again only when it did. A draw that overran its
            // reservation has a larger one next time, so that frame is captured again too.
            const bool grown = got.full && scene_gpu.grow(got.wanted);
            const uint32_t face = run.schedule.face();
            const Judgement judgement = judge_face(face, got.records, run.gbuffer, got.full || got.overran != 0, grown || got.overran != 0, camera,
                run.reference);
            facts.read = judgement;
            if (judgement.verdict != FaceVerdict::ok)
                return;
            if (!run.reference)
                run.reference = camera->position;
            // Stream output under DXVK writing what D3D11 promises is this capture's first unknown, so each face says how
            // many draws wrote another count than their call implies, and how many left corners of their reservation
            // unwritten, which build 198's triangle replays did for two thirds of every draw.
            uint32_t replayed = 0, mismatched = 0;
            uint64_t triangles = 0;
            for (const SceneDrawRecord &r : got.records)
            {
                replayed += r.skip == DrawSkip::none;
                triangles += r.written;
                const std::optional<uint64_t> expected = expected_triangles(r);
                mismatched += r.skip == DrawSkip::none && expected && *expected != r.written && r.needed == r.written;
            }
            log(reshade::log::level::info, std::string("the scene capture's ") + kFaces[face].label + " face: " + std::to_string(replayed) + " of "
                + std::to_string(got.records.size()) + " G-buffer draws replayed, " + std::to_string(triangles) + " triangles, "
                + std::to_string(mismatched) + " draws whose triangle count differs from their call's, " + std::to_string(got.unwritten)
                + " draws with unwritten corners left out, camera " + kCameraSourceNames[static_cast<size_t>(camera->source)]
                + (note.empty() ? "" : " (" + note + ")") + (got.full ? ", saved partial at the largest buffer." : "."));
            SceneFaceData data;
            data.face = face;
            data.frame = run.frame;
            data.attempts = run.schedule.attempts;
            data.camera = *camera;
            data.camera_note = note;
            data.sun = run.sun;
            data.pushed = run.pushed;
            data.status = run.status;
            data.render = got.render;
            data.records = std::move(got.records);
            data.clip = std::move(got.clip);
            data.attributes = std::move(got.attributes);
            data.constants = std::move(got.constants);
            data.atlas = std::move(got.atlas);
            data.depth = std::move(got.depth);
            data.overflowed = got.full;
            data.origin = *run.reference;
            scene_backlog++;
            data.stencil = std::move(got.stencil);
            data.normals = std::move(got.normals);
            data.mask = std::move(got.mask);
            data.irradiance = std::move(got.irradiance);
            data.albedo = std::move(got.albedo);
            data.specular = std::move(got.specular);
            data.smoothness = std::move(got.smoothness);
            data.material = std::move(got.material);
            data.hdr = std::move(got.hdr);
            if (run.schedule.request.light)
            {
                const size_t pixels = size_t(got.render.width) * got.render.height;
                data.light_why = data.albedo.size() != pixels * 4 ? "no albedo" : data.hdr.size() != pixels ? "no hdr" : data.stencil.size() != pixels ? "no stencil" : "";
            }
            worker.push([folder = run.folder, request = run.schedule.request, data = std::move(data), picture = std::move(got.picture), trace = run.trace]() mutable {
                if (picture)
                {
                    data.rgb = to_rgb(*picture);
                    data.picture = picture->size;
                }
                log_unwritten(write_scene_face(*folder, data, request));
                for (const SceneDrawRecord &record : data.records)
                    if (record.unsupported_code)
                    {
                        const fs::path path = output_root() / ("alpha-" + shader_name(record.ps) + ".ps.dxbc");
                        if (!fs::exists(path))
                        {
                            write_file(path, *record.unsupported_code);
                            log(reshade::log::level::info, "saved pixel shader " + shader_name(record.ps) + ", whose alpha test the trace cannot run ("
                                + record.analysis->why + "), as " + path.u8string() + ".");
                        }
                    }
                if (trace)
                {
                    try
                    {
                        trace->reference = data.origin;
                        if (!trace->floating_origin && data.sun)
                            trace->floating_origin = sun_facts(*data.sun).floating_origin;
                        add_face(trace->builder, data.camera, data.origin, data.records, data.clip, data.attributes, data.constants);
                        // Every face's read holds the atlas whole, so the last one's is the capture's.
                        if (!data.atlas.empty())
                            trace->builder.set_atlas(data.atlas);
                        // The light's images, at half size past kFullFacePixels; the first face's G-buffer for the ambient fit.
                        if (trace->light)
                        {
                            if (std::optional<FaceImages> images = face_images(data.face, data.camera, data.render))
                            {
                                if (trace->inputs.faces.empty())
                                {
                                    trace->inputs.first_size = data.render;
                                    trace->inputs.first_normals = data.normals;
                                    trace->inputs.first_irradiance = data.irradiance;
                                    trace->inputs.first_stencil = data.stencil;
                                    trace->inputs.first_depth = data.depth;
                                }
                                images->depth = std::move(data.depth);
                                images->albedo = std::move(data.albedo);
                                images->stencil = std::move(data.stencil);
                                images->hdr = std::move(data.hdr);
                                images->normals = std::move(data.normals);
                                images->specular = std::move(data.specular);
                                images->smoothness = std::move(data.smoothness);
                                images->material = std::move(data.material);
                                if (uint64_t(data.render.width) * data.render.height > kFullFacePixels)
                                    halve_face(*images);
                                trace->inputs.faces.push_back(std::move(*images));
                            }
                        }
                    }
                    catch (const std::exception &e)
                    {
                        log(reshade::log::level::error, std::string("the traced scene could not take the face's triangles: ") + e.what());
                    }
                }
                scene_backlog--;
                scene_remaining--;
            });
        }

        // One present of the scene capture, after the frame's report is finished.
        void tick_scene(swapchain *chain)
        {
            SceneRun &run = *scene;
            SceneFacts facts;
            facts.backlog = scene_backlog.load();
            if (sticky_error != ENHANCEMENTS_ERROR_NONE)
                facts.stop = "the add-on is off after an error";
            else if (!gpu.ready())
                facts.stop = "there is no D3D11 device";
            else if (run.stop)
                facts.stop = run.stop;
            else if (run.schedule.wants_read())
                read_scene_face(run, facts);
            const SceneTick tick = scene_tick(run.schedule, facts);
            scene_face = tick.publish_face;
            scene_frame = tick.capture_next_frame;
            scene_gbuffer = scene_frame && run.schedule.request.gbuffer && tick.publish_face == kFaceView;
            scene_light = scene_frame && run.schedule.request.light;
            scene_first = scene_frame && run.schedule.saved == 0;
            if (tick.copy_at_present)
            {
                // The frame that just ended: its report, its camera, which the mailbox has not replaced yet, and its map.
                run.frame = frames - 1;
                run.status = describe(report);
                run.gbuffer = report.found.has(Step::gbuffer);
                run.pushed = camera_known() ? std::optional<Camera>(camera) : std::nullopt;
                run.sun.reset();
                const resource back_buffer = chain->get_current_back_buffer();
                const char *moved = nullptr;
                const bool copied = scene_gpu.copy_at_present(tracker.map()[Entry::depth], reinterpret_cast<ID3D11Resource *>(back_buffer.handle), moved);
                if (moved)
                    trip(moved);
                if (!copied)
                {
                    end_scene_capture(std::string("the captured frame's depth could not be copied"));
                    return;
                }
            }
            if (tick.stop)
                end_scene_capture(tick.stop);
            else if (tick.done)
                end_scene_capture(std::nullopt);
        }

        void init(command_queue *queue)
        {
            device *const dev = queue->get_device();
            if (dev->get_api() != device_api::d3d11)
            {
                sticky_error = ENHANCEMENTS_ERROR_NOT_D3D11;
                log(reshade::log::level::warning, "only D3D11 is supported.");
                return;
            }
            immediate = queue->get_immediate_command_list();
            if (!gpu.init(reinterpret_cast<ID3D11Device *>(dev->get_native()), reinterpret_cast<ID3D11DeviceContext *>(immediate->get_native())))
            {
                sticky_error = ENHANCEMENTS_ERROR_SHADER;
                log(reshade::log::level::error, "could not create its shaders or states. Enhancements are off.");
                return;
            }
            scene_gpu.init(gpu.device(), gpu.context(), gpu.no_write(), gpu.no_depth());
            trace_gpu.init(gpu.device(), gpu.context());
            log(reshade::log::level::info, "ready." + gpu.memory_note());
        }

        std::string megabytes(uint64_t bytes)
        {
            char text[32];
            std::snprintf(text, sizeof text, "%.1f MB", bytes / 1e6);
            return text;
        }

        // The traced scene's state into ReShade.log when it changed.
        void log_trace_state()
        {
            const TraceState state = trace_gpu.state();
            if (state == trace_logged)
                return;
            trace_logged = state;
            const SceneBuilder::Counts &c = trace_scene.counts;
            char hash[24], seconds[24];
            std::snprintf(hash, sizeof hash, "%016llx", static_cast<unsigned long long>(trace_gpu.hash()));
            std::snprintf(seconds, sizeof seconds, "%.2f", trace_scene.seconds);
            switch (state)
            {
            case TraceState::none:
                log(reshade::log::level::info, "the traced scene is released." + gpu.memory_note());
                break;
            case TraceState::building:
                log(reshade::log::level::info, "building a traced scene; the raster passes run meanwhile.");
                break;
            case TraceState::uploading:
                if (trace_scene.game_light_count != 0)
                    log(reshade::log::level::info, "the game's " + std::to_string(trace_scene.game_light_count) + " lights are baked on " + std::to_string(trace_scene.game_lights.lit)
                        + " triangles for the gather's hits no face shows, with " + std::to_string(trace_scene.game_lights.rays) + " shadow rays, in " + std::to_string(trace_scene.game_light_seconds) + " s.");
                log(reshade::log::level::info, "the traced scene: " + std::to_string(trace_gpu.triangles()) + " triangles of " + std::to_string(c.in)
                    + " captured, or of the self-test scene when none were (" + std::to_string(c.unique) + " unique on the 1 mm grid, " + std::to_string(c.replaced) + " prepass or equal-depth copies "
                    "replaced by a main draw's, " + std::to_string(c.pre_only) + " drawn by the prepass alone, " + std::to_string(c.dropped_class)
                    + " of grass and " + std::to_string(c.dropped_no_depth) + " of draws that write no depth left out, " + std::to_string(c.dropped_equal_alone)
                    + " equal-depth copies without an earlier twin left out, " + std::to_string(c.dropped_degenerate) + " degenerate, " + std::to_string(c.past_max)
                    + " farthest past the cap" + (c.past_max > 0 ? " (the rest within " + std::to_string(int(c.kept_reach)) + " m)" : std::string()) + "; " + std::to_string(c.alpha) + " alpha-tested, " + std::to_string(c.inherited) + " of them equal-depth copies with their prepass copy's test, "
                    + std::to_string(c.alpha_past_max) + " whole past the alpha records' 64 MB; " + bake_summary(trace_scene) + "), a BVH of "
                    + std::to_string(trace_gpu.nodes()) + " nodes built in " + seconds + " s, hash " + hash + "; uploading " + megabytes(uint64_t(trace_gpu.nodes()) * sizeof(BvhNode) + uint64_t(trace_gpu.triangles())
                    * sizeof(BvhTriangle) + trace_gpu.alpha_bytes()) + " (" + megabytes(trace_gpu.alpha_bytes()) + " of alpha tests) a part of " + megabytes(kTraceUploadBytes)
                    + " each present. trace-scene.bin is in " + trace_scene.folder + ".");
                if (const SceneLight *light = trace_scene.light.get())
                {
                    const AlbedoCounts &a = light->albedo;
                    const double area = a.area[0] + a.area[1] + a.area[2] + a.area[3];
                    char line[640];
                    std::snprintf(line, sizeof line, "the traced scene's light, built in %.2f s: albedo %llu direct, %llu covered, %llu by material, %llu by class "
                        "(by area %.1f%%, %.1f%%, %.1f%%, %.1f%%); a sky map of %u real texels of %u%s; the ambient light %s (r2 %.4f %.4f %.4f over %u pixels: "
                        "%.3f %.3f %.3f + n.y %.3f %.3f %.3f); the sun's color %s from the %s, shading direction %s from the %s%s, cascade 0's %s; "
                        "trace-light.bin is in %s.", trace_scene.light_seconds, static_cast<unsigned long long>(a.triangles[0]),
                        static_cast<unsigned long long>(a.triangles[1]), static_cast<unsigned long long>(a.triangles[2]), static_cast<unsigned long long>(a.triangles[3]),
                        area > 0 ? 100 * a.area[0] / area : 0.0, area > 0 ? 100 * a.area[1] / area : 0.0, area > 0 ? 100 * a.area[2] / area : 0.0,
                        area > 0 ? 100 * a.area[3] / area : 0.0, light->sky.real, kSkyMapSide * kSkyMapSide, light->sky.fallback ? ", fell back to the pushed sky" : "",
                        light->ambient.kind == AmbientFit::Kind::fit ? "fit" : light->ambient.kind == AmbientFit::Kind::mean ? "the irradiance's mean" : "the pushed sky",
                        light->ambient.r2[0], light->ambient.r2[1], light->ambient.r2[2], light->ambient.pixels, light->ambient.rows[0][0], light->ambient.rows[0][1],
                        light->ambient.rows[0][2], light->ambient.rows[2][0], light->ambient.rows[2][1], light->ambient.rows[2][2], vec_text(light->sun.color).c_str(),
                        light->sun.color_source == LightSource::game ? "combine constants" : "pushed camera", vec_text(light->sun.shade).c_str(),
                        light->sun.shade_source == LightSource::game ? "combine constants" : "pushed camera",
                        light->sun.why.empty() ? "" : (" (" + light->sun.why + ")").c_str(), vec_text(light->cascade).c_str(), trace_scene.folder.c_str());
                    log(reshade::log::level::info, line);
                    uint64_t face_bytes = 0;
                    std::string kept;
                    for (const FaceLight &f : light->faces)
                    {
                        face_bytes += f.pixels.size() * 4;
                        kept += (kept.empty() ? "" : ", ") + std::to_string(f.face);
                    }
                    log(light->faces.empty() ? reshade::log::level::warning : reshade::log::level::info, "the gather's hits take the game's light from "
                        + (light->faces.empty() ? std::string("no face's picture") : std::to_string(light->faces.size()) + " faces' pictures (" + kept + ") at "
                            + std::to_string(light->faces[0].size.width) + "x" + std::to_string(light->faces[0].size.height) + ", " + megabytes(face_bytes))
                        + (light->faces_left_out.empty() ? std::string() : "; left out: " + light->faces_left_out) + ".");
                    const std::optional<std::pair<Size, uint32_t>> materials = trace_gpu.materials();
                    log(reshade::log::level::info, !materials ? std::string("the faces' materials are not up: no face has its G-buffer.")
                        : "the faces' materials, for Surface detail: " + std::to_string(materials->second) + " faces at " + std::to_string(materials->first.width)
                            + "x" + std::to_string(materials->first.height) + ", " + megabytes(uint64_t(materials->first.width) * materials->first.height * 16 * materials->second)
                            + " on the GPU.");
                }
                break;
            case TraceState::ready:
                log(reshade::log::level::info, "the traced scene is ready after " + std::to_string(trace_gpu.upload_presents()) + " presents of upload, generation "
                    + std::to_string(trace_gpu.generation()) + ".");
                break;
            case TraceState::stale:
                log(reshade::log::level::warning, "the traced scene is stale: " + trace_gpu.why() + ". The raster passes run until another capture or a release.");
                break;
            case TraceState::failed:
                log(reshade::log::level::error, "the traced scene failed: " + trace_gpu.why() + ". The raster passes run.");
                break;
            case TraceState::count:
                break;
            }
        }

        // At present: the writer thread's built scene into its upload, the upload's next part, the dispatches'
        // measurements, a finished save to the writer thread, and the scene's state into the log when it changed.
        void tick_trace()
        {
            TraceBuilt built;
            if (trace_box.take(built, trace_seen) && trace_gpu.state() == TraceState::building && built.scene.asked == trace_asked)
            {
                if (!built.bvh)
                    trace_gpu.fail(built.error);
                else
                {
                    bool buffer = false;
                    trace_scene = built.scene;
                    trace_scene.materials.reset();
                    trace_gpu.check_consistency(!trace_scene.self_test);
                    if (!trace_gpu.begin_upload(built.bvh, built.alpha, trace_scene.light, std::move(built.scene.materials), ++trace_generations, buffer) && buffer)
                    {
                        trace_max_triangles = std::max<uint64_t>(trace_max_triangles / 2, 1);
                        trace_gpu.fail(trace_gpu.why() + "; the next traced capture keeps its nearest " + std::to_string(trace_max_triangles) + " triangles");
                    }
                }
            }
            log_trace_state();
            if (trace_gpu.state() == TraceState::uploading)
                trace_gpu.upload_step();
            if (wants_combine())
                combine_read = gpu.combine_constants(frames);
            {
                // A debug dump of anchored moves while C:\ReShade\Enhancements\dump-holes exists.
                std::error_code missing;
                trace_gpu.set_dump_holes(fs::exists(output_root() / "dump-holes", missing));
                TraceGpu::Poll polled = trace_gpu.poll(settings.trace);
                for (const std::string &line : polled.log)
                    log(reshade::log::level::info, line);
                for (const auto &[name, bytes] : polled.files)
                {
                    write_file(output_root() / "holes" / name, bytes);
                    log(reshade::log::level::info, "wrote the debug dump Enhancements\\holes\\" + name + ".");
                }
            }
            if (restart_burst.count != 0 && trace_gpu.passes() >= 1)
            {
                if (restart_burst.count > 1)
                    log(reshade::log::level::info, "the trace's samples hold: a full pass came in after " + std::to_string(restart_burst.count) + " starts over "
                        + std::to_string(frames - restart_burst_frame) + " presents.");
                restart_burst = {};
            }
            bool failed = false;
            std::optional<TraceSave> save;
            try
            {
                save = trace_gpu.read_save(failed);
            }
            catch (const std::exception &e)
            {
                log(reshade::log::level::warning, std::string("the trace's frame could not be kept for its save: ") + e.what());
            }
            if (save)
            {
                fs::path folder = output_root() / ("trace-" + timestamp());
                for (int i = 2; fs::exists(folder); i++)
                    folder = output_root() / ("trace-" + timestamp() + "-" + std::to_string(i));
                log(reshade::log::level::info, "saving the trace's frame " + std::to_string(save->frame) + " after " + std::to_string(save->passes) + " passes"
                    + (save->state == TraceState::stale ? ", its scene stale and its history as it was then," : "") + " into " + folder.u8string() + ".");
                worker.push([folder, save = std::move(*save)] { log_unwritten(write_trace_folder(folder, save)); });
            }
            else if (failed)
                log(reshade::log::level::warning, "the trace's frame could not be read back for its save.");
            if (trace_save_wanted.load() && presents.load() - trace_save_asked.load() > kTraceSaveWait)
            {
                trace_save_wanted = false;
                log(reshade::log::level::warning, "the trace save was given up: the trace pass wrote no frame, nor had a history to save, within " + std::to_string(kTraceSaveWait)
                    + " presents.");
            }
            log_trace_state();
        }

        // At present: once the frame save's copies are read back, the worker writes its folder.
        void read_frame_save()
        {
            if (frame_copy)
            {
                std::vector<uint8_t> hdr, depth;
                const Readback::Read read = gpu.read_frame(hdr, depth);
                if (read == Readback::Read::not_ready)
                    return;
                FrameSave save = std::move(*frame_copy);
                frame_copy.reset();
                const size_t pixels = size_t(save.size.width) * save.size.height;
                if (read != Readback::Read::ok || hdr.size() != pixels * 4 || depth.size() != pixels * 8)
                {
                    log(reshade::log::level::warning, "the frame save's images could not be read back.");
                    return;
                }
                save.hdr.resize(pixels);
                std::memcpy(save.hdr.data(), hdr.data(), hdr.size());
                // The depth copy holds 8 bytes a texel: the float depth, then the stencil and padding.
                save.depth.resize(pixels);
                for (size_t i = 0; i < pixels; i++)
                    std::memcpy(&save.depth[i], &depth[i * 8], 4);
                fs::path folder = output_root() / ("frame-" + timestamp());
                for (int i = 2; fs::exists(folder); i++)
                    folder = output_root() / ("frame-" + timestamp() + "-" + std::to_string(i));
                log(reshade::log::level::info, "saving frame " + std::to_string(save.frame) + " into " + folder.u8string() + ".");
                frames_saved++;
                frame_saved = folder.filename().u8string();
                worker.push([folder, save = std::move(save)] { log_unwritten(write_frame_folder(folder, save)); });
            }
            else if (frame_save_wanted.load() && presents.load() - frame_save_asked.load() > kFrameSaveWait)
            {
                frame_save_wanted = false;
                log(reshade::log::level::warning, "the frame save was given up: no bloom step came within " + std::to_string(kFrameSaveWait) + " presents.");
            }
        }

        void publish(uint32_t remaining)
        {
            Published published;
            EnhancementsStatus &s = published.status;
            s.size = sizeof s;
            s.armed = report.armed;
            s.frames = frames;
            s.settings_applied = settings_seen;
            s.render_width = report.render.width;
            s.render_height = report.render.height;
            s.steps_found = report.found.bits;
            s.steps_wanted = report.wanted.bits;
            s.passes_ran = report.ran.bits;
            s.passes_skipped = report.skipped.bits;
            s.entries_missing = report.missing.bits;
            s.view_shown = static_cast<uint32_t>(report.view_shown());
            s.camera_age = camera_age;
            s.restarts = report.restarts;
            s.error = report.error;
            s.compare_remaining = remaining;
            s.accum_mode = static_cast<uint32_t>(report.accumulate);
            s.accum_samples = accumulator.samples;
            s.accum_generation = accumulator.generation;
            s.scene_face = scene_face;
            s.scene_remaining = scene_remaining.load();
            s.scene_support = scene_gpu.support();
            s.trace_state = static_cast<uint32_t>(trace_gpu.state());
            s.trace_triangles = trace_gpu.triangles();
            s.trace_samples = trace_gpu.passes();
            s.trace_mrays_x100 = static_cast<uint32_t>(std::min(trace_gpu.mrays() * 100, 4e9));
            s.trace_generation = static_cast<uint32_t>(trace_gpu.generation());
            s.trace_target = trace_gpu.target();
            // A traced shot's caustics take some frames after the trace begins; the picture is not final before they are in.
            s.trace_converged = trace_gpu.state() == TraceState::ready && trace_wrote && trace_gpu.target() != 0 && trace_gpu.passes() >= trace_gpu.target()
                && gpu.caustics_settled();
            s.trace_error_x10000 = static_cast<uint32_t>(std::min(trace_gpu.error() * 10000, 4e9));
            s.trace_light = trace_gpu.light() ? trace_gpu.light()->flags() : 0;
            s.trace_restarts = static_cast<uint32_t>(trace_gpu.starts());
            s.trace_restart_reason = static_cast<uint32_t>(trace_gpu.restart());
            s.shot_active = shot_frame ? 1 : 0;
            s.frames_saved = frames_saved;
            s.dof_focus_meters = dof_focus;
            s.flare_visibility = flare_visibility;
            s.trace_lens_index = trace_lens_index;
            s.shutter_window = gpu.shutter_window();
            s.shutter_presents = shutter_presents.load();
            {
                std::lock_guard lock(dng_mutex);
                s.dng_id = dng.id;
                s.dng_state = static_cast<uint32_t>(dng.state);
                s.dng_failure = static_cast<uint32_t>(dng.failure);
            }
            report.accumulated = accumulator.samples;
            published.line = describe(report);
            status_box.put(published);
        }

        // Runs the deferred depth of field on the back buffer, once; where says where, for the log, which names each new place.
        // EnhancementsSetKeepRect's rectangle: what the passes drawn on the back buffer leave as it was.
        std::array<float, 4> keep_rect()
        {
            std::lock_guard<std::mutex> lock(keep_mutex);
            return keep;
        }

        void run_dof_display(ID3D11Resource *back_buffer, const std::string &where)
        {
            const DofDisplayFrame frame = *dof_display;
            dof_display.reset();
            bool ran = false;
            gpu.save_keep(back_buffer, keep_rect());
            const char *moved = gpu.run_depth_of_field_display(back_buffer, frame, ran);
            gpu.restore_keep(back_buffer);
            if (moved)
            {
                trip(moved);
                return;
            }
            const std::string said = ran ? where : "nowhere: the back buffer's format or a texture of ours did not allow it, " + where;
            if (said != dof_where)
                log(ran ? reshade::log::level::info : reshade::log::level::warning, "the depth of field ran on the back buffer " + said + ".");
            dof_where = said;
        }

        // Draws the lens flare the bloom step left, once: on the tone map's output at the tonemap-read step in the scene place,
        // else on the back buffer, where the scene place's flare also goes on a frame whose tonemap-read step never came.
        void run_flare(ID3D11Resource *back_buffer, const FrameMap *map)
        {
            const FlareDisplayFrame frame = *flare_display;
            flare_display.reset();
            bool ran = false;
            if (!map)
                gpu.save_keep(back_buffer, keep_rect());
            const char *moved = map ? gpu.run_lens_flare_scene(*map, frame, ran) : gpu.run_lens_flare(back_buffer, frame, ran);
            if (!map)
                gpu.restore_keep(back_buffer);
            if (moved)
                trip(moved);
            else if (!ran && !flare_failed_logged)
            {
                log(reshade::log::level::warning, "the lens flare could not draw on the back buffer: its format or a texture of ours did not allow it.");
                flare_failed_logged = true;
            }
        }

        bool on_back_buffer(effect_runtime *runtime, resource_view rtv)
        {
            return runtime->get_device()->get_resource_from_view(rtv) == runtime->get_current_back_buffer();
        }

        std::string effect_name_of(effect_runtime *runtime, effect_technique technique)
        {
            size_t size = 0;
            runtime->get_technique_effect_name(technique, nullptr, &size);
            std::string name(size, '\0');
            runtime->get_technique_effect_name(technique, name.data(), &size);
            name.resize(std::strlen(name.c_str()));
            return name;
        }

        std::string technique_name_of(effect_runtime *runtime, effect_technique technique)
        {
            size_t size = 0;
            runtime->get_technique_name(technique, nullptr, &size);
            std::string name(size, '\0');
            runtime->get_technique_name(technique, name.data(), &size);
            name.resize(std::strlen(name.c_str()));
            return name;
        }

        // Whether an effect has a texture whose binding is a depth buffer: the one ReShade binds to the DEPTH semantic, the
        // game's own or a copy of it. An effect that includes ReShade.fxh declares that texture whether its techniques sample
        // it or not, and ReShade's API does not say which do, so such an effect counts as reading the depth buffer.
        bool effect_reads_depth(effect_runtime *runtime, const std::string &effect)
        {
            struct Search
            {
                device *dev;
                bool found = false;
            } search { runtime->get_device() };
            runtime->enumerate_texture_variables(effect.c_str(), [](effect_runtime *rt, effect_texture_variable variable, void *user) {
                auto &s = *static_cast<Search *>(user);
                resource_view srv { 0 };
                rt->get_texture_binding(variable, &srv, nullptr);
                if (s.found || srv.handle == 0)
                    return;
                const resource res = s.dev->get_resource_from_view(srv);
                if (res.handle == 0)
                    return;
                const resource_desc desc = s.dev->get_resource_desc(res);
                s.found = desc.type == resource_type::texture_2d
                    && ((desc.usage & resource_usage::depth_stencil) != 0 || dof_depth_format(static_cast<uint32_t>(desc.texture.format)));
            }, &search);
            return search.found;
        }

        // Before ReShade's first technique: this frame's enabled techniques in their order, and whether each reads the depth
        // buffer, which say where the deferred depth of field runs; with none that does, it runs now.
        void on_begin_effects(effect_runtime *runtime, command_list *, resource_view rtv, resource_view)
        {
            if (!on_back_buffer(runtime, rtv))
                return;
            effects_began = true;
            in_effects = true;
            dof_techniques.clear();
            dof_point = {};
            if (!dof_display)
                return;
            struct Listing
            {
                std::vector<effect_technique> enabled;
            } listing;
            if (runtime->get_effects_state())
                runtime->enumerate_techniques(nullptr, [](effect_runtime *rt, effect_technique technique, void *user) {
                    if (rt->get_technique_state(technique))
                        static_cast<Listing *>(user)->enabled.push_back(technique);
                }, &listing);
            std::unordered_map<std::string, bool> effects;
            std::vector<bool> reads;
            for (const effect_technique technique : listing.enabled)
            {
                const std::string effect = effect_name_of(runtime, technique);
                const auto known = effects.find(effect);
                reads.push_back(known != effects.end() ? known->second : (effects[effect] = effect_reads_depth(runtime, effect)));
                dof_techniques.push_back(technique.handle);
            }
            dof_point = dof_effects_point(reads);
            if (!dof_point.after)
                run_dof_display(reinterpret_cast<ID3D11Resource *>(runtime->get_current_back_buffer().handle), "before ReShade's "
                    + std::to_string(listing.enabled.size()) + " enabled techniques, none of which reads the depth buffer");
            else
                dof_where_planned = "after " + technique_name_of(runtime, listing.enabled[*dof_point.after]) + " of " + effect_name_of(runtime,
                    listing.enabled[*dof_point.after]) + ", the last of " + std::to_string(std::count(reads.begin(), reads.end(), true)) + " of ReShade's "
                    + std::to_string(listing.enabled.size()) + " enabled techniques that read the depth buffer";
        }

        // After each technique: the deferred depth of field once the last that reads the depth buffer has rendered, or a later
        // one when that one was skipped.
        void on_render_technique(effect_runtime *runtime, effect_technique technique, command_list *, resource_view rtv, resource_view)
        {
            if (!dof_display || !in_effects || !on_back_buffer(runtime, rtv))
                return;
            const auto at = std::find(dof_techniques.begin(), dof_techniques.end(), technique.handle);
            if (at == dof_techniques.end() || !dof_runs_after(dof_point, size_t(at - dof_techniques.begin())))
                return;
            run_dof_display(reinterpret_cast<ID3D11Resource *>(runtime->get_current_back_buffer().handle), size_t(at - dof_techniques.begin()) == *dof_point.after
                ? dof_where_planned : "after " + technique_name_of(runtime, technique) + ", as the technique it was to follow did not render");
        }

        // After ReShade's last technique: a depth of field still waiting runs here, where its order against another add-on
        // that saves the screenshot in this event, as CameraTools' bridge does, is the add-ons' load order.
        void on_finish_effects(effect_runtime *runtime, command_list *, resource_view rtv, resource_view)
        {
            if (!on_back_buffer(runtime, rtv))
                return;
            in_effects = false;
            if (dof_display)
                run_dof_display(reinterpret_cast<ID3D11Resource *>(runtime->get_current_back_buffer().handle),
                    "after ReShade's effects, as none of the techniques it was to follow rendered");
            if (flare_display)
                run_flare(reinterpret_cast<ID3D11Resource *>(runtime->get_current_back_buffer().handle));
        }

        // The frame boundary. Runs before ReShade's effects, so the frame it closes is the game's whole frame.
        void on_present(command_queue *queue, swapchain *chain, const rect *, const rect *, uint32_t, const rect *)
        {
            if (!gpu.ready() && sticky_error == ENHANCEMENTS_ERROR_NONE)
                init(queue);
            // ReShade drew no effects on the back buffer the frame before, so it most likely draws none on this one: the
            // deferred depth of field runs now, before them.
            const bool effects_expected = effects_began;
            effects_began = false;
            if (dof_display && !effects_expected && gpu.ready() && sticky_error == ENHANCEMENTS_ERROR_NONE)
                run_dof_display(reinterpret_cast<ID3D11Resource *>(chain->get_current_back_buffer().handle),
                    "at present, before ReShade's effects, which drew nothing on the back buffer the frame before");
            if (flare_display && !effects_expected && gpu.ready() && sticky_error == ENHANCEMENTS_ERROR_NONE)
                run_flare(reinterpret_cast<ID3D11Resource *>(chain->get_current_back_buffer().handle));

            frames++;
            gpu.start_frame(frames);
            presents.store(frames, std::memory_order_relaxed);
            if (gpu.ready() && !plugins_tried && host != nullptr)
                load_plugins();
            plugins.present();
            if ((grass_layered || grass_unlayered) && frames >= grass_logged_at + 3600)
            {
                grass_logged_at = frames;
                log(reshade::log::level::info, "Grass depth's layers: " + std::to_string(grass_layered) + " grass draws drawn again, " + std::to_string(grass_unlayered)
                    + " not, since the last count.");
                grass_layered = grass_unlayered = 0;
            }
            const auto now = std::chrono::steady_clock::now();
            // A long gap, such as a load, eases the autofocus at most a quarter second's worth.
            frame_seconds = std::min(std::chrono::duration<float>(now - last_present).count(), 0.25f);
            last_present = now;
            if (gpu.ready())
            {
                read_depth();
                read_frame_save();
                if (const std::optional<float> focus = gpu.read_dof_focus())
                    dof_focus = *focus;
                if (const std::optional<float> visibility = gpu.read_flare_visibility())
                    flare_visibility = *visibility;
                if (const std::optional<float> stops = gpu.read_auto_exposure())
                    if (!logged_exposure || (std::fabs(*stops - *logged_exposure) >= 0.5f && now - logged_exposure_at >= std::chrono::seconds(5)))
                    {
                        char text[96];
                        std::snprintf(text, sizeof text, "the auto exposure meters %+.2f stops from the game's exposure.", *stops);
                        log(reshade::log::level::info, text);
                        logged_exposure = *stops;
                        logged_exposure_at = now;
                    }
            }
            tick_dng();
            if (report.armed)
                report.finish(tracker, settings, inputs());
            if (report.armed && report.fell_back.has(Step::bloom))
                diagnose_bloom();
            report.error = sticky_error != ENHANCEMENTS_ERROR_NONE ? sticky_error : frame_error;

            std::vector<Variant> variants;
            if (!capture && compare_box.take(variants, compare_seen))
                start_capture(std::move(variants));
            if (capture)
                if (const std::string why = tick_capture(chain); !why.empty())
                    stop_capture(why);
            const uint32_t remaining = compare_remaining.load();
            if (remaining == 0 && !capture)
                compare_count = 0;
            report.compare_count = compare_count;
            report.compare_saved = compare_count - std::min(remaining, compare_count);

            SceneRequest request;
            if (!scene && scene_box.take(request, scene_seen))
                begin_scene_capture(request);
            // After the take, so a capture asked for just before its release stops too.
            if (const uint64_t released = scene_release.exchange(0))
            {
                if (scene && scene_seen < released)
                    end_scene_capture(std::string("the caller released the scene"));
                if (trace_asked < released)
                {
                    trace_gpu.release();
                    gpu.release_shot_targets();
                }
            }
            if (scene)
                tick_scene(chain);
            if (gpu.ready())
                tick_trace();
            const uint32_t scene_left = scene_remaining.load();
            if (scene_left == 0 && !scene)
                scene_count = 0;
            report.scene_count = scene_count;
            report.scene_saved = scene_count - std::min(scene_left, scene_count);
            report.scene_stopped = scene_stopped;
            report.frame_saved = frame_saved;
            publish(remaining);

            // A capture owns the settings until it ends; settings applied meanwhile take over after it, and so does a shot.
            if (!capture)
            {
                settings_box.take(applied, settings_seen);
                if (lights_box.take(shot_lights, lights_seen))
                {
                    std::string said = "the traced shot's lights: " + std::to_string(shot_lights.size());
                    for (const TraceLight &l : shot_lights)
                    {
                        char text[160];
                        std::snprintf(text, sizeof text, "; %s at (%.2f, %.2f, %.2f), range %.1f, radiance (%.2f, %.2f, %.2f)", l.cos_outer < -1 ? "point" : "spot",
                            l.position[0], l.position[1], l.position[2], l.range, l.radiance[0], l.radiance[1], l.radiance[2]);
                        said += text;
                    }
                    log(reshade::log::level::info, said + ".");
                }
                if (shot_box.take(shot, shot_seen))
                    log(reshade::log::level::info, shot.active ? "a traced shot begins: the trace and the gather run over the applied settings"
                        + (applied.enabled ? std::string() : std::string(", whose master switch is off, so alone")) + ", " + (shot.samples != 0
                        ? std::to_string(shot.samples) : "the applied") + " samples within " + (shot.budget_ms != 0 ? std::to_string(int(shot.budget_ms)) + " ms"
                        : std::string("the applied budget")) + " a frame." : std::string("the traced shot ended; the applied settings run as before.")
                        + gpu.memory_note());
                if (character_light_box.take(character_light, character_light_seen) && character_light.enabled != settings.character_light.enabled)
                    log(reshade::log::level::info, character_light.enabled ? "studio lighting for characters is on, with " + std::to_string(character_light.lights.size())
                        + " lights." : std::string("studio lighting for characters is off."));
                settings = with_character_light(with_shot(applied, shot), character_light);
                settings.plugins = plugins.loaded();
                settings.traced_lights = shot.active && !shot_lights.empty();
            }
            shot_frame = !capture && shot.active;
            trace_gpu.shot_consistency(shot_frame);
            // The camera is taken at the frame's first step, not here: the game's main thread pushes the camera of the frame
            // it is about to render after the last frame's present, so taken here every frame ran on the camera before it, which
            // a lens-sampled shot holding a sample one frame showed as each view reprojected with the last view's camera.
            camera_taken = false;
            if (camera_age != UINT32_MAX)
                camera_age++;
            accumulate_box.take(accumulate, accumulate_seen);
            if (accumulate.mode != AccumulateMode::shutter && gpu.ready())
                gpu.release_trails();
            celestial_box.take(celestial, celestial_seen);
            // With its setup failed the GPU side has no device to put the skies up with.
            if (gpu.ready())
                tick_sky();
            frame_error = ENHANCEMENTS_ERROR_NONE;
            sun_frame = SunCheck::unread;
            if (!wants_sun(settings))
                sun_parse = {};
            bool reading_depth;
            {
                std::lock_guard lock(depth_mutex);
                if (depth_ask.active && frames - depth_ask.last > kDepthForget)
                    depth_ask = {};
                reading_depth = depth_ask.active;
            }

            const bool arm = (settings.enabled || accumulate.mode != AccumulateMode::off || reading_depth || scene || frame_save_wanted.load() || dng_develop_id)
                && sticky_error == ENHANCEMENTS_ERROR_NONE && gpu.ready();
            scene_frame &= arm;
            scene_gbuffer &= scene_frame;
            scene_light &= scene_frame;
            scene_first &= scene_frame;
            in_gbuffer = false;
            in_scene_forward = false;
            if (scene_frame)
                scene_gpu.begin_frame();
            gpu.end_frame(arm && settings.enabled ? settings.view : View::off);
            record_present();
            tracker.trace(record_frame || (bloom_traces < kBloomTraces && frames < bloom_trace_until));
            tracker.begin_frame();
            report = FrameReport::start(settings);
            report.armed = arm;
            report.accumulate = arm ? accumulate.mode : AccumulateMode::off;
            trace_frame.reset();
            trace_traced = false;
            accum_presented = false;
            if (!report.armed || !settings.trace.enabled)
            {
                trace_wrote = false;
                trace_lens_index = 0xffffffffu;
            }
            combine_copied = false;
            armed.store(arm, std::memory_order_relaxed);
        }

        // After ReShade's effects: the debug view goes on top of everything, except during a comparison capture.
        void on_reshade_present(effect_runtime *runtime)
        {
            dof_display.reset();
            flare_display.reset();
            in_effects = false;
            if (!armed.load(std::memory_order_relaxed) || capture)
                return;
            const resource back_buffer = runtime->get_current_back_buffer();
            if (const char *moved = gpu.composite(reinterpret_cast<ID3D11Resource *>(back_buffer.handle), settings.flip))
                trip(moved);
        }

        // Every GPU resource of ours, and the captures that would use them.
        void release_device(const char *why)
        {
            armed.store(false, std::memory_order_relaxed);
            plugins.unload();
            plugins_tried = false;
            gpu = Gpu {};
            dof_display.reset();
            flare_display.reset();
            immediate = nullptr;
            accumulator = {};
            depth_copy.reset();
            if (capture)
                stop_capture(why);
            if (scene)
                end_scene_capture(std::string(why));
            scene_gpu = SceneGpu {};
            trace_gpu = TraceGpu {};
            dng_copy.reset();
            dng_develop_id.reset();
            trace_frame.reset();
            trace_traced = false;
            restart_burst = {};
        }

        void on_destroy_device(device *dev)
        {
            if (!gpu.ready() || reinterpret_cast<ID3D11Device *>(dev->get_native()) != gpu.device())
                return;
            release_device("the D3D11 device went away");
        }

        template <reshade::addon_event ev>
        bool listen(typename reshade::addon_event_traits<ev>::decl callback)
        {
            return host->listen(static_cast<uint32_t>(ev), reinterpret_cast<void *>(callback));
        }
    }
}

namespace enhancements
{
    namespace
    {
        bool on_copy_resource(command_list *cmd_list, resource source, resource dest)
        {
            if (record_frame && cmd_list == immediate)
                if (const std::string note = hdr_copy_note(source, dest, "a copy"); !note.empty())
                    note_record(note);
            return false;
        }

        bool on_copy_texture_region(command_list *cmd_list, resource source, uint32_t, const subresource_box *, resource dest, uint32_t, const subresource_box *, filter_mode)
        {
            if (record_frame && cmd_list == immediate)
                if (const std::string note = hdr_copy_note(source, dest, "a region copy"); !note.empty())
                    note_record(note);
            return false;
        }

        bool on_resolve_texture_region(command_list *cmd_list, resource source, uint32_t, const subresource_box *, resource dest, uint32_t, uint32_t, uint32_t, uint32_t, format)
        {
            if (record_frame && cmd_list == immediate)
                if (const std::string note = hdr_copy_note(source, dest, "a resolve"); !note.empty())
                    note_record(note);
            return false;
        }
    }
}

using namespace enhancements;


extern "C" uint32_t EnhancementsVersion(void)
{
    return ENHANCEMENTS_VERSION;
}

extern "C" uint64_t EnhancementsApply(const EnhancementsSettings *raw)
{
    if (raw == nullptr || raw->size < offsetof(EnhancementsSettings, enabled) + sizeof raw->enabled)
        return settings_box.generation.load();
    // Only the bytes the caller says it has; parse_settings defaults the rest.
    EnhancementsSettings copy {};
    std::memcpy(&copy, raw, std::min<size_t>(raw->size, sizeof copy));
    return settings_box.put(parse_settings(copy));
}

extern "C" uint32_t EnhancementsCompare(const EnhancementsVariant *variants, uint32_t count)
{
    std::optional<std::vector<Variant>> parsed = parse_variants(variants, count);
    uint32_t idle = 0;
    if (!parsed || !compare_remaining.compare_exchange_strong(idle, count))
        return 0;
    compare_box.put(*parsed);
    return 1;
}

extern "C" uint32_t EnhancementsCaptureScene(const EnhancementsSceneRequest *raw)
{
    const std::optional<SceneRequest> request = parse_scene_request(raw);
    if (!request)
        return 0;
    // A release waits for no capture: it stops the one that runs.
    if (request->release)
    {
        scene_release = scene_box.generation.load() + 1;
        return 1;
    }
    // Raised before the render thread takes the request, so a second call is refused until every face is written.
    uint32_t idle = 0;
    if (!scene_remaining.compare_exchange_strong(idle, static_cast<uint32_t>(start_scene(*request).order.size())))
        return 0;
    scene_box.put(*request);
    return 1;
}

extern "C" void EnhancementsSetCamera(const EnhancementsCamera *raw)
{
    if (raw == nullptr)
        return;
    camera_box.put(parse_camera(*raw));
}

extern "C" void EnhancementsSetCelestial(const EnhancementsCelestial *raw)
{
    celestial_box.put(parse_celestial(raw));
}

extern "C" void EnhancementsGetWorldLight(const EnhancementsCelestial *raw, float haze, EnhancementsWorldLight *out)
{
    const std::optional<Celestial> bodies = parse_celestial(raw);
    if (!bodies || out == nullptr || out->size < offsetof(EnhancementsWorldLight, sky_share) + sizeof out->sky_share)
        return;
    const SkyRequest request = sky_request(*bodies, haze, running_sunset.load());
    if (request.sun.toward == Vec3f {})
        return;
    // One caller, CameraTools' main thread; the tables are kept while the haze and the sunset stay.
    static std::mutex lock;
    static std::shared_ptr<const Atmosphere> air;
    std::lock_guard<std::mutex> hold(lock);
    if (!air || air->settings.aerosol_depth != request.haze || air->settings.sunset != request.sunset)
    {
        SkySettings settings;
        settings.aerosol_depth = request.haze;
        settings.sunset = request.sunset;
        air = std::make_shared<const Atmosphere>(make_atmosphere(settings));
    }
    const WorldLight light = world_light(*air, request);
    for (int k = 0; k < 3; k++)
    {
        out->sun[k] = light.sun[size_t(k)];
        out->moon[k] = light.moon[size_t(k)];
    }
    out->sky_share = light.sky_share;
}

extern "C" void EnhancementsSetAccumulate(const EnhancementsAccumulate *raw)
{
    if (raw == nullptr || raw->size < offsetof(EnhancementsAccumulate, mode) + sizeof raw->mode)
        return;
    EnhancementsAccumulate copy {};
    std::memcpy(&copy, raw, std::min<size_t>(raw->size, sizeof copy));
    accumulate_box.put(parse_accumulate(copy));
}

extern "C" uint64_t EnhancementsShutterPresents(void)
{
    return shutter_presents.load();
}

extern "C" void EnhancementsSetKeepRect(float left, float top, float right, float bottom)
{
    std::lock_guard<std::mutex> lock(keep_mutex);
    keep = { left, top, right, bottom };
}

extern "C" void EnhancementsSetShotLights(const EnhancementsShotLight *lights, uint32_t count)
{
    lights_box.put(parse_trace_lights(lights, count));
}

extern "C" void EnhancementsSetCharacterLights(const EnhancementsCharacterLights *raw)
{
    // Only the bytes the caller says it has, as for the settings.
    EnhancementsCharacterLights copy {};
    if (raw != nullptr && raw->size >= offsetof(EnhancementsCharacterLights, enabled) + sizeof raw->enabled)
        std::memcpy(&copy, raw, std::min<size_t>(raw->size, sizeof copy));
    character_light_box.put(parse_character_lights(&copy));
}

extern "C" uint32_t EnhancementsPluginCall(const char *plugin, const char *function, const void *in, uint32_t in_size, void *out, uint32_t out_size)
{
    return plugins.call(plugin, function, in, in_size, out, out_size);
}

extern "C" void EnhancementsSetGameLights(const EnhancementsShotLight *lights, uint32_t count)
{
    game_lights_box.put(lights ? std::vector<EnhancementsShotLight>(lights, lights + std::min<uint32_t>(count, ENHANCEMENTS_MAX_GAME_LIGHTS))
                               : std::vector<EnhancementsShotLight>{});
}

extern "C" void EnhancementsSetShot(const EnhancementsShot *raw)
{
    // Only the bytes the caller says it has, as for the settings.
    EnhancementsShot copy {};
    if (raw != nullptr && raw->size >= offsetof(EnhancementsShot, active) + sizeof raw->active)
        std::memcpy(&copy, raw, std::min<size_t>(raw->size, sizeof copy));
    shot_box.put(parse_shot(&copy));
}

extern "C" float EnhancementsDepthAt(float u, float v)
{
    if (!(u >= 0 && u <= 1 && v >= 0 && v <= 1))
        return -1;
    const uint64_t now = presents.load(std::memory_order_relaxed);
    std::lock_guard lock(depth_mutex);
    if (!depth_ask.active || depth_ask.u != u || depth_ask.v != v)
        depth_ask = { true, u, v, now, now, -1, 0 };
    depth_ask.last = now;
    return depth_ask.answered > depth_ask.asked ? depth_ask.meters : -1;
}

extern "C" uint32_t EnhancementsSaveTrace(void)
{
    EnhancementsStatus status;
    {
        std::lock_guard lock(status_box.mutex);
        status = status_box.value.status;
    }
    // A stale scene keeps its history, which a save takes as it was; a ready one waits for its first full pass.
    const bool ready = status.trace_state == ENHANCEMENTS_TRACE_STATE_READY && status.trace_samples != 0;
    if (!(ready || status.trace_state == ENHANCEMENTS_TRACE_STATE_STALE) || trace_save_wanted.load())
        return 0;
    // The present first, so the render thread never sees the request with an older one.
    trace_save_asked = presents.load(std::memory_order_relaxed);
    trace_save_wanted = true;
    return 1;
}

extern "C" uint32_t EnhancementsSaveFrame(void)
{
    // The present first, so the render thread never sees the request with an older one.
    frame_save_asked = presents.load(std::memory_order_relaxed);
    bool idle = false;
    return frame_save_wanted.compare_exchange_strong(idle, true) ? 1 : 0;
}

extern "C" uint32_t EnhancementsDevelopDng(uint32_t id)
{
    std::lock_guard lock(dng_mutex);
    if (!dng_develop(dng, id, presents.load(std::memory_order_relaxed)))
        return 0;
    dng_held = {};
    return 1;
}

extern "C" uint32_t EnhancementsWriteDng(uint32_t id, const char *path, const EnhancementsDngInfo *info)
{
    if (path == nullptr || *path == '\0')
        return 0;
    DngExif exif;
    const auto knows = [info](size_t end) { return info != nullptr && info->size >= end; };
    if (knows(offsetof(EnhancementsDngInfo, exposure_time_s)))
    {
        exif.focal_length_mm = std::isfinite(info->focal_length_mm) ? info->focal_length_mm : 0;
        exif.f_number = std::isfinite(info->f_number) ? info->f_number : 0;
        exif.subject_distance_m = std::isfinite(info->subject_distance_m) ? info->subject_distance_m : 0;
        exif.date_time.assign(info->date_time, strnlen(info->date_time, sizeof info->date_time - 1));
    }
    if (knows(sizeof *info))
    {
        exif.exposure_time_s = std::isfinite(info->exposure_time_s) ? info->exposure_time_s : 0;
        exif.iso = info->iso;
    }
    fs::path file;
    try
    {
        file = fs::u8path(path);
    }
    catch (const std::exception &)
    {
        return 0;
    }
    std::lock_guard lock(dng_mutex);
    if (!dng_write(dng, id))
        return 0;
    worker.push([id, file, exif, held = std::move(dng_held)]
    {
        const bool ok = write_dng(file, { held.rgba.data(), held.size.width, held.size.height, 4, held.flip }, exif);
        log(ok ? reshade::log::level::info : reshade::log::level::warning, (ok ? "wrote DNG " : "could not write DNG ") + std::to_string(id) + " to "
            + file.u8string() + ".");
        std::lock_guard lock(dng_mutex);
        dng_written(dng, id, ok);
    });
    dng_held = {};
    return 1;
}

extern "C" void EnhancementsGetStatus(EnhancementsStatus *status)
{
    if (status == nullptr || status->size < sizeof status->size)
        return;
    const uint32_t size = std::min<uint32_t>(status->size, sizeof *status);
    std::lock_guard lock(status_box.mutex);
    std::memcpy(status, &status_box.value.status, size);
    status->size = size;
}

extern "C" uint32_t EnhancementsDescribe(char *text, uint32_t size)
{
    if (text == nullptr || size == 0)
        return 0;
    std::lock_guard lock(status_box.mutex);
    const std::string &line = status_box.value.line;
    if (line.size() >= size)
    {
        text[0] = '\0';
        return 0;
    }
    line.copy(text, line.size());
    text[line.size()] = '\0';
    return static_cast<uint32_t>(line.size());
}

extern "C" __declspec(dllexport) uint32_t EnhancementsHostVersion(void)
{
    return ENHANCEMENTS_HOST_VERSION;
}

// The stub (stub.cpp) runs the add-on: at the game's start and again for each reload, in a game that runs. Nothing else
// is set up here; the first present after it sets up the GPU side, as on the game's first.
extern "C" __declspec(dllexport) bool EnhancementsStart(const Host *stub)
{
    if (stub == nullptr || stub->version != ENHANCEMENTS_HOST_VERSION)
        return false;
    host = stub;
    addon_module = static_cast<HMODULE>(stub->addon_module);
    // ReShade knows the stub, so the log's lines carry its name.
    reshade::internal::get_current_module_handle(addon_module);
    return listen<reshade::addon_event::present>(on_present)
        && listen<reshade::addon_event::reshade_present>(on_reshade_present)
        && listen<reshade::addon_event::reshade_begin_effects>(on_begin_effects)
        && listen<reshade::addon_event::reshade_render_technique>(on_render_technique)
        && listen<reshade::addon_event::reshade_finish_effects>(on_finish_effects)
        && listen<reshade::addon_event::bind_render_targets_and_depth_stencil>(on_bind_render_targets)
        && listen<reshade::addon_event::clear_render_target_view>(on_clear_rtv)
        && listen<reshade::addon_event::draw>(on_draw)
        && listen<reshade::addon_event::draw_indexed>(on_draw_indexed)
        && listen<reshade::addon_event::draw_or_dispatch_indirect>(on_draw_or_dispatch_indirect)
        && listen<reshade::addon_event::copy_resource>(on_copy_resource)
        && listen<reshade::addon_event::copy_texture_region>(on_copy_texture_region)
        && listen<reshade::addon_event::resolve_texture_region>(on_resolve_texture_region)
        && listen<reshade::addon_event::destroy_device>(on_destroy_device);
}

// Called by the stub with no other thread inside the add-on, before it unloads it: its threads must have ended and
// its GPU resources gone, as nothing of it may run after.
extern "C" __declspec(dllexport) void EnhancementsStop(void)
{
    if (port_registered)
    {
        shaders.remove(gpu.grass_port_vs());
        shaders.remove(gpu.grass_port_ps());
        port_registered = false;
    }
    release_device("the add-on was reloaded");
    worker.finish();
    live_sky_builder.reset();
    log(reshade::log::level::info, "stopped, for the stub to unload it.");
    host = nullptr;
}
