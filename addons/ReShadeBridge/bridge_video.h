// The parts of the bridge's video capture that need no Windows or ReShade: ffmpeg's command line for a back buffer, and
// the frames passed from the render thread to the thread that writes them to ffmpeg. They compile off Windows, for the
// tests.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace bridge
{
    // ffmpeg's name for the pixels of a back buffer in this DXGI format, copied as they are, or nullptr for a format it
    // cannot take. All of them are 4 bytes a pixel.
    inline const char *ffmpeg_pixel_format(uint32_t dxgi_format)
    {
        switch (dxgi_format)
        {
        case 28: // R8G8B8A8_UNORM
        case 29: // R8G8B8A8_UNORM_SRGB
            return "rgba";
        case 87: // B8G8R8A8_UNORM
        case 91: // B8G8R8A8_UNORM_SRGB
            return "bgra";
        case 88: // B8G8R8X8_UNORM
        case 93: // B8G8R8X8_UNORM_SRGB
            return "bgr0";
        case 24: // R10G10B10A2_UNORM, red in the low bits
            return "x2bgr10le";
        default:
            return nullptr;
        }
    }

    // One argument as CreateProcess's command line parsing reads it back: quoted, with the backslashes before a quote
    // doubled.
    inline std::string quote_argument(const std::string &argument)
    {
        std::string quoted = "\"";
        size_t backslashes = 0;
        for (const char c : argument)
        {
            if (c == '\\')
            {
                backslashes++;
                continue;
            }
            quoted.append(c == '"' ? backslashes * 2 + 1 : backslashes, '\\');
            backslashes = 0;
            quoted += c;
        }
        quoted.append(backslashes * 2, '\\');
        return quoted + "\"";
    }

    struct VideoSettings
    {
        std::string ffmpeg;
        std::string output;
        uint32_t fps = 60;
        // x264's constant rate factor: lower keeps more detail in a bigger file.
        uint32_t crf = 18;
    };

    // Raw frames on standard input, H.264 4:2:0 in BT.709 out. The input is tagged with BT.709's primaries and transfer,
    // which the game's sRGB shares closely enough for video, so the file is tagged with them too and nothing converts
    // them. 4:2:0 needs an even size, so an odd one loses its last column or row.
    inline std::string ffmpeg_command(const VideoSettings &settings, uint32_t width, uint32_t height, const char *pixel_format)
    {
        return quote_argument(settings.ffmpeg) + " -hide_banner -nostats -loglevel warning -y"
            + " -f rawvideo -pix_fmt " + pixel_format + " -s " + std::to_string(width) + "x" + std::to_string(height)
            + " -framerate " + std::to_string(settings.fps) + " -color_primaries bt709 -color_trc bt709 -colorspace rgb -i pipe:0"
            + " -vf crop=trunc(iw/2)*2:trunc(ih/2)*2,scale=out_color_matrix=bt709:out_range=tv,format=yuv420p"
            + " -c:v libx264 -preset medium -crf " + std::to_string(settings.crf)
            + " -color_primaries bt709 -color_trc bt709 -colorspace bt709 -movflags +faststart "
            + quote_argument(settings.output);
    }

    // A fixed set of frame buffers that go round between the render thread and the writer. The render thread blocks in
    // acquire while every buffer waits for the writer, so a slow encoder slows the game instead of dropping frames.
    class FramePipe
    {
    public:
        explicit FramePipe(size_t buffers) : spare(buffers) {}

        // An empty buffer to fill, or an empty vector once the pipe is closed or aborted.
        std::vector<uint8_t> acquire(size_t size)
        {
            std::unique_lock lock(mutex);
            changed.wait(lock, [&] { return closed || !free.empty() || spare > 0; });
            if (closed)
                return {};
            std::vector<uint8_t> buffer;
            if (!free.empty())
            {
                buffer = std::move(free.front());
                free.pop_front();
            }
            else
                spare--;
            buffer.resize(size);
            return buffer;
        }

        void submit(std::vector<uint8_t> frame)
        {
            std::lock_guard lock(mutex);
            if (!aborted)
                ready.push_back(std::move(frame));
            changed.notify_all();
        }

        // The next frame to write, waiting for one. False once the pipe is closed and every frame was taken, or aborted.
        bool take(std::vector<uint8_t> &frame)
        {
            std::unique_lock lock(mutex);
            changed.wait(lock, [&] { return aborted || closed || !ready.empty(); });
            if (aborted || ready.empty())
                return false;
            frame = std::move(ready.front());
            ready.pop_front();
            return true;
        }

        void release(std::vector<uint8_t> frame)
        {
            std::lock_guard lock(mutex);
            free.push_back(std::move(frame));
            changed.notify_all();
        }

        // No more frames come: the writer takes what is queued, then take returns false.
        void close()
        {
            std::lock_guard lock(mutex);
            closed = true;
            changed.notify_all();
        }

        // The writer cannot go on: queued frames are dropped and acquire returns at once.
        void abort()
        {
            std::lock_guard lock(mutex);
            closed = aborted = true;
            ready.clear();
            changed.notify_all();
        }

    private:
        std::mutex mutex;
        std::condition_variable changed;
        std::deque<std::vector<uint8_t>> free, ready;
        size_t spare;
        bool closed = false, aborted = false;
    };
}
