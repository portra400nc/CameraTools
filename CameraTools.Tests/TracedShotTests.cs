using CameraTools;
using CameraToolsEnhancements;
using Vec3 = System.Numerics.Vector3;

internal static class TracedShotTests
{
    public static void Run(Action<string, bool> check)
    {
        // The sky's light.
        var dawn = new SkyLight(new Vec3(0.239f, 0.574f, -0.784f), new Vec3(0.303f, 0.808f, 1.331f), new Vec3(0.24f, 0.53f, 0.81f), 0f);
        var later = dawn with { SunColor = new Vec3(0.301f, 0.805f, 1.327f) };
        check("a light is near itself, and build 210's dawn a moment later is not still but may use a scene again",
            dawn.Near(dawn, TracedShot.StillTolerance) && !dawn.Near(later, TracedShot.StillTolerance) && dawn.Near(later, TracedShot.ReuseTolerance));
        check("a sun a degree off, a tenth more wetness, or an ambient light 5% dimmer is another light",
            !dawn.Near(dawn with { TowardSun = new Vec3(0.239f, 0.574f + 0.03f, -0.784f) }, TracedShot.ReuseTolerance)
            && !dawn.Near(dawn with { Wetness = 0.1f }, TracedShot.ReuseTolerance) && !dawn.Near(dawn with { Ambient = dawn.Ambient * 0.95f }, TracedShot.ReuseTolerance));
        var bright = dawn with { SunColor = new Vec3(4f, 3.9f, 1.6f) };
        check("a bright color counts by its share: 1% of 4 is near at 2%, 5% is not",
            bright.Near(bright with { SunColor = new Vec3(4.04f, 3.9f, 1.6f) }, TracedShot.ReuseTolerance)
            && !bright.Near(bright with { SunColor = new Vec3(4.2f, 3.9f, 1.6f) }, TracedShot.ReuseTolerance));
        {
            // A sun that moves 0.00004 a frame for 10 frames, then stops: no frame is far from the last, the third is from the first.
            var still = new StillLight(dawn, 10f);
            int restarts = 0;
            float since = still.Since;
            for (int frame = 1; frame <= 10; frame++)
            {
                var light = dawn with { TowardSun = dawn.TowardSun + new Vec3(0.00004f * frame, 0, 0) };
                still = still.Next(light, 10f + frame / 30f);
                restarts += still.Since != since ? 1 : 0;
                since = still.Since;
            }
            check("a slow drift starts the still wait again each time it has gone past the tolerance from where the wait began", restarts == 3 && !still.Held(10.4f));
            var stopped = still.Reference;
            still = still.Next(stopped, 10.5f).Next(stopped, 10.8f);
            check("a light that stopped has held still half a second after its last start", !still.Held(still.Since + 0.49f) && still.Held(still.Since + 0.5f));
        }

        // A kept scene.
        var kept = new SceneFacts(4, new Vec3(10, 2, -5), new Vec3(-1024, 0, 2048), 0, 7, dawn);
        string Unusable(SceneFacts now, EnhancementsTraceState state = EnhancementsTraceState.Ready) => TracedShot.Unusable(kept, now, state);
        check("a kept scene serves a shot from the same spot, and one 0.25 m away under a slightly other light",
            Unusable(kept) == null && Unusable(kept with { Camera = new Vec3(10.25f, 2, -5), Light = later }) == null);
        check("not a camera that moved further", Unusable(kept with { Camera = new Vec3(10.3f, 2.1f, -5) }) == "the camera moved 0.32 m");
        check("not a scene the add-on calls stale, failed or gone", Unusable(kept, EnhancementsTraceState.Stale) == "the add-on's scene is stale"
            && Unusable(kept, EnhancementsTraceState.Failed) == "the add-on's scene is failed" && Unusable(kept, EnhancementsTraceState.None) == "the add-on's scene is none");
        check("not another caller's scene", Unusable(kept with { Generation = 5 }) == "the add-on holds another scene");
        check("not after a world shift, though the camera's scene position is the same", Unusable(kept with { Origin = new Vec3(0, 0, 2048) }) == "the world's origin shifted");
        check("not after the weather, the pose or the light changed", Unusable(kept with { Weather = 3 }) == "the weather was changed"
            && Unusable(kept with { Pose = 8 }) == "the pose was changed" && Unusable(kept with { Light = dawn with { SunColor = default } }) == "the sky's light changed");
        check("a camera at no position is no camera within reach", Unusable(kept with { Camera = new Vec3(float.NaN, 2, -5) }) != null);
        check("a kept scene is released when the game runs, the free camera goes off or the add-on unloads, and kept while paused in the free camera",
            TracedShot.Release(true, true, true) == null && TracedShot.Release(true, true, false) == "the game was unpaused"
            && TracedShot.Release(true, false, true) == "the free camera is off" && TracedShot.Release(false, true, true) == "the Enhancements add-on was unloaded");

        // A capture, as the add-on's status shows it present after present.
        EnhancementsStatus Status(EnhancementsTraceState state, uint generation, uint remaining = 0, uint samples = 0, uint target = 64, uint converged = 0, uint shot = 1,
            uint restarts = 1, EnhancementsTraceRestart reason = EnhancementsTraceRestart.Scene, uint passes = 0x80)
            => new()
            {
                TraceState = state, TraceGeneration = generation, SceneRemaining = remaining, TraceSamples = samples, TraceTarget = target, TraceConverged = converged,
                ShotActive = shot, TraceRestarts = restarts, TraceRestartReason = reason, PassesRan = passes,
            };
        {
            bool seen = false;
            var verdicts = new List<CaptureVerdict>
            {
                // The status still shows the failed scene of an earlier capture, then this capture's faces, build and upload.
                TracedShot.Capture(ref seen, 4, Status(EnhancementsTraceState.Failed, 4)),
                TracedShot.Capture(ref seen, 4, Status(EnhancementsTraceState.Building, 4, remaining: 7)),
                TracedShot.Capture(ref seen, 4, Status(EnhancementsTraceState.Building, 4)),
                TracedShot.Capture(ref seen, 4, Status(EnhancementsTraceState.Uploading, 5)),
                TracedShot.Capture(ref seen, 4, Status(EnhancementsTraceState.Ready, 5)),
            };
            check("a capture is ready at a ready scene of a new generation, and an old failure before the add-on took the request is not its own",
                verdicts.SequenceEqual(new[] { CaptureVerdict.Waiting, CaptureVerdict.Waiting, CaptureVerdict.Waiting, CaptureVerdict.Waiting, CaptureVerdict.Ready }));
            seen = false;
            check("the ready scene from before the capture is not the capture's", TracedShot.Capture(ref seen, 4, Status(EnhancementsTraceState.Ready, 4)) == CaptureVerdict.Waiting && !seen);
            check("a capture that stopped, or whose scene was released, has failed once the status had shown it",
                TracedShot.Capture(ref seen, 4, Status(EnhancementsTraceState.Building, 4, remaining: 5)) == CaptureVerdict.Waiting
                && TracedShot.Capture(ref seen, 4, Status(EnhancementsTraceState.Failed, 4, remaining: 5)) == CaptureVerdict.Failed
                && TracedShot.Capture(ref seen, 4, Status(EnhancementsTraceState.None, 4)) == CaptureVerdict.Failed);
        }

        // The trace.
        check("the lighting has converged only on a frame that ran with the shot",
            TracedShot.Trace(5, Status(EnhancementsTraceState.Ready, 5, samples: 64, converged: 1)) == TraceVerdict.Converged
            && TracedShot.Trace(5, Status(EnhancementsTraceState.Ready, 5, samples: 64, converged: 1, shot: 0)) == TraceVerdict.Waiting
            && TracedShot.Trace(5, Status(EnhancementsTraceState.Ready, 5, samples: 40)) == TraceVerdict.Waiting);
        check("a scene that went stale or failed, or another scene, is lost", TracedShot.Trace(5, Status(EnhancementsTraceState.Stale, 5)) == TraceVerdict.Lost
            && TracedShot.Trace(5, Status(EnhancementsTraceState.Failed, 5)) == TraceVerdict.Lost && TracedShot.Trace(5, Status(EnhancementsTraceState.Ready, 6)) == TraceVerdict.Lost);
        {
            uint baseline = 3;
            bool early = TracedShot.Stalled(ref baseline, Status(EnhancementsTraceState.Ready, 5, restarts: 10));
            bool stalled = TracedShot.Stalled(ref baseline, Status(EnhancementsTraceState.Ready, 5, restarts: 11));
            bool sampled = TracedShot.Stalled(ref baseline, Status(EnhancementsTraceState.Ready, 5, samples: 2, restarts: 400));
            bool again = TracedShot.Stalled(ref baseline, Status(EnhancementsTraceState.Ready, 5, restarts: 407));
            check("no sample accumulates once the samples started 8 times without one, counted from the last start that kept a sample",
                !early && stalled && !sampled && baseline == 400 && !again && TracedShot.Stalled(ref baseline, Status(EnhancementsTraceState.Ready, 5, restarts: 408)));
        }

        // What the screen says while a traced shot waits.
        var tracing = Status(EnhancementsTraceState.Ready, 5, samples: 12);
        var changing = Status(EnhancementsTraceState.Ready, 5, restarts: 2910, reason: EnhancementsTraceRestart.Light);
        ShotProgress? Notice(ShotPhase phase, EnhancementsStatus status, bool stalled = false, float elapsed = 0f) => TracedShot.Progress(phase, status, stalled, elapsed);
        check("low memory leads the tracing line with what to do", TracedShot.Progress(ShotPhase.Tracing, new EnhancementsStatus { TraceSamples = 4, TraceTarget = 64 }, false, 10f, true)?.Detail
            .StartsWith("Memory is low, restart the game if this is slow. ") == true);
        check("the notices: the capture's direction, its build and upload, the samples with the time left, and what keeps changing in place of 0 samples",
            Notice(ShotPhase.Capturing, Status(EnhancementsTraceState.Building, 4, remaining: 5)) == new ShotProgress("Capturing the scene", "Turning the camera, 3 of 7 directions", 0.15f * 2 / 7)
            && Notice(ShotPhase.Capturing, Status(EnhancementsTraceState.Building, 4, remaining: 7)) == new ShotProgress("Capturing the scene", "Turning the camera, 1 of 7 directions", 0f)
            && Notice(ShotPhase.Capturing, Status(EnhancementsTraceState.Building, 4)) == new ShotProgress("Building the scene", "Unpause the game to cancel", 0.2f)
            && Notice(ShotPhase.Capturing, Status(EnhancementsTraceState.Uploading, 5) with { TraceTriangles = 1_940_000 })
                == new ShotProgress("Sending the scene to the GPU", "1.9 million triangles", 0.2f)
            && Notice(ShotPhase.Requesting, tracing) == new ShotProgress("Capturing the scene", "Unpause the game to cancel", 0f)
            && Notice(ShotPhase.Tracing, tracing, elapsed: 30f)
                == new ShotProgress("Tracing the light, 12 of 64 samples", "About 2 minutes left. Unpause the game to cancel", 0.25f + 0.75f * 12 / 64)
            && Notice(ShotPhase.Tracing, Status(EnhancementsTraceState.Ready, 5)) == new ShotProgress("Tracing the light, 0 of 64 samples", "Unpause the game to cancel", 0.25f)
            && Notice(ShotPhase.Tracing, Status(EnhancementsTraceState.Ready, 5, target: 0)) == new ShotProgress("Tracing the light", "Unpause the game to cancel", 0.25f)
            && Notice(ShotPhase.Tracing, changing, stalled: true) == new ShotProgress("Tracing the light", "The light keeps changing. Unpause the game to cancel", 0.25f)
            && Notice(ShotPhase.Settling, tracing) == null && Notice(ShotPhase.Done, tracing) == null);
        check("the time left: minutes past 90 s, a minute from 45 s, less below, and none before the first sample",
            TracedShot.TimeLeft(8, 64, 60f) == "About 7 minutes left" && TracedShot.TimeLeft(32, 64, 60f) == "About a minute left"
            && TracedShot.TimeLeft(60, 64, 60f) == "Less than a minute left" && TracedShot.TimeLeft(0, 64, 60f) == null);
        check("a failed capture's reason comes from the add-on's status line",
            TracedShot.Stopped("1920x1200 found gbuffer combine; ran trace@combine; scene stopped: the camera moved; error texture") == "the camera moved"
            && TracedShot.Stopped("found nothing; scene stopped: pos-x was not saved within 900 presents") == "pos-x was not saved within 900 presents"
            && TracedShot.Stopped("1920x1200 found gbuffer; scene 3/7") == null);
        check("each restart reason has its words", TracedShot.Changing(EnhancementsTraceRestart.Camera) == "the camera keeps moving"
            && TracedShot.Changing(EnhancementsTraceRestart.SunDirection) == "the sun keeps moving" && TracedShot.Changing(EnhancementsTraceRestart.RenderSize) == "the render size keeps changing"
            && TracedShot.Changing(EnhancementsTraceRestart.Settings) == "the Enhancements settings keep changing" && TracedShot.Changing(EnhancementsTraceRestart.Scene) == "the scene keeps changing"
            && TracedShot.Changing(EnhancementsTraceRestart.None) == "the samples keep starting again");
    }
}
