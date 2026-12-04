using UnityEngine;

namespace CameraTools
{
    // The real-time clock of everything in CameraTools that moves on its own: camera paths and their shake, replays,
    // the time-lapse, the sky and weather blends. It is Unity's unscaled time, except while a video renders: then every
    // frame stands for the time the video gives it, however long it took to draw, so they move in the video as they would
    // live. The video sets each frame's time a frame ahead, as it sets Unity's captureFramerate for that frame.
    internal static class RealClock
    {
        // Set while a video renders: the unscaled time it started at, the seconds since, this frame's and the next's.
        private static (float Start, double Elapsed, double Step, double Next)? video;

        public static float Now => video is var (start, elapsed, _, _) ? start + (float)elapsed : Time.unscaledTime;

        public static float Delta => video is var (_, _, step, _) ? (float)step : Time.unscaledDeltaTime;

        // The time this frame stands for while a video renders, else 0.
        public static float VideoDelta => video is var (_, _, step, _) ? (float)step : 0f;

        // From the next frame on, each frame stands for next seconds until SetNext changes it.
        public static void BeginVideo(double next) => video = (Time.unscaledTime, 0, Time.unscaledDeltaTime, next);

        public static void SetNext(double next)
        {
            if (video is var (start, elapsed, step, _))
                video = (start, elapsed, step, next);
        }

        // Once a frame, before anything reads the clock.
        public static void Step()
        {
            if (video is var (start, elapsed, _, next))
                video = (start, elapsed + next, next, next);
        }

        public static void EndVideo() => video = null;
    }
}
