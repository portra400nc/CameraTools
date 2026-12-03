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

        // Shutter speed.
        var at60 = VideoModel.ShutterLabels(60);
        check("the shutter is Off, then the 180° rule, then 1/250 s to 1 s in half stops",
            at60.Length == 19 && at60[0] == "Off" && at60[1] == "180° · 1/120 s" && at60[2] == "1/250 s" && at60[3] == "1/180 s"
            && at60[16] == "1/2 s" && at60[17] == "0.7 s" && at60[18] == "1 s" && VideoModel.DefaultShutter == 0);
        check("the 180° rule is half a frame at each frame rate",
            VideoModel.ShutterLabels(24)[1] == "180° · 1/48 s" && VideoModel.ShutterLabels(30)[1] == "180° · 1/60 s"
            && VideoModel.ShutterSeconds(1, 24) == 1f / 48 && VideoModel.ShutterSeconds(0, 60) == 0f);
        check("smoothness draws 8 to 64 frames a video frame, 16 by default",
            VideoModel.SmoothnessLabels.SequenceEqual(new[] { "8/frame", "16/frame", "32/frame", "64/frame" })
            && VideoModel.Smoothness[VideoModel.DefaultSmoothness] == 16);

        var rule = new ShutterPlan(60, 1f / 120, 16);
        check("the 180° rule at 60 fps spreads 16 samples over the first half of each frame and presents on the last",
            !rule.Trails && rule.PreRoll == 0 && Near(rule.Time(0), 0.5 / 1920) && Near(rule.Time(15), 15.5 / 1920)
            && rule.Presents(15) && !rule.Presents(14) && rule.VideoFrame(16) == 1 && Near(rule.Time(16), 1.0 / 60 + 0.5 / 1920)
            && rule.SampleRate == 1920 && rule.Drawn(721) == 721 * 16);
        check("the game reaches every sample's time through whole frame rates, 1/1920 s apart and the rest of the frame in one step",
            Steps(rule, 16 * 10) is var (worst, rates) && worst < 1e-5 && rates.Contains(1920) && rates.Contains(113));
        var trails = new ShutterPlan(60, 1f, 8);
        check("a 1 s shutter at 60 fps covers each frame whole, averages 60 of them and draws 59 before the path",
            trails.Trails && trails.Window == 60 && trails.PreRoll == 59 && trails.VideoFrame(0) == -59 && Near(trails.Time(0), -59.0 / 60 + 0.5 / 480)
            && trails.SampleRate == 480 && trails.Drawn(601) == 660 * 8);
        var odd = new ShutterPlan(60, 1f / 45, 16);
        check("1/45 s at 60 fps averages a frame and a third, one frame drawn before the path",
            odd.Trails && Math.Abs(odd.Window - 4.0 / 3) < 1e-6 && odd.PreRoll == 1);
        check("a shutter of a frame or less leaves no trails", !new ShutterPlan(60, 1f / 60, 16).Trails && !new ShutterPlan(24, 1f / 45, 16).Trails);
        check("trails warn past the graphics memory the Deck can spare",
            VideoModel.ShutterNote(trails, 1280, 800) == ("Longer than a frame, so motion leaves trails", false)
            && VideoModel.ShutterNote(trails, 3840, 2160) == ("Trails of 1 s need 2.0 GB at this size, lower the resolution or the shutter", true)
            && VideoModel.ShutterNote(rule, 3840, 2160) == null);
        check("a shutter's estimate counts the frames the game draws",
            VideoModel.Estimate(12f, 60, 1280, 800, 1, 0.01f, null, frames => rule.Drawn(frames)) == "12.0 s · 721 frames · about 2 min");
    }

    private static bool Near(double a, double b) => Math.Abs(a - b) < 1e-9;

    // Steps the game through a plan's first frames as Screenshot does: the worst gap between where the game is and where
    // each frame should be, and the frame rates it used.
    private static (double Worst, HashSet<int> Rates) Steps(ShutterPlan plan, int frames)
    {
        double game = plan.Time(0), worst = 0;
        var rates = new HashSet<int>();
        for (long j = 0; j < frames; j++)
        {
            worst = Math.Max(worst, Math.Abs(game - plan.Time(j)));
            int rate = plan.NextRate(j, game);
            rates.Add(rate);
            game += 1.0 / rate;
        }
        return (worst, rates);
    }
}
