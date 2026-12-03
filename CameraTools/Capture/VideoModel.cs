namespace CameraTools
{
    // What a video render needs to know before and after it runs, with nothing of Unity or the game.
    internal static class VideoModel
    {
        public static readonly int[] Rates = { 24, 30, 60 };
        public static readonly string[] RateLabels = { "24 fps", "30 fps", "60 fps" };
        public const int DefaultRate = 2;

        public static readonly string[] QualityLabels = { "Standard", "High", "Very high" };
        // x264's constant rate factor for each.
        public static readonly int[] Crf = { 23, 18, 14 };
        // How much bigger each makes a file than High, from x264's rule of thumb: 6 less doubles the size.
        public static readonly float[] SizeRatio = { 0.56f, 1f, 1.59f };
        public const int DefaultQuality = 1;

        // Shutter speed's choices after Off and the 180° rule: a camera's half stops from 1/250 s to 1 s.
        public static readonly float[] Shutters =
            { 1f / 250, 1f / 180, 1f / 125, 1f / 90, 1f / 60, 1f / 45, 1f / 30, 1f / 20, 1f / 15, 1f / 10, 1f / 8, 1f / 6, 1f / 4, 1f / 3, 1f / 2, 0.7f, 1f };
        public const int ShutterChoices = 2 + 17;
        public const int DefaultShutter = 0;

        public static readonly int[] Smoothness = { 8, 16, 32, 64 };
        public static readonly string[] SmoothnessLabels = Smoothness.Select(samples => $"{samples}/frame").ToArray();
        public const int DefaultSmoothness = 1;

        // Past this, the trails' frames need more graphics memory than the Deck can spare beside the game.
        public const long TrailsBudget = 2L << 30;

        // The shutter's time for a choice: none for Off, half a frame for the 180° rule, else the half stop.
        public static float ShutterSeconds(int choice, int fps) => choice <= 0 ? 0f : choice == 1 ? 1f / (2 * fps) : Shutters[Math.Min(choice - 2, Shutters.Length - 1)];

        public static string ShutterLabel(int choice, int fps) => choice <= 0 ? "Off" : choice == 1 ? $"180° · {Speed(1f / (2 * fps))}" : Speed(ShutterSeconds(choice, fps));

        public static string[] ShutterLabels(int fps) => Enumerable.Range(0, ShutterChoices).Select(choice => ShutterLabel(choice, fps)).ToArray();

        private static string Speed(float seconds) => seconds < 0.6f ? $"1/{MathF.Round(1f / seconds):0} s" : $"{seconds:0.#} s";

        // Every frame from the path's start to its end, both included.
        public static int Frames(float seconds, int fps) => Math.Max(1, (int)MathF.Round(seconds * fps)) + 1;

        public static float Megapixels(int width, int height) => width * (float)height / 1_000_000f;

        public static string Duration(float seconds) => seconds < 90f ? $"about {Math.Max(10, (int)MathF.Round(seconds / 10f) * 10)} s"
            : $"about {(int)MathF.Round(seconds / 60f)} min";

        public static string Left(float seconds) => seconds < 60f ? $"{Math.Max(1, (int)MathF.Ceiling(seconds))} s left"
            : $"{(int)(seconds / 60f)} min {(int)(seconds % 60f)} s left";

        public static string Megabytes(double bytes) => bytes < 10e6 ? $"{bytes / 1e6:0.0} MB" : $"{bytes / 1e6:0} MB";

        // The Render row's line: how long the video is and its frames, then the time it takes here and its size, from the
        // last render's seconds for each megapixel of frame the game drew and bytes for each megapixel of video frame at
        // High. Before the first render there are none. drawn is the frames the game draws for the video's frames.
        public static string Estimate(float seconds, int fps, int width, int height, int quality, float? secondsPerMegapixel, float? bytesPerMegapixel,
            Func<int, long> drawn = null)
        {
            int frames = Frames(seconds, fps);
            float megapixels = Megapixels(width, height);
            string line = $"{seconds:0.0} s · {frames:N0} frames";
            if (secondsPerMegapixel is float time)
                line += $" · {Duration(megapixels * (drawn?.Invoke(frames) ?? frames) * time)}";
            if (bytesPerMegapixel is float bytes)
                line += $" · about {Megabytes(megapixels * frames * bytes * SizeRatio[quality])}";
            return line;
        }

        // The Shutter speed row's line, or null: a shutter past a frame leaves trails, and warns past the memory they can have.
        public static (string Text, bool Warn)? ShutterNote(ShutterPlan plan, int width, int height)
        {
            if (!plan.Trails)
                return null;
            long bytes = plan.TrailsBytes(width, height);
            return bytes > TrailsBudget
                ? ($"Trails of {Speed(plan.Seconds)} need {bytes / (double)(1L << 30):0.0} GB at this size, lower the resolution or the shutter", true)
                : ("Longer than a frame, so motion leaves trails", false);
        }

        // The file's name, from the path's name and when the render started, without the characters Windows refuses.
        public static string FileName(string path, DateTime started)
        {
            var name = new string(path.Select(c => "<>:\"/\\|?*".IndexOf(c) >= 0 || c < ' ' ? '-' : c).ToArray()).Trim();
            return $"{(name.Length > 0 ? name : "Path")} {started:yyyy-MM-dd HH-mm-ss}.mp4";
        }
    }

    // A shutter render's frames. The game draws Samples frames for each video frame, evenly over its shutter time, and the
    // last of them presents the sum's average, which the video keeps. A shutter longer than a frame leaves trails: each
    // video frame's samples then cover the whole frame, and the Enhancements add-on averages the last Window of them,
    // after PreRoll video frames drawn before the path's start so the first frame has its whole trail.
    internal readonly record struct ShutterPlan(int Fps, float Seconds, int Samples)
    {
        // Video frames each kept frame averages.
        public double Window => (double)Seconds * Fps;

        public bool Trails => Window > 1.0 + 1e-6;

        public int PreRoll => Trails ? (int)Math.Ceiling(Window - 1e-6) - 1 : 0;

        // The game seconds one video frame's samples cover.
        private double Span => Trails ? 1.0 / Fps : Seconds;

        // captureFramerate between one sample and the next.
        public int SampleRate => (int)Math.Clamp(Math.Round(Samples / Span), 1, 1_000_000);

        // Drawn frame j's video frame, from -PreRoll, whether it presents it, and its time from video frame 0's start.
        public long VideoFrame(long j) => Math.DivRem(j, Samples, out _) - PreRoll;

        public bool Presents(long j) => j % Samples == Samples - 1;

        public double Time(long j) => VideoFrame(j) / (double)Fps + (j % Samples + 0.5) * Span / Samples;

        // Frames the game draws for a video of frames frames.
        public long Drawn(int frames) => (frames + (long)PreRoll) * Samples;

        // The add-on's ring of R11G11B10 video frames and its RGBA32F window sum.
        public long TrailsBytes(int width, int height) => Trails ? ((long)Math.Floor(Window) + 1) * width * height * 4 + (long)width * height * 16 : 0;

        // captureFramerate for the frame after j, the game having reached game seconds since video frame 0's start: as
        // close to the next frame's time as whole frame rates come, each frame's rounding made up by the next.
        public int NextRate(long j, double game) => (int)Math.Clamp(Math.Round(1.0 / Math.Max(Time(j + 1) - game, 1e-6)), 1, 1_000_000);
    }
}
