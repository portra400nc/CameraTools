using MelonLoader;
using MelonLoader.Utils;
using Enhancements = CameraToolsEnhancements.Enhancements;

namespace CameraTools
{
    // A video render's settings, as Render video starts it: the path's frames to draw and the file ffmpeg writes. Plan is
    // the shutter's, null when it is off.
    internal sealed record VideoShot(string PathLabel, int Fps, int Quality, ScreenSize Size, int Frames, string Output, ShutterPlan? Plan, string ShutterLabel);

    // The Paths tab's Video section. Render video plays the active path frame by frame through the screenshot's sequence
    // (Screenshot.Film), and the ReShade bridge hands each frame after the effects to the ffmpeg.exe beside CameraTools.
    internal static class Video
    {
        private static readonly ScreenSize DefaultSize = new(1280, 800);

        private static MelonPreferences_Entry<int> rate, quality, shutter, smoothness;
        private static MelonPreferences_Entry<string> size;
        // What the last render measured, 0 before the first: real seconds for each megapixel of frame the game drew, with the
        // shutter off and on, since the shutter's frames draw no ReShade effects but the kept ones, and bytes at High for
        // each megapixel of video frame.
        private static MelonPreferences_Entry<float> secondsPerMegapixel, shutterSecondsPerMegapixel, bytesPerMegapixel;
        private static (int Fps, string[] Labels) shutterLabels;

        public static string FfmpegPath => Path.Combine(MelonEnvironment.ModsDirectory, "CameraTools", "ffmpeg.exe");

        public static string LogPath => Path.Combine(MelonEnvironment.UserDataDirectory, "CameraTools", "ffmpeg.log");

        public static int Rate => Math.Clamp(rate.Value, 0, VideoModel.Rates.Length - 1);

        public static int Quality => Math.Clamp(quality.Value, 0, VideoModel.QualityLabels.Length - 1);

        public static ScreenSize Size => ScreenSize.TryParse(size.Value, out var parsed) ? parsed : DefaultSize;

        public static int Shutter => Math.Clamp(shutter.Value, 0, VideoModel.ShutterChoices - 1);

        public static int Smoothness => Math.Clamp(smoothness.Value, 0, VideoModel.Smoothness.Length - 1);

        // The shutter blurs with the Enhancements add-on's accumulator.
        public static bool ShutterAvailable => Enhancements.Connected;

        public static ShutterPlan? Plan => Shutter == 0 ? null
            : new ShutterPlan(VideoModel.Rates[Rate], VideoModel.ShutterSeconds(Shutter, VideoModel.Rates[Rate]), VideoModel.Smoothness[Smoothness]);

        // The 180° rule's label follows the frame rate.
        public static string[] ShutterLabels
        {
            get
            {
                int fps = VideoModel.Rates[Rate];
                if (shutterLabels.Labels == null || shutterLabels.Fps != fps)
                    shutterLabels = (fps, VideoModel.ShutterLabels(fps));
                return shutterLabels.Labels;
            }
        }

        public static string ShutterNote => !ShutterAvailable ? "Needs the Enhancements add-on"
            : Plan is ShutterPlan plan ? VideoModel.ShutterNote(plan, Size.Width, Size.Height)?.Text : null;

        public static bool ShutterWarns => ShutterAvailable && Plan is ShutterPlan plan && VideoModel.ShutterNote(plan, Size.Width, Size.Height)?.Warn == true;

        public static void Load()
        {
            var category = MelonPreferences.CreateCategory("CameraToolsVideo");
            rate = category.CreateEntry("FramesPerSecond", VideoModel.DefaultRate,
                description: "Render video's frame rate: 0 is 24 fps, 1 is 30 fps, 2 is 60 fps.");
            size = category.CreateEntry("Size", $"{DefaultSize.Width}x{DefaultSize.Height}",
                description: "The size a video renders and is saved at, such as 3840x2160. The game resizes to it for the render.");
            quality = category.CreateEntry("Quality", VideoModel.DefaultQuality,
                description: "0 is Standard, 1 is High, 2 is Very high: x264's constant rate factor 23, 18 or 14.");
            shutter = category.CreateEntry("ShutterSpeed", VideoModel.DefaultShutter,
                description: "0 is Off, 1 is the 180° rule (half a frame), then 2 to 18 are 1/250 s to 1 s in half stops.");
            smoothness = category.CreateEntry("Smoothness", VideoModel.DefaultSmoothness,
                description: "With a shutter: 0 to 3 draw 8, 16, 32 or 64 frames for each video frame.");
            secondsPerMegapixel = category.CreateEntry("SecondsPerMegapixel", 0f,
                description: "Measured by the last render without a shutter: real seconds each megapixel of frame took, for the time estimate.");
            shutterSecondsPerMegapixel = category.CreateEntry("ShutterSecondsPerMegapixel", 0f,
                description: "Measured by the last render with a shutter: real seconds each megapixel of frame the game drew took.");
            bytesPerMegapixel = category.CreateEntry("BytesPerMegapixel", 0f,
                description: "Measured by the last render: bytes each megapixel of frame took at High, for the size estimate.");
            MelonPreferences.Save();
        }

        public static void SetRate(int choice) => Save(rate, Math.Clamp(choice, 0, VideoModel.Rates.Length - 1));

        public static void SetQuality(int choice) => Save(quality, Math.Clamp(choice, 0, VideoModel.QualityLabels.Length - 1));

        public static void SetShutter(int choice) => Save(shutter, Math.Clamp(choice, 0, VideoModel.ShutterChoices - 1));

        public static void SetSmoothness(int choice) => Save(smoothness, Math.Clamp(choice, 0, VideoModel.Smoothness.Length - 1));

        public static void SetSize(string text)
        {
            if (!ScreenSize.TryParse(text, out var parsed))
            {
                CameraUi.Toast($"Type a size like 3840x2160, from {ScreenSize.MinWidth}x{ScreenSize.MinHeight} to {ScreenSize.MaxSide}x{ScreenSize.MaxSide}");
                return;
            }
            Save(size, $"{parsed.Width}x{parsed.Height}");
        }

        private static void Save<T>(MelonPreferences_Entry<T> entry, T value)
        {
            entry.Value = value;
            MelonPreferences.Save();
        }

        public static string Estimate => !CameraPaths.CanPlay ? "Add at least 2 nodes"
            : Plan is ShutterPlan plan
                ? VideoModel.Estimate(PathPlayback.VideoLength(CameraPaths.Current), VideoModel.Rates[Rate], Size.Width, Size.Height, Quality,
                    Measured(shutterSecondsPerMegapixel), Measured(bytesPerMegapixel), frames => plan.Drawn(frames))
                : VideoModel.Estimate(PathPlayback.VideoLength(CameraPaths.Current), VideoModel.Rates[Rate], Size.Width, Size.Height, Quality,
                    Measured(secondsPerMegapixel), Measured(bytesPerMegapixel));

        private static float? Measured(MelonPreferences_Entry<float> entry) => entry.Value > 0f ? entry.Value : null;

        public static void Render()
        {
            if (!CameraPaths.FreecamOn())
                return;
            if (!CameraPaths.CanPlay)
            {
                CameraUi.Toast(CameraPaths.HasPath ? $"{CameraPaths.CurrentLabel} needs at least 2 nodes" : "Add 2 nodes to render a path");
                return;
            }
            if (!ReShade.Connected)
            {
                CameraUi.Toast(ReShade.Missing ?? "ReShade is not loaded");
                return;
            }
            if (!File.Exists(FfmpegPath))
            {
                CameraUi.Toast("ffmpeg.exe is missing from Mods/CameraTools");
                return;
            }
            if (Plan != null && !ShutterAvailable)
            {
                CameraUi.Toast("Shutter speed needs the Enhancements add-on");
                return;
            }
            int fps = VideoModel.Rates[Rate];
            string label = CameraPaths.CurrentLabel;
            string output = Path.Combine(ReShade.ScreenshotFolder ?? Path.Combine(MelonEnvironment.UserDataDirectory, "CameraTools"), "Videos",
                VideoModel.FileName(label, DateTime.Now));
            Screenshot.Film(new VideoShot(label, fps, Quality, Size, VideoModel.Frames(PathPlayback.VideoLength(CameraPaths.Current), fps), output, Plan,
                VideoModel.ShutterLabel(Shutter, fps).Replace("180° · ", "")));
        }

        // A render's measurements, for the next estimate: frames of the size drawn in seconds into a file of bytes.
        public static void Learn(VideoShot shot, ulong frames, float seconds, long bytes)
        {
            float megapixels = VideoModel.Megapixels(shot.Size.Width, shot.Size.Height) * frames;
            if (megapixels <= 0f || seconds <= 0f)
                return;
            if (shot.Plan is ShutterPlan plan)
                shutterSecondsPerMegapixel.Value = seconds / (VideoModel.Megapixels(shot.Size.Width, shot.Size.Height) * plan.Drawn((int)frames));
            else
                secondsPerMegapixel.Value = seconds / megapixels;
            if (bytes > 0)
                bytesPerMegapixel.Value = bytes / megapixels / VideoModel.SizeRatio[shot.Quality];
            MelonPreferences.Save();
        }
    }
}
