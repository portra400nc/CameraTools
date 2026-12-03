using CameraTools;

internal static class VideoTests
{
    public static void Run(Action<string, bool> check)
    {
        // Render video's settings and estimate (CameraTools/Capture/VideoModel.cs).
        check("the frame rates are 24, 30 and 60 fps, 60 by default",
            VideoModel.RateLabels.SequenceEqual(new[] { "24 fps", "30 fps", "60 fps" }) && VideoModel.Rates[VideoModel.DefaultRate] == 60);
        check("a video has a frame for its start and one for every step to its end",
            VideoModel.Frames(12f, 60) == 721 && VideoModel.Frames(2.5f, 24) == 61 && VideoModel.Frames(0f, 30) == 2);
        check("before the first render the estimate names the length and the frames alone",
            VideoModel.Estimate(12f, 60, 1280, 800, 1, null, null) == "12.0 s · 721 frames");
        check("after one it adds the time and the size from what it measured",
            VideoModel.Estimate(12f, 60, 1280, 800, 1, 0.1f, 30_000f) == "12.0 s · 721 frames · about 70 s · about 22 MB");
        check("Very high writes bigger files than High and Standard smaller",
            VideoModel.Estimate(12f, 60, 1280, 800, 2, null, 30_000f) == "12.0 s · 721 frames · about 35 MB"
            && VideoModel.Estimate(12f, 60, 1280, 800, 0, null, 30_000f) == "12.0 s · 721 frames · about 12 MB");
        check("long renders read in minutes", VideoModel.Estimate(30f, 60, 3840, 2160, 1, 0.1f, null) == "30.0 s · 1,801 frames · about 25 min");
        check("time left reads in seconds under a minute, then minutes and seconds",
            VideoModel.Left(0.2f) == "1 s left" && VideoModel.Left(40.2f) == "41 s left" && VideoModel.Left(70f) == "1 min 10 s left");
        check("the file is named after the path and the start, without characters Windows refuses",
            VideoModel.FileName("Sunset pan", new DateTime(2026, 12, 3, 14, 22, 5)) == "Sunset pan 2026-12-03 14-22-05.mp4"
            && VideoModel.FileName("a/b:c?", new DateTime(2026, 12, 3, 14, 22, 5)) == "a-b-c- 2026-12-03 14-22-05.mp4"
            && VideoModel.FileName("  ", new DateTime(2026, 12, 3, 14, 22, 5)) == "Path 2026-12-03 14-22-05.mp4");
    }
}
