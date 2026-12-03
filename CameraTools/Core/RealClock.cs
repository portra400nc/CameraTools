using UnityEngine;

namespace CameraTools
{
    // The real-time clock of everything in CameraTools that moves on its own: camera paths and their shake, replays,
    // the time-lapse, the sky and weather blends. It is Unity's unscaled time, except while a video renders: then every
    // frame is exactly one frame of the video, however long it took to draw, so they move in the video as they would live.
    internal static class RealClock
    {
        // Set while a video renders: its frame rate, the unscaled time it started at and the frames stepped since.
        private static (int Fps, float Start, int Frames)? video;

        public static float Now => video is var (fps, start, frames) ? start + frames / (float)fps : Time.unscaledTime;

        public static float Delta => video is var (fps, _, _) ? 1f / fps : Time.unscaledDeltaTime;

        public static void BeginVideo(int fps) => video = (fps, Time.unscaledTime, 0);

        // Once a frame, before anything reads the clock.
        public static void Step()
        {
            if (video is var (fps, start, frames))
                video = (fps, start, frames + 1);
        }

        public static void EndVideo() => video = null;
    }
}
