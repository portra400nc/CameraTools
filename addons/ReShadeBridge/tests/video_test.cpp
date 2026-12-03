#include "bridge_video.h"
#include <cstdio>
#include <cstring>
#include <thread>

int failures = 0;
void check(const char *name, bool ok) { std::printf("%s %s\n", ok ? "PASS" : "FAIL", name); if (!ok) failures++; }

int main()
{
    check("R8G8B8A8 is rgba", std::strcmp(bridge::ffmpeg_pixel_format(28), "rgba") == 0);
    check("B8G8R8A8 sRGB is bgra", std::strcmp(bridge::ffmpeg_pixel_format(91), "bgra") == 0);
    check("R10G10B10A2 is x2bgr10le", std::strcmp(bridge::ffmpeg_pixel_format(24), "x2bgr10le") == 0);
    check("R16G16B16A16 float is refused", bridge::ffmpeg_pixel_format(10) == nullptr);

    check("plain path is quoted", bridge::quote_argument("C:\\a b\\ffmpeg.exe") == "\"C:\\a b\\ffmpeg.exe\"");
    check("trailing backslash is doubled", bridge::quote_argument("C:\\out\\") == "\"C:\\out\\\\\"");
    check("quote is escaped", bridge::quote_argument("a\"b") == "\"a\\\"b\"");

    bridge::VideoSettings settings { "C:\\ffmpeg.exe", "C:\\Videos\\Path 1.mp4", 24, 14 };
    check("command line", bridge::ffmpeg_command(settings, 2560, 1600, "bgra") ==
        "\"C:\\ffmpeg.exe\" -hide_banner -nostats -loglevel warning -y -f rawvideo -pix_fmt bgra -s 2560x1600 -framerate 24"
        " -color_primaries bt709 -color_trc bt709 -colorspace rgb -i pipe:0"
        " -vf crop=trunc(iw/2)*2:trunc(ih/2)*2,scale=out_color_matrix=bt709:out_range=tv,format=yuv420p"
        " -c:v libx264 -preset medium -crf 14 -color_primaries bt709 -color_trc bt709 -colorspace bt709 -movflags +faststart"
        " \"C:\\Videos\\Path 1.mp4\"");

    {
        bridge::FramePipe pipe(2);
        std::vector<uint8_t> written;
        std::thread writer([&] {
            std::vector<uint8_t> frame;
            while (pipe.take(frame))
            {
                written.push_back(frame[0]);
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                pipe.release(std::move(frame));
            }
        });
        for (uint8_t i = 0; i < 20; i++)
        {
            auto frame = pipe.acquire(16);
            frame[0] = i;
            pipe.submit(std::move(frame));
        }
        pipe.close();
        writer.join();
        bool in_order = written.size() == 20;
        for (size_t i = 0; in_order && i < written.size(); i++)
            in_order = written[i] == i;
        check("every frame reaches a slow writer in order", in_order);
    }
    {
        bridge::FramePipe pipe(1);
        pipe.submit(pipe.acquire(4));
        std::thread writer([&] { std::vector<uint8_t> frame; pipe.take(frame); pipe.abort(); });
        writer.join();
        check("acquire returns empty after the writer aborts", pipe.acquire(4).empty());
    }
    return failures == 0 ? 0 : 1;
}
