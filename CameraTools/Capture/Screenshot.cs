using MelonLoader;
using MelonLoader.Utils;
using UnityEngine;
using static CameraTools.CameraTools;

namespace CameraTools
{
    // What the screenshot button changes, as it was when the button was pressed. Traced: the Enhancements add-on's path
    // tracer lights this shot, and EnhancementsShot holds what that changes. Long, when set, makes the shot a long exposure.
    // Supersampled: the add-on averages Supersampling's samples into the shot. Dng: the add-on develops a DNG of the frame
    // the PNG captures. Video, when set, makes the shot a video of the active camera path.
    internal sealed record ShotBefore(bool PanelOpen, bool UiHidden, GraphicsState Graphics, ScreenSize Window, bool Traced, LongShot Long,
        bool Supersampled, bool Dng, VideoShot Video = null);

    // A long exposure's settings, with the game frames it adds for each second of shutter time.
    internal sealed record LongShot(Exposure Exposure, int FramesPerSecond);

    internal abstract record ShotState
    {
        public sealed record Idle : ShotState;

        // Resized: the button asked for another window size, which may not have arrived yet. Started is when the button
        // changed the settings.
        public abstract record Busy(ShotBefore Before, bool Resized, float Started) : ShotState;

        // Shown is the number last shown in the countdown, 0 before the first.
        public sealed record Countdown(ShotBefore Before, bool Resized, float Started, float Until, int Shown) : Busy(Before, Resized, Started);

        // Since is when this wait began. Dirty is the bridge's present count when CameraTools last had something on screen.
        public sealed record Settling(ShotBefore Before, bool Resized, float Started, float Since, ulong Dirty) : Busy(Before, Resized, Started)
        {
            // When ReShade was last still creating its runtime or compiling its effects, or 0 when it never was.
            public float Loading { get; init; }
        }

        // Supersampling, after Settling: Index is the sample on screen, and Frame how many frames it has been there. Index
        // -1 waits for the add-on to empty its sum for Generation. Since is when the samples began.
        public sealed record Sampling(ShotBefore Before, bool Resized, float Started, float Since, uint Generation, int Count, int Index, int Frame)
            : Busy(Before, Resized, Started);

        // A long exposure, after Settling: Index frames were shown, each one step of game time, until the add-on's sum for
        // Generation holds Target of them. Since is when it began and Advanced when the sum last grew to Samples, both in
        // real time, since the game's clocks step by the frame meanwhile.
        public sealed record Recording(ShotBefore Before, bool Resized, float Started, float Since, uint Generation, int Target, int Index,
            uint Samples, float Advanced) : Busy(Before, Resized, Started);

        // The camera is back at the pixels' centres, and the add-on was asked to show the average from the bridge's present
        // count Presents on.
        public sealed record Presenting(ShotBefore Before, bool Resized, float Started, float Since, uint Generation, ulong Presents)
            : Busy(Before, Resized, Started);

        // Shots is the bridge's screenshot count when the capture was requested, and Dng the DNG the add-on took with it, or
        // null when it has none.
        public sealed record Saving(ShotBefore Before, bool Resized, float Started, float Requested, ulong Shots, DngTake Dng) : Busy(Before, Resized, Started);

        // ReShade saved Png, and the add-on's DNG goes beside it: Since is when this wait began, and Writing when the write
        // was asked for, or null before.
        public sealed record SavingDng(ShotBefore Before, bool Resized, float Started, string Png, DngTake Dng, float Since, float? Writing)
            : Busy(Before, Resized, Started);

        // A video, after Settling: the path plays a step of game time a frame and the bridge hands each frame to ffmpeg.
        // Since is when it began and Advanced when the render last moved on from Progress, both in real time, since the
        // game's clocks step by the frame meanwhile. Run is the shutter's, null without one.
        public sealed record Filming(ShotBefore Before, bool Resized, float Started, float Since, ulong Captured, float Advanced,
            ulong Progress = 0, ShutterRun Run = null) : Busy(Before, Resized, Started);

        // A shutter video's frames as the game draws them. J is the plan's index of this frame, -1 until the Enhancements
        // add-on runs the shutter, and Game the game seconds from video frame 0's start at it. Presents is the add-on's count
        // of the shutter's presents when the video began.
        public sealed record ShutterRun(ShutterPlan Plan, uint Generation, long J, double Game, ulong Presents);

        // The capture ended, finished or Stopped early, and ffmpeg writes the end of the file. Since is when this wait began,
        // and Took how long the frames took, both in real seconds.
        public sealed record Closing(ShotBefore Before, bool Resized, float Started, float Since, float Took, bool Stopped)
            : Busy(Before, Resized, Started);
    }

    // The ReShade tab's one-button screenshot: hide everything, apply the Highest preset and the resolution, turn ReShade's
    // effects on, capture through ReShade once the picture has settled, and put everything back. It runs on unscaled
    // time, so a paused game still takes its screenshot.
    internal static partial class Screenshot
    {
        private const float CountdownSeconds = 3f;
        private const float SettleTimeout = 60f;
        // ReShade compiles every effect again the first time the window has a size, and the first frames after that are
        // slow: 51 s and 9 s more at 3840x2160 on the Deck, which the settle's own limit then cut short. So that time has
        // a limit of its own, and the settle's limit counts from when the effects are in.
        private const float LoadTimeout = 180f;
        private const float SaveTimeout = 15f;
        // Each of the DNG's two waits, for its develop and for its write; 50 MB at 3840x2160.
        private const float DngTimeout = 30f;
        private const float MaxSettle = 30f;
        // Presents after the last CameraTools element left the screen, so the countdown is not in the capture.
        private const ulong CleanFrames = 3;
        // Presents between asking ReShade to save its preset and resizing. A resize destroys ReShade's runtime and loads
        // the effects from the preset again, so a save still queued then would lose the depth of field's last changes.
        private const ulong SaveFrames = 3;
        // A sample's limit counts from the previous one, so a slow frame rate at 4K does not fail a long run.
        private const float SampleTimeout = 15f;
        // Frames each sample stays on screen: one, as the add-on adds the frame whose camera push came in time, and in a
        // traced shot traces a view's unseen pixels in the frame its camera moves. Two took 256 untraced samples 186 s at 4K
        // on the Deck and one 94.5 s, all 256 added; waiting for the add-on's count to grow, which CameraTools reads about two
        // frames late, 207 s.
        private const int HoldFrames = 1;
        // A developer's override, read as a shot's samples begin: UserData/CameraTools/lens-hold-frames holding a number
        // from 1 to 8, to compare holds without a rebuild.
        private static readonly string HoldFramesFile = Path.Combine(MelonEnvironment.UserDataDirectory, "CameraTools", "lens-hold-frames");
        private static int holdFrames = HoldFrames;

        private static int ReadHoldFrames()
        {
            try
            {
                if (File.Exists(HoldFramesFile) && int.TryParse(File.ReadAllText(HoldFramesFile).Trim(), out int frames))
                    return Math.Clamp(frames, 1, 8);
            }
            catch (IOException)
            {
            }
            return HoldFrames;
        }
        // Presents of the average before the capture, so it reaches ReShade's frame and RTGI's history.
        private const ulong PresentFrames = 4;

        // Name completes "timed out waiting for ...".
        // Sizing: a condition about the window's size, which a traced shot's capture does not wait for.
        private sealed record Condition(string Name, Func<ShotState.Settling, BridgeStatus, bool> Met, bool Sizing = false);

        // In the order they are reported: the first unmet one is named when the wait times out. A new window size makes
        // ReShade build its runtime and compile its effects again, which can take many seconds the first time at a size.
        private static readonly Condition[] Conditions =
        {
            new("the CameraTools UI to leave the screen", (_, _) => !CameraUi.OnScreen),
            new("ReShade to create its runtime", (_, bridge) => bridge.Runtime == 1),
            new("ReShade to compile its effects", (_, bridge) => bridge.EffectsReady == 1),
            new("ReShade to turn its effects on", (_, bridge) => bridge.EffectsEnabled == 1),
            new("the depth of field's focus paint to clear", (_, _) => !DepthOfField.Painting),
            new("ReShade to save its preset before the resize", (_, _) => resize == null && laterSize == null, Sizing: true),
            new("ReShade to reach the window's size", (_, bridge) => bridge.Width == Screen.width && bridge.Height == Screen.height, Sizing: true),
            new("the render resolution to follow the window", (_, _) => !Graphics.SizePending, Sizing: true),
            new("the depth of field to focus", (_, _) => focusing is float since && DepthOfField.Focused(Time.unscaledTime - since)),
            new("the graphics settings to settle",
                (settling, _) => Time.unscaledTime - Math.Max(settling.Started, Graphics.Changed) >= SettleSeconds),
            new($"{CleanFrames} frames without the CameraTools UI", (settling, bridge) => bridge.Presents >= settling.Dirty + CleanFrames),
            // A traced shot's two, which begin once the ones above hold. Its notices keep the frames above from being clean
            // until the lighting has converged.
            new("the Enhancements scene to be captured", (settling, _) => !settling.Before.Traced || EnhancementsShot.SceneCaptured),
            new("the lighting to converge", (settling, _) => !settling.Before.Traced || EnhancementsShot.Converged),
        };

        // The conditions before the traced shot's two.
        private static readonly int Plain = Conditions.Length - 2;

        // Each runs even if an earlier one throws.
        private static readonly (string What, Action<ShotState.Busy> Run)[] Restores =
        {
            ("the video", busy =>
            {
                if (busy.Before.Video != null)
                    EndFilming(stopBridge: true);
            }),
            ("the supersampling", busy =>
            {
                // A lens-sampled long exposure is not supersampled but sets the lens too, which left the live view's depth of
                // field off after it.
                if (busy.Before.Supersampled || Supersampling.Lens != null)
                    Supersampling.End();
            }),
            ("the traced lighting", busy =>
            {
                if (busy.Before.Traced)
                    EnhancementsShot.End();
            }),
            ("the long exposure", busy =>
            {
                if (busy.Before.Long != null)
                    NativeExposure.End();
            }),
            ("the graphics settings", busy => Graphics.PutBack(busy.Before.Graphics)),
            ("the resolution", busy =>
            {
                if (busy.Resized || Window != busy.Before.Window)
                    Graphics.Resize(busy.Before.Window, quiet: true);
                Graphics.RememberWindow(null);
            }),
            // Off after the shot whatever they were before, as the user asked, unless sphere lights need them.
            ("ReShade's effects", _ => ReShade.SetEffects(Lights.KeepsEffectsOn)),
            ("the UI", busy =>
            {
                if (uiHidden != busy.Before.UiHidden)
                    SetUiHidden(busy.Before.UiHidden);
                if (busy.Before.PanelOpen && freecamActive)
                    CameraUi.OpenPanel();
            }),
        };

        private static MelonPreferences_Entry<bool> countdown;
        private static MelonPreferences_Entry<bool> dng;
        private static MelonPreferences_Entry<float> settle;
        // The size to change to once the bridge has presented After frames.
        private static (ScreenSize Size, ulong After)? resize;
        // A traced shot's size, kept until its scene is captured: the capture renders every face at the window's size, about
        // four times faster at the Deck's 1280x800 than at 4K, and its scene serves the shot at any size.
        private static ScreenSize? laterSize;
        // Since when ReShade has drawn its effects at the screenshot's size without a break. The depth of field's
        // autofocus only moves while it is drawn, and starts again when ReShade loads its effects again.
        private static float? focusing;

        public static ShotState State { get; private set; } = new ShotState.Idle();

        // The samples move the camera within each pixel, so the user's input must not move it.
        public static bool HoldsCamera => State is ShotState.Sampling or ShotState.Recording or ShotState.Presenting;

        // Whether a video renders, from its button to its file.
        public static bool Filming => State is ShotState.Busy { Before.Video: not null };

        public static bool Countdown
        {
            get => countdown.Value;
            set
            {
                countdown.Value = value;
                MelonPreferences.Save();
            }
        }

        public static bool Dng
        {
            get => dng.Value;
            set
            {
                dng.Value = value;
                MelonPreferences.Save();
            }
        }

        private static float SettleSeconds => Math.Clamp(settle.Value, 0f, MaxSettle);

        private static ScreenSize Window => new(Screen.width, Screen.height);

        public static void Load()
        {
            var category = MelonPreferences.CreateCategory("CameraToolsReShade");
            countdown = category.CreateEntry("ScreenshotCountdown", true,
                description: "Count down 3 seconds before the screenshot, while the settings settle.");
            settle = category.CreateEntry("ScreenshotSettleSeconds", 2f,
                description: $"The least time, in seconds, between changing the graphics settings and taking the screenshot, from 0 to {MaxSettle:0}.");
            dng = category.CreateEntry("ScreenshotDng", false,
                description: "Also save a DNG beside each screenshot: 16-bit linear light before the tone curve, for a raw editor such as Lightroom. Needs CameraToolsEnhancements.addon64.");
            MelonPreferences.Save();
            EnhancementsShot.Load();
            Supersampling.Load();
        }

        // The hotkey shoots only over the plain free camera: not with the settings panel open, nor in Move light, Pose joints,
        // Move character or Edit replay, which read Enter and A themselves, nor while a path, a replay or a recording runs
        // or counts down. Read before the UI's update, so the press that closes the panel does not also shoot.
        public static bool HotkeyLive => freecamActive && ReShade.Connected && !CameraUi.PanelOpen && !Lights.Moving && !Posing.Editing
            && !Posing.Moving && !Posing.Reaching && PathPlayback.Idle && ReplayPlayer.Idle && ReplayRecorder.Idle;

        public static void Take() => Take(null);

        // A video takes the screenshot's steps up to the capture: the panel and UI hidden, the Highest preset, the video's
        // size, ReShade's effects on and settled. It has no countdown, traced lighting, supersampling or DNG.
        public static void Film(VideoShot video) => Take(video);

        private static void Take(VideoShot video)
        {
            if (State is not ShotState.Idle || !freecamActive || !ReShade.Connected)
                return;
            float now = Time.unscaledTime;
            var shot = LongExposure.Active && video == null ? new LongShot(LongExposure.Current, LongExposure.FramesPerSecond) : null;
            var kinds = video != null ? ShotKinds.Of(false, false, false, false, false)
                : ShotKinds.Of(shot != null, EnhancementsShot.Wanted, Supersampling.Enabled || DepthOfField.LensSampledWanted, Dng,
                    CameraToolsEnhancements.Enhancements.Connected);
            var before = new ShotBefore(CameraUi.PanelOpen, uiHidden, Graphics.Capture(), Window, kinds.Traced, shot, kinds.Supersampled, kinds.Dng, video);
            bool supersampled = kinds.Supersampled;
            var slot = video?.Size ?? Graphics.Slot(1);
            bool resized = slot != before.Window;
            focusing = null;
            var bridge = ReShade.Status;
            ShotState.Busy busy = Countdown && video == null
                ? new ShotState.Countdown(before, resized, now, now + CountdownSeconds, 0)
                : new ShotState.Settling(before, resized, now, now, bridge.Presents);
            // Before the first change, so a failure below puts back whatever was changed.
            State = busy;
            try
            {
                DepthOfField.Flush();
                CameraUi.ClosePanel();
                SetUiHidden(true);
                string preset = Graphics.ApplyForShot();
                if (supersampled)
                    preset += $"; supersampling {Supersampling.Samples} samples, {Graphics.AntiAliasingOff()}";
                else if (shot != null)
                    preset += $"; {Graphics.AntiAliasingOff()}";
                if (resized && before.Traced)
                    laterSize = slot;
                else if (resized)
                    resize = (slot, bridge.Presents + SaveFrames);
                ReShade.SetEffects(true);
                if (before.Traced)
                    EnhancementsShot.Start();
                if (before.Traced && busy is ShotState.Settling)
                    EnhancementsShot.Hold();
                Melon<CameraTools>.Logger.Msg($"Screenshot: started{(video != null ? $" a video of {video.PathLabel}, {video.Frames} frames at {video.Fps} fps, quality {VideoModel.QualityLabels[video.Quality]}, to {video.Output}" : "")}. "
                    + $"Window {before.Window}, {(video != null ? "video" : "slot 1")} {slot}{(resized ? "" : " (no resize)")}; {preset}; "
                    + $"countdown {(Countdown ? "on" : "off")}, settle {SettleSeconds:0.##} s{(before.Traced ? ", traced lighting" : "")}{(before.Dng ? ", with a DNG" : "")}"
                    + $"{(shot != null ? $", long exposure {shot.Exposure} at {shot.FramesPerSecond} frames a second" : "")}; {bridge}.");
            }
            catch (Exception e)
            {
                Finish(busy, $"{What(before)} failed; see the log", $"starting failed: {e}");
            }
        }

        public static void Update()
        {
            EnhancementsShot.Watch();
            if (State is not ShotState.Busy busy)
                return;
            try
            {
                // Hide UI, opening the settings panel and a camera path's countdown all show the UI again.
                string what = What(busy.Before);
                string stopped = !freecamActive ? $"{what} cancelled: the free camera is off"
                    : !uiHidden ? $"{what} cancelled"
                    : !ReShade.Connected ? $"{what} failed: ReShade was unloaded"
                    : (busy.Before.Supersampled || busy.Before.Dng || busy.Before.Long != null) && !CameraToolsEnhancements.Enhancements.Connected
                        ? "Screenshot failed: the Enhancements add-on was unloaded"
                    : !busy.Before.Traced ? null
                    : !CameraToolsEnhancements.Enhancements.Connected ? "Screenshot failed: the Enhancements add-on was unloaded"
                    : EnhancementsShot.Unpaused ? "Screenshot cancelled: the game was unpaused"
                    : null;
                // A video keeps the frames it has however it stops, and ffmpeg finishes the file whatever happens on screen.
                if (stopped != null && ReShade.Connected && busy is ShotState.Filming frames)
                {
                    EndFrames(frames, stopped);
                    return;
                }
                if (stopped != null && !(ReShade.Connected && busy is ShotState.Closing))
                {
                    Finish(busy, stopped);
                    return;
                }
                if (laterSize is { } later && EnhancementsShot.SceneCaptured)
                {
                    resize = (later, ReShade.Status.Presents + SaveFrames);
                    laterSize = null;
                }
                if (resize is var (size, after) && ReShade.Status.Presents >= after)
                {
                    resize = null;
                    Graphics.RememberWindow(busy.Before.Window);
                    Graphics.Resize(size, quiet: true);
                }
                var bridge = ReShade.Status;
                if (resize != null || bridge.Runtime != 1 || bridge.EffectsReady != 1 || bridge.EffectsEnabled != 1
                    || bridge.Width != Screen.width || bridge.Height != Screen.height || (busy.Before.Traced && EnhancementsShot.Capturing))
                    focusing = null;
                else
                    focusing ??= Time.unscaledTime;
                switch (busy)
                {
                    case ShotState.Countdown counting:
                        Count(counting);
                        break;
                    case ShotState.Settling settling:
                        Settle(settling);
                        break;
                    case ShotState.Sampling sampling:
                        Sample(sampling);
                        break;
                    case ShotState.Recording recording:
                        Record(recording);
                        break;
                    case ShotState.Presenting presenting:
                        Present(presenting);
                        break;
                    case ShotState.Saving saving:
                        Save(saving);
                        break;
                    case ShotState.SavingDng saving:
                        SaveDng(saving);
                        break;
                    case ShotState.Filming filming:
                        Film(filming);
                        break;
                    case ShotState.Closing closing:
                        Close(closing);
                        break;
                }
            }
            catch (Exception e)
            {
                Finish(busy, $"{What(busy.Before)} failed; see the log", $"failed while {busy.GetType().Name}: {e}");
            }
        }

        private static void Count(ShotState.Countdown counting)
        {
            float now = Time.unscaledTime;
            float remaining = counting.Until - now;
            if (remaining <= 0f)
            {
                CameraUi.ClearToast();
                State = new ShotState.Settling(counting.Before, counting.Resized, counting.Started, now, ReShade.Status.Presents);
                if (counting.Before.Traced)
                    EnhancementsShot.Hold();
                return;
            }
            int shown = (int)MathF.Ceiling(remaining);
            if (shown == counting.Shown)
                return;
            CameraUi.Toast(counting.Shown == 0 ? $"Screenshot in {shown}" : $"{shown}", whileHidden: true);
            State = counting with { Shown = shown };
        }

        private static void Settle(ShotState.Settling settling)
        {
            float now = Time.unscaledTime;
            var bridge = ReShade.Status;
            // A runtime that ReShade created again for the new size may come back with its switch off.
            if (bridge.Runtime == 1 && bridge.EffectsEnabled == 0 && !EnhancementsShot.HoldsEffectsOff)
                ReShade.SetEffects(true);
            if (CameraUi.OnScreen)
            {
                settling = settling with { Dirty = bridge.Presents };
                State = settling;
            }
            bool loading = bridge.Runtime != 1 || bridge.EffectsReady != 1;
            if (loading)
            {
                settling = settling with { Loading = now };
                State = settling;
            }
            bool traced = settling.Before.Traced;
            // While its size waits for the capture, the capture waits for the rest only.
            bool settledForStep = Array.FindIndex(Conditions, 0, Plain, condition => !condition.Met(settling, bridge) && !(laterSize != null && condition.Sizing)) < 0;
            if (traced && EnhancementsShot.Step(settledForStep, bridge.Presents) is var (toast, detail))
            {
                Finish(settling, toast, detail);
                return;
            }
            var unmet = Array.Find(Conditions, condition => !condition.Met(settling, bridge));
            if (unmet == null && settling.Before.Video != null)
            {
                StartFilming(settling, bridge);
                return;
            }
            if (unmet == null && settling.Before.Long is { } shot)
            {
                uint generation = CameraToolsEnhancements.Enhancements.Status.AccumGeneration + 1;
                int target = LongExposurePlan.Frames(shot.Exposure.Seconds, shot.FramesPerSecond), rate = shot.FramesPerSecond;
                string lens = "";
                // Through Lens samples, each frame is a time step and an aperture point at once, so the motion and the lens
                // blur average in one sum, as on film: at least the lens samples' frames, their order spread over the shutter.
                if (DepthOfField.LensSampledWanted)
                {
                    (target, rate) = LongExposurePlan.LensFrames(shot.Exposure.Seconds, shot.FramesPerSecond, Supersampling.LensSamples);
                    var (lensShot, why) = DepthOfField.LensShot(target, LensSampler.TimeOrder(target));
                    if (lensShot != null)
                        Supersampling.BeginLens(lensShot);
                    else
                        (target, rate) = (LongExposurePlan.Frames(shot.Exposure.Seconds, shot.FramesPerSecond), shot.FramesPerSecond);
                    lens = lensShot != null ? $"lens-sampled, a point a frame: {why}; " : $"not lens-sampled: {why}; ";
                }
                string world = NativeExposure.Start(rate, generation);
                Melon<CameraTools>.Logger.Msg($"Screenshot: recording {target} frames for generation {generation} {now - settling.Started:0.0} s after the button; "
                    + $"{lens}{world}; window {Window}; {bridge}.");
                float real = Time.realtimeSinceStartup;
                State = new ShotState.Recording(settling.Before, settling.Resized, settling.Started, real, generation, target, 0, 0, real);
                return;
            }
            if (unmet == null && settling.Before.Supersampled)
            {
                // A generation the add-on's sum does not have yet, so it empties before the first sample.
                uint generation = CameraToolsEnhancements.Enhancements.Status.AccumGeneration + 1;
                string lens = "";
                // A traced shot's lens samples reuse the lighting it converged at the aperture's center.
                if (Supersampling.LensSampled && (!traced || EnhancementsShot.Converged))
                {
                    var (lensShot, why) = DepthOfField.LensShot();
                    if (lensShot != null)
                    {
                        Supersampling.BeginLens(lensShot);
                        if (traced)
                            EnhancementsShot.AnchorForLensSamples();
                    }
                    lens = lensShot != null ? $"lens-sampled: {why}; " : $"not lens-sampled: {why}; ";
                }
                string hold = Supersampling.Hold();
                Supersampling.Accumulate(CameraToolsEnhancements.EnhancementsAccumulateMode.Add, generation);
                // ReShade's effects draw on the finished frame, after the add-on's sum, so the samples need none of them;
                // with RTGI on, they cost most of each 4K frame on the Deck (build 263: 64 frames in 40 s). The depth of
                // field skips the samples too while the add-on adds them, and blurs the average once after the effects.
                ReShade.SetEffects(false);
                Melon<CameraTools>.Logger.Msg($"Screenshot: settled {now - settling.Started:0.0} s after the button; {lens}{hold}; "
                    + $"{Supersampling.Samples} samples for generation {generation}; window {Window}; {bridge}.");
                State = new ShotState.Sampling(settling.Before, settling.Resized, settling.Started, now, generation, Supersampling.Samples, -1, 0);
                return;
            }
            if (unmet == null)
            {
                State = Capture(settling, now, bridge);
                Melon<CameraTools>.Logger.Msg($"Screenshot: capture requested {now - settling.Started:0.0} s after the button, "
                    + $"{now - settling.Since:0.0} s of them waiting after the countdown; window {Window}; {bridge}.");
                return;
            }
            // A traced shot captures and traces for as long as it takes: unpausing the game cancels it. Its own conditions
            // have their usual time from the phase they began in.
            if (traced && EnhancementsShot.Busy)
                return;
            float timeout = loading ? LoadTimeout : SettleTimeout;
            float since = traced ? Math.Max(settling.Since, EnhancementsShot.PhaseBegan) : loading ? settling.Since : Math.Max(settling.Since, settling.Loading);
            if (now - since < timeout)
                return;
            string waited = unmet.Name;
            Finish(settling, $"{What(settling.Before)} failed: timed out waiting for {waited}",
                $"timed out after {timeout:0} s waiting for {waited}; window {Window}; {bridge}");
        }

        // One frame of one sample. Runs before the free camera applies its pose and pushes the camera this frame.
        private static void Sample(ShotState.Sampling sampling)
        {
            float now = Time.unscaledTime;
            if (sampling.Index < 0)
            {
                var status = CameraToolsEnhancements.Enhancements.Status;
                if (status.AccumMode == CameraToolsEnhancements.EnhancementsAccumulateMode.Add && status.AccumGeneration == sampling.Generation)
                {
                    holdFrames = ReadHoldFrames();
                    if (holdFrames != HoldFrames)
                        Melon<CameraTools>.Logger.Msg($"Screenshot: each sample holds {holdFrames} frames ({HoldFramesFile}).");
                    State = sampling = sampling with { Index = 0, Frame = 0, Since = now };
                }
                else
                {
                    if (now - sampling.Since >= SampleTimeout)
                        Finish(sampling, "Screenshot failed: the Enhancements add-on did not start averaging",
                            $"the add-on did not start generation {sampling.Generation} within {SampleTimeout:0} s; {CameraToolsEnhancements.Enhancements.Describe()}");
                    return;
                }
            }
            if (sampling.Index == sampling.Count)
            {
                Supersampling.Centre();
                Supersampling.Accumulate(CameraToolsEnhancements.EnhancementsAccumulateMode.Present, sampling.Generation);
                ReShade.SetEffects(true);
                Melon<CameraTools>.Logger.Msg($"Screenshot: {sampling.Count} samples shown in {now - sampling.Since:0.0} s.");
                State = new ShotState.Presenting(sampling.Before, sampling.Resized, sampling.Started, now, sampling.Generation, ReShade.Status.Presents);
                return;
            }
            // Every frame of a sample is marked: the add-on adds it once, from the first whose camera push came in time and, in
            // a traced lens-sampled shot, which it traced whole under that sample. The capture's log counts the samples added.
            Supersampling.Show(sampling.Index, mark: true);
            State = sampling.Frame + 1 < holdFrames ? sampling with { Frame = sampling.Frame + 1 } : sampling with { Index = sampling.Index + 1, Frame = 0 };
        }

        // One frame of a long exposure. Runs before the free camera pushes the camera this frame. Every frame looks through
        // another point of each pixel, and the add-on adds a frame when its index is new, so each frame is added once. A
        // frame whose camera push came late is not added, which leaves a step of game time out; the log's count of frames
        // shown against frames added says whether that happened.
        private static void Record(ShotState.Recording recording)
        {
            float real = Time.realtimeSinceStartup;
            if (Time.timeScale != 1f)
            {
                Finish(recording, "Screenshot cancelled: the game speed changed", $"the game speed changed to {Time.timeScale:0.##} "
                    + $"{real - recording.Since:0.0} s into the recording, with {recording.Samples} of {recording.Target} frames added");
                return;
            }
            var status = CameraToolsEnhancements.Enhancements.Status;
            bool started = status.AccumMode == CameraToolsEnhancements.EnhancementsAccumulateMode.Add && status.AccumGeneration == recording.Generation;
            uint samples = started ? status.AccumSamples : 0;
            if (samples > recording.Samples)
                State = recording = recording with { Samples = samples, Advanced = real };
            if (samples >= recording.Target)
            {
                float seconds = real - recording.Since;
                var shot = recording.Before.Long;
                NativeExposure.Freeze(recording.Generation, shot.Exposure.Iso / 100f);
                LongExposure.Recorded(samples, seconds);
                Melon<CameraTools>.Logger.Msg($"Screenshot: {samples} frames added of {recording.Target}, {recording.Index} shown, in {seconds:0.0} s, "
                    + $"{samples / Math.Max(seconds, 1e-3f):0.0} a second; ISO {shot.Exposure.Iso}.");
                State = new ShotState.Presenting(recording.Before, recording.Resized, recording.Started, Time.unscaledTime, recording.Generation, ReShade.Status.Presents);
                return;
            }
            if (real - recording.Advanced >= SampleTimeout)
            {
                string what = started ? "the Enhancements add-on stopped adding frames" : "the Enhancements add-on did not start averaging";
                Finish(recording, $"Screenshot failed: {what}", $"{what}: {samples} of {recording.Target} frames added, {recording.Index} shown, "
                    + $"none added in {SampleTimeout:0} s; {CameraToolsEnhancements.Enhancements.Describe()}");
                return;
            }
            Supersampling.Show(recording.Index, mark: true);
            State = recording with { Index = recording.Index + 1 };
        }

        private static void Present(ShotState.Presenting presenting)
        {
            float now = Time.unscaledTime;
            var status = CameraToolsEnhancements.Enhancements.Status;
            var bridge = ReShade.Status;
            // The effects came back on for the average, and RTGI's history and the depth of field's autofocus build up again
            // from then: as long as the settle, and the autofocus's own time.
            bool effectsSettled = focusing is float since && now - since >= Math.Max(SettleSeconds, DepthOfField.FocusSeconds);
            if (status.AccumMode == CameraToolsEnhancements.EnhancementsAccumulateMode.Present && status.AccumGeneration == presenting.Generation
                && bridge.Presents >= presenting.Presents + PresentFrames && effectsSettled)
            {
                if (status.AccumSamples == 0)
                {
                    Finish(presenting, "Screenshot failed: no sample reached the Enhancements add-on",
                        $"the add-on added no sample; {CameraToolsEnhancements.Enhancements.Describe()}");
                    return;
                }
                State = Capture(presenting, now, bridge);
                Melon<CameraTools>.Logger.Msg($"Screenshot: capture requested {now - presenting.Started:0.0} s after the button, "
                    + $"the average of {status.AccumSamples} samples; window {Window}; {bridge}.");
                return;
            }
            float timeout = SampleTimeout + Math.Max(SettleSeconds, DepthOfField.FocusSeconds);
            if (now - presenting.Since < timeout)
                return;
            string waited = status.AccumMode != CameraToolsEnhancements.EnhancementsAccumulateMode.Present || status.AccumGeneration != presenting.Generation
                ? "the Enhancements add-on to show the average" : "ReShade's effects to settle";
            Finish(presenting, $"Screenshot failed: timed out waiting for {waited}",
                $"timed out after {timeout:0} s waiting for {waited}; {CameraToolsEnhancements.Enhancements.Describe()}; {bridge}");
        }

        // ReShade's capture and, for a shot with a DNG, the add-on's DNG of the same frame, asked for at the same moment.
        private static ShotState.Saving Capture(ShotState.Busy busy, float now, BridgeStatus bridge)
        {
            ReShade.SaveScreenshot();
            DngTake dng = null;
            if (busy.Before.Dng)
            {
                // An id the add-on has not had, as a supersampled shot's generation is.
                uint id = Math.Max(1u, CameraToolsEnhancements.Enhancements.Status.DngId + 1);
                if (CameraToolsEnhancements.Enhancements.DevelopDng(id))
                    dng = new DngTake(id, CameraNow(busy.Before.Long));
            }
            return new ShotState.Saving(busy.Before, busy.Resized, busy.Started, now, bridge.Screenshots, dng);
        }

        // The camera of the frame being captured, with the long exposure it was recorded with, for its DNG's EXIF.
        private static DngCamera CameraNow(LongShot exposure)
        {
            float? stop = DepthOfField.OwnAperture;
            float focus = CameraToolsEnhancements.Enhancements.Status.DofFocusMeters;
            return new DngCamera(MathF.Round(DepthOfField.ViewFocalLength), stop, stop != null && focus > 0f ? focus : null, DateTime.Now,
                exposure?.Exposure.Seconds, exposure?.Exposure.Iso);
        }

        // The toast's suffix that says what kind of shot it was.
        private static string Kind(ShotBefore before) => before.Traced ? EnhancementsShot.Saved()
            : before.Long is { } shot ? $" · {shot.Exposure.ShutterLabel} long exposure"
            : before.Supersampled ? " · supersampled" : "";

        private static void Save(ShotState.Saving saving)
        {
            var bridge = ReShade.Status;
            if (bridge.Screenshots > saving.Shots)
            {
                string path = ReShade.LastScreenshot;
                string kind = Kind(saving.Before);
                string saved = $"saved {(path.Length > 0 ? path : "a file whose path the bridge did not return")} "
                    + $"{Time.unscaledTime - saving.Started:0.0} s after the button{kind}";
                if (saving.Before.Dng && saving.Dng is { } dng && path.Length > 0)
                {
                    Melon<CameraTools>.Logger.Msg($"Screenshot: {saved}; waiting for DNG {dng.Id}, {dng.Camera}.");
                    State = new ShotState.SavingDng(saving.Before, saving.Resized, saving.Started, path, dng, Time.unscaledTime, null);
                }
                else if (saving.Before.Dng)
                {
                    string why = saving.Dng == null ? "the Enhancements add-on was busy with another DNG" : "ReShade did not say where it saved the PNG";
                    Finish(saving, ScreenshotDng.SavedWithout(path, why, kind), $"{saved}, but no DNG: {why}");
                }
                else
                    Finish(saving, ScreenshotDng.Saved(path, false, kind), saved);
                return;
            }
            if (Time.unscaledTime - saving.Requested >= SaveTimeout)
                Finish(saving, $"Screenshot failed: ReShade did not save it within {SaveTimeout:0} s",
                    $"ReShade did not save the capture within {SaveTimeout:0} s; {bridge}");
        }

        private static void SaveDng(ShotState.SavingDng saving)
        {
            float now = Time.unscaledTime;
            var status = CameraToolsEnhancements.Enhancements.Status;
            string path = ScreenshotDng.PathFor(saving.Png);
            string kind = Kind(saving.Before);
            var (id, camera) = saving.Dng;
            switch (ScreenshotDng.Next(id, saving.Writing != null, status.DngId, status.DngState))
            {
                case DngStep.Write:
                    if (CameraToolsEnhancements.Enhancements.WriteDng(id, path, camera.FocalLength, camera.FNumber, camera.FocusMeters, camera.Taken,
                        camera.ExposureSeconds, camera.Iso))
                        State = saving with { Writing = now };
                    else
                        Finish(saving, ScreenshotDng.SavedWithout(saving.Png, "the Enhancements add-on would not write it", kind),
                            $"saved {saving.Png}, but the add-on refused to write DNG {id} to {path}");
                    return;
                case DngStep.Written:
                    Finish(saving, ScreenshotDng.Saved(saving.Png, true, kind), $"saved {saving.Png} and {path} {now - saving.Started:0.0} s after the button{kind}");
                    return;
                case DngStep.Failed:
                    string why = ScreenshotDng.Why(status.DngFailure);
                    Finish(saving, ScreenshotDng.SavedWithout(saving.Png, why, kind), $"saved {saving.Png}, but no DNG {id}: {why}; "
                        + CameraToolsEnhancements.Enhancements.Describe());
                    return;
            }
            if (now - (saving.Writing ?? saving.Since) < DngTimeout)
                return;
            string waited = $"the Enhancements add-on to {(saving.Writing == null ? "develop" : "write")} it";
            Finish(saving, ScreenshotDng.SavedWithout(saving.Png, $"timed out waiting for {waited}", kind),
                $"saved {saving.Png}, but timed out after {DngTimeout:0} s waiting for {waited}, DNG {id}; the add-on's DNG is {status.DngId} "
                + $"{status.DngState}; {CameraToolsEnhancements.Enhancements.Describe()}");
        }

        // The one way out of every case. detail is the log's version of the toast, where it says more, and toastDetail a
        // second line under the toast.
        private static void Finish(ShotState.Busy busy, string toast, string detail = null, string toastDetail = null)
        {
            State = new ShotState.Idle();
            resize = null;
            laterSize = null;
            focusing = null;
            var log = Melon<CameraTools>.Logger;
            foreach (var (what, run) in Restores)
            {
                try
                {
                    run(busy);
                }
                catch (Exception e)
                {
                    log.Warning($"Screenshot: putting back {what} failed: {e}");
                }
            }
            log.Msg($"Screenshot: {detail ?? toast}.");
            CameraUi.Toast(toast, detail: toastDetail);
            if (busy.Resized)
                WindowFocus.Repair($"the {What(busy.Before).ToLowerInvariant()} put the resolution back");
        }
    }
}
