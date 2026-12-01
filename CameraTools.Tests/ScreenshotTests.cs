using CameraTools;
using CameraToolsEnhancements;

internal static class ScreenshotTests
{
    public static void Run(Action<string, bool> check)
    {
        // The screenshot's DNG (CameraTools/Capture/ScreenshotModel.cs).
        check("the DNG's states and failures count as enhancements.h's", (uint)EnhancementsDngState.Ready == 2 && (uint)EnhancementsDngState.Failed == 5
            && (uint)EnhancementsDngFailure.Write == 4 && (uint)EnhancementsDngFailure.Dropped == 5);
        check("a plain shot with the switch on and the add-on connected gets a DNG, supersampled or not",
            ShotKinds.Of(false, false, false, true, true) == new ShotKinds(false, false, true) && ShotKinds.Of(false, false, true, true, true) == new ShotKinds(false, true, true));
        check("a traced shot gets one and supersampling, and a shot without the add-on or with the switch off gets none",
            ShotKinds.Of(false, true, true, true, true) == new ShotKinds(true, true, true) && ShotKinds.Of(false, true, false, false, true) == new ShotKinds(true, false, false)
            && !ShotKinds.Of(false, false, true, true, false).Dng
            && !ShotKinds.Of(false, false, false, false, true).Dng);
        check("a long exposure is neither traced nor supersampled, and gets a DNG with the switch on and the add-on connected",
            ShotKinds.Of(true, true, true, true, true) == new ShotKinds(false, false, true)
            && ShotKinds.Of(true, false, false, false, true) == new ShotKinds(false, false, false)
            && ShotKinds.Of(true, false, true, true, false) == new ShotKinds(false, false, false));
        check("the DNG goes beside the PNG with its name", ScreenshotDng.PathFor(@"C:\ReShade\Screenshots\GenshinImpact 2026-10-28 21-14-05.png")
            == @"C:\ReShade\Screenshots\GenshinImpact 2026-10-28 21-14-05.dng");
        check("the toast names the PNG and the DNG, then the shot's kind",
            ScreenshotDng.Saved("GenshinImpact 2026-10-28 21-14-05.png", true, " · supersampled") == "Saved GenshinImpact 2026-10-28 21-14-05.png and .dng · supersampled"
            && ScreenshotDng.Saved("a.png", false, "") == "Saved a.png"
            && ScreenshotDng.SavedWithout("a.png", ScreenshotDng.Why(EnhancementsDngFailure.Write), "") == "Saved a.png, but no DNG: its file could not be written");
        check("a ready DNG is written once: a status still reading Ready after the write was asked for is a present behind",
            ScreenshotDng.Next(4, false, 4, EnhancementsDngState.Ready) == DngStep.Write && ScreenshotDng.Next(4, true, 4, EnhancementsDngState.Ready) == DngStep.Wait);
        check("it waits while developing or writing, and on a status of another id, ready or written",
            ScreenshotDng.Next(4, false, 4, EnhancementsDngState.Developing) == DngStep.Wait && ScreenshotDng.Next(4, true, 4, EnhancementsDngState.Writing) == DngStep.Wait
            && ScreenshotDng.Next(4, false, 3, EnhancementsDngState.Ready) == DngStep.Wait && ScreenshotDng.Next(4, true, 3, EnhancementsDngState.Written) == DngStep.Wait);
        check("its own id written ends the shot, and failed ends it without the DNG",
            ScreenshotDng.Next(4, true, 4, EnhancementsDngState.Written) == DngStep.Written && ScreenshotDng.Next(4, false, 4, EnhancementsDngState.Failed) == DngStep.Failed);
    }
}
