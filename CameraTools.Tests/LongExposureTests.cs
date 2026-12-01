using CameraTools;

internal static class LongExposureTests
{
    public static void Run(Action<string, bool> check)
    {
        // The long exposure.
        check("the shutters run 1/250 s to 1/8 s in half stops, then to 120 s in full stops",
            Exposure.ShutterLabels.SequenceEqual(new[] { "1/250 s", "1/180 s", "1/125 s", "1/90 s", "1/60 s", "1/45 s", "1/30 s", "1/20 s", "1/15 s", "1/10 s",
                "1/8 s", "1/4 s", "1/2 s", "1 s", "2 s", "4 s", "8 s", "15 s", "30 s", "60 s", "120 s" }));
        check("a saved shutter time rounds to the nearest stop: 7 s to 8 s, 0.1 s to 1/10 s, 0.004 s to 1/250 s, 0.0001 s to 1/250 s, 500 s to 120 s",
            Exposure.ShutterLabels[Exposure.NearestShutter(7f)] == "8 s" && Exposure.ShutterLabels[Exposure.NearestShutter(0.1f)] == "1/10 s"
            && Exposure.ShutterLabels[Exposure.NearestShutter(0.004f)] == "1/250 s" && Exposure.NearestShutter(0.0001f) == 0
            && Exposure.ShutterLabels[Exposure.NearestShutter(500f)] == "120 s");
        // The long exposure's frames and estimate (CameraTools/Capture/LongExposureModel.cs).
        check("the frames are the shutter time times the smoothness, rounded half up, at least 1",
            LongExposurePlan.Frames(4f, 240) == 960 && LongExposurePlan.Frames(0.125f, 60) == 8 && LongExposurePlan.Frames(120f, 480) == 57600
            && LongExposurePlan.Frames(0f, 240) == 1);
        check("the smoothness labels read per second, and a saved value picks the nearest choice",
            LongExposurePlan.SmoothnessLabels.SequenceEqual(new[] { "60 / s", "120 / s", "240 / s", "480 / s" })
            && LongExposurePlan.NearestSmoothness(240) == 2 && LongExposurePlan.NearestSmoothness(1000) == 3 && LongExposurePlan.NearestSmoothness(0) == 0);
        check("the estimate names the frames and the time from the last speed, in seconds under 90 s and in minutes from then",
            LongExposurePlan.Estimate(960, 6.4) == ("960 frames · about 3 min", false) && LongExposurePlan.Estimate(240, 6.4) == ("240 frames · about 38 s", false)
            && LongExposurePlan.Estimate(570, 6.4) == ("570 frames · about 89 s", false) && LongExposurePlan.Estimate(576, 6.4) == ("576 frames · about 2 min", false));
        check("before the first long exposure it shows the frames alone, with thousands separators",
            LongExposurePlan.Estimate(1920, 0) == ("1,920 frames", false) && LongExposurePlan.Estimate(57600, double.NaN) == ("57,600 frames", false));
        check("past ten minutes the estimate warns", LongExposurePlan.Estimate(3841, 6.4) == ("3,841 frames · about 10 min", true)
            && LongExposurePlan.Estimate(3840, 6.4) == ("3,840 frames · about 10 min", false));
    }
}
