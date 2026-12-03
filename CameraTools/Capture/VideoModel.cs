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

        // Every frame from the path's start to its end, both included.
        public static int Frames(float seconds, int fps) => Math.Max(1, (int)MathF.Round(seconds * fps)) + 1;

        public static float Megapixels(int width, int height) => width * (float)height / 1_000_000f;

        public static string Duration(float seconds) => seconds < 90f ? $"about {Math.Max(10, (int)MathF.Round(seconds / 10f) * 10)} s"
            : $"about {(int)MathF.Round(seconds / 60f)} min";

        public static string Left(float seconds) => seconds < 60f ? $"{Math.Max(1, (int)MathF.Ceiling(seconds))} s left"
            : $"{(int)(seconds / 60f)} min {(int)(seconds % 60f)} s left";

        public static string Megabytes(double bytes) => bytes < 10e6 ? $"{bytes / 1e6:0.0} MB" : $"{bytes / 1e6:0} MB";

        // The Render row's line: how long the video is and its frames, then the time it takes here and its size, from the
        // last render's seconds and bytes for each megapixel of frame at High. Before the first render there are none.
        public static string Estimate(float seconds, int fps, int width, int height, int quality, float? secondsPerMegapixel, float? bytesPerMegapixel)
        {
            int frames = Frames(seconds, fps);
            float megapixels = Megapixels(width, height) * frames;
            string line = $"{seconds:0.0} s · {frames:N0} frames";
            if (secondsPerMegapixel is float time)
                line += $" · {Duration(megapixels * time)}";
            if (bytesPerMegapixel is float bytes)
                line += $" · about {Megabytes(megapixels * bytes * SizeRatio[quality])}";
            return line;
        }

        // The file's name, from the path's name and when the render started, without the characters Windows refuses.
        public static string FileName(string path, DateTime started)
        {
            var name = new string(path.Select(c => "<>:\"/\\|?*".IndexOf(c) >= 0 || c < ' ' ? '-' : c).ToArray()).Trim();
            return $"{(name.Length > 0 ? name : "Path")} {started:yyyy-MM-dd HH-mm-ss}.mp4";
        }
    }
}
