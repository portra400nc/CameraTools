using MelonLoader;
using UnityEngine;

namespace CameraTools
{
    // A video's steps after the screenshot's settle: the path plays on RealClock, one video frame a rendered frame, with
    // Unity's captureFramerate stepping the game's time to match at the game speed it has, and the bridge hands every frame
    // to ffmpeg until it has them all.
    internal static partial class Screenshot
    {
        // Real seconds without a new frame before the render counts as stuck.
        private const float FrameTimeout = 30f;
        // ffmpeg's own limit in the bridge is 5 minutes; this one waits a little longer for its answer.
        private const float CloseTimeout = 330f;
        private const string StopHint = "Stop and keep what's rendered";
        private static readonly PadBinding PadB = new(PadButtons.B, PadAxis.None);

        // captureFramerate as it was before the video, set from the start of the frames to their end.
        private static int? filmHeld;
        private static string cardShown;

        private static string What(ShotBefore before) => before.Video != null ? "Video" : "Screenshot";

        private static void StartFilming(ShotState.Settling settling, BridgeStatus bridge)
        {
            var video = settling.Before.Video;
            Directory.CreateDirectory(Path.GetDirectoryName(video.Output));
            Directory.CreateDirectory(Path.GetDirectoryName(Video.LogPath));
            if (!ReShade.StartVideo(Video.FfmpegPath, video.Output, Video.LogPath, video.Fps, VideoModel.Crf[video.Quality], video.Frames))
            {
                Finish(settling, "Video failed: the ReShade bridge is busy with another video");
                return;
            }
            filmHeld ??= Time.captureFramerate;
            RealClock.BeginVideo(video.Fps);
            Time.captureFramerate = video.Fps;
            if (!PathPlayback.PlayForVideo())
            {
                Finish(settling, "Video failed: the path would not play");
                return;
            }
            float real = Time.realtimeSinceStartup;
            Melon<CameraTools>.Logger.Msg($"Screenshot: filming {video.Frames} frames at {video.Fps} fps {Time.unscaledTime - settling.Started:0.0} s after the button, "
                + $"game speed {Time.timeScale:0.##}; window {Window}; {bridge}.");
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
            bool captured = status.State is BridgeVideoState.Finishing or BridgeVideoState.Finished;
            // B, Esc, the path's hotkey or another path's stop the path, and with it the video.
            bool stopped = !captured && PathPlayback.State is not PlaybackState.Playing { Filmed: true };
            if (captured || stopped)
            {
                EndFrames(filming, stopped ? "the path stopped" : null);
                return;
            }
            if (status.Captured > filming.Captured)
                State = filming = filming with { Captured = status.Captured, Advanced = real };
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

        // The frames end, all of them or, with why, early: ffmpeg finishes the file with the frames it has.
        private static void EndFrames(ShotState.Filming filming, string why)
        {
            var video = filming.Before.Video;
            EndFilming(stopBridge: why != null);
            var status = ReShade.VideoStatus;
            float real = Time.realtimeSinceStartup;
            Melon<CameraTools>.Logger.Msg($"Screenshot: {(why != null ? $"stopped ({why})" : "captured")} {status.Captured} of {video.Frames} frames in {real - filming.Since:0.0} s, "
                + $"{status.Captured / Math.Max(real - filming.Since, 1e-3f):0.0} a second; {status.Written} with ffmpeg.");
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
                string toast = closing.Stopped ? $"Stopped, saved the first {seconds:0.0} s" : $"Saved {name}";
                string detail = closing.Stopped ? $"{name} · {VideoModel.Megabytes(bytes)}"
                    : $"{status.Width} × {status.Height} · {video.Fps} fps · {seconds:0.0} s · {VideoModel.Megabytes(bytes)}";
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
            RealClock.EndVideo();
            if (PathPlayback.State is PlaybackState.Playing { Filmed: true })
                PathPlayback.Stop(null);
            if (cardShown != null)
                ReShade.SetVideoCard(null);
            cardShown = null;
        }
    }
}
