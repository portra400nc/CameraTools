using CameraToolsEnhancements;
using MelonLoader;
using UnityEngine;
using Enhancements = CameraToolsEnhancements.Enhancements;

namespace CameraTools
{
    // A video's steps after the screenshot's settle: the path plays on RealClock, one video frame a rendered frame, with
    // Unity's captureFramerate stepping the game's time to match at the game speed it has, and the bridge hands every frame
    // to ffmpeg until it has them all. With a shutter, the game draws the shutter's samples of each video frame, the
    // Enhancements add-on averages them, and the bridge keeps only the frames the add-on presents.
    internal static partial class Screenshot
    {
        // Real seconds without a new frame, or with a shutter without a sample added, before the render counts as stuck.
        private const float FrameTimeout = 30f;
        // ffmpeg's own limit in the bridge is 5 minutes; this one waits a little longer for its answer.
        private const float CloseTimeout = 330f;
        private const string StopHint = "Stop and keep what's rendered";
        private static readonly PadBinding PadB = new(PadButtons.B, PadAxis.None);

        // captureFramerate as it was before the video, set from the start of the frames to their end.
        private static int? filmHeld;
        // The add-on's accumulator runs the shutter, from the start of the frames to their end.
        private static bool shutterHeld;
        // The time of day as it was before the video, which moves on the video's clock from the start of the frames to their end.
        private static TimeOfDay.Held? clockHeld;
        private static string cardShown;

        private static string What(ShotBefore before) => before.Video != null ? "Video" : "Screenshot";

        private static void StartFilming(ShotState.Settling settling, BridgeStatus bridge)
        {
            var video = settling.Before.Video;
            Directory.CreateDirectory(Path.GetDirectoryName(video.Output));
            Directory.CreateDirectory(Path.GetDirectoryName(Video.LogPath));
            IntPtr presents = video.Plan != null ? Enhancements.ShutterPresentsAddress : IntPtr.Zero;
            if (video.Plan != null && presents == IntPtr.Zero)
            {
                Finish(settling, "Video failed: shutter speed needs the Enhancements add-on");
                return;
            }
            if (!ReShade.StartVideo(Video.FfmpegPath, video.Output, Video.LogPath, video.Fps, VideoModel.Crf[video.Quality], video.Frames, presents,
                video.Plan?.PreRoll ?? 0))
            {
                Finish(settling, "Video failed: the ReShade bridge is busy with another video");
                return;
            }
            filmHeld ??= Time.captureFramerate;
            clockHeld ??= TimeOfDay.Follow();
            float real = Time.realtimeSinceStartup;
            string start = $"Screenshot: filming {video.Frames} frames at {video.Fps} fps {Time.unscaledTime - settling.Started:0.0} s after the button, "
                + $"game speed {Time.timeScale:0.##}, time of day {TimeOfDay.Clock(TimeOfDay.Hour)} at {TimeOfDay.Speed:0.##}× the game's day";
            if (video.Plan is ShutterPlan plan)
            {
                var status = Enhancements.Status;
                uint generation = status.AccumGeneration + 1;
                shutterHeld = true;
                Supersampling.Accumulate(EnhancementsAccumulateMode.Shutter, generation, window: (float)plan.Window);
                Melon<CameraTools>.Logger.Msg($"{start}, shutter {plan.Seconds:0.#####} s with {plan.Samples} samples a frame, window {plan.Window:0.###} frames, "
                    + $"{plan.PreRoll} frames before the path, generation {generation}; window {Window}; {bridge}.");
                State = new ShotState.Filming(settling.Before, settling.Resized, settling.Started, real, 0, real, 0,
                    new ShotState.ShutterRun(plan, generation, -1, 0, status.ShutterPresents));
                return;
            }
            RealClock.BeginVideo(1.0 / video.Fps);
            Time.captureFramerate = video.Fps;
            if (!PathPlayback.PlayForVideo())
            {
                Finish(settling, "Video failed: the path would not play");
                return;
            }
            Melon<CameraTools>.Logger.Msg($"{start}; window {Window}; {bridge}.");
            State = new ShotState.Filming(settling.Before, settling.Resized, settling.Started, real, 0, real);
        }

        private static void Film(ShotState.Filming filming)
        {
            var video = filming.Before.Video;
            var status = ReShade.VideoStatus;
            float real = Time.realtimeSinceStartup;
            if (status.State == BridgeVideoState.Failed)
            {
                Finish(filming, $"Video failed: {ReShade.VideoError}", $"the bridge failed after {status.Captured} of {video.Frames} frames: {ReShade.VideoError}");
                return;
            }
            var enhancements = filming.Run != null ? Enhancements.Status : default;
            if (filming.Run is { J: < 0 } waiting)
            {
                if (enhancements.AccumMode == EnhancementsAccumulateMode.Shutter)
                    BeginShutter(filming, waiting);
                else if (real - filming.Since >= FrameTimeout)
                    Finish(filming, "Video failed: the Enhancements add-on did not start the shutter",
                        $"the add-on did not run the shutter of generation {waiting.Generation} within {FrameTimeout:0} s; {Enhancements.Describe()}");
                return;
            }
            bool captured = status.State is BridgeVideoState.Finishing or BridgeVideoState.Finished;
            // B, Esc, the path's hotkey or another path's stop the path, and with it the video.
            bool stopped = !captured && PathPlayback.State is not PlaybackState.Playing { Filmed: true };
            if (captured || stopped)
            {
                EndFrames(filming, stopped ? "the path stopped" : null);
                return;
            }
            if (filming.Run is { } run)
            {
                if (run.Plan.Trails && enhancements.ShutterPresents >= run.Presents + 2 && enhancements.ShutterWindow < 2)
                {
                    Finish(filming, "Video failed: not enough graphics memory for the trails, lower the resolution or the shutter",
                        $"the add-on averaged {enhancements.ShutterWindow} frames of the {run.Plan.Window:0.###} asked for; {Enhancements.Describe()}");
                    return;
                }
                State = filming = filming with { Run = Shutter(run) };
            }
            // A shutter's frames are kept a few dozen drawn frames apart, so its samples count as progress too.
            ulong progress = status.Captured + enhancements.ShutterPresents + enhancements.AccumSamples;
            if (progress != filming.Progress)
                State = filming = filming with { Captured = status.Captured, Progress = progress, Advanced = real };
            else if (real - filming.Advanced >= FrameTimeout)
            {
                Finish(filming, "Video failed: ReShade stopped handing over frames",
                    $"no frame for {FrameTimeout:0} s after {status.Captured} of {video.Frames}; video {status}; {ReShade.Status}");
                return;
            }
            // Esc stops the path in PathPlayback, from Unity's key events. The pad is read once a frame, and a frame can take
            // longer than a press while the video renders, so B counts while it is held rather than when it goes down.
            if (Controls.Owner == InputOwner.CameraTools && PadB.Held(Gamepad.Current))
                PathPlayback.Stop(null);
            float share = filming.Captured / (float)video.Frames;
            string left = filming.Captured < 2 ? "" : VideoModel.Left((real - filming.Since) / filming.Captured * (video.Frames - (float)filming.Captured));
            string frame = $"Frame {filming.Captured:N0} of {video.Frames:N0}";
            if (cardShown != frame + left)
            {
                cardShown = frame + left;
                ReShade.SetVideoCard($"Rendering {video.PathLabel}", frame, left, share, StopHint);
            }
        }

        // The add-on runs the shutter: this frame is the plan's frame -1, a sample's step before frame 0, which starts the
        // path and the clocks so that frame 0 lands at its time. Its own camera is not marked.
        private static void BeginShutter(ShotState.Filming filming, ShotState.ShutterRun run)
        {
            var plan = run.Plan;
            double first = plan.Time(0);
            int rate = plan.SampleRate;
            double before = first - 1.0 / rate;
            RealClock.BeginVideo(1.0 / rate);
            Time.captureFramerate = rate;
            if (!PathPlayback.PlayForVideo(-(float)before))
            {
                Finish(filming, "Video failed: the path would not play");
                return;
            }
            float real = Time.realtimeSinceStartup;
            State = filming with { Since = real, Advanced = real, Run = run with { J = 0, Game = first } };
        }

        // This frame is the plan's frame J: its camera is marked for the add-on, and the next frame's time is set.
        private static ShotState.ShutterRun Shutter(ShotState.ShutterRun run)
        {
            int rate = run.Plan.NextRate(run.J, run.Game);
            Time.captureFramerate = rate;
            RealClock.SetNext(1.0 / rate);
            Supersampling.MarkFrame(run.J, run.Plan.Presents(run.J));
            return run with { J = run.J + 1, Game = run.Game + 1.0 / rate };
        }

        // The frames end, all of them or, with why, early: ffmpeg finishes the file with the frames it has.
        private static void EndFrames(ShotState.Filming filming, string why)
        {
            var video = filming.Before.Video;
            string clock = TimeOfDay.Clock(TimeOfDay.Hour);
            EndFilming(stopBridge: why != null);
            var status = ReShade.VideoStatus;
            float real = Time.realtimeSinceStartup;
            string shutter = filming.Run is { } run
                ? $"; the shutter presented {Enhancements.Status.ShutterPresents - run.Presents} of the {Math.Max(0, run.J) / run.Plan.Samples} frames marked to"
                : "";
            Melon<CameraTools>.Logger.Msg($"Screenshot: {(why != null ? $"stopped ({why})" : "captured")} {status.Captured} of {video.Frames} frames in {real - filming.Since:0.0} s, "
                + $"{status.Captured / Math.Max(real - filming.Since, 1e-3f):0.0} a second; {status.Written} with ffmpeg{shutter}; time of day {clock}.");
            State = new ShotState.Closing(filming.Before, filming.Resized, filming.Started, real, real - filming.Since, why != null);
        }

        private static void Close(ShotState.Closing closing)
        {
            var video = closing.Before.Video;
            var status = ReShade.VideoStatus;
            float real = Time.realtimeSinceStartup;
            string name = Path.GetFileName(video.Output);
            if (status.State == BridgeVideoState.Finished)
            {
                long bytes = File.Exists(video.Output) ? new FileInfo(video.Output).Length : 0;
                Video.Learn(video, status.Captured, closing.Took, bytes);
                float seconds = Math.Max(0, (long)status.Captured - 1) / (float)video.Fps;
                string shutter = video.Plan != null ? $" · {video.ShutterLabel} shutter" : "";
                string toast = closing.Stopped ? $"Stopped, saved the first {seconds:0.0} s" : $"Saved {name}";
                string detail = closing.Stopped ? $"{name} · {VideoModel.Megabytes(bytes)}"
                    : $"{status.Width} × {status.Height} · {video.Fps} fps{shutter} · {seconds:0.0} s · {VideoModel.Megabytes(bytes)}";
                Finish(closing, toast, $"saved {video.Output}, {status.Captured} frames of {status.Width}x{status.Height}, {bytes} bytes, "
                    + $"{real - closing.Since:0.0} s for ffmpeg to finish", detail);
                return;
            }
            if (status.State == BridgeVideoState.Failed)
            {
                Finish(closing, $"Video failed: {ReShade.VideoError}", $"ffmpeg did not finish {video.Output}: {ReShade.VideoError}; see {Video.LogPath}");
                return;
            }
            if (real - closing.Since >= CloseTimeout)
                Finish(closing, "Video failed: ffmpeg did not finish the file", $"no answer from the bridge {CloseTimeout:0} s after the frames; video {status}");
        }

        // Puts back what the frames changed. Safe to call when nothing was, and more than once.
        private static void EndFilming(bool stopBridge)
        {
            if (stopBridge && ReShade.VideoStatus.State is BridgeVideoState.Starting or BridgeVideoState.Recording)
                ReShade.StopVideo();
            if (filmHeld is int capture)
                Time.captureFramerate = capture;
            filmHeld = null;
            if (shutterHeld)
            {
                Supersampling.Centre();
                Supersampling.Accumulate(EnhancementsAccumulateMode.Off, 0);
            }
            shutterHeld = false;
            if (clockHeld is { } clock)
                TimeOfDay.Release(clock);
            clockHeld = null;
            RealClock.EndVideo();
            if (PathPlayback.State is PlaybackState.Playing { Filmed: true })
                PathPlayback.Stop(null);
            if (cardShown != null)
                ReShade.SetVideoCard(null);
            cardShown = null;
        }
    }
}
