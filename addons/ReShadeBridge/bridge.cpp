#include "bridge.h"
#include "bridge_tables.h"
#include "bridge_video.h"

#define ImTextureID ImU64
#include <imgui.h>
#include <reshade.hpp>

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

#define BRIDGE_STRINGIFY_VALUE(value) #value
#define BRIDGE_STRINGIFY(value) BRIDGE_STRINGIFY_VALUE(value)

using reshade::api::effect_runtime;

namespace
{
    struct VideoRequest
    {
        bridge::VideoSettings settings;
        std::string log;
        uint64_t frames;
        uint64_t (*presents)(void);
        uint64_t skip;
    };

    struct VideoCard
    {
        std::string title, left, right, hint;
        float progress = 0.0f;
    };

    struct State
    {
        std::mutex mutex;
        effect_runtime *runtime = nullptr;
        BridgeStatus status = {};
        std::optional<bool> set_effects;
        bool screenshot_requested = false;
        std::string last_screenshot;
        bridge::Tables tables;
        std::optional<VideoRequest> video_request;
        bool video_stop = false;
        BridgeVideoStatus video = {};
        std::string video_error;
        VideoCard card;
    };

    State state;

    // The capture that is recording or finishing. Only the render thread touches it. Each frame is copied to one of two
    // staging textures and read back a frame later, when the GPU has long finished the copy, so the game does not wait
    // for it. Copies counts the frames copied, and captured the frames read back and handed to the writer. With presents,
    // only a frame at which its count rose is kept, after skip of them, and keep says whether this one is.
    struct Recording
    {
        effect_runtime *runtime = nullptr;
        uint64_t (*presents)(void) = nullptr;
        uint64_t presents_seen = 0, skip = 0;
        bool keep = false, effects_before = true;
        std::unique_ptr<bridge::FramePipe> pipe;
        std::thread writer;
        reshade::api::device *device = nullptr;
        reshade::api::resource staging[2] = {};
        uint32_t row_bytes = 0, rows = 0;
        uint64_t frames = 0;
        uint64_t copies = 0;
        uint64_t captured = 0;
        bool capturing = false;
    };

    Recording recording;
    bool overlay_registered = false;

    void copy_out(const std::string &text, char *out, uint32_t size, uint32_t &length)
    {
        length = 0;
        if (size == 0)
            return;
        if (text.size() >= size)
        {
            out[0] = '\0';
            return;
        }
        text.copy(out, text.size());
        out[text.size()] = '\0';
        length = static_cast<uint32_t>(text.size());
    }

    std::wstring wide(const std::string &utf8)
    {
        const int length = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
        std::wstring text(length > 0 ? length - 1 : 0, L'\0');
        if (length > 1)
            MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, text.data(), length);
        return text;
    }

    void video_failed(const std::string &why)
    {
        reshade::log::message(reshade::log::level::error, ("CameraTools ReShade Bridge video: " + why).c_str());
        std::lock_guard lock(state.mutex);
        state.video.state = BRIDGE_VIDEO_FAILED;
        state.video_error = why;
    }

    bool write_all(HANDLE input, const std::vector<uint8_t> &frame)
    {
        size_t done = 0;
        while (done < frame.size())
        {
            DWORD wrote = 0;
            const DWORD chunk = static_cast<DWORD>(std::min<size_t>(frame.size() - done, 1u << 24));
            if (!WriteFile(input, frame.data() + done, chunk, &wrote, nullptr) || wrote == 0)
                return false;
            done += wrote;
        }
        return true;
    }

    // The writer thread: hands each frame to ffmpeg, then waits for ffmpeg to finish the file.
    void write_frames(bridge::FramePipe *pipe, HANDLE input, HANDLE process)
    {
        std::vector<uint8_t> frame;
        bool broken = false;
        while (pipe->take(frame))
        {
            if (!write_all(input, frame))
            {
                broken = true;
                pipe->abort();
                break;
            }
            pipe->release(std::move(frame));
            std::lock_guard lock(state.mutex);
            state.video.written++;
        }
        CloseHandle(input);
        // The last frames' encoding and the MP4's index, which take a few seconds at 4K on the Deck.
        const DWORD waited = WaitForSingleObject(process, 300000);
        if (waited != WAIT_OBJECT_0)
            TerminateProcess(process, 1);
        DWORD code = 1;
        GetExitCodeProcess(process, &code);
        CloseHandle(process);
        std::lock_guard lock(state.mutex);
        state.video.exit_code = code;
        if (!broken && waited == WAIT_OBJECT_0 && code == 0)
        {
            state.video.state = BRIDGE_VIDEO_FINISHED;
            return;
        }
        state.video.state = BRIDGE_VIDEO_FAILED;
        state.video_error = waited != WAIT_OBJECT_0 ? "ffmpeg did not finish the file within 5 minutes"
            : broken ? "ffmpeg stopped taking frames, exit code " + std::to_string(code)
            : "ffmpeg failed, exit code " + std::to_string(code);
    }

    void launch_video(effect_runtime *runtime, const VideoRequest &request)
    {
        reshade::api::device *const device = runtime->get_device();
        const reshade::api::device_api api = device->get_api();
        if (api != reshade::api::device_api::d3d10 && api != reshade::api::device_api::d3d11)
            return video_failed("only D3D10 and D3D11 games can be recorded");
        const reshade::api::resource_desc desc = device->get_resource_desc(runtime->get_current_back_buffer());
        const auto format = reshade::api::format_to_default_typed(desc.texture.format, 0);
        const char *const pixel_format = bridge::ffmpeg_pixel_format(static_cast<uint32_t>(format));
        if (pixel_format == nullptr)
            return video_failed("the back buffer's format " + std::to_string(static_cast<uint32_t>(format)) + " cannot be recorded");
        if (desc.texture.samples > 1)
            return video_failed("a multisampled back buffer cannot be recorded");
        const uint32_t width = desc.texture.width, height = desc.texture.height;
        reshade::api::resource staging[2] = {};
        for (reshade::api::resource &texture : staging)
        {
            if (device->create_resource(reshade::api::resource_desc(width, height, 1, 1, format, 1, reshade::api::memory_heap::readback,
                    reshade::api::resource_usage::copy_dest), nullptr, reshade::api::resource_usage::copy_dest, &texture))
                continue;
            for (reshade::api::resource &made : staging)
                if (made.handle != 0)
                    device->destroy_resource(made);
            return video_failed("could not create the textures to read frames back into");
        }

        SECURITY_ATTRIBUTES inherit = {};
        inherit.nLength = sizeof(inherit);
        inherit.bInheritHandle = TRUE;
        const HANDLE log = CreateFileW(wide(request.log).c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        const auto give_up = [&](const std::string &why) {
            for (reshade::api::resource &texture : staging)
                device->destroy_resource(texture);
            video_failed(why);
        };
        if (log == INVALID_HANDLE_VALUE)
            return give_up("could not create " + request.log);
        HANDLE read = nullptr, write = nullptr;
        if (!CreatePipe(&read, &write, &inherit, 0) || !SetHandleInformation(write, HANDLE_FLAG_INHERIT, 0))
        {
            CloseHandle(log);
            return give_up("could not create the pipe to ffmpeg");
        }
        STARTUPINFOW startup = {};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = read;
        startup.hStdOutput = log;
        startup.hStdError = log;
        PROCESS_INFORMATION process = {};
        std::wstring command = wide(bridge::ffmpeg_command(request.settings, width, height, pixel_format));
        const BOOL started = CreateProcessW(wide(request.settings.ffmpeg).c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
            nullptr, nullptr, &startup, &process);
        CloseHandle(read);
        CloseHandle(log);
        if (!started)
        {
            CloseHandle(write);
            return give_up("could not start " + request.settings.ffmpeg + ", error " + std::to_string(GetLastError()));
        }
        CloseHandle(process.hThread);

        if (recording.writer.joinable())
            recording.writer.join();
        recording.pipe = std::make_unique<bridge::FramePipe>(3);
        recording.runtime = runtime;
        recording.presents = request.presents;
        recording.presents_seen = request.presents != nullptr ? request.presents() : 0;
        recording.skip = request.skip;
        recording.keep = false;
        recording.effects_before = runtime->get_effects_state();
        recording.device = device;
        recording.staging[0] = staging[0];
        recording.staging[1] = staging[1];
        recording.row_bytes = width * 4;
        recording.rows = height;
        recording.frames = request.frames;
        recording.copies = 0;
        recording.captured = 0;
        recording.capturing = true;
        recording.writer = std::thread(write_frames, recording.pipe.get(), write, process.hProcess);
        reshade::log::message(reshade::log::level::info, ("CameraTools ReShade Bridge video: recording " + std::to_string(request.frames) + " frames of "
            + std::to_string(width) + "x" + std::to_string(height) + " " + pixel_format + " to " + request.settings.output
            + (request.presents != nullptr ? ", keeping the frames the shutter presents after the first " + std::to_string(request.skip) : std::string())).c_str());
        std::lock_guard lock(state.mutex);
        state.video.state = BRIDGE_VIDEO_RECORDING;
        state.video.width = width;
        state.video.height = height;
    }

    // Hands the frame in a staging texture to the writer. Mapping waits for the GPU's copy if it has not finished.
    bool read_back(reshade::api::resource staging)
    {
        std::vector<uint8_t> frame = recording.pipe->acquire(static_cast<size_t>(recording.row_bytes) * recording.rows);
        // The writer gave up, and says why.
        if (frame.empty())
            return false;
        reshade::api::subresource_data mapped = {};
        if (!recording.device->map_texture_region(staging, 0, nullptr, reshade::api::map_access::read_only, &mapped))
        {
            recording.pipe->release(std::move(frame));
            video_failed("could not read a frame back from the GPU");
            return false;
        }
        for (uint32_t y = 0; y < recording.rows; y++)
            std::memcpy(frame.data() + static_cast<size_t>(y) * recording.row_bytes, static_cast<const uint8_t *>(mapped.data) + static_cast<size_t>(y) * mapped.row_pitch,
                recording.row_bytes);
        recording.device->unmap_texture_region(staging, 0);
        recording.pipe->submit(std::move(frame));
        recording.captured++;
        std::lock_guard lock(state.mutex);
        state.video.captured = recording.captured;
        return true;
    }

    // No more frames: the last copy is read back, and ffmpeg gets the frames queued and finishes the file. drain is false
    // after a failure, which leaves the last copy out.
    void end_capture(bool drain = true)
    {
        if (!recording.capturing)
            return;
        recording.capturing = false;
        if (recording.presents != nullptr)
            recording.runtime->set_effects_state(recording.effects_before);
        if (drain && recording.copies > recording.captured)
            read_back(recording.staging[(recording.copies - 1) % 2]);
        for (reshade::api::resource &texture : recording.staging)
        {
            recording.device->destroy_resource(texture);
            texture = {};
        }
        recording.pipe->close();
        std::lock_guard lock(state.mutex);
        if (state.video.state == BRIDGE_VIDEO_RECORDING)
            state.video.state = BRIDGE_VIDEO_FINISHING;
    }

    void capture_frame(effect_runtime *runtime)
    {
        if (!recording.capturing || (recording.presents != nullptr && !std::exchange(recording.keep, false)))
            return;
        if (runtime->get_device() != recording.device)
        {
            end_capture(false);
            return video_failed("the game's graphics device changed");
        }
        reshade::api::command_queue *const queue = runtime->get_command_queue();
        reshade::api::command_list *const commands = queue->get_immediate_command_list();
        const reshade::api::resource back_buffer = runtime->get_current_back_buffer();
        const reshade::api::resource staging = recording.staging[recording.copies % 2];
        commands->barrier(back_buffer, reshade::api::resource_usage::render_target, reshade::api::resource_usage::copy_source);
        commands->copy_texture_region(back_buffer, 0, nullptr, staging, 0, nullptr);
        commands->barrier(back_buffer, reshade::api::resource_usage::copy_source, reshade::api::resource_usage::render_target);
        queue->flush_immediate_command_list();
        recording.copies++;
        // The previous frame's copy, which has had a frame to finish.
        if (recording.copies >= 2 && !read_back(recording.staging[(recording.copies - 2) % 2]))
            return end_capture(false);
        if (recording.copies >= recording.frames)
            end_capture();
    }

    ImU32 rgba(int r, int g, int b, float a) { return IM_COL32(r, g, b, static_cast<int>(a * 255.0f + 0.5f)); }

    // Text at a pixel size in the overlay's font, and its width.
    float text_width(const std::string &text, float size)
    {
        return ImGui::CalcTextSize(text.c_str(), nullptr, false, -1.0f).x * size / ImGui::GetFontSize();
    }

    // CameraTools' toast colours, laid out on the 1280x800 canvas CameraTools' UI is designed on and scaled to the window.
    void on_overlay(effect_runtime *runtime)
    {
        VideoCard card;
        {
            std::lock_guard lock(state.mutex);
            card = state.card;
        }
        if (card.title.empty())
            return;
        uint32_t width = 0, height = 0;
        runtime->get_screenshot_width_and_height(&width, &height);
        const float s = height / 800.0f;
        const float title = 14 * s, small = 12 * s, glyph = 20 * s, pad = 18 * s;
        const float card_height = 12 * s + title + 5 * s + small + 9 * s + 4 * s + 9 * s + glyph + 14 * s;
        const ImVec2 max(width - 22 * s, height - 22 * s), min(max.x - 300 * s, max.y - card_height);
        ImDrawList *const draw = ImGui::GetForegroundDrawList(nullptr);
        ImFont *const font = ImGui::GetFont();
        const ImU32 text = rgba(236, 229, 216, 1.0f), dim = rgba(236, 229, 216, 0.62f), cream = rgba(211, 188, 142, 1.0f);
        draw->AddRectFilled(min, max, rgba(24, 28, 37, 0.78f), 14 * s, 0);
        draw->AddRect(min, max, rgba(211, 188, 142, 0.35f), 14 * s, 0, 1 * s);

        float x = min.x + pad, y = min.y + 12 * s;
        draw->AddCircleFilled(ImVec2(x + 4.5f * s, y + title / 2), 4.5f * s, rgba(255, 107, 107, 1.0f), 0);
        draw->AddText(font, title, ImVec2(x + 17 * s, y), text, card.title.c_str(), nullptr, 0.0f, nullptr);
        y += title + 5 * s;
        draw->AddText(font, small, ImVec2(x, y), dim, card.left.c_str(), nullptr, 0.0f, nullptr);
        draw->AddText(font, small, ImVec2(max.x - pad - text_width(card.right, small), y), dim, card.right.c_str(), nullptr, 0.0f, nullptr);
        y += small + 9 * s;
        const float right = max.x - pad;
        draw->AddRectFilled(ImVec2(x, y), ImVec2(right, y + 4 * s), rgba(52, 62, 80, 1.0f), 2 * s, 0);
        draw->AddRectFilled(ImVec2(x, y), ImVec2(x + (right - x) * std::clamp(card.progress, 0.0f, 1.0f), y + 4 * s), cream, 2 * s, 0);
        y += 4 * s + 9 * s;

        const float key = 11 * s;
        const ImVec2 centre(x + glyph / 2, y + glyph / 2);
        draw->AddCircleFilled(centre, glyph / 2, rgba(28, 32, 41, 1.0f), 0);
        draw->AddCircle(centre, glyph / 2, rgba(255, 255, 255, 0.18f), 0, 1 * s);
        draw->AddText(font, key, ImVec2(centre.x - text_width("B", key) / 2, centre.y - key / 2), rgba(224, 70, 60, 1.0f), "B", nullptr, 0.0f, nullptr);
        x += glyph + 6 * s;
        const float esc = text_width("Esc", key) + 12 * s;
        draw->AddRectFilled(ImVec2(x, centre.y - 9 * s), ImVec2(x + esc, centre.y + 9 * s), rgba(234, 230, 222, 1.0f), 4 * s, 0);
        draw->AddText(font, key, ImVec2(x + 6 * s, centre.y - key / 2), rgba(34, 38, 46, 1.0f), "Esc", nullptr, 0.0f, nullptr);
        x += esc + 6 * s;
        draw->AddText(font, small, ImVec2(x, centre.y - small / 2), dim, card.hint.c_str(), nullptr, 0.0f, nullptr);
    }

    // Only the render thread touches these, so they need no lock.
    std::set<bridge::Key> warned_sets;
    bridge::OverrideState override_state;

    void warn_dropped_set(const bridge::Key &key)
    {
        const std::string message = "CameraTools ReShade Bridge dropped a set of \"" + key.second + "\" in \"" + key.first + "\", which the loaded effects do not have.";
        reshade::log::message(reshade::log::level::warning, message.c_str());
    }

    template <class Values, class Value>
    void queue_uniform_set(const char *effect, const char *name, const Value *values, uint32_t count)
    {
        if (effect == nullptr || name == nullptr || values == nullptr || count == 0)
            return;
        bridge::UniformSet set = { Values {}, std::min<uint32_t>(count, 4) };
        std::copy_n(values, set.count, std::get<Values>(set.values).begin());
        std::lock_guard lock(state.mutex);
        state.tables.uniform_sets.insert_or_assign(bridge::Key(effect, name), set);
    }

    // Starts watching the entry on the first call, and returns its reading when the render thread has made one.
    template <class Values>
    const Values *watch(bridge::Kind kind, const char *effect, const char *name)
    {
        const std::optional<bridge::Reading> &reading = state.tables.watched.try_emplace({ kind, bridge::Key(effect, name) }).first->second;
        return reading.has_value() ? std::get_if<Values>(&*reading) : nullptr;
    }

    template <class Values, class Value>
    uint32_t read_uniform(bridge::Kind kind, const char *effect, const char *name, Value *values, uint32_t count)
    {
        if (effect == nullptr || name == nullptr || values == nullptr || count == 0)
            return 0;
        std::lock_guard lock(state.mutex);
        const Values *const reading = watch<Values>(kind, effect, name);
        if (reading == nullptr)
            return 0;
        count = std::min<uint32_t>(count, 4);
        std::copy_n(reading->begin(), count, values);
        return count;
    }

    void on_init_effect_runtime(effect_runtime *runtime)
    {
        std::lock_guard lock(state.mutex);
        if (state.runtime != nullptr)
            return;
        state.runtime = runtime;
        state.status.runtime = 1;
        state.status.effects_ready = 0;
        runtime->get_screenshot_width_and_height(&state.status.width, &state.status.height);
    }

    void on_destroy_effect_runtime(effect_runtime *runtime)
    {
        std::lock_guard lock(state.mutex);
        if (state.runtime != runtime)
            return;
        state.runtime = nullptr;
        state.status.runtime = 0;
        state.status.effects_ready = 0;
        state.tables.clear_readings();
        // A resize: the frames so far make the video.
        state.video_stop = true;
    }

    // Returns whether this call may take the screenshot. The lock is released before save_screenshot runs, because
    // that call can take a while and BridgeGetStatus must not wait for it.
    bool claim_screenshot(effect_runtime *runtime)
    {
        std::lock_guard lock(state.mutex);
        // A pending effects change applies at present, so the shot waits for the frame after it.
        if (state.runtime != runtime || !state.screenshot_requested || state.set_effects.has_value())
            return false;
        state.screenshot_requested = false;
        return true;
    }

    void on_finish_effects(effect_runtime *runtime, reshade::api::command_list *, reshade::api::resource_view rtv, reshade::api::resource_view)
    {
        reshade::api::device *const device = runtime->get_device();
        // save_screenshot expects the back buffer in the present state, and ReShade renders effects with it in the
        // render target state. Only the APIs without resource states do not care.
        const reshade::api::device_api api = device->get_api();
        if (api == reshade::api::device_api::d3d12 || api == reshade::api::device_api::vulkan)
            return;
        // Other add-ons can render effects into their own targets, any number of times per frame.
        if (device->get_resource_from_view(rtv) != runtime->get_current_back_buffer())
            return;
        if (claim_screenshot(runtime))
            runtime->save_screenshot(nullptr);
        capture_frame(runtime);
    }

    // Before ReShade draws its effects for the frame: with presents, whether the frame is kept, and the effects only on a
    // frame that presented. The count rose at the frame's bloom step, earlier on the render thread.
    void on_swapchain_present(reshade::api::command_queue *, reshade::api::swapchain *, const reshade::api::rect *, const reshade::api::rect *,
        uint32_t, const reshade::api::rect *)
    {
        if (!recording.capturing || recording.presents == nullptr)
            return;
        const uint64_t count = recording.presents();
        const bool presented = count != recording.presents_seen;
        recording.presents_seen = count;
        recording.keep = presented && recording.skip == 0;
        if (presented && recording.skip > 0)
            recording.skip--;
        recording.runtime->set_effects_state(presented && recording.effects_before);
    }

    void on_present(effect_runtime *runtime)
    {
        std::optional<bool> set_effects;
        bridge::Tables tables;
        std::optional<VideoRequest> video_request;
        bool video_stop = false, card_shown = false, video_done = false;
        {
            std::lock_guard lock(state.mutex);
            if (state.runtime != runtime)
                return;
            set_effects.swap(state.set_effects);
            tables = state.tables.check_out();
            video_request.swap(state.video_request);
            video_stop = std::exchange(state.video_stop, false);
            card_shown = !state.card.title.empty();
            video_done = state.video.state == BRIDGE_VIDEO_FINISHED || state.video.state == BRIDGE_VIDEO_FAILED;
        }
        // The writer has exited: its frames, up to 110 MB at 4K, are freed.
        if (video_done && recording.pipe != nullptr && !recording.capturing)
        {
            recording.writer.join();
            recording.pipe.reset();
        }
        if (video_stop)
            end_capture();
        if (video_request.has_value())
            launch_video(runtime, *video_request);
        // ReShade draws its overlay every frame while an add-on listens for it, so the bridge listens only while the card shows.
        if (card_shown != overlay_registered)
        {
            if (card_shown)
                reshade::register_event<reshade::addon_event::reshade_overlay>(on_overlay);
            else
                reshade::unregister_event<reshade::addon_event::reshade_overlay>(on_overlay);
            overlay_registered = card_shown;
        }

        if (set_effects.has_value())
            runtime->set_effects_state(*set_effects);
        else if (claim_screenshot(runtime))
            runtime->save_screenshot(nullptr);

        bridge::sync(runtime, tables, warned_sets, override_state, warn_dropped_set);

        const bool enabled = runtime->get_effects_state();
        const bool ready = bridge::effects_loaded(runtime);
        uint32_t width = 0, height = 0;
        runtime->get_screenshot_width_and_height(&width, &height);

        std::lock_guard lock(state.mutex);
        state.tables.check_in(std::move(tables));
        if (state.runtime != runtime)
            return;
        state.status.effects_enabled = enabled;
        state.status.effects_ready = ready;
        state.status.width = width;
        state.status.height = height;
        state.status.presents++;
    }

    void on_screenshot(effect_runtime *, const char *path)
    {
        std::lock_guard lock(state.mutex);
        state.last_screenshot = path;
        state.status.screenshots++;
    }
}

extern "C" __declspec(dllexport) const char *NAME = "CameraTools ReShade Bridge";
extern "C" __declspec(dllexport) const char *DESCRIPTION = "Lets CameraTools toggle effects, set uniforms and techniques, read preprocessor definitions, save screenshots and record videos through C exports.";

extern "C" uint32_t BridgeVersion(void)
{
    return BRIDGE_VERSION;
}

extern "C" void BridgeGetStatus(BridgeStatus *status)
{
    std::lock_guard lock(state.mutex);
    *status = state.status;
}

extern "C" void BridgeSetEffects(uint32_t enabled)
{
    std::lock_guard lock(state.mutex);
    state.set_effects = enabled != 0;
}

extern "C" void BridgeSaveScreenshot(void)
{
    std::lock_guard lock(state.mutex);
    state.screenshot_requested = true;
}

extern "C" uint32_t BridgeGetLastScreenshot(char *path, uint32_t size)
{
    if (size == 0)
        return 0;
    std::lock_guard lock(state.mutex);
    if (state.last_screenshot.size() >= size)
    {
        path[0] = '\0';
        return 0;
    }
    state.last_screenshot.copy(path, state.last_screenshot.size());
    path[state.last_screenshot.size()] = '\0';
    return static_cast<uint32_t>(state.last_screenshot.size());
}

extern "C" void BridgeSetFloat(const char *effect, const char *name, const float *values, uint32_t count)
{
    queue_uniform_set<bridge::Floats>(effect, name, values, count);
}

extern "C" void BridgeSetInt(const char *effect, const char *name, const int32_t *values, uint32_t count)
{
    queue_uniform_set<bridge::Ints>(effect, name, values, count);
}

extern "C" void BridgeSetTechnique(const char *effect, const char *technique, uint32_t enabled)
{
    if (effect == nullptr || technique == nullptr)
        return;
    std::lock_guard lock(state.mutex);
    state.tables.technique_sets.insert_or_assign(bridge::Key(effect, technique), enabled != 0);
}

extern "C" uint32_t BridgeGetFloat(const char *effect, const char *name, float *values, uint32_t count)
{
    return read_uniform<bridge::Floats>(bridge::Kind::float_uniform, effect, name, values, count);
}

extern "C" uint32_t BridgeGetInt(const char *effect, const char *name, int32_t *values, uint32_t count)
{
    return read_uniform<bridge::Ints>(bridge::Kind::int_uniform, effect, name, values, count);
}

extern "C" uint32_t BridgeGetTechnique(const char *effect, const char *technique, uint32_t *enabled)
{
    if (effect == nullptr || technique == nullptr || enabled == nullptr)
        return 0;
    std::lock_guard lock(state.mutex);
    const bool *const reading = watch<bool>(bridge::Kind::technique, effect, technique);
    if (reading == nullptr)
        return 0;
    *enabled = *reading;
    return 1;
}

extern "C" uint32_t BridgeGetDefinition(const char *effect, const char *name, char *value, uint32_t size)
{
    if (effect == nullptr || name == nullptr || value == nullptr || size == 0)
        return 0;
    std::lock_guard lock(state.mutex);
    const std::string *const reading = watch<std::string>(bridge::Kind::definition, effect, name);
    if (reading == nullptr)
        return 0;
    const uint32_t length = std::min<uint32_t>(static_cast<uint32_t>(reading->size()), size - 1);
    std::copy_n(reading->begin(), length, value);
    value[length] = '\0';
    return length + 1;
}

extern "C" void BridgeSetOverride(const char *forced_effects, uint32_t solo)
{
    bridge::Override wanted;
    wanted.solo = solo != 0;
    for (const char *line = forced_effects; line != nullptr && *line != '\0';)
    {
        const char *const end = std::strchr(line, '\n');
        const std::string effect = end != nullptr ? std::string(line, end) : std::string(line);
        if (!effect.empty())
            wanted.forced.insert(effect);
        line = end != nullptr ? end + 1 : nullptr;
    }
    std::lock_guard lock(state.mutex);
    state.tables.override_request = std::move(wanted);
}

extern "C" uint32_t BridgeStartVideo(const char *ffmpeg, const char *output, const char *log, uint32_t fps, uint32_t crf, uint64_t frames,
    uint64_t (*presents)(void), uint64_t skip)
{
    if (ffmpeg == nullptr || output == nullptr || log == nullptr || fps == 0 || frames == 0)
        return 0;
    std::lock_guard lock(state.mutex);
    const uint32_t now = state.video.state;
    if (now == BRIDGE_VIDEO_STARTING || now == BRIDGE_VIDEO_RECORDING || now == BRIDGE_VIDEO_FINISHING)
        return 0;
    state.video = {};
    state.video.state = BRIDGE_VIDEO_STARTING;
    state.video_error.clear();
    state.video_stop = false;
    state.video_request = VideoRequest { { ffmpeg, output, fps, std::min<uint32_t>(crf, 51) }, log, frames, presents, skip };
    return 1;
}

extern "C" void BridgeStopVideo(void)
{
    std::lock_guard lock(state.mutex);
    if (state.video_request.has_value())
    {
        state.video_request.reset();
        state.video.state = BRIDGE_VIDEO_IDLE;
        return;
    }
    state.video_stop = true;
}

extern "C" void BridgeGetVideoStatus(BridgeVideoStatus *status)
{
    std::lock_guard lock(state.mutex);
    *status = state.video;
}

extern "C" uint32_t BridgeGetVideoError(char *message, uint32_t size)
{
    std::lock_guard lock(state.mutex);
    uint32_t length = 0;
    copy_out(state.video_error, message, size, length);
    return length;
}

extern "C" void BridgeSetVideoCard(const char *title, const char *left, const char *right, float progress, const char *hint)
{
    std::lock_guard lock(state.mutex);
    state.card = { title != nullptr ? title : "", left != nullptr ? left : "", right != nullptr ? right : "", hint != nullptr ? hint : "", progress };
}

extern "C" void BridgeSavePreset(void)
{
    std::lock_guard lock(state.mutex);
    state.tables.save_preset = true;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    switch (reason)
    {
    case DLL_PROCESS_ATTACH:
        if (!reshade::register_addon(module))
            return FALSE;
        reshade::register_event<reshade::addon_event::init_effect_runtime>(on_init_effect_runtime);
        reshade::register_event<reshade::addon_event::destroy_effect_runtime>(on_destroy_effect_runtime);
        reshade::register_event<reshade::addon_event::reshade_finish_effects>(on_finish_effects);
        reshade::register_event<reshade::addon_event::reshade_present>(on_present);
        reshade::register_event<reshade::addon_event::present>(on_swapchain_present);
        reshade::register_event<reshade::addon_event::reshade_screenshot>(on_screenshot);
        reshade::log::message(reshade::log::level::info, "CameraTools ReShade Bridge registered, bridge version " BRIDGE_STRINGIFY(BRIDGE_VERSION) ".");
        break;
    case DLL_PROCESS_DETACH:
        // A thread cannot be joined under the loader lock.
        if (recording.writer.joinable())
            recording.writer.detach();
        reshade::unregister_addon(module);
        break;
    }
    return TRUE;
}
