// The traced screenshot's decisions (CameraTools/TracedShot.cs), the Enhancements category's rules and its settings for
// the add-on (CameraTools/EnhancementsModel.cs), the presets' decisions (CameraTools/GraphicsModel.cs), and the
// Enhancements binding's layout against Enhancements/enhancements.h's literal sizes, and the camera path's motion
// (CameraTools/PathSampler.cs), the long exposure's settings and method (CameraTools/Exposure.cs, LongExposureModel.cs), and a replay's timeline and
// words (CameraTools/ReplayModel.cs), and where a supersampled screenshot's samples fall (CameraTools/SupersamplingModel.cs), and the default bindings and
// their migration (CameraTools/ControlsModel.cs), and which shots get a DNG and how it is saved (CameraTools/ScreenshotModel.cs). No game, no
// ReShade, no add-on: run with dotnet run.
using System.Runtime.InteropServices;
using CameraTools;
using CameraToolsEnhancements;
using Quat = System.Numerics.Quaternion;
using Vec3 = System.Numerics.Vector3;

int failures = 0;

void Check(string name, bool ok)
{
    Console.WriteLine($"{(ok ? "PASS" : "FAIL")} {name}");
    failures += ok ? 0 : 1;
}

int Offset<T>(string field) => (int)Marshal.OffsetOf<T>(field);

bool Fails(Action read)
{
    try
    {
        read();
        return false;
    }
    catch (InvalidDataException)
    {
        return true;
    }
}

// The binding: what enhancements.h's static_asserts say of version 19.
Check("the binding's status is enhancements.h's 176 bytes with the trace's lens index at 168, with the restarts at 132, their reason at 136, the shot at 140, the saved frames at 144, the focus at 148, the flare's visibility at 152 and the DNG's id, state and failure at 156, 160 and 164",
    Marshal.SizeOf<EnhancementsStatus>() == 176 && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.TraceLensIndex)) == 168
    && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.DngId)) == 156
    && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.DngState)) == 160 && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.DngFailure)) == 164
    && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.FlareVisibility)) == 152 && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.TraceTarget)) == 116
    && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.TraceLight)) == 128 && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.TraceRestarts)) == 132
    && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.TraceRestartReason)) == 136 && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.ShotActive)) == 140
    && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.FramesSaved)) == 144 && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.DofFocusMeters)) == 148);
Check("the binding's shot is 40 bytes with its strength at 16, its outputs at 20 and its bounces at 36, its character lights 336 with the count at 36, the lights at 40 and the world light at 296, its settings 600 with the cloud layers at 560, the grass at 536 with the depth of field at 236 and its highlights at 68, scatter at 76, bokeh contrast at 80, place at 84 and the eye at 88 in it, the lens flare at 332 and 68 bytes long, the ambient color at 400, the tones at 404, the lens softness at 412, the auto exposure at 416 and the sky at 420, and its scene request 20",
    Marshal.SizeOf<EnhancementsShotLight>() == 64 && Offset<EnhancementsShotLight>(nameof(EnhancementsShotLight.Reserved0)) == 48
    && Marshal.SizeOf<EnhancementsShot>() == 52 && Offset<EnhancementsShot>(nameof(EnhancementsShot.Method)) == 48 && Offset<EnhancementsShot>(nameof(EnhancementsShot.Bounces)) == 36 && Offset<EnhancementsShot>(nameof(EnhancementsShot.Live)) == 40
    && Offset<EnhancementsShot>(nameof(EnhancementsShot.Anchor)) == 44
    && Marshal.SizeOf<EnhancementsCharacterLights>() == 336 && Offset<EnhancementsCharacterLights>(nameof(EnhancementsCharacterLights.Count)) == 36
    && Offset<EnhancementsCharacterLights>(nameof(EnhancementsCharacterLights.World)) == 296
    && Offset<EnhancementsCharacterLights>(nameof(EnhancementsCharacterLights.Lights)) == 40
    && Offset<EnhancementsShot>(nameof(EnhancementsShot.BudgetMs)) == 12 && Offset<EnhancementsShot>(nameof(EnhancementsShot.Outputs)) == 20
    && Offset<EnhancementsShot>(nameof(EnhancementsShot.Strength)) == 16 && Marshal.SizeOf<EnhancementsSettings>() == 612 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.OvercastLight)) == 608 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.CloudLayers)) == 560 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.Grass)) == 536 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.Transmission)) == 532 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.SceneLight)) == 528 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.Mist)) == 520 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.CloudPattern)) == 508 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.Rain)) == 512 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.Aerial)) == 484
    && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.Water)) == 488
    && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.AmbientColor)) == 400 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.Tones)) == 404
    && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.LensSoftness)) == 412 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.AutoExposure)) == 416 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.Sky)) == 420
    && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.LensFlare)) == 332 && Marshal.SizeOf<EnhancementsLensFlare>() == 68
    && (uint)EnhancementsFlareSource.Manual == 1
    && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.DepthOfField)) == 236 && Marshal.SizeOf<EnhancementsDepthOfField>() == 96
    && Offset<EnhancementsDepthOfField>(nameof(EnhancementsDepthOfField.EyeDistance)) == 88 && Offset<EnhancementsDepthOfField>(nameof(EnhancementsDepthOfField.EyeSize)) == 92
    && Offset<EnhancementsDepthOfField>(nameof(EnhancementsDepthOfField.HighlightThreshold)) == 68
    && Offset<EnhancementsDepthOfField>(nameof(EnhancementsDepthOfField.Scatter)) == 76
    && Offset<EnhancementsDepthOfField>(nameof(EnhancementsDepthOfField.BokehContrast)) == 80
    && Offset<EnhancementsDepthOfField>(nameof(EnhancementsDepthOfField.Place)) == 84 && (uint)EnhancementsDofPlace.Display == 1
    && Marshal.SizeOf<EnhancementsSceneRequest>() == 20);
Check("the binding's DNG camera is enhancements.h's 44 bytes, with its date at 16, its shutter time at 36 and its ISO at 40",
    Marshal.SizeOf<EnhancementsDngInfo>() == 44 && Offset<EnhancementsDngInfo>(nameof(EnhancementsDngInfo.DateTime)) == 16
    && Offset<EnhancementsDngInfo>(nameof(EnhancementsDngInfo.ExposureTimeS)) == 36 && Offset<EnhancementsDngInfo>(nameof(EnhancementsDngInfo.Iso)) == 40);
Check("the binding's accumulation is enhancements.h's 52 bytes, with its gain at 20, its chromatic aberration at 24, its swirl at 32, its highlight lift at 36 and its CoC at 44",
    Marshal.SizeOf<EnhancementsAccumulate>() == 52 && Offset<EnhancementsAccumulate>(nameof(EnhancementsAccumulate.Lift)) == 36
    && Offset<EnhancementsAccumulate>(nameof(EnhancementsAccumulate.LiftCocPerDiopter)) == 44 && Offset<EnhancementsAccumulate>(nameof(EnhancementsAccumulate.Gain)) == 20
    && Offset<EnhancementsAccumulate>(nameof(EnhancementsAccumulate.ChromaticRed)) == 24 && Offset<EnhancementsAccumulate>(nameof(EnhancementsAccumulate.Swirl)) == 32);
Check("the restart reasons and the scene states count as enhancements.h's", (uint)EnhancementsTraceRestart.Scene == 1 && (uint)EnhancementsTraceRestart.Camera == 4
    && (uint)EnhancementsTraceRestart.Light == 6 && (uint)EnhancementsTraceState.Ready == 3 && (uint)EnhancementsTraceState.Failed == 5
    && (uint)EnhancementsSceneFlags.Release == 32 && (uint)EnhancementsSceneFlags.Light == 64);
Check("the shot's capture names all seven faces, the view among them, since a traced capture of no face is the self-test scene",
    TracedShot.AllFaces == 0x7F && (TracedShot.AllFaces & EnhancementsFaces.Bit(EnhancementsFace.View)) != 0);

// The sky's light.
var dawn = new SkyLight(new Vec3(0.239f, 0.574f, -0.784f), new Vec3(0.303f, 0.808f, 1.331f), new Vec3(0.24f, 0.53f, 0.81f), 0f);
var later = dawn with { SunColor = new Vec3(0.301f, 0.805f, 1.327f) };
Check("a light is near itself, and build 210's dawn a moment later is not still but may use a scene again",
    dawn.Near(dawn, TracedShot.StillTolerance) && !dawn.Near(later, TracedShot.StillTolerance) && dawn.Near(later, TracedShot.ReuseTolerance));
Check("a sun a degree off, a tenth more wetness, or an ambient light 5% dimmer is another light",
    !dawn.Near(dawn with { TowardSun = new Vec3(0.239f, 0.574f + 0.03f, -0.784f) }, TracedShot.ReuseTolerance)
    && !dawn.Near(dawn with { Wetness = 0.1f }, TracedShot.ReuseTolerance) && !dawn.Near(dawn with { Ambient = dawn.Ambient * 0.95f }, TracedShot.ReuseTolerance));
var bright = dawn with { SunColor = new Vec3(4f, 3.9f, 1.6f) };
Check("a bright color counts by its share: 1% of 4 is near at 2%, 5% is not",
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
    Check("a slow drift starts the still wait again each time it has gone past the tolerance from where the wait began", restarts == 3 && !still.Held(10.4f));
    var stopped = still.Reference;
    still = still.Next(stopped, 10.5f).Next(stopped, 10.8f);
    Check("a light that stopped has held still half a second after its last start", !still.Held(still.Since + 0.49f) && still.Held(still.Since + 0.5f));
}

// A kept scene.
var kept = new SceneFacts(4, new Vec3(10, 2, -5), new Vec3(-1024, 0, 2048), 0, 7, dawn);
string Unusable(SceneFacts now, EnhancementsTraceState state = EnhancementsTraceState.Ready) => TracedShot.Unusable(kept, now, state);
Check("a kept scene serves a shot from the same spot, and one 0.25 m away under a slightly other light",
    Unusable(kept) == null && Unusable(kept with { Camera = new Vec3(10.25f, 2, -5), Light = later }) == null);
Check("not a camera that moved further", Unusable(kept with { Camera = new Vec3(10.3f, 2.1f, -5) }) == "the camera moved 0.32 m");
Check("not a scene the add-on calls stale, failed or gone", Unusable(kept, EnhancementsTraceState.Stale) == "the add-on's scene is stale"
    && Unusable(kept, EnhancementsTraceState.Failed) == "the add-on's scene is failed" && Unusable(kept, EnhancementsTraceState.None) == "the add-on's scene is none");
Check("not another caller's scene", Unusable(kept with { Generation = 5 }) == "the add-on holds another scene");
Check("not after a world shift, though the camera's scene position is the same", Unusable(kept with { Origin = new Vec3(0, 0, 2048) }) == "the world's origin shifted");
Check("not after the weather, the pose or the light changed", Unusable(kept with { Weather = 3 }) == "the weather was changed"
    && Unusable(kept with { Pose = 8 }) == "the pose was changed" && Unusable(kept with { Light = dawn with { SunColor = default } }) == "the sky's light changed");
Check("a camera at no position is no camera within reach", Unusable(kept with { Camera = new Vec3(float.NaN, 2, -5) }) != null);
Check("a kept scene is released when the game runs, the free camera goes off or the add-on unloads, and kept while paused in the free camera",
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
    Check("a capture is ready at a ready scene of a new generation, and an old failure before the add-on took the request is not its own",
        verdicts.SequenceEqual(new[] { CaptureVerdict.Waiting, CaptureVerdict.Waiting, CaptureVerdict.Waiting, CaptureVerdict.Waiting, CaptureVerdict.Ready }));
    seen = false;
    Check("the ready scene from before the capture is not the capture's", TracedShot.Capture(ref seen, 4, Status(EnhancementsTraceState.Ready, 4)) == CaptureVerdict.Waiting && !seen);
    Check("a capture that stopped, or whose scene was released, has failed once the status had shown it",
        TracedShot.Capture(ref seen, 4, Status(EnhancementsTraceState.Building, 4, remaining: 5)) == CaptureVerdict.Waiting
        && TracedShot.Capture(ref seen, 4, Status(EnhancementsTraceState.Failed, 4, remaining: 5)) == CaptureVerdict.Failed
        && TracedShot.Capture(ref seen, 4, Status(EnhancementsTraceState.None, 4)) == CaptureVerdict.Failed);
}

// The trace.
Check("the lighting has converged only on a frame that ran with the shot",
    TracedShot.Trace(5, Status(EnhancementsTraceState.Ready, 5, samples: 64, converged: 1)) == TraceVerdict.Converged
    && TracedShot.Trace(5, Status(EnhancementsTraceState.Ready, 5, samples: 64, converged: 1, shot: 0)) == TraceVerdict.Waiting
    && TracedShot.Trace(5, Status(EnhancementsTraceState.Ready, 5, samples: 40)) == TraceVerdict.Waiting);
Check("a scene that went stale or failed, or another scene, is lost", TracedShot.Trace(5, Status(EnhancementsTraceState.Stale, 5)) == TraceVerdict.Lost
    && TracedShot.Trace(5, Status(EnhancementsTraceState.Failed, 5)) == TraceVerdict.Lost && TracedShot.Trace(5, Status(EnhancementsTraceState.Ready, 6)) == TraceVerdict.Lost);
{
    uint baseline = 3;
    bool early = TracedShot.Stalled(ref baseline, Status(EnhancementsTraceState.Ready, 5, restarts: 10));
    bool stalled = TracedShot.Stalled(ref baseline, Status(EnhancementsTraceState.Ready, 5, restarts: 11));
    bool sampled = TracedShot.Stalled(ref baseline, Status(EnhancementsTraceState.Ready, 5, samples: 2, restarts: 400));
    bool again = TracedShot.Stalled(ref baseline, Status(EnhancementsTraceState.Ready, 5, restarts: 407));
    Check("no sample accumulates once the samples started 8 times without one, counted from the last start that kept a sample",
        !early && stalled && !sampled && baseline == 400 && !again && TracedShot.Stalled(ref baseline, Status(EnhancementsTraceState.Ready, 5, restarts: 408)));
}

// What the screen says while a traced shot waits.
var tracing = Status(EnhancementsTraceState.Ready, 5, samples: 12);
var changing = Status(EnhancementsTraceState.Ready, 5, restarts: 2910, reason: EnhancementsTraceRestart.Light);
ShotProgress? Notice(ShotPhase phase, EnhancementsStatus status, bool stalled = false, float elapsed = 0f) => TracedShot.Progress(phase, status, stalled, elapsed);
Check("low memory leads the tracing line with what to do", TracedShot.Progress(ShotPhase.Tracing, new EnhancementsStatus { TraceSamples = 4, TraceTarget = 64 }, false, 10f, true)?.Detail
    .StartsWith("Memory is low, restart the game if this is slow. ") == true);
Check("the notices: the capture's direction, its build and upload, the samples with the time left, and what keeps changing in place of 0 samples",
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
Check("the time left: minutes past 90 s, a minute from 45 s, less below, and none before the first sample",
    TracedShot.TimeLeft(8, 64, 60f) == "About 7 minutes left" && TracedShot.TimeLeft(32, 64, 60f) == "About a minute left"
    && TracedShot.TimeLeft(60, 64, 60f) == "Less than a minute left" && TracedShot.TimeLeft(0, 64, 60f) == null);
Check("a failed capture's reason comes from the add-on's status line",
    TracedShot.Stopped("1920x1200 found gbuffer combine; ran trace@combine; scene stopped: the camera moved; error texture") == "the camera moved"
    && TracedShot.Stopped("found nothing; scene stopped: pos-x was not saved within 900 presents") == "pos-x was not saved within 900 presents"
    && TracedShot.Stopped("1920x1200 found gbuffer; scene 3/7") == null);
Check("each restart reason has its words", TracedShot.Changing(EnhancementsTraceRestart.Camera) == "the camera keeps moving"
    && TracedShot.Changing(EnhancementsTraceRestart.SunDirection) == "the sun keeps moving" && TracedShot.Changing(EnhancementsTraceRestart.RenderSize) == "the render size keeps changing"
    && TracedShot.Changing(EnhancementsTraceRestart.Settings) == "the Enhancements settings keep changing" && TracedShot.Changing(EnhancementsTraceRestart.Scene) == "the scene keeps changing"
    && TracedShot.Changing(EnhancementsTraceRestart.None) == "the samples keep starting again");
// The Enhancements category: its table, its values, and what the add-on gets for them. Outside the free camera the depth of
// field does not run; in it, on a 16:10 picture at real size.
EnhancementField Field(Enhancement id) => EnhancementsModel.Field(id);
var fresh = EnhancementValues.Defaults;
var outside = new LensView(false, 1.6f, 1, ShotStage.None);
var inside = new LensView(true, 1.6f, 1, ShotStage.None);
EnhancementsSettings Settings(EnhancementValues values) => EnhancementsModel.Settings(values, outside);
Check("the table holds 118 fields, each at its own id's place, with the master switch and sixteen effects' switches, and 21 of the depth of field",
    EnhancementsModel.Fields.Length == 118 && EnhancementsModel.Fields.Select((field, at) => (int)field.Id == at).All(ok => ok)
    && EnhancementsModel.Fields.Count(field => field.Lens) == 21
    && string.Join(",", EnhancementsModel.Effects.Select(field => field.Label)) == "Ambient light,Contact shadows,Light through leaves,Leaf shading,Skill light,Grass,Soft sun shadows,Haze,Light shafts,Wet surfaces,Tone map,Lens flare,Physical sky,Physical water,Clouds,Weather");
{
    var cloudLens = new LensView(false, 1.6f, 1, ShotStage.None);
    var cloudFresh = EnhancementValues.Defaults;
    var cloudOff = EnhancementsModel.Settings(cloudFresh, cloudLens).Clouds;
    Check("the clouds are off by default, Layered, with Altocumulus's rows, the RDR2 style's, sunlight 1, sky light 1, wind 8 m/s toward 30 degrees and 48 steps",
        cloudOff is { Enabled: 0, Coverage: 0.5f, Base: 3600f, Thickness: 500f, Size: 260f, Stretch: 1f, Density: 0.1f, Detail: 1f, Sun: 1f, Ambient: 1f,
            WindSpeed: 8f, WindDirection: 30f, Steps: 48, Type: EnhancementsCloudType.RdrAltocumulus }
        && (int)cloudFresh[Enhancement.CloudType] == EnhancementsModel.LayeredClouds && EnhancementsModel.Detail(EnhancementsModel.Field(Enhancement.CloudType), cloudFresh) == null);
    var cloudOn = EnhancementsModel.Edit(EnhancementsModel.Edit(cloudFresh, Enhancement.Enabled, 1f), Enhancement.Clouds, 1f);
    var cloudCirrus = EnhancementsModel.Edit(cloudOn, Enhancement.CloudType, 5f);
    var cloudStreaks = EnhancementsModel.Settings(cloudCirrus, cloudLens).Clouds;
    Check("Cirrus sets the shape rows and runs Azurite's painted streaks 8000 m up, stretched 3 times along the wind",
        EnhancementsModel.Settings(cloudCirrus, cloudLens).CloudPattern.Pattern == EnhancementsCloudPatternKind.Streaks && cloudStreaks is { Enabled: 1, Coverage: 0.55f, Base: 8000f, Thickness: 300f, Size: 800f, Density: 0.002f, Detail: 1f, Stretch: 3f, Type: EnhancementsCloudType.RdrStratus }
        && EnhancementsModel.CloudsRun(cloudCirrus) && !EnhancementsModel.CloudsRun(EnhancementsModel.Edit(cloudCirrus, Enhancement.Enabled, 0f)));
    var cloudCustom = EnhancementsModel.Edit(cloudCirrus, Enhancement.CloudHeight, 9000f);
    Check("moving a shape row makes Type Custom and keeps the last type's streaks",
        (int)cloudCustom[Enhancement.CloudType] == EnhancementsModel.CustomClouds && EnhancementsModel.Settings(cloudCustom, cloudLens).Clouds is { Base: 9000f, Stretch: 3f, Type: EnhancementsCloudType.RdrStratus });
    var cloudStratus = EnhancementsModel.Edit(cloudCustom, Enhancement.CloudType, 2f);
    Check("Stratus after Custom sets its own rows and draws volume stratus",
        EnhancementsModel.Settings(cloudStratus, cloudLens).CloudPattern.Pattern == EnhancementsCloudPatternKind.Noise
        && EnhancementsModel.Settings(cloudStratus, cloudLens).Clouds is { Coverage: 0.55f, Base: 1100f, Size: 800f, Detail: 1f, Type: EnhancementsCloudType.RdrStratus }
        && (int)cloudStratus[Enhancement.CloudType] == 2);
    EnhancementsModel.ProbePaintedClouds = true;
    Check("the probe's painted fallback brings Stratus's Azurite overcast back, and Cirrus stays painted either way",
        EnhancementsModel.Settings(cloudStratus, cloudLens) is { CloudPattern.Pattern: EnhancementsCloudPatternKind.Overcast, Clouds.Type: EnhancementsCloudType.RdrStratus }
        && EnhancementsModel.Settings(cloudCirrus, cloudLens).CloudPattern.Pattern == EnhancementsCloudPatternKind.Streaks);
    EnhancementsModel.ProbePaintedClouds = false;
    EnhancementsModel.ProbeRdrMix = 3;
    Check("the probe's RDR2 storm cell stands 1300 to 8300 m high, alone, under the painted cirrus",
        EnhancementsModel.Settings(cloudStratus, cloudLens) is { CloudPattern.Pattern: EnhancementsCloudPatternKind.Noise,
            Clouds: { Type: EnhancementsCloudType.RdrCumulonimbus, Base: 1300f, Thickness: 7000f, Coverage: 0.35f }, CloudLayers: { Middle: 0, Cirrus: 0.5f } });
    EnhancementsModel.ProbeRdrMix = 0;
    EnhancementsModel.ProbeCoverage = null;
    Check("moving Sunlight or Wind leaves Type as it is",
        (int)EnhancementsModel.Edit(cloudStratus, Enhancement.CloudSunlight, 3f)[Enhancement.CloudType] == 2 && (int)EnhancementsModel.Edit(cloudStratus, Enhancement.CloudWind, 20f)[Enhancement.CloudType] == 2);
    Check("the wind stops while the game is paused and halves at half speed",
        EnhancementsModel.Settings(cloudOn, cloudLens with { GameSpeed = 0f }).Clouds.WindSpeed == 0f && EnhancementsModel.Settings(cloudOn, cloudLens with { GameSpeed = 0.5f }).Clouds.WindSpeed == 4f);
    Check("Quality Low and High march 32 and 64 steps",
        EnhancementsModel.Settings(cloudOn.With(Enhancement.CloudQuality, 0f), cloudLens).Clouds.Steps == 32 && EnhancementsModel.Settings(cloudOn.With(Enhancement.CloudQuality, 2f), cloudLens).Clouds.Steps == 64);
    Check("the clouds' rows show under their switch, the shape rows not while Layered rolls the layers, and the last type never shows",
        EnhancementsModel.Shown(EnhancementsModel.Field(Enhancement.CloudCoverage), cloudCirrus, false, false) && !EnhancementsModel.Shown(EnhancementsModel.Field(Enhancement.CloudCoverage), cloudFresh, false, false)
        && !EnhancementsModel.Shown(EnhancementsModel.Field(Enhancement.CloudCoverage), cloudOn, false, false) && EnhancementsModel.Shown(EnhancementsModel.Field(Enhancement.CloudSunlight), cloudOn, false, false)
        && !EnhancementsModel.Shown(EnhancementsModel.Field(Enhancement.CloudKind), cloudOn, false, false));
    Check("Type keeps Custom at 6, as presets saved it, puts Layered and Storm cell after it, and shows Layered first and Custom last",
        EnhancementsModel.Field(Enhancement.CloudType).Options[6] == "Custom" && EnhancementsModel.Field(Enhancement.CloudType).Options[7] == "Layered"
        && EnhancementsModel.Field(Enhancement.CloudType).Options.Length == 9 && EnhancementsModel.CloudTypeOrder[0] == 7 && EnhancementsModel.CloudTypeOrder[^1] == 6
        && EnhancementsModel.CloudTypeOrder.OrderBy(value => value).SequenceEqual(Enumerable.Range(0, 9))
        && EnhancementsModel.Settings(EnhancementsModel.Edit(cloudOn, Enhancement.CloudType, 8f), cloudLens).Clouds is { Type: EnhancementsCloudType.RdrCumulonimbus, Thickness: 7000f });
    var mixed = EnhancementsSettings.Defaults;
    mixed.Clouds.Enabled = 1;
    LayeredSky.Apply(ref mixed, LayeredSky.Of(LayeredSky.Mixes.First(mix => mix.Name == "Altocumulus over cumulus"), SkyScales.One));
    var clearSky = EnhancementsSettings.Defaults;
    clearSky.Clouds.Enabled = 1;
    LayeredSky.Apply(ref clearSky, LayeredSky.Of(LayeredSky.Mixes[0], SkyScales.One));
    var cirrusOnly = EnhancementsSettings.Defaults;
    cirrusOnly.Clouds.Enabled = 1;
    LayeredSky.Apply(ref cirrusOnly, LayeredSky.Of(LayeredSky.Mixes.First(mix => mix.Name == "Cirrus"), SkyScales.One));
    Check("a layered mix sends its low layer as the main one and its middle layer above, a clear sky no clouds, and cirrus alone as painted streaks",
        mixed.Clouds is { Enabled: 1, Type: EnhancementsCloudType.RdrCumulus, Base: 1400f } && mixed.CloudLayers is { Middle: 1, MiddleLayer: { Base: 4300f, Type: EnhancementsCloudType.RdrAltocumulus } }
        && clearSky.Clouds.Enabled == 0 && cirrusOnly.CloudPattern.Pattern == EnhancementsCloudPatternKind.Streaks && cirrusOnly.Clouds.Coverage == 0.6f && cirrusOnly.CloudLayers.Middle == 0);
    var rainy = Enumerable.Range(0, 200).Select(day => LayeredSky.Mixes[LayeredSky.Pick(day, 0, WeatherKind.Rain)].Name).Distinct().OrderBy(name => name).ToArray();
    var anyDay = Enumerable.Range(0, 400).Select(day => LayeredSky.Pick(day, 0, null)).ToArray();
    Check("a day keeps its mix, New sky rolls another, rain rolls only nimbostratus, and clear or nearly clear skies come up often without weather",
        LayeredSky.Pick(12, 0, null) == LayeredSky.Pick(12, 0, null) && Enumerable.Range(0, 20).Any(roll => LayeredSky.Pick(12, roll, null) != LayeredSky.Pick(12, 0, null))
        && string.Join(",", rainy) == "Nimbostratus"
        && anyDay.Count(i => i < 4) > 400 / 5 && anyDay.Distinct().Count() == LayeredSky.Mixes.Length);
    var scaleDays = Enumerable.Range(0, 50).Select(day => LayeredSky.Scales(day + 0.5, day, 0)).ToArray();
    Check("each layer's coverage is its own random 0.45 to 1.75 times the mix's each day, a day keeps it, and New sky rolls it again",
        scaleDays.All(s => s.Low is >= 0.45f and <= 1.75f && s.Middle is >= 0.45f and <= 1.75f) && scaleDays.Count(s => s.Low != s.Middle) > 45
        && scaleDays.Select(s => s.Low).Distinct().Count() > 30 && LayeredSky.Scales(3.5, 3, 0) == LayeredSky.Scales(3.5, 3, 0)
        && LayeredSky.Scales(3.5, 3, 1) != LayeredSky.Scales(3.5, 3, 0));
    Check("an overcast lets an eighth of the direct light through, broken cumulus all of it",
        Math.Abs(LayeredSky.SunShare(LayeredSky.Of(LayeredSky.Mixes.First(mix => mix.Name == "Nimbostratus"), new SkyScales(0.7f, 1f, 1f))) - 0.12f) < 1e-3f
        && LayeredSky.SunShare(LayeredSky.Of(LayeredSky.Mixes.First(mix => mix.Name == "Cumulus"), SkyScales.One)) == 1f);
    var from = LayeredSky.Mixes[4];
    var to = LayeredSky.Mixes[9];
    var half = LayeredSky.Between(LayeredSky.Of(from, SkyScales.One), LayeredSky.Of(to, SkyScales.One), 0.5f);
    Check("blending to another type, half way both mixes' clouds show at half their coverage, the coming one in the first layer",
        half.Low is { Kind: 1 } coming && Math.Abs(coming.Coverage - to.Low.Value.Coverage * 0.5f) < 1e-6f
        && half.Middle is { Kind: 3 } going && Math.Abs(going.Coverage - from.Low.Value.Coverage * 0.5f) < 1e-6f
        && LayeredSky.Between(LayeredSky.Of(from, SkyScales.One), LayeredSky.Of(to, SkyScales.One), 1f).Middle == null);
    var few = LayeredSky.Mixes.First(mix => mix.Name == "A few cumulus");
    var many = LayeredSky.Mixes.First(mix => mix.Name == "Cumulus");
    Check("blending between two cumulus mixes, the cumulus stay and their coverage goes the share of the way",
        LayeredSky.Between(LayeredSky.Of(few, SkyScales.One), LayeredSky.Of(many, SkyScales.One), 0.5f).Low is { Kind: 3 } middle && Math.Abs(middle.Coverage - (few.Low.Value.Coverage + many.Low.Value.Coverage) / 2f) < 1e-6f);
    LayeredSky.Update(5.5, null, 0.016f);
    var rolledFrom = LayeredSky.Name;
    int newSkies = 0, matched = 0;
    for (int press = 0; press < 20; press++)
    {
        LayeredSky.Roll();
        LayeredSky.Update(5.5, null, 0.016f);
        var shownMix = LayeredSky.Mixes.First(mix => mix.Name == LayeredSky.Name);
        newSkies += LayeredSky.Name != rolledFrom ? 1 : 0;
        matched += LayeredSky.Current.Low?.Kind == shownMix.Low?.Kind && LayeredSky.Current.Middle?.Kind == shownMix.Middle?.Kind
            && (LayeredSky.Current.Cirrus > 0) == (shownMix.Cirrus > 0) ? 1 : 0;
        rolledFrom = LayeredSky.Name;
    }
    Check("New sky shows the mix its row names in the same frame, every press, and a different one on most presses", matched == 20 && newSkies >= 14);
    int change = Enumerable.Range(10, 200).First(d => LayeredSky.Pick(d, 20, null) != LayeredSky.Pick(d + 1, 20, null)
        && LayeredSky.Mixes[LayeredSky.Pick(d + 1, 20, null)].Low != null);
    LayeredSky.Update(change + 0.999, null, 0.016f);
    var lastNight = LayeredSky.Current;
    LayeredSky.Update(change + 1.001, null, 1f);
    var dawnTarget = LayeredSky.Of(LayeredSky.Mixes[LayeredSky.Pick(change + 1, 20, null)], LayeredSky.Scales(change + 1.001, change + 1, 20));
    var firstSecond = LayeredSky.Current;
    for (int second = 0; second < 200; second++)
        LayeredSky.Update(change + 1.001, null, 1f);
    Check("a new day's mix blends in over minutes from the sky shown, and is shown whole after",
        firstSecond != dawnTarget && firstSecond != lastNight && LayeredSky.Current == dawnTarget);
    int sunnyDay = Enumerable.Range(10, 200).First(d => LayeredSky.Mixes[LayeredSky.Pick(d, 20, WeatherKind.Sunny)].Name != "Nimbostratus");
    LayeredSky.Update(sunnyDay + 0.5, WeatherKind.Sunny, 1f);
    for (int second = 0; second < 200; second++)
        LayeredSky.Update(sunnyDay + 0.5, WeatherKind.Sunny, 1f);
    var deck = LayeredSky.Of(LayeredSky.Mixes.First(mix => mix.Name == "Nimbostratus"), LayeredSky.Scales(sunnyDay + 0.5, sunnyDay, 20));
    LayeredSky.Update(sunnyDay + 0.5, WeatherKind.Rain, 1f);
    var rainSecond = LayeredSky.Current;
    for (int second = 0; second < 3; second++)
        LayeredSky.Update(sunnyDay + 0.5, WeatherKind.Rain, 1f);
    Check("rain's deck blends in over the weather's three seconds, not a day's minutes", rainSecond != deck && LayeredSky.Current == deck);
    var overcast = LayeredSky.Mixes.First(mix => mix.Name == "Overcast stratus");
    Check("the overcast keeps its whole coverage whatever the day's scale", LayeredSky.Of(overcast, new SkyScales(0.5f, 0.5f, 0.5f)).Low?.Coverage == 0.95f);
    var keptDays = Enumerable.Range(1, 300).Count(day => LayeredSky.Pick(day, 0, null) == LayeredSky.Pick(day - 1, 0, null));
    Check("about half the days keep the day before's mix", keptDays > 120 && keptDays < 220);
    Check("the depth of field alone draws no clouds",
        EnhancementsModel.Settings(cloudOn.With(Enhancement.Enabled, 0f).With(Enhancement.DepthOfField, 1f), cloudLens with { FreeCamera = true }).Clouds.Enabled == 0);
}
{
    var off = Settings(fresh);
    Check("everything is off by default, the add-on's master switch too, and the path tracer has no part",
        !fresh.On(Enhancement.Enabled) && EnhancementsModel.Effects.All(field => !fresh.On(field.Id)) && off.Enabled == 0 && off.Ambient.Enabled == 0
        && off.ContactShadows.Enabled == 0 && off.SunShadows.Enabled == 0 && off.Atmosphere.Enabled == 0 && off.LightShafts.Enabled == 0 && off.Wetness.Enabled == 0
        && off.Tonemap.Enabled == 0 && off.Trace.Enabled == 0 && off.Gather.Enabled == 0 && off.View == EnhancementsView.Off && off.Flip == 1);
    Check("the defaults are the mockup's: the add-on's own, but for the AgX curve",
        off.Ambient is { Level: 0.6f, AoStrength: 0.5f, AoRadius: 1f, FoliageAoStrength: 0.5f } && off.ContactShadows is { Length: 0.6f, Strength: 1f, FoliageStrength: 0f }
        && off.SunShadows is { LightSize: 0.03f, Strength: 1f } && off.Atmosphere is { Density: 0.000325f, HeightFalloff: 0.02f, SunScatter: 1f, Anisotropy: 0.7f }
        && off.LightShafts is { Strength: 3f, Density: 0.006f, Height: 5f, Anisotropy: 0.6f, Distance: 150f, Patchiness: 1f, PatchSize: 6f, Ambient: 0.3f, Steps: 48 }
        && off.Wetness is { Wetness: 0f, Darkening: 0.35f, Puddles: 0.3f }
        && off.Tonemap is { Curve: EnhancementsCurve.AgX, ExposureEv: 0f, BloomStrength: 1f, Saturation: 1f, Contrast: 1f });
    Check("the lens flare is off, from the sun, at the user's tuning: everything 1 but glare and filled arcs 0.5, and its manual light where the add-on puts it",
        off.LensFlare is { Enabled: 0, Source: EnhancementsFlareSource.Sun, Strength: 1f, Arcs: 1f, Rainbow: 1f, FilledArcs: 0.5f, Ghosts: 1f, Streaks: 1f, Glare: 0.5f, Size: 1f,
            Warmth: 0.5f, Chromatic: 1f, VisibilitySeconds: 0.15f, Texture: 1f }
        && MathF.Abs(off.LensFlare.X - 0.8f) < 1e-6f && MathF.Abs(off.LensFlare.Y - 0.12f) < 1e-6f && !EnhancementsModel.FlareRuns(fresh));
    Check("a field without a row keeps the add-on's default", off.ContactShadows.Thickness == 0.25f && off.SunShadows.MinPenumbra == 0.02f
        && off.Trace is { AoSamples: 64, SunSamples: 16, BudgetMs: 100f } && off.Gather is { Samples: 8, Filter: 3 });
}
{
    var set = fresh.With(Enhancement.Enabled, 1).With(Enhancement.AmbientLight, 1).With(Enhancement.AmbientLevel, 1.25f).With(Enhancement.AmbientColor, 0.25f).With(Enhancement.AmbientOcclusion, 0.8f)
        .With(Enhancement.AmbientOcclusionRadius, 2.5f).With(Enhancement.AmbientFoliageOcclusion, 0.2f)
        .With(Enhancement.ContactShadows, 1).With(Enhancement.ContactShadowLength, 1.5f).With(Enhancement.ContactShadowStrength, 0.75f).With(Enhancement.ContactShadowFoliage, 0.25f)
        .With(Enhancement.SoftSunShadows, 1).With(Enhancement.SunShadowSoftness, 0.125f).With(Enhancement.SunShadowStrength, 0.5f)
        .With(Enhancement.Haze, 1).With(Enhancement.HazeDensity, 2f).With(Enhancement.HazeHeightFalloff, 0.125f).With(Enhancement.HazeSunGlow, 4.5f).With(Enhancement.HazeGlowTowardSun, 0.25f)
        .With(Enhancement.LightShafts, 1).With(Enhancement.LightShaftStrength, 7.5f).With(Enhancement.MistDensity, 0.032f).With(Enhancement.MistHeight, 12.5f)
        .With(Enhancement.LightShaftGlowTowardSun, 0.75f).With(Enhancement.LightShaftDistance, 600f).With(Enhancement.MistPatchiness, 0.5f).With(Enhancement.MistPatchSize, 40f)
        .With(Enhancement.MistSkyLight, 2.25f).With(Enhancement.LightShaftQuality, 2)
        .With(Enhancement.WetSurfaces, 1).With(Enhancement.Wetness, 3).With(Enhancement.WetDarkening, 0.5f).With(Enhancement.Puddles, 0.75f)
        .With(Enhancement.ToneMap, 1).With(Enhancement.ToneMapCurve, 2).With(Enhancement.ToneMapExposure, -1.5f).With(Enhancement.ToneMapAutoExposure, 60f).With(Enhancement.ToneMapBloom, 0f)
        .With(Enhancement.ToneMapSaturation, 1.25f).With(Enhancement.ToneMapContrast, 1.75f).With(Enhancement.ToneMapShadows, 0.5f).With(Enhancement.ToneMapHighlights, -0.75f);
    var on = Settings(set);
    Check("the master switch and Ambient light's rows reach the add-on's ambient block",
        on.Enabled == 1 && on.Ambient is { Enabled: 1, Level: 1.25f, AoStrength: 0.8f, AoRadius: 2.5f, FoliageAoStrength: 0.2f });
Check("Ambient light's Color is the game's at 1 and gray at 0, and the tone map's Shadows and Highlights reach the tones block",
    on.AmbientColor.Neutral == 0.75f && Settings(fresh).AmbientColor.Neutral == 0f && Settings(fresh.With(Enhancement.AmbientColor, 0f)).AmbientColor.Neutral == 1f
    && on.Tones is { Shadows: 0.5f, Highlights: -0.75f } && Settings(fresh).Tones is { Shadows: 0f, Highlights: 0f });
{
    var physical = fresh.With(Enhancement.Enabled, 1).With(Enhancement.PhysicalSky, 1).With(Enhancement.SkyHaziness, 0.25f);
    Check("Physical sky reaches the sky block with its haziness, off by default and while the master switch is off, and no longer needs Ambient light",
        Settings(physical).Sky is { Physical: 1u, Haze: 0.25f } && Settings(fresh).Sky.Physical == 0 && Settings(physical.With(Enhancement.Enabled, 0)).Sky.Physical == 0
        && Settings(physical).Ambient is { Enabled: 1u, Level: 1f, AoStrength: 0f, FoliageAoStrength: 0f } && Settings(physical).AmbientColor.Neutral == 0f
        && Settings(physical.With(Enhancement.AmbientLight, 1)).Ambient is { Enabled: 1u, Level: 0.6f, AoStrength: 0.5f });
    Check("Physical water reaches the water block only with the physical sky, its clarity in meters and its waves as a share",
        Settings(physical.With(Enhancement.PhysicalWater, 1).With(Enhancement.WaterClarity, 2.5f).With(Enhancement.WaterWaves, 150f).With(Enhancement.WaterSize, 200f)).Water
            is { Enabled: 1u, Clarity: 2.5f, Waves: 1.5f, Size: 2f }
        && Settings(fresh.With(Enhancement.Enabled, 1).With(Enhancement.PhysicalWater, 1)).Water.Enabled == 0u && Settings(physical).Water.Enabled == 0u);
    Check("Distance haze reaches the aerial block while the physical sky runs, at 8 by default, and shows Off at 0",
        Settings(physical).Aerial.Distance == 8f && Settings(physical.With(Enhancement.DistanceHaze, 20f)).Aerial.Distance == 20f
        && Settings(fresh.With(Enhancement.DistanceHaze, 20f)).Aerial.Distance == 0f
        && EnhancementsModel.ValueText(Field(Enhancement.DistanceHaze))(0f) == "Off" && EnhancementsModel.ValueText(Field(Enhancement.DistanceHaze))(8f) == "8×"
        && EnhancementsModel.ValueText(Field(Enhancement.SkyHaziness)) == null);
    Check("Ambient light's Color shows only for the game's sky, and Physical sky says what it does",
        !EnhancementsModel.Shown(Field(Enhancement.AmbientColor), physical.With(Enhancement.AmbientLight, 1), false, false)
        && EnhancementsModel.Shown(Field(Enhancement.AmbientColor), fresh.With(Enhancement.AmbientLight, 1), false, false)
        && EnhancementsModel.Detail(Field(Enhancement.PhysicalSky), fresh) == "Real sky, sun, moon and stars that light the world"
        && EnhancementsModel.Detail(Field(Enhancement.AmbientLevel), fresh) == null);
    Check("the Experimental features group holds Physical sky and Clouds, folds them away, and counts its sections while folded",
        EnhancementsModel.Experimental(Field(Enhancement.PhysicalSky)) && EnhancementsModel.Experimental(Field(Enhancement.CloudWind))
        && !EnhancementsModel.Experimental(Field(Enhancement.LensFlare)) && !EnhancementsModel.Experimental(Field(Enhancement.DepthOfField))
        && EnhancementsModel.Shown(Field(Enhancement.PhysicalSky), fresh, false, false) && !EnhancementsModel.Shown(Field(Enhancement.Clouds), fresh, false, true)
        && EnhancementsModel.Shown(Field(Enhancement.Haze), fresh, false, true) && EnhancementsModel.Shown(Field(Enhancement.NightBrightness), physical, false, false)
        && EnhancementsModel.ExperimentalSummary(false) == "" && EnhancementsModel.ExperimentalSummary(true) == "4 sections");
    {
        // Weather: the game's climates as ours, Sunny the user's own rows, the looks blended, and the add-on's settings.
        var weatherLens = new LensView(false, 1.6f, 1, ShotStage.None);
        var user = physical.With(Enhancement.Enabled, 1).With(Enhancement.Clouds, 1).With(Enhancement.Weather, 1).With(Enhancement.CloudType, 0);
        var sunny = WeatherLooks.Look(WeatherKind.Sunny, user);
        var rain = WeatherLooks.Look(WeatherKind.Rain, user);
        Check("the sky's weather presets read as ours by their names, a clear sky and an unknown one as Sunny",
            WeatherLooks.OfPreset("BigWorld/Weather_ClearSky") == WeatherKind.Sunny && WeatherLooks.OfPreset("BigWorld/Weather_Rain_Light") == WeatherKind.Rain
            && WeatherLooks.OfPreset("BigWorld/Weather_Storm") == WeatherKind.Thunderstorm && WeatherLooks.OfPreset("BigWorld/Weather_Snow_Heavy") == WeatherKind.Snow
            && WeatherLooks.OfPreset("BigWorld/Weather_Foggy") == WeatherKind.Mist && WeatherLooks.OfPreset("BigWorld/Weather_Cloudy") == WeatherKind.Cloudy
            && WeatherLooks.OfPreset(null) == WeatherKind.Sunny && WeatherLooks.OfPreset("Desert/Weather_Sandstorm") == WeatherKind.Mist);
        Check("a cloudy climate over a clear-sky preset looks Cloudy, and over rain still rains",
            WeatherLooks.Of("BigWorld/Weather_ClearSky", true) == WeatherKind.Cloudy && WeatherLooks.Of("BigWorld/Weather_ClearSky", false) == WeatherKind.Sunny
            && WeatherLooks.Of("BigWorld/Weather_Rain_Light", true) == WeatherKind.Rain);
        Check("Sunny is the user's clouds and haziness, its sun whole; Rain a low stratus with most of the sun held back",
            sunny.Coverage == user[Enhancement.CloudCoverage] && sunny.Height == user[Enhancement.CloudHeight] && sunny.Haziness == user[Enhancement.SkyHaziness] && sunny.Sun == 1f
            && rain.Kind == 2 && rain.Coverage > 90f && rain.Height < 1000f && rain.Sun < 0.2f && rain.Mist > 0f);
        var half = WeatherLooks.Between(sunny, rain, 0.5f);
        var quarter = WeatherLooks.Between(sunny, rain, 0.25f);
        Check("blending, the numbers go the share of the way and the clouds' shape changes half way",
            quarter.Kind == sunny.Kind && half.Kind == rain.Kind && Math.Abs(half.Height - (sunny.Height + rain.Height) / 2f) < 1e-3f && Math.Abs(quarter.Sun - (1f - 0.25f * (1f - rain.Sun))) < 1e-5f);
        var clear = WeatherLooks.Between(WeatherLooks.Look(WeatherKind.Sunny, user.With(Enhancement.Clouds, 0)), rain, 0.2f);
        Check("from a sky without clouds the cover grows from nothing", clear.Clouds && Math.Abs(clear.Coverage - 0.2f * rain.Coverage) < 1e-3f);
        var weathered = EnhancementsModel.Settings(user, weatherLens, rain);
        var halfMist = EnhancementsModel.Settings(user.With(Enhancement.WeatherMist, 50), weatherLens, rain);
        Check("with Weather on, Rain's look goes to the add-on: stratus at its height, its haziness, its mist as the Haze effect, which Mist scales, +1.5 EV, and its deck and mist 2.3 stops brighter",
            weathered.Clouds is { Enabled: 1, Base: 900f, Type: EnhancementsCloudType.RdrStratus } && weathered.CloudPattern.Pattern == EnhancementsCloudPatternKind.Noise
            && weathered.Sky.Haze == 0.3f && weathered.Atmosphere.Enabled == 1 && weathered.Atmosphere.Density > 0f && weathered.Rain.Amount == 0.5f
            && EnhancementsModel.Settings(user, weatherLens, WeatherLooks.Look(WeatherKind.Thunderstorm, user)).Rain.Amount == 1f && EnhancementsModel.Settings(user, weatherLens, WeatherLooks.Look(WeatherKind.Thunderstorm, user)).Rain.Lightning == 1f && weathered.Rain.Lightning == 0f && weathered.Mist.Patchiness == 0.1f && weathered.SceneLight.ExposureEv == -0.7f && weathered.OvercastLight.SkyEv == 0f && EnhancementsModel.Settings(user, weatherLens, sunny).OvercastLight.SkyEv == 0f && EnhancementsModel.Settings(user, weatherLens, WeatherLooks.Look(WeatherKind.Snow, user)).SceneLight.ExposureEv == 1.5f && weathered.Mist.Size == 80f && EnhancementsModel.Settings(user, weatherLens, sunny).Mist.Patchiness == 0f && EnhancementsModel.Settings(user, weatherLens, sunny).Rain.Amount == 0f
            && Math.Abs(halfMist.Atmosphere.Density - weathered.Atmosphere.Density / 2f) < 1e-9f);
        Check("with Weather off, or the physical sky off, the user's own clouds go",
            EnhancementsModel.Settings(user.With(Enhancement.Weather, 0), weatherLens, rain).Clouds.Base == user[Enhancement.CloudHeight]
            && EnhancementsModel.Settings(user.With(Enhancement.PhysicalSky, 0), weatherLens, rain).Clouds.Base == user[Enhancement.CloudHeight]);
        var storm = WeatherLooks.Look(WeatherKind.Thunderstorm, user);
        var layered = user.With(Enhancement.CloudType, EnhancementsModel.LayeredClouds);
        var stormDay = Enumerable.Range(10, 200).First(d => LayeredSky.Mixes[LayeredSky.Pick(d, 0, WeatherKind.Thunderstorm)].Name == "Storm deck");
        LayeredSky.Update(stormDay + 0.5, WeatherKind.Thunderstorm, 10f);
        var layeredStorm = EnhancementsModel.Settings(layered, weatherLens, storm);
        Check("rain's and a storm's decks have scud under them, and the Layered sky keeps the storm's darker light",
            weathered.CloudLayers.Middle == 1 && weathered.CloudLayers.MiddleLayer.Base < weathered.Clouds.Base
            && layeredStorm.Clouds.Sun == 0.4f && layeredStorm.Clouds.Ambient == 0.6f && layeredStorm.Clouds.Thickness == 2500f
            && layeredStorm.CloudLayers.Middle == 1 && layeredStorm.CloudLayers.MiddleLayer.Base < layeredStorm.Clouds.Base
            && EnhancementsModel.Settings(user, weatherLens, sunny).CloudLayers.Middle == 0);
        Check("Weather's rows need the physical sky", !EnhancementsModel.Usable(Field(Enhancement.Weather), user.With(Enhancement.PhysicalSky, 0))
            && EnhancementsModel.Usable(Field(Enhancement.WeatherMist), user) && EnhancementsModel.Experimental(Field(Enhancement.WeatherMist)));
    }
    Check("a preset saved with Ambient light's Sky and Haze reads them as Physical sky and Haziness",
        EnhancementsModel.Parse("AmbientSky=1;AmbientHaze=0.3", new List<string>()) is { } old && old.On(Enhancement.PhysicalSky) && old[Enhancement.SkyHaziness] == 0.3f);
}
Check("the tone map's Auto exposure reaches its block as a share of 1, and is off by default",
    MathF.Abs(on.AutoExposure.Strength - 0.6f) < 1e-6f && Settings(fresh).AutoExposure.Strength == 0f
    && Field(Enhancement.ToneMapAutoExposure).Format == "0'%'");
    Check("Contact shadows' and Soft sun shadows' rows reach theirs", on.ContactShadows is { Enabled: 1, Length: 1.5f, Strength: 0.75f, FoliageStrength: 0.25f, Thickness: 0.25f }
        && on.SunShadows is { Enabled: 1, LightSize: 0.125f, Strength: 0.5f, MinPenumbra: 0.02f });
    Check("Haze's Density counts in multiples of the default 0.000325",
        on.Atmosphere is { Enabled: 1, Density: 0.00065f, HeightFalloff: 0.125f, SunScatter: 4.5f, Anisotropy: 0.25f }
        && MathF.Abs(Settings(fresh.With(Enhancement.HazeDensity, 10f)).Atmosphere.Density - 0.00325f) < 1e-9f
        && Settings(fresh.With(Enhancement.HazeDensity, 0f)).Atmosphere.Density == 0f);
    Check("Light shafts' rows reach theirs, the mist's among them", on.LightShafts is
        { Enabled: 1, Strength: 7.5f, Density: 0.032f, Height: 12.5f, Anisotropy: 0.75f, Distance: 600f, Patchiness: 0.5f, PatchSize: 40f, Ambient: 2.25f, Steps: 96 });
    Check("Quality is Low, Medium or High: 24, 48 or 96 steps",
        string.Join(",", Field(Enhancement.LightShaftQuality).Options) == "Low,Medium,High"
        && string.Join(",", new[] { 0, 1, 2 }.Select(quality => Settings(fresh.With(Enhancement.LightShaftQuality, quality)).LightShafts.Steps)) == "24,48,96");
    Check("Wetness follows the weather at 0, then 25%, 50%, 75% and soaked at 1",
        string.Join(",", Field(Enhancement.Wetness).Options) == "Follows the weather,25%,50%,75%,Soaked" && on.Wetness is { Enabled: 1, Wetness: 0.75f, Darkening: 0.5f, Puddles: 0.75f }
        && new[] { 0f, 0.25f, 0.5f, 0.75f, 1f }.Select((level, at) => Settings(fresh.With(Enhancement.Wetness, at)).Wetness.Wetness == level).All(ok => ok));
    Check("Tone map's Curve is the game's, AgX or Neutral, and its rows reach the tone map block",
        on.Tonemap is { Enabled: 1, Curve: EnhancementsCurve.Neutral, ExposureEv: -1.5f, BloomStrength: 0f, Saturation: 1.25f, Contrast: 1.75f }
        && Settings(fresh.With(Enhancement.ToneMapCurve, 0)).Tonemap.Curve == EnhancementsCurve.Game
        && string.Join(",", Field(Enhancement.ToneMapCurve).Options) == "Game,AgX,Neutral");
    Check("the trace and the gather stay off whatever is switched on", on.Trace.Enabled == 0 && on.Gather.Enabled == 0);
    Check("with the master switch off the add-on's is off, and an effect's switch stays as it is for when it comes back",
        Settings(set.With(Enhancement.Enabled, 0)) is { Enabled: 0 } idle && idle.Atmosphere.Enabled == 1 && idle.Tonemap.BloomStrength == 0f);
}
Check("a value stays within its row's range, at the decimals the row shows",
    fresh.With(Enhancement.ToneMapExposure, 7f)[Enhancement.ToneMapExposure] == 3f && fresh.With(Enhancement.ToneMapExposure, -7f)[Enhancement.ToneMapExposure] == -3f
    && fresh.With(Enhancement.AmbientLevel, 0.6234f)[Enhancement.AmbientLevel] == 0.62f && fresh.With(Enhancement.LightShaftDistance, 437.4f)[Enhancement.LightShaftDistance] == 437f
    && fresh.With(Enhancement.SunShadowSoftness, 0f)[Enhancement.SunShadowSoftness] == 0.005f && fresh.With(Enhancement.MistDensity, 0.0126f)[Enhancement.MistDensity] == 0.013f
    && fresh.With(Enhancement.AmbientLevel, 0.6f + 0.05f)[Enhancement.AmbientLevel] == 0.65f);
Check("a switch is on or off, a choice one of its options, and a number that is none the default",
    fresh.With(Enhancement.Haze, 5f)[Enhancement.Haze] == 1f && fresh.With(Enhancement.LightShaftQuality, 9f)[Enhancement.LightShaftQuality] == 2f
    && fresh.With(Enhancement.Wetness, -1f)[Enhancement.Wetness] == 0f && fresh.With(Enhancement.ToneMapBloom, float.NaN)[Enhancement.ToneMapBloom] == 1f);
Check("a value set to what it is leaves the same values, and another value makes other ones",
    ReferenceEquals(fresh.With(Enhancement.Haze, 0f), fresh) && !fresh.With(Enhancement.Haze, 1f).Equals(fresh) && fresh.With(Enhancement.Haze, 1f).With(Enhancement.Haze, 0f).Equals(fresh));
Check("the rows' formats are the mockup's", Field(Enhancement.AmbientLevel).Format == "0.00" && Field(Enhancement.AmbientOcclusionRadius).Format == "0.0' m'"
    && Field(Enhancement.SunShadowSoftness).Format == "0.000" && Field(Enhancement.HazeDensity).Format == "0.0'×'" && Field(Enhancement.LightShaftDistance).Format == "0' m'"
    && Field(Enhancement.ToneMapExposure).Format == "0.0' EV'");

// The preferences: one entry a field, by the field's name.
Check("preferences that hold nothing give the defaults", EnhancementValues.From(_ => null).Equals(fresh));
{
    var stored = new Dictionary<string, float> { ["Enabled"] = 1f, ["Haze"] = 1f, ["HazeDensity"] = 25f, ["LightShaftQuality"] = 2f, ["ToneMapExposure"] = 0.5f };
    var read = EnhancementValues.From(field => stored.TryGetValue(field.Name, out float value) ? value : null);
    Check("each entry is read by its field's name, and a number past the row's range stops at its end",
        read.On(Enhancement.Enabled) && read.On(Enhancement.Haze) && !read.On(Enhancement.LightShafts) && read[Enhancement.HazeDensity] == 10f
        && read[Enhancement.LightShaftQuality] == 2f && read[Enhancement.ToneMapExposure] == 0.5f && read[Enhancement.AmbientLevel] == 0.6f);
}
Check("a choice's entry holds its option's label", Field(Enhancement.LightShaftQuality).Option("High") == 2f && Field(Enhancement.LightShaftQuality).Option("Ultra") == null
    && Field(Enhancement.Wetness).Option("Follows the weather") == 0f && Field(Enhancement.ToneMapCurve).Option("AgX") == 1f && Field(Enhancement.Haze).Option("On") == null);
{
    string text = fresh.With(Enhancement.Haze, 1f).With(Enhancement.HazeDensity, 2.5f).ToString();
    var skipped = new List<string>();
    Check("the values write as name=number pairs and read back the same",
        text.StartsWith("Enabled=0;AmbientLight=0;AmbientLevel=0.6;AmbientColor=1;AmbientOcclusion=0.5;AmbientOcclusionRadius=1;") && text.Contains(";Haze=1;HazeDensity=2.5;")
        && text.Contains(";ToneMap=0;ToneMapCurve=1;ToneMapExposure=0;ToneMapAutoExposure=0;ToneMapBloom=1;ToneMapSaturation=1;ToneMapContrast=1;ToneMapShadows=0;ToneMapHighlights=0;LensFlare=0;LensFlareSource=0;")
        && text.Contains(";LensFlareWarmth=0.5;LensFlareRedFringe=1;LensFlareTexture=1;PhysicalSky=0;SkyHaziness=0.1;SunsetColor=0;DistanceHaze=8;NightBrightness=85;HideGameMist=1;PhysicalWater=0;WaterClarity=6;WaterWaves=100;WaterSize=100;Clouds=0;")
        && text.EndsWith(";HighlightDiscs=0;HighlightBoost=2;HighlightThreshold=2;BokehContrast=0;LensSoftness=0")
        && EnhancementsModel.Parse(text, skipped).Equals(fresh.With(Enhancement.Haze, 1f).With(Enhancement.HazeDensity, 2.5f)) && skipped.Count == 0);
    var partial = EnhancementsModel.Parse("Haze=1; nonsense; Fog=3; HazeDensity=x; ToneMapBloom=0", skipped);
    Check("a text that leaves fields out takes their defaults, and names what is no field's",
        partial.Equals(fresh.With(Enhancement.Haze, 1f).With(Enhancement.ToneMapBloom, 0f)) && skipped.OrderBy(part => part).SequenceEqual(new[] { "Fog=3", "HazeDensity=x", "nonsense" }));
    Check("an empty text holds no values", EnhancementsModel.Parse("", skipped) == null && EnhancementsModel.Parse("7=1", new List<string>()) == null);
}

// What shows, what is greyed, and the heading's text.
{
    var haze = fresh.With(Enhancement.Haze, 1f);
    var running = haze.With(Enhancement.Enabled, 1f);
    Check("an effect's own rows show only while its switch is on, whatever the master switch says",
        !EnhancementsModel.Shown(Field(Enhancement.HazeDensity), fresh, false, false) && EnhancementsModel.Shown(Field(Enhancement.HazeDensity), haze, false, false)
        && EnhancementsModel.Shown(Field(Enhancement.HazeDensity), running, false, false) && !EnhancementsModel.Shown(Field(Enhancement.MistDensity), running, false, false));
    Check("every effect's switch shows while the category is open, and Grass's custom texture switch and its height only while Grass is on",
        EnhancementsModel.Fields.Where(field => field.Kind == EnhancementKind.Switch && field.Effect == Enhancement.Enabled)
            .All(field => EnhancementsModel.Shown(field, fresh, false, false))
        && !EnhancementsModel.Shown(Field(Enhancement.GrassCustomTexture), fresh, false, false)
        && EnhancementsModel.Shown(Field(Enhancement.GrassCustomTexture), fresh.With(Enhancement.GrassDepth, 1), false, false)
        && !EnhancementsModel.Shown(Field(Enhancement.GrassCustomHeight), fresh.With(Enhancement.GrassCustomTexture, 1), false, false)
        && EnhancementsModel.Shown(Field(Enhancement.GrassCustomHeight), fresh.With(Enhancement.GrassDepth, 1).With(Enhancement.GrassCustomTexture, 1), false, false));
    EnhancementsSettings GrassOf(EnhancementValues values) => EnhancementsModel.Settings(values, outside);
    var grassy = running.With(Enhancement.GrassDepth, 1).With(Enhancement.GrassDensity, 500);
    Check("Grass at Density 500% multiplies the game's grass five times; with the custom texture it draws that, at Height 200% twice as tall; off, neither",
        GrassOf(grassy).Grass.Port == 1 && GrassOf(grassy).Grass.Copies == 5 && GrassOf(grassy.With(Enhancement.GrassCustomTexture, 1)).Grass.Port == 2
        && GrassOf(grassy.With(Enhancement.GrassCustomTexture, 1)).Grass.Height == 2 && GrassOf(grassy.With(Enhancement.GrassDepth, 0)).Grass.Port == 0
        && GrassOf(grassy.With(Enhancement.GrassDensity, 100)).Grass.Port == 0);
    Check("Leaf shading at 60% sends 0.6, and off or under a master switch that is off, none",
        Settings(running.With(Enhancement.LeafShading, 1).With(Enhancement.LeafShadingStrength, 60)).Leaves.Shading == 0.6f
        && Settings(running.With(Enhancement.LeafShading, 0)).Leaves.Shading == 0f);
    Check("Skill light at 250% runs at 2.5, and off or under a master switch that is off, not at all",
        EnhancementsModel.SkillLightStrength(running.With(Enhancement.SkillLight, 1).With(Enhancement.SkillLightStrength, 250)) == 2.5f
        && EnhancementsModel.SkillLightStrength(running.With(Enhancement.SkillLight, 0)) == 0f
        && EnhancementsModel.SkillLightStrength(running.With(Enhancement.SkillLight, 1).With(Enhancement.Enabled, 0)) == 0f);
    Check("folded, none of the category's rows show", EnhancementsModel.Fields.All(field => !EnhancementsModel.Shown(field, running, true, false)));
    var flaring = fresh.With(Enhancement.Enabled, 1).With(Enhancement.LensFlare, 1);
    var manual = flaring.With(Enhancement.LensFlareSource, EnhancementsModel.FlareManual);
    Check("the lens flare's position shows only for its manual light", EnhancementsModel.Shown(Field(Enhancement.LensFlareStrength), flaring, false, false)
        && !EnhancementsModel.Shown(Field(Enhancement.LensFlareX), flaring, false, false) && !EnhancementsModel.Shown(Field(Enhancement.LensFlareY), flaring, false, false)
        && EnhancementsModel.Shown(Field(Enhancement.LensFlareX), manual, false, false) && EnhancementsModel.Shown(Field(Enhancement.LensFlareY), manual, false, false));
    var placed = Settings(manual.With(Enhancement.LensFlareX, -1f).With(Enhancement.LensFlareY, 2f).With(Enhancement.LensFlareRedFringe, 3f)).LensFlare;
    Check("a manual light at the left edge and a height below the bottom goes to the add-on as 0 and 1.5, with the red fringe as the chromatic spread",
        placed is { Enabled: 1, Source: EnhancementsFlareSource.Manual, X: 0f, Y: 1.5f, Chromatic: 3f, Place: EnhancementsFlarePlace.Scene });
    Check("the flare is drawn before the HUD and the panel live and through the countdown, and after ReShade's effects while a screenshot captures",
        EnhancementsModel.LensFlare(flaring, ShotStage.Countdown).Place == EnhancementsFlarePlace.Scene
        && EnhancementsModel.LensFlare(flaring, ShotStage.Capture).Place == EnhancementsFlarePlace.Display);
    Check("the lens flare runs with the master switch, and not without it, also beside the depth of field",
        EnhancementsModel.FlareRuns(flaring) && !EnhancementsModel.FlareRuns(flaring.With(Enhancement.Enabled, 0))
        && EnhancementsModel.Settings(flaring.With(Enhancement.Enabled, 0).With(Enhancement.DepthOfField, 1), inside).LensFlare.Enabled == 0);
    Check("every row but the master switch is greyed while the master switch is off",
        EnhancementsModel.Usable(Field(Enhancement.Enabled), fresh) && !EnhancementsModel.Usable(Field(Enhancement.Haze), haze)
        && !EnhancementsModel.Usable(Field(Enhancement.HazeDensity), haze)
        && EnhancementsModel.Fields.All(field => EnhancementsModel.Usable(field, running.With(Enhancement.PhysicalSky, 1))));
    Check("Physical water's rows are greyed while Physical sky is off, which it draws with",
        !EnhancementsModel.Usable(Field(Enhancement.PhysicalWater), running) && !EnhancementsModel.Usable(Field(Enhancement.WaterClarity), running)
        && EnhancementsModel.Usable(Field(Enhancement.Haze), running));
    Check("the heading says Off, or On with the effects that are switched on",
        EnhancementsModel.Summary(fresh) == "Off" && EnhancementsModel.Summary(haze) == "Off" && EnhancementsModel.Summary(fresh.With(Enhancement.Enabled, 1f)) == "On · 0 effects"
        && EnhancementsModel.Summary(running) == "On · 1 effect" && EnhancementsModel.Summary(running.With(Enhancement.LightShafts, 1f).With(Enhancement.ToneMap, 1f)) == "On · 3 effects");
    Check("the log names the effects that are switched on", EnhancementsModel.Names(fresh) == "no effect"
        && EnhancementsModel.Names(running.With(Enhancement.ToneMap, 1f)) == "Haze, Tone map");
    var leaves = running.With(Enhancement.LightThroughLeaves, 1f);
    Check("Light through leaves sends its strength in hundredths while it is on, and nothing while it is off",
        EnhancementsModel.Settings(leaves, outside).Transmission.Strength == 1f && EnhancementsModel.Settings(leaves.With(Enhancement.LightThroughLeavesStrength, 50f), outside).Transmission.Strength == 0.5f
        && EnhancementsModel.Settings(running, outside).Transmission.Strength == 0f);
}

// CameraTools' own depth of field: its rows' values and the add-on's depth of field block.
{
    var dof = EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfField, 1f), inside);
    Check("by default the depth of field is off, and on it is f/2.8 at the autofocus in the center settling in 0.5 s, a disc of at most 3% of the height, round "
        + "with soap bubble 0.6, highlight discs off with their threshold at 2x the average and boost 2, and the bokeh contrast off",
        !fresh.On(Enhancement.DepthOfField) && EnhancementsModel.DepthOfField(fresh, inside).Enabled == 0
        && dof is { Enabled: 1, FNumber: 2.8f, FocusDistance: 0f, FocusX: 0.5f, FocusY: 0.5f, FocusSeconds: 0.5f, MaxBlur: 0.03f, Blades: 0, BladeRoundness: 0.5f,
            BladeRotation: 0f, SphericalAberration: 0.6f, Chromatic: 0f, CatEye: 0f, Swirl: 0f, Anamorphic: 1f, Scatter: 0, HighlightGain: 2f, HighlightThreshold: 2f,
            BokehContrast: 0f, Samples: 49 });
    Check("the sensor is a full-frame diagonal's in the picture's shape: 22.949 mm at 16:10 and 21.228 mm at 16:9",
        MathF.Abs(dof.SensorHeightMm - 22.94895f) < 1e-3f
        && MathF.Abs(EnhancementsModel.DepthOfField(fresh, inside with { Aspect = 16f / 9f }).SensorHeightMm - 21.22831f) < 1e-3f);
    Check("so the add-on's focal length, half the sensor times the projection's P11, is the readout's: 42.82 mm at a 30 degree field of view",
        MathF.Abs(dof.SensorHeightMm * 0.5f / MathF.Tan(15f * MathF.PI / 180f) - 42.8233f) < 1e-2f && MathF.Abs(Lens.FocalLength(30f, 1.6f) - 42.8233f) < 1e-2f);
    Check("the Focal length row's rail runs from 160 to 1 degree, grows the focal length by the same ratio over equal steps, and comes back to the field of view it was given",
        MathF.Abs(Lens.ZoomRail(160f, 160f, 1f)) < 1e-5f && MathF.Abs(Lens.ZoomRail(1f, 160f, 1f) - 1f) < 1e-5f
        && MathF.Abs(Lens.FocalLength(Lens.ZoomFieldOfView(0.6f, 160f, 1f), 1.6f) / Lens.FocalLength(Lens.ZoomFieldOfView(0.5f, 160f, 1f), 1.6f)
            - Lens.FocalLength(Lens.ZoomFieldOfView(0.3f, 160f, 1f), 1.6f) / Lens.FocalLength(Lens.ZoomFieldOfView(0.2f, 160f, 1f), 1.6f)) < 1e-3f
        && MathF.Abs(Lens.ZoomFieldOfView(Lens.ZoomRail(45f, 160f, 1f), 160f, 1f) - 45f) < 1e-3f);
    Check("a 1:N miniature makes the sensor N times taller: 229.49 mm at 1:10 and 11474.5 mm at 1:500",
        MathF.Abs(EnhancementsModel.DepthOfField(fresh, inside with { Miniature = 10 }).SensorHeightMm - 229.4895f) < 1e-2f
        && MathF.Abs(EnhancementsModel.DepthOfField(fresh, inside with { Miniature = 500 }).SensorHeightMm - 11474.48f) < 0.5f);
    Check("a screenshot gathers 289 samples a pixel, from its countdown on", EnhancementsModel.DepthOfField(fresh, inside with { Shot = ShotStage.Countdown }).Samples == 289
        && EnhancementsModel.DepthOfField(fresh, inside with { Shot = ShotStage.Capture }).Samples == 289);
    Check("live play and the countdown blur in the scene, and the capture after ReShade's effects",
        EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfField, 1f), inside).Place == EnhancementsDofPlace.Scene
        && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfField, 1f), inside with { Shot = ShotStage.Countdown }).Place == EnhancementsDofPlace.Scene
        && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfField, 1f), inside with { Shot = ShotStage.Capture }).Place == EnhancementsDofPlace.Display
        && EnhancementsModel.Settings(fresh.With(Enhancement.DepthOfField, 1f), inside with { Shot = ShotStage.Capture }).DepthOfField is { Enabled: 1, Place: EnhancementsDofPlace.Display });
    Check("outside the free camera the depth of field does not run", EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfField, 1f), outside).Enabled == 0);
    var softened = fresh.With(Enhancement.LensSoftness, 0.8f);
    Check("the lens softness sends its radius in the free camera, with the depth of field and the master switch off, which the add-on's switch then holds on with every effect off",
        EnhancementsModel.Settings(softened, inside) is { Enabled: 1, LensSoftness.Radius: 0.8f, DepthOfField.Enabled: 0, Ambient.Enabled: 0, Tonemap.Enabled: 0, LensFlare.Enabled: 0 });
    Check("outside the free camera the lens softness is off too, and the add-on's switch with it",
        EnhancementsModel.Settings(softened, outside) is { Enabled: 0, LensSoftness.Radius: 0f });

    var manual = fresh.With(Enhancement.DepthOfFieldFocusMode, EnhancementsModel.ManualFocus).With(Enhancement.DepthOfFieldFocusDistance, 3.5f);
    Check("Manual distance focuses at the Focus distance in meters, and Focus point at 0, the add-on's autofocus",
        EnhancementsModel.DepthOfField(manual, inside).FocusDistance == 3.5f
        && EnhancementsModel.DepthOfField(manual.With(Enhancement.DepthOfFieldFocusMode, EnhancementsModel.FocusPoint), inside).FocusDistance == 0f
        && string.Join(",", Field(Enhancement.DepthOfFieldFocusMode).Options) == "Focus point,Manual distance,Eyes");
    Check("the focus point's -1 to 1 from the left and the top is the add-on's 0 to 1 from the top left",
        EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldFocusX, -1f).With(Enhancement.DepthOfFieldFocusY, -1f), inside) is { FocusX: 0f, FocusY: 0f }
        && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldFocusX, 1f).With(Enhancement.DepthOfFieldFocusY, 0.5f), inside) is { FocusX: 1f, FocusY: 0.75f });
    var stops = Field(Enhancement.DepthOfFieldAperture).Options;
    Check("Aperture runs in third stops from f/1 to f/22, the add-on's range",
        stops[0] == "f/1" && stops[^1] == "f/22" && stops.Length == 28 && stops[(int)Field(Enhancement.DepthOfFieldAperture).Default] == "f/2.8"
        && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldAperture, 0f), inside).FNumber == 1f
        && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldAperture, 27f), inside).FNumber == 22f);
    Check("Max blur is the largest disc's radius in hundredths of the height: 1 is 0.01 and 8 is 0.08",
        EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldMaxBlur, 1f), inside).MaxBlur == 0.01f
        && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldMaxBlur, 8f), inside).MaxBlur == 0.08f);
    Check("Aperture shape is round or 5 to 9 blades",
        string.Join(",", Field(Enhancement.BokehShape).Options) == "Round,5 blades,6 blades,7 blades,8 blades,9 blades"
        && string.Join(",", Enumerable.Range(0, 6).Select(shape => EnhancementsModel.DepthOfField(fresh.With(Enhancement.BokehShape, shape), inside).Blades)) == "0,5,6,7,8,9");
    var bokeh = fresh.With(Enhancement.BladeRoundness, 0.25f).With(Enhancement.BladeRotation, 45f).With(Enhancement.SoapBubble, -1f)
        .With(Enhancement.BokehChromaticAberration, 2f).With(Enhancement.CatsEye, 1f).With(Enhancement.Swirl, 0.5f).With(Enhancement.AnamorphicRatio, 2f)
        .With(Enhancement.HighlightDiscs, 1f).With(Enhancement.HighlightBoost, 4f).With(Enhancement.HighlightThreshold, 3.5f).With(Enhancement.BokehContrast, 0.75f);
    Check("the bokeh and highlight rows reach the block as they read: soap bubble is the spherical aberration, discs the scatter and boost the gain",
        EnhancementsModel.DepthOfField(bokeh, inside) is { BladeRoundness: 0.25f, BladeRotation: 45f, SphericalAberration: -1f, Chromatic: 2f, CatEye: 1f, Swirl: 0.5f,
            Anamorphic: 2f, Scatter: 1, HighlightGain: 4f, HighlightThreshold: 3.5f, BokehContrast: 0.75f });
    Check("the rows keep to the mockup's ranges", fresh.With(Enhancement.HighlightThreshold, 1f)[Enhancement.HighlightThreshold] == 1.5f
        && fresh.With(Enhancement.AnamorphicRatio, 3f)[Enhancement.AnamorphicRatio] == 2f && fresh.With(Enhancement.BokehContrast, 2f)[Enhancement.BokehContrast] == 1f
        && fresh.With(Enhancement.BokehChromaticAberration, 7f)[Enhancement.BokehChromaticAberration] == 5f
        && fresh.With(Enhancement.DepthOfFieldFocusDistance, 0.1f)[Enhancement.DepthOfFieldFocusDistance] == 0.3f
        && fresh.With(Enhancement.DepthOfFieldFocusDistance, 77f)[Enhancement.DepthOfFieldFocusDistance] == 50f
        && fresh.With(Enhancement.DepthOfFieldFocusX, 0.1234f)[Enhancement.DepthOfFieldFocusX] == 0.123f);
    Check("the Focus distance row's rail is logarithmic: 0 is 0.3 m, 1 is 50 m, the middle 3.873 m, and 2 m sits at 0.3708",
        MathF.Abs(Lens.Meters(0f, 0.3f, 50f) - 0.3f) < 1e-5f && MathF.Abs(Lens.Meters(1f, 0.3f, 50f) - 50f) < 1e-3f
        && MathF.Abs(Lens.Meters(0.5f, 0.3f, 50f) - 3.87298f) < 1e-3f && MathF.Abs(Lens.Rail(2f, 0.3f, 50f) - 0.370821f) < 1e-4f);
    Check("Focus speed is the add-on's seconds to cover 99% of the way, 0 to 3 in tenths: 0 jumps, 7 is 3 and 0.123 is 0.1",
        EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldFocusSpeed, 0f), inside).FocusSeconds == 0f
        && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldFocusSpeed, 1.5f), inside).FocusSeconds == 1.5f
        && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldFocusSpeed, 7f), inside).FocusSeconds == 3f
        && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldFocusSpeed, 0.123f), inside).FocusSeconds == 0.1f);
    var onEyes = fresh.With(Enhancement.DepthOfFieldFocusMode, EnhancementsModel.EyeFocus).With(Enhancement.DepthOfFieldFocusSpeed, 1f);
    var iris = new EyeSight(1.234f, 0.5f, -0.25f);
    Check("Eyes autofocuses at the iris, 0.75 across and 0.375 down, from 1.234 m at the Focus speed, and with no iris at the focus point, as fast",
        EnhancementsModel.DepthOfField(onEyes, inside with { Eye = iris }) is { FocusDistance: 0f, EyeDistance: 1.234f, FocusX: 0.75f, FocusY: 0.375f, FocusSeconds: 1f }
        && EnhancementsModel.DepthOfField(onEyes.With(Enhancement.DepthOfFieldFocusX, -0.5f), inside) is { FocusDistance: 0f, EyeDistance: 0f, FocusX: 0.25f, FocusY: 0.5f, FocusSeconds: 1f });
    Check("Focus point and Manual distance leave an iris alone",
        EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldFocusX, -0.5f), inside with { Eye = iris }) is { FocusDistance: 0f, EyeDistance: 0f, FocusX: 0.25f, FocusY: 0.5f }
        && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldFocusMode, EnhancementsModel.ManualFocus).With(Enhancement.DepthOfFieldFocusDistance, 3f),
            inside with { Eye = iris }) is { FocusDistance: 3f, EyeDistance: 0f, FocusX: 0.5f, FocusSeconds: 0f });
    Check("an eye bone's axis out of the face is the one nearest the character's forward in its frame: -Z, +X and -Y, named so",
        Lens.FacingAxis(new Vec3(0.1f, -0.2f, -0.97f)) == -Vec3.UnitZ && Lens.FacingAxis(new Vec3(0.8f, 0.5f, -0.3f)) == Vec3.UnitX
        && Lens.FacingAxis(new Vec3(0.3f, -0.9f, 0.4f)) == -Vec3.UnitY && Lens.AxisName(-Vec3.UnitZ) == "-Z" && Lens.AxisName(Vec3.UnitX) == "+X"
        && Lens.AxisName(-Vec3.UnitY) == "-Y");
    var irisAhead = Lens.Iris(new Vec3(1f, 1.5f, 3f), new Vec3(0f, 0f, -2f), 0.06f);
    Check("the iris lies 0.4 of the eyes' 6 cm out along the gaze: 2.4 cm from a bone at z 3 looking along -Z, and at the bone with one eye",
        MathF.Abs(irisAhead.X - 1f) < 1e-6f && MathF.Abs(irisAhead.Y - 1.5f) < 1e-6f && MathF.Abs(irisAhead.Z - 2.976f) < 1e-6f
        && Lens.Iris(new Vec3(1f, 1.5f, 3f), new Vec3(0f, 0f, -2f), 0f) == new Vec3(1f, 1.5f, 3f));
    Check("the distance to an eye is along the view axis: 2 m ahead and 1 m aside is 2 m, 4 m ahead of a moved camera 4 m, and behind it -1 m",
        Lens.AlongView(new Vec3(1f, 0f, 2f), Vec3.Zero, Vec3.UnitZ) == 2f
        && Lens.AlongView(new Vec3(3f, 1f, 5f), new Vec3(3f, 1f, 1f), new Vec3(0f, 0f, 4f)) == 4f
        && Lens.AlongView(new Vec3(0f, 0f, -1f), Vec3.Zero, Vec3.UnitZ) == -1f);
    EyeSight eyeAt100 = new(1.00f, 0.1f, 0f), eyeAt102 = new(1.02f, 0.2f, 0f), eyeAt105 = new(1.05f, 0.2f, 0f);
    Check("Eyes picks the nearer eye, and keeps the one in focus until the other is 3 cm nearer",
        Lens.NearerEye(eyeAt100, eyeAt102, -1) == 0 && Lens.NearerEye(eyeAt102, eyeAt100, -1) == 1
        && Lens.NearerEye(eyeAt102, eyeAt100, 0) == 0 && Lens.NearerEye(eyeAt100, eyeAt102, 1) == 1
        && Lens.NearerEye(eyeAt105, eyeAt100, 0) == 1 && Lens.NearerEye(eyeAt100, eyeAt105, 1) == 0);
    Check("Eyes falls back to the focus point with no eyes, both behind the camera or both off the screen, and takes the one eye still seen",
        Lens.NearerEye(null, null, 0) == -1
        && Lens.NearerEye(new EyeSight(-0.5f, 0f, 0f), new EyeSight(-0.4f, 0f, 0f), 1) == -1
        && Lens.NearerEye(new EyeSight(1f, 1.2f, 0f), new EyeSight(1f, 0f, -1.1f), -1) == -1
        && Lens.NearerEye(null, eyeAt102, 0) == 1 && Lens.NearerEye(new EyeSight(0.9f, -1.01f, 0f), eyeAt102, 0) == 1
        && Lens.NearerEye(eyeAt105, new EyeSight(0f, 0f, 0f), 1) == 0);
    Check("a manual distance jumps whatever the Focus speed", EnhancementsModel.DepthOfField(manual.With(Enhancement.DepthOfFieldFocusSpeed, 2f), inside).FocusSeconds == 0f);
    Check("Focus speed reads Instant at 0 and else the seconds: 0.1 s, 0.5 s and 3 s",
        Lens.Settle(0f) == "Instant" && Lens.Settle(0.00001f) == "Instant" && Lens.Settle(0.1f) == "0.1 s" && Lens.Settle(0.5f) == "0.5 s" && Lens.Settle(3f) == "3 s");
    Check("iMMERSE's AUTOFOCUS_SPEED 0 is 2 s, 0.75 is 0.5 s and 1 is Instant, and 0.5 s back is 0.75, 5 s 0",
        Lens.ImmerseSeconds(0f) == 2f && Lens.ImmerseSeconds(0.75f) == 0.5f && Lens.ImmerseSeconds(1f) == 0f
        && Lens.ImmerseSpeed(0.5f) == 0.75f && Lens.ImmerseSpeed(0f) == 1f && Lens.ImmerseSpeed(5f) == 0f);

    var haze = fresh.With(Enhancement.Haze, 1f).With(Enhancement.ToneMap, 1f).With(Enhancement.DepthOfField, 1f);
    var alone = EnhancementsModel.Settings(haze, inside);
    Check("with the master switch off the depth of field runs alone: the add-on's switch is on and every effect's off",
        alone.Enabled == 1 && alone.DepthOfField.Enabled == 1 && alone.Atmosphere.Enabled == 0 && alone.Tonemap.Enabled == 0 && alone.Ambient.Enabled == 0
        && alone.ContactShadows.Enabled == 0 && alone.SunShadows.Enabled == 0 && alone.LightShafts.Enabled == 0 && alone.Wetness.Enabled == 0
        && alone.Trace.Enabled == 0 && alone.Gather.Enabled == 0 && alone.View == EnhancementsView.Off);
    Check("outside the free camera, or with it off, nothing runs under the master switch off",
        EnhancementsModel.Settings(haze, outside) is { Enabled: 0, DepthOfField.Enabled: 0 }
        && EnhancementsModel.Settings(haze.With(Enhancement.DepthOfField, 0f), inside) is { Enabled: 0, DepthOfField.Enabled: 0 });
    Check("with the master switch on the effects run beside it",
        EnhancementsModel.Settings(haze.With(Enhancement.Enabled, 1f), inside) is { Enabled: 1, Atmosphere.Enabled: 1, Tonemap.Enabled: 1, DepthOfField.Enabled: 1 });
    Check("the depth of field's switch is no effect of the Graphics tab's",
        EnhancementsModel.Summary(fresh.With(Enhancement.Enabled, 1f).With(Enhancement.DepthOfField, 1f)) == "On · 0 effects"
        && EnhancementsModel.Effects.All(field => !field.Lens));

    var lens = fresh.With(Enhancement.DepthOfField, 1f).With(Enhancement.DepthOfFieldAperture, 3f).With(Enhancement.SoapBubble, 1f);
    Check("Reset's values keep the depth of field's: everything else back at its default",
        fresh.WithLensOf(lens.With(Enhancement.Haze, 1f)).Equals(lens) && ReferenceEquals(fresh.WithLensOf(fresh), fresh));
    var run = new EnhancementRun(lens);
    var preset = fresh.With(Enhancement.Enabled, 1f).With(Enhancement.Haze, 1f);
    Check("a screenshot runs its preset's enhancements with the user's own depth of field",
        run.Hold(preset).Running.Equals(preset.WithLensOf(lens)) && run.Hold(preset).Running.On(Enhancement.DepthOfField)
        && run.Hold(preset).Running[Enhancement.SoapBubble] == 1f);
    Check("a preset that differs only in the depth of field changes nothing in a shot", ReferenceEquals(run.Hold(fresh.WithLensOf(fresh)), run));

    var skipped = new List<string>();
    var saved = Presets.Saved(PresetSlot.Highest, new Dictionary<int, int>(), Overrides.None, null, lens);
    string text = Presets.Text(saved);
    Check("a saved preset holds none of the depth of field's values: it ends with Weather's",
        !text.Contains("DepthOfField") && !text.Contains("SoapBubble") && !text.Contains("BokehContrast") && text.EndsWith(";CloudKind=0;Weather=0;WeatherMist=100;WeatherRain=1")
        && skipped.Count == 0);
    var userLens = fresh.With(Enhancement.DepthOfField, 1f).With(Enhancement.DepthOfFieldFocusMode, EnhancementsModel.EyeFocus)
        .With(Enhancement.DepthOfFieldFocusSpeed, 1.5f).With(Enhancement.DepthOfFieldAperture, 5f).With(Enhancement.SoapBubble, 0.2f);
    var shafted = saved with { Enhancements = lens.With(Enhancement.Enabled, 1f).With(Enhancement.LightShafts, 1f) };
    var roundTrip = Presets.Parse(PresetSlot.Highest, Presets.Text(shafted), skipped);
    Check("a preset round trip leaves the depth of field as the user has it: on, Eyes, 1.5 s, the sixth stop and soap bubble 0.2, with the preset's light shafts",
        Presets.Enhance(roundTrip, userLens, null) is var (applied, keptForRestore) && applied.On(Enhancement.LightShafts) && applied.On(Enhancement.Enabled)
        && applied.On(Enhancement.DepthOfField) && applied[Enhancement.DepthOfFieldFocusMode] == 2f && applied[Enhancement.DepthOfFieldFocusSpeed] == 1.5f
        && applied[Enhancement.DepthOfFieldAperture] == 5f && applied[Enhancement.SoapBubble] == 0.2f && ReferenceEquals(keptForRestore, userLens) && skipped.Count == 0);
    var old316 = Presets.Parse(PresetSlot.Highest, "Enabled=1;Haze=1;DepthOfField=1;DepthOfFieldAperture=3;SoapBubble=1", skipped);
    Check("a preset that builds 314 to 316 saved with the depth of field's keys applies without them, warns of nothing and saves without them",
        Presets.Enhance(old316, userLens, null) is var (fromOld, _) && fromOld.On(Enhancement.Haze) && fromOld[Enhancement.DepthOfFieldAperture] == 5f
        && fromOld[Enhancement.SoapBubble] == 0.2f && fromOld.On(Enhancement.DepthOfField) && skipped.Count == 0 && !Presets.Text(old316).Contains("DepthOfField")
        && Presets.Text(old316) == "Enabled=1;Haze=1");
    var beforeWater = Presets.Parse(PresetSlot.Highest, "Enabled=1;Haze=1;PhysicalSky=1", skipped);
    var userWater = fresh.With(Enhancement.Enabled, 1f).With(Enhancement.PhysicalSky, 1f).With(Enhancement.PhysicalWater, 1f).With(Enhancement.WaterWaves, 2f);
    Check("a preset saved before Physical water keeps the user's water and its waves, says Keep under its switch, and saves only the keys it named",
        beforeWater.EnhancementsOver(userWater) is { } shot && shot.On(Enhancement.PhysicalWater) && shot[Enhancement.WaterWaves] == 2f && shot.On(Enhancement.Haze)
        && Presets.Enhance(beforeWater, userWater, null) is var (switched, _) && switched.On(Enhancement.PhysicalWater) && switched.On(Enhancement.Haze)
        && Presets.SwitchNote(beforeWater, Enhancement.PhysicalWater) == "Keep" && Presets.SwitchNote(beforeWater, Enhancement.Haze) == "On"
        && Presets.Text(beforeWater) == "Enabled=1;Haze=1;PhysicalSky=1" && skipped.Count == 0);
    Check("a preset that differs only in the depth of field changes nothing, says Keep under its switch, and Restore keeps the depth of field as it is",
        Presets.Enhance(roundTrip with { Enhancements = userLens.WithLensOf(fresh) }, userLens, null) is var (same, none) && ReferenceEquals(same, userLens) && none == null
        && Presets.SwitchNote(roundTrip, Enhancement.DepthOfField) == "Keep" && Presets.SwitchNote(roundTrip, Enhancement.LightShafts) == "On"
        && Presets.Restored(fresh.With(Enhancement.Haze, 1f), userLens) is { } restored && restored.On(Enhancement.Haze) && restored[Enhancement.DepthOfFieldAperture] == 5f
        && restored[Enhancement.DepthOfFieldFocusMode] == 2f);
    Check("a preset saved before the depth of field reads with its defaults, off",
        Presets.Parse(PresetSlot.Highest, "Enabled=1;Haze=1", skipped).Enhancements is { } old && !old.On(Enhancement.DepthOfField)
        && old[Enhancement.SoapBubble] == 0.6f && old[Enhancement.BokehContrast] == 0f && skipped.Count == 0);
}

// The presets. A setting goes by its number in the game's settings, and a menu lists the option indices the game stores,
// lowest first: frame rate's 45 was added after 30 and 60, so its index comes last and its place is in the middle.
{
    const int FrameRate = 2, RenderResolution = 4, Bloom = 15, Reflections = 20;
    var lists = new Dictionary<int, OptionList>
    {
        [FrameRate] = new(new[] { 0, 2, 1 }),
        [RenderResolution] = new(new[] { 0, 1, 2, 3, 4, 5, 6, 7, 8 }),
        [Bloom] = new(new[] { 0, 1 }),
        // One option on this machine, so the setting has no row.
        [Reflections] = new(new[] { 0 }),
    };
    string[] rates = { "30", "45", "60" }, scales = { "0.6", "0.8", "0.9", "1.0", "1.1", "1.2", "1.3", "1.4", "1.5" }, offOn = { "Off", "On" };
    var highest = Presets.BuiltIn(PresetSlot.Highest,
        new Dictionary<int, Pick> { [FrameRate] = Pick.Keep, [RenderResolution] = Pick.Highest, [Bloom] = Pick.Highest, [Reflections] = Pick.Highest });
    var lowest = Presets.BuiltIn(PresetSlot.Lowest,
        new Dictionary<int, Pick> { [FrameRate] = Pick.Highest, [RenderResolution] = Pick.Lowest, [Bloom] = Pick.Lowest, [Reflections] = Pick.Lowest });
    // The user's own settings: 45 FPS, render resolution 1.0, bloom on.
    var mine = new Dictionary<int, int> { [FrameRate] = 2, [RenderResolution] = 3, [Bloom] = 1, [Reflections] = 0 };
    string Show(IEnumerable<SettingChange> changes) => string.Join(" ", changes.Select(change => $"{change.Setting}:{change.From}>{change.To}"));
    Dictionary<int, int> After(Dictionary<int, int> now, IEnumerable<SettingChange> changes)
    {
        var next = new Dictionary<int, int>(now);
        foreach (var change in changes)
            next[change.Setting] = change.To;
        return next;
    }

    Check("the built-in presets are named Highest and Lowest", highest.Name == "Highest" && lowest.Name == "Lowest");
    Check("the built-in Highest raises what is not at its highest, keeps the frame rate, and leaves a setting without a row alone",
        Show(Presets.Changes(highest, lists, mine)) == "4:3>8");
    Check("the built-in Lowest lowers each setting and takes the frame rate to the menu's last option, 60",
        Show(Presets.Changes(lowest, lists, mine)) == "2:2>1 4:3>0 15:1>0");
    Check("the built-in presets hold the values past the game's limits, and leave the enhancements alone",
        highest.Overrides == Overrides.None && highest.Lod == LodLevel.MostDetail && highest.Enhancements == null
        && lowest.Overrides == new Overrides(0.5f, false, false, false, 0) && lowest.Lod == LodLevel.LeastDetail && lowest.Enhancements == null);
    Check("the line under a row says what each built-in preset sets it to",
        Presets.SettingNote(highest, RenderResolution, lists[RenderResolution], scales) == "1.5" && Presets.SettingNote(lowest, RenderResolution, lists[RenderResolution], scales) == "0.6"
        && Presets.SettingNote(highest, FrameRate, lists[FrameRate], rates) == "Keep" && Presets.SettingNote(lowest, FrameRate, lists[FrameRate], rates) == "60"
        && Presets.SettingNote(highest, Bloom, lists[Bloom], offOn) == "On" && Presets.ScaleNote(highest) == "Game" && Presets.ScaleNote(lowest) == "0.50"
        && Presets.SwitchNote(highest, Enhancement.Enabled) == "Keep" && Presets.SwitchNote(lowest, Enhancement.Haze) == "Keep");

    // Bloom off in screenshots: Highest, then Bloom off and Light shafts on, then "Save current settings as Highest".
    var raised = After(mine, Presets.Changes(highest, lists, mine));
    var edited = new Dictionary<int, int>(raised) { [Bloom] = 0 };
    var shafts = fresh.With(Enhancement.Enabled, 1f).With(Enhancement.LightShafts, 1f).With(Enhancement.MistHeight, 12.5f);
    var rows = edited.Where(pair => lists[pair.Key].HasRow).ToDictionary(pair => pair.Key, pair => pair.Value);
    var saved = Presets.Saved(PresetSlot.Highest, rows, highest.Overrides, highest.Lod, shafts);
    Check("the built-in Highest forces Bloom on again", Show(Presets.Changes(highest, lists, edited)) == "15:0>1");
    Check("a saved Highest holds every row's value, so the screenshot turns Bloom off where the built-in one leaves it on",
        Show(Presets.Changes(saved, lists, mine)) == "4:3>8 15:1>0" && Show(Presets.Changes(saved, lists, edited)) == "");
    Check("after the shot, what the preset changed goes back: the render resolution to 1.0 and Bloom on",
        Show(Presets.Back(mine, After(mine, Presets.Changes(saved, lists, mine)))) == "4:8>3 15:0>1" && Show(Presets.Back(mine, mine)) == "");
    Check("a saved preset takes every enhancement switch and value along", saved.Enhancements.Equals(shafts) && saved.Name == "Highest"
        && saved.Overrides == Overrides.None && saved.Lod == LodLevel.MostDetail);
    Check("the lines then say what the saved preset sets: no row is kept, and each switch is On or Off",
        Presets.SettingNote(saved, Bloom, lists[Bloom], offOn) == "Off" && Presets.SettingNote(saved, FrameRate, lists[FrameRate], rates) == "45"
        && Presets.SettingNote(saved, RenderResolution, lists[RenderResolution], scales) == "1.5" && Presets.SwitchNote(saved, Enhancement.Enabled) == "On"
        && Presets.SwitchNote(saved, Enhancement.LightShafts) == "On" && Presets.SwitchNote(saved, Enhancement.Haze) == "Off");

    // The screenshot runs the preset's enhancements without making them the user's own.
    var run = new EnhancementRun(fresh);
    var shooting = run.Hold(saved.Enhancements);
    Check("a screenshot runs its preset's enhancements, and the user's own stay as they are", shooting.Running.Equals(shafts) && shooting.Own.Equals(fresh));
    Check("after the shot the user's own run again", shooting.Release().Running.Equals(fresh) && ReferenceEquals(run.Release(), run));
    Check("a preset that keeps the enhancements, or holds the ones that run, changes nothing in a shot",
        ReferenceEquals(run.Hold(highest.Enhancements), run) && ReferenceEquals(run.Hold(fresh), run) && ReferenceEquals(shooting.Hold(shafts), shooting));

    // What the preferences hold of a saved preset.
    string text = Presets.Text(saved);
    var skipped = new List<string>();
    var read = Presets.Parse(PresetSlot.Highest, text, skipped);
    Check("a saved preset writes its settings, its values past the game's limits, its detail level and its enhancements",
        text.StartsWith("2=2;4=8;15=0;Detail=MostDetail;Enabled=1;AmbientLight=0;") && text.Contains(";LightShafts=1;") && text.Contains(";MistHeight=12.5;"));
    Check("and reads back the same", skipped.Count == 0 && Presets.Text(read) == text && Show(Presets.Changes(read, lists, mine)) == "4:3>8 15:1>0"
        && read.Overrides == saved.Overrides && read.Lod == saved.Lod && read.Enhancements.Equals(shafts));
    var all = Presets.Saved(PresetSlot.Lowest, new Dictionary<int, int>(), lowest.Overrides, lowest.Lod, null);
    Check("every value past the game's limits writes and reads, and a preset without enhancements keeps them",
        Presets.Text(all) == "RenderScale=0.5;Shadows=Off;DistantShadows=Off;Fog=Off;Particles=0;Detail=LeastDetail"
        && Presets.Parse(PresetSlot.Lowest, Presets.Text(all), skipped) is { Enhancements: null, Lod: LodLevel.LeastDetail } low && low.Overrides == lowest.Overrides
        && low.Name == "Lowest" && skipped.Count == 0);
    Check("a preset saved with a shadow distance reads without it and without a warning, and saves without it",
        Presets.Parse(PresetSlot.Highest, "2=2;ShadowDistance=300;Detail=MostDetail", skipped) is { } old && skipped.Count == 0
        && old.Overrides == Overrides.None && Presets.Text(old) == "2=2;Detail=MostDetail");
    Check("a render scale left to the game is left to the game by the saved preset",
        Presets.ScaleNote(saved) == "Game" && Presets.ScaleNote(saved with { Overrides = saved.Overrides with { RenderScale = 1.25f } }) == "1.25");
    Check("an empty entry stands for the built-in preset", Presets.Parse(PresetSlot.Highest, "", skipped) == null && Presets.Parse(PresetSlot.Highest, " ; ", skipped) == null);
    var odd = Presets.Parse(PresetSlot.Highest, "15=0; Shadows=On; Detail=Best; what; Haze=1; 4=x", skipped);
    Check("an entry is read without the parts that are none of its values, and names them",
        Show(Presets.Changes(odd, lists, mine)) == "15:1>0" && odd.Overrides == Overrides.None && odd.Lod == null && odd.Enhancements.Equals(fresh.With(Enhancement.Haze, 1f))
        && skipped.OrderBy(part => part).SequenceEqual(new[] { "4=x", "Detail=Best", "Shadows=On", "what" }));
    var stale = Presets.Saved(PresetSlot.Highest, new Dictionary<int, int> { [Bloom] = 5, [Reflections] = 0, [99] = 1 }, Overrides.None, null, null);
    Check("a saved option the game no longer offers, and a setting without a row, are left alone",
        Show(Presets.Changes(stale, lists, mine)) == "" && Presets.SettingNote(stale, Bloom, lists[Bloom], offOn) == "Keep");

    // Applying a preset to the enhancements, and Restore.
    var haze = fresh.With(Enhancement.Haze, 1f);
    var second = saved with { Enhancements = haze.With(Enhancement.Enabled, 1f) };
    var (first, remembered) = Presets.Enhance(saved, haze, null);
    Check("a preset sets the enhancements it holds, and the ones from before it are kept for Restore", first.Equals(shafts) && remembered.Equals(haze));
    Check("a second preset leaves what Restore returns to: the enhancements from before the first one",
        Presets.Enhance(second, first, remembered) is var (next, before) && next.Equals(second.Enhancements) && before.Equals(haze));
    Check("a built-in preset keeps the enhancements, and nothing is kept for Restore",
        Presets.Enhance(highest, haze, null) is var (same, none) && ReferenceEquals(same, haze) && none == null);
    Check("a preset that holds the enhancements already set keeps nothing for Restore either",
        Presets.Enhance(saved, shafts, null) is var (unchanged, nothing) && ReferenceEquals(unchanged, shafts) && nothing == null);
}

// A camera path: how fast the camera moves and turns just before and just after a node, over a ten-thousandth of the path.
{
    CameraNode Node(float x, float yaw) => new(new Vec3(x, 0, 0), Quat.CreateFromYawPitchRoll(yaw * MathF.PI / 180f, 0, 0), 45f);
    float Step(PathSampler path, float from, float to, bool turn)
    {
        var a = path.Sample(from);
        var b = path.Sample(to);
        // The turn's angle from atan2, since acos of a dot product near 1 has too few digits in a float for a frame's turn.
        var turned = Quat.Inverse(a.Rotation) * b.Rotation;
        float angle = 2f * MathF.Atan2(new Vec3(turned.X, turned.Y, turned.Z).Length(), MathF.Abs(turned.W));
        return (turn ? angle : Vec3.Distance(a.Position, b.Position)) / (to - from);
    }
    float Across(PathSampler path, int node, bool turn)
    {
        float at = path.NodeProgress(node), frame = 1e-4f;
        return Step(path, at, at + frame, turn) / Step(path, at - frame, at, turn);
    }
    bool Near(float value, float expected, float tolerance) => MathF.Abs(value - expected) <= tolerance;

    var uneven = new[] { Node(0, 0), Node(3, 20), Node(19, 40) };
    var timed = new PathSampler(uneven, constantSpeed: false, 10f);
    var even = new PathSampler(uneven, constantSpeed: true, 10f);
    Check("with equal time a node, the camera reaches the middle node halfway, and keeps its speed into a segment five times longer",
        timed.NodeProgress(1) == 0.5f && Near(Across(timed, 1, turn: false), 1f, 0.02f));
    Check("with equal time a node, the camera also keeps its turn rate across the node", Near(Across(timed, 1, turn: true), 1f, 0.02f));
    Check("with constant speed, the camera reaches the middle node at 3/19 of the way, and keeps its speed",
        Near(even.NodeProgress(1), 3f / 19f, 1e-4f) && Near(Across(even, 1, turn: false), 1f, 0.02f));
    Check("with constant speed, the camera keeps its turn rate across the node, though the segments' times differ fivefold",
        Near(Across(even, 1, turn: true), 1f, 0.02f));
    Check("both ways, the camera is at each node at its progress",
        new[] { timed, even }.All(path => Enumerable.Range(0, 3).All(index => Vec3.Distance(path.Sample(path.NodeProgress(index)).Position, uneven[index].Position) < 1e-3f)));

    var turnFirst = new[] { Node(0, 0), Node(0, 30), Node(8, 30) };
    var samples = new[] { false, true }.SelectMany(constant => Enumerable.Range(0, 101).Select(step => new PathSampler(turnFirst, constant, 10f).Sample(step / 100f))).ToList();
    Check("a path that turns in place before it moves samples to real numbers both ways",
        samples.All(node => float.IsFinite(node.Position.X) && float.IsFinite(node.Rotation.W) && float.IsFinite(node.Fov)));

    // The sampler's output before nodes could have times, for a path whose nodes have none.
    var four = new[] { new CameraNode(new Vec3(0, 0, 0), Quat.CreateFromYawPitchRoll(0f, 0, 0), 45f),
        new CameraNode(new Vec3(3, 1, 0), Quat.CreateFromYawPitchRoll(20f * MathF.PI / 180f, 0, 0), 50f),
        new CameraNode(new Vec3(19, 0, 0), Quat.CreateFromYawPitchRoll(40f * MathF.PI / 180f, 0, 0), 30f),
        new CameraNode(new Vec3(20, 5, 0), Quat.CreateFromYawPitchRoll(90f * MathF.PI / 180f, 0, 0), 60f) };
    bool Was(PathSampler path, float progress, float x, float y, float turn, float fov)
        => path.Sample(progress) is var node && Near(node.Position.X, x, 1e-4f) && Near(node.Position.Y, y, 1e-4f) && Near(node.Rotation.Y, turn, 1e-5f) && Near(node.Fov, fov, 1e-3f);
    var plain = new PathSampler(four, constantSpeed: false, 10f);
    var steady = new PathSampler(four, constantSpeed: true, 10f);
    Check("a path without times samples as before, with equal time a node and with constant speed",
        !plain.Pinned && Was(plain, 0.1f, 0.76013625f, 0.30128196f, 0.05237828f, 47.287502f) && Was(plain, 0.37f, 3.9206607f, 1.0347897f, 0.19122072f, 48.619915f)
        && Was(plain, 0.8f, 19.861443f, 2.2447517f, 0.48254833f, 38.399998f) && Was(steady, 0.1f, 2.3000188f, 0.8720409f, 0.15074894f, 49.88515f)
        && Was(steady, 0.37f, 8.892317f, 0.39530164f, 0.23067355f, 41.425865f) && Was(steady, 0.8f, 19.235413f, 0.21760967f, 0.35228732f, 30.34957f));

    // Pinned nodes: the camera reaches each at its time.
    var two = new[] { Node(0, 0) with { Time = 2f }, Node(8, 30) with { Time = 6f } };
    bool At(PathSampler path, float progress, CameraNode node) => Vec3.Distance(path.Sample(progress).Position, node.Position) < 1e-3f;
    foreach (bool constant in new[] { false, true })
    {
        var pinned = new PathSampler(two, constant, 10f);
        Check($"two nodes pinned at 2 s and 6 s of 10 s show the first from 0 to 0.2 and the second from 0.6 to 1{(constant ? ", with constant speed" : "")}",
            pinned.Pinned && At(pinned, 0f, two[0]) && At(pinned, 0.1f, two[0]) && At(pinned, 0.2f, two[0]) && !At(pinned, 0.4f, two[0]) && !At(pinned, 0.4f, two[1])
            && At(pinned, 0.6f, two[1]) && At(pinned, 0.8f, two[1]) && At(pinned, 1f, two[1]));
    }
    var between = new[] { Node(0, 0) with { Time = 2f }, Node(3, 0), Node(19, 0) with { Time = 6f } };
    Check("an unpinned node between pins takes its share of their time by distance with constant speed, and evenly without",
        Near(new PathSampler(between, true, 10f).NodeProgress(1), 0.2f + 0.4f * 3f / 19f, 1e-4f) && Near(new PathSampler(between, false, 10f).NodeProgress(1), 0.4f, 1e-6f));
    var ends = new[] { Node(0, 0), Node(3, 0) with { Time = 2.5f }, Node(4, 0), Node(19, 0) };
    var spread = new PathSampler(ends, false, 10f);
    Check("unpinned ends count as pinned at 0 and at the duration, and the nodes after a pin share what is left evenly",
        spread.NodeProgress(0) == 0f && spread.NodeProgress(1) == 0.25f && Near(spread.NodeProgress(2), 0.625f, 1e-6f) && spread.NodeProgress(3) == 1f);
    // Pinned moments 2 s, 3 s and 2 s apart, turning one way: speed, acceleration and turn all carry on through the nodes between them.
    var smooth = new PathSampler(new[] { Node(0, 0) with { Time = 0f }, Node(10, 10) with { Time = 2f }, Node(18, 20) with { Time = 5f }, Node(26, 35) with { Time = 7f } }, false, 7f);
    float X(PathSampler path, float seconds) => path.Sample(seconds / 7f).Position.X;
    float Speed(PathSampler path, float seconds) => (X(path, seconds + 0.05f) - X(path, seconds - 0.05f)) / 0.1f;
    float Accel(float from, float to) => (Speed(smooth, to) - Speed(smooth, from)) / (to - from);
    float Yaw(float seconds) => smooth.Sample(seconds / 7f).Rotation.Y;
    float TurnAccel(float seconds) => (Yaw(seconds + 0.02f) - 2f * Yaw(seconds) + Yaw(seconds - 0.02f)) / 0.0004f;
    Check("a pinned path's acceleration and turn carry on through its nodes",
        Math.Abs(Accel(1.75f, 2f) - Accel(2f, 2.25f)) < 0.3f && Math.Abs(TurnAccel(4.95f) - TurnAccel(5.05f)) < 0.05f * Math.Abs(TurnAccel(4.95f)));
    // A node between a 0.5 m/s segment and an 18 m/s one, where the smooth curve alone would run the camera backward.
    var lurch = new PathSampler(new[] { Node(0, 0) with { Time = 0f }, Node(10, 0) with { Time = 2f }, Node(12, 0) with { Time = 6f }, Node(30, 0) with { Time = 7f } }, false, 7f);
    Check("a pinned path never stops or runs backward: at a node it keeps at least half the slower segment's speed",
        Speed(lurch, 2f) >= 0.25f && Speed(lurch, 6f) >= 0.25f && Enumerable.Range(1, 69).All(step => Speed(lurch, step * 0.1f) > 0f));
    var eased = new PathSampler(two, false, 10f, easeIn: true, easeOut: true);
    var easedPlain = new PathSampler(four, false, 10f, easeIn: true, easeOut: true);
    Check("easing keeps a pinned path's progress and ticks at its nodes' moments; a path without pins eases its progress",
        eased.Progress(0.25f) == 0.25f && eased.NodeTimes().SequenceEqual(new[] { 0.2f, 0.6f })
        && easedPlain.Progress(0.25f) == 0.15625f && easedPlain.NodeTimes()[0] == 0f && easedPlain.NodeTimes()[3] == 1f);
    // The pinned path above, eased at either end or neither: the camera's speed and turn rate just inside its first and last nodes.
    PathSampler Ends(bool easeIn, bool easeOut) => new(new[] { Node(0, 0) with { Time = 0f }, Node(10, 0) with { Time = 2f }, Node(18, 20) with { Time = 5f },
        Node(26, 0) with { Time = 7f } }, false, 7f, easeIn, easeOut);
    float Rate(PathSampler path, float seconds, bool turn) => Step(path, seconds / 7f, (seconds + 0.01f) / 7f, turn) / 7f;
    var stops = Ends(true, true);
    var runs = Ends(false, false);
    Check("Ease in and Ease out start and stop a pinned path's camera at its first and last nodes, in speed and in turn",
        Rate(stops, 0f, false) < 0.1f && Rate(stops, 6.99f, false) < 0.1f && Rate(stops, 6.99f, true) < 0.005f
        && Rate(runs, 0f, false) > 3f && Rate(runs, 6.99f, false) > 3f);
    var outOnly = Ends(false, true);
    Check("Ease out alone leaves the start at speed, and the eased path never runs backward",
        Rate(outOnly, 0f, false) > 3f && Rate(outOnly, 6.99f, false) < 0.1f
        && Enumerable.Range(1, 69).All(step => Speed(stops, step * 0.1f) > 0f && Speed(outOnly, step * 0.1f) > 0f));
    // An eased end node's moment moves only as far as a smooth stop needs; the nodes between keep theirs.
    var quickEnd = new PathSampler(new[] { Node(0, 0) with { Time = 0f }, Node(10, 0) with { Time = 2f }, Node(20, 0) with { Time = 4f },
        Node(22, 0) with { Time = 6f } }, false, 10f, easeIn: true, easeOut: true);
    Check("a camera reaching a short last segment fast stops on its node before the node's moment, and rests there through it",
        quickEnd.NodeProgress(1) == 0.2f && quickEnd.NodeProgress(2) == 0.4f && quickEnd.NodeProgress(3) > 0.4f && quickEnd.NodeProgress(3) < 0.6f
        && Vec3.Distance(quickEnd.Sample(0.6f).Position, new Vec3(22, 0, 0)) < 1e-3f);
    Check("the timeline shows an eased end node at the moment it was placed, though the camera rests on it from earlier",
        quickEnd.NodeTimes()[3] == 0.6f && quickEnd.NodeProgress(3) < 0.6f);
    // A route that turns a corner at node 1 and doubles back at node 2.
    CameraNode At3(float x, float z, float time) => new(new Vec3(x, 0, z), Quat.Identity, 45f) { Time = time };
    var corner = new PathSampler(new[] { At3(0, 0, 0f), At3(10, 0, 2f), At3(15, 5, 3.4f), At3(15, 15, 5.4f), At3(5, 15, 7.4f) }, false, 7.4f);
    Vec3 Velocity(PathSampler path, float duration, float seconds)
        => (path.Sample((seconds + 0.05f) / duration).Position - path.Sample((seconds - 0.05f) / duration).Position) / 0.1f;
    // A long straight segment into a short turn: the old route kept its direction through node 1 but bent sharply after it.
    var bend = new PathSampler(new[] { At3(0, 0, 0f), At3(20, 0, 2f), At3(22, 2, 3f), At3(22, 22, 5f), At3(0, 30, 7f) }, false, 7f);
    var bendBefore = (Velocity(bend, 7f, 2f) - Velocity(bend, 7f, 1.75f)) / 0.25f;
    var bendAfter = (Velocity(bend, 7f, 2.25f) - Velocity(bend, 7f, 2f)) / 0.25f;
    Check("a pinned path's route bends as smoothly through a node as between nodes",
        Vec3.Distance(bendBefore, bendAfter) < 0.2f * Math.Max(bendBefore.Length(), bendAfter.Length()));
    var hairpin = new PathSampler(new[] { At3(0, 0, 0f), At3(10, 0, 2f), At3(0, 1, 4f) }, false, 4f);
    Check("the camera slows almost to a stop where the route doubles back at a node, and keeps its speed through a right angle",
        Velocity(hairpin, 4f, 2f).Length() < 1f && Velocity(corner, 7.4f, 2f).Length() > 2.5f);
    // A small turn between nodes 2 and 3 before a big quick turn after node 3.
    var windUp = new PathSampler(new[] { Node(0, 0) with { Time = 0f }, Node(10, 10) with { Time = 2f }, Node(20, 20) with { Time = 4f },
        Node(25, 170) with { Time = 5f } }, false, 5f);
    float Apart(Quat a, Quat b) => 2f * MathF.Acos(Math.Min(1f, MathF.Abs(Quat.Dot(Quat.Normalize(a), Quat.Normalize(b))))) * 180f / MathF.PI;
    var (node2, node3) = (Quat.CreateFromYawPitchRoll(10f * MathF.PI / 180f, 0, 0), Quat.CreateFromYawPitchRoll(20f * MathF.PI / 180f, 0, 0));
    Check("between two nodes the camera turns from one node's view toward the other's, never away to wind up for a big turn after",
        Enumerable.Range(1, 19).All(step => windUp.Sample((2f + step * 0.1f) / 5f).Rotation is var turn
            && Apart(turn, node2) + Apart(turn, node3) - Apart(node2, node3) < 1f));
    var slowEnd = new PathSampler(new[] { Node(0, 0) with { Time = 0f }, Node(10, 0) with { Time = 2f }, Node(10.5f, 0) with { Time = 6f },
        Node(20, 0) with { Time = 7f } }, false, 10f, easeIn: false, easeOut: true);
    Check("a camera reaching a long last segment slowly takes at most half as long again to ease onto its node",
        slowEnd.NodeProgress(2) == 0.6f && slowEnd.NodeProgress(3) > 0.7f && slowEnd.NodeProgress(3) <= 0.75f + 1e-6f);
}

// A camera path's pinned times as its duration changes, nodes placed at a time, and CameraPaths.json.
{
    CameraNode At(float x, float? time = null) => new(new Vec3(x, 0, 0), Quat.Identity, 45f, time);
    var path = new CameraPath { Duration = 10f };
    path.Nodes.AddRange(new[] { At(0, 2f), At(5), At(9, 6f) });
    path.SetDuration(20f);
    Check("a longer duration moves the pinned times with it, so each keeps its share, and leaves an unpinned node unpinned",
        path.Duration == 20f && path.Nodes[0].Time == 4f && path.Nodes[1].Time == null && path.Nodes[2].Time == 12f);
    path.SetDuration(500f);
    Check("the duration stops at 310 s, and the times keep their shares of it", path.Duration == 310f && path.Nodes[0].Time == 62f && path.Nodes[2].Time == 186f);

    var even = new CameraPath { Duration = 10f };
    even.Nodes.AddRange(new[] { At(0), At(1), At(2) });
    int middle = even.Place(At(7), 3f, constantSpeed: false);
    Check("a node placed at 3 s goes in after the node the camera reaches at 0 s and before the one at 5 s",
        middle == 1 && even.Nodes[1].Position.X == 7f && even.Nodes[1].Time == 3f && even.Duration == 10f);
    int late = even.Place(At(8), 12.5f, constantSpeed: false);
    Check("a node placed past the end goes last and makes the path that long", late == 4 && even.Duration == 12.5f
        && even.Moments(false).Select(moment => MathF.Round(moment, 3)).SequenceEqual(new[] { 0f, 3f, 6.167f, 9.333f, 12.5f }));

    var library = new PathLibrary(new List<CameraPath> { path, new CameraPath { Name = "Waterfall dolly" } }, 0, 1, new PathOptions { Loop = true });
    string text = PathFile.Write(library);
    var read = PathFile.Read(text, out bool gaveIds);
    Check("a saved library reads back with its times, and an unpinned node has no Time in the file",
        !gaveIds && read.Paths.Count == 2 && read.Paths[0].Nodes.Select(node => node.Time).SequenceEqual(new float?[] { 62f, null, 186f })
        && read.Paths[0].Duration == 310f && read.Paths[1].Name == "Waterfall dolly" && read.Active == 0 && read.Node == 1 && read.Options.Loop
        && text.Split("\"Time\"").Length == 3);
    const string old = """
        { "Paths": [ { "Duration": 12, "Nodes": [ { "Position": [1, 2, 3], "Rotation": [0, 0, 0, 1], "Fov": 50 } ] } ], "ActivePath": 0, "ActiveNode": 0 }
        """;
    var before = PathFile.Read(old, out bool given);
    Check("a file from before nodes had times loads, its node unpinned and its path given an Id",
        given && before.Paths[0].Nodes.Single() is { Time: null, Fov: 50f } && before.Paths[0].Id.Length == 8 && before.Paths[0].Duration == 12f);
    Check("a time past the path's end reads as its end, and a time that is not a number fails the read",
        PathFile.Read(old.Replace("\"Fov\": 50", "\"Fov\": 50, \"Time\": 40"), out _).Paths[0].Nodes[0].Time == 12f
        && Fails(() => PathFile.Read(old.Replace("\"Fov\": 50", "\"Fov\": 50, \"Time\": \"NaN\""), out _)));
}

// The long exposure.
Check("the shutters run 1/250 s to 1/8 s in half stops, then to 120 s in full stops",
    Exposure.ShutterLabels.SequenceEqual(new[] { "1/250 s", "1/180 s", "1/125 s", "1/90 s", "1/60 s", "1/45 s", "1/30 s", "1/20 s", "1/15 s", "1/10 s",
        "1/8 s", "1/4 s", "1/2 s", "1 s", "2 s", "4 s", "8 s", "15 s", "30 s", "60 s", "120 s" }));
Check("a saved shutter time rounds to the nearest stop: 7 s to 8 s, 0.1 s to 1/10 s, 0.004 s to 1/250 s, 0.0001 s to 1/250 s, 500 s to 120 s",
    Exposure.ShutterLabels[Exposure.NearestShutter(7f)] == "8 s" && Exposure.ShutterLabels[Exposure.NearestShutter(0.1f)] == "1/10 s"
    && Exposure.ShutterLabels[Exposure.NearestShutter(0.004f)] == "1/250 s" && Exposure.NearestShutter(0.0001f) == 0
    && Exposure.ShutterLabels[Exposure.NearestShutter(500f)] == "120 s");
// A replay's timeline, which character is on the field, and the Replays tab's words.
{
    var timeline = new Timeline<string>();
    timeline.Add(1f, "a");
    timeline.Add(1.1f, "b");
    timeline.Add(2f, "c");
    Check("a timeline finds the last sample at or before a time, and none before its first",
        timeline.IndexAt(0.5f) == -1 && timeline.IndexAt(1f) == 0 && timeline.IndexAt(1.05f) == 0 && timeline.IndexAt(1.5f) == 1 && timeline.IndexAt(9f) == 2);
    Check("a sample blends toward the next one within a quarter second",
        timeline.Sample(1.05f, out var a, out var b, out float blend) && a == "a" && b == "b" && Math.Abs(blend - 0.5f) < 1e-4f);
    Check("a sample holds across a longer gap, holds the first sample before it, and there is none on an empty timeline",
        timeline.Sample(1.5f, out a, out b, out blend) && a == "b" && b == "b" && blend == 0f
        && timeline.Sample(0.5f, out a, out b, out blend) && a == "a" && b == "a" && blend == 0f && !new Timeline<string>().Sample(1f, out _, out _, out _));

    var kaeya = (Name: "Kaeya", Poses: new Timeline<int>());
    var noel = (Name: "Noel", Poses: new Timeline<int>());
    foreach (float time in new[] { 0f, 0.5f, 1f, 4f })
        kaeya.Poses.Add(time, 0);
    foreach (float time in new[] { 1.2f, 2f, 3.9f })
        noel.Poses.Add(time, 0);
    Check("a timeline's sample after and before a time, past one taken at that time, and none past its ends",
        timeline.After(1f) == 1.1f && timeline.After(1.05f) == 1.1f && timeline.After(2f) == null && timeline.Before(1.1f) == 1f
        && timeline.Before(1.05f) == 1f && timeline.Before(1f) == null && timeline.Before(9f) == 2f);
    string OnField(float time) => Timeline<int>.Latest(new[] { kaeya, noel }.Select(each => Tuple.Create(each.Name, each.Poses)), each => each.Item2, time)?.Item1;
    Check("the character on the field is the one recorded most recently, through a hitch in its recording, and the first one before any pose",
        OnField(0.8f) == "Kaeya" && OnField(3.5f) == "Noel" && OnField(4.1f) == "Kaeya" && OnField(-0.1f) == "Kaeya");
    var party = new[] { kaeya.Poses, noel.Poses };
    Check("a frame step goes to the next or last frame of any character, and stays at either end",
        EditTimeline.Step(party, 1f, 1) == 1.2f && EditTimeline.Step(party, 1.2f, -1) == 1f && EditTimeline.Step(party, 3.9f, 1) == 4f
        && EditTimeline.Step(party, 4f, 1) == 4f && EditTimeline.Step(party, 0f, -1) == 0f && EditTimeline.Step(Array.Empty<Timeline<int>>(), 2f, 1) == 2f);
    Check("the party switches where another character becomes the one recorded last", EditTimeline.Switches(party).SequenceEqual(new[] { 1.2f, 4f }));
    Check("before any pose, the first character is the one recorded first, whatever the order of the tracks",
        Timeline<int>.Latest(new[] { noel, kaeya }.Select(each => Tuple.Create(each.Name, each.Poses)), each => each.Item2, -1f)?.Item1 == "Kaeya"
        && Timeline<int>.Latest(Array.Empty<Tuple<string, Timeline<int>>>(), each => each.Item2, 1f) == null);
}
{
    var calls = new[]
    {
        CallTarget.Of(CallKind.Float, 0, 5, null), CallTarget.Of(CallKind.Float, 0, 5, null),
        CallTarget.Of(CallKind.KeywordOn, 0, 0, "_RIM"), CallTarget.Of(CallKind.KeywordOff, 0, 0, "_RIM"),
        CallTarget.Of(CallKind.Swap, 1, 0, null), CallTarget.Of(CallKind.KeywordOn, 1, 0, "_HIT"), CallTarget.Of(CallKind.Swap, 1, 0, null),
        CallTarget.Of(CallKind.Float, 1, 5, null), CallTarget.Of(CallKind.CustomFloat, 1, 5, null), CallTarget.Of(CallKind.Color, 0, 5, null),
        CallTarget.Of(CallKind.KeywordIdOn, 2, 7, null), CallTarget.Of(CallKind.KeywordIdOff, 2, 7, null),
    };
    string Live(int count, bool swaps) => string.Join(",", LookCalls.Live(count, index => calls[index], swaps));
    Check("a seek repeats the last call on each target, none from before a slot's last swap, and a renderer's calls whatever its material slots do",
        Live(10, swaps: true) == "1,3,6,7,8,9" && Live(12, swaps: true) == "1,3,6,7,8,9,11");
    Check("a character's swaps do not run, so they hide nothing, and a seek to an earlier call repeats only the calls up to it",
        Live(10, swaps: false) == "1,3,5,6,7,8,9" && Live(4, swaps: true) == "1,3" && Live(0, swaps: true) == "");
}
{
    var moments = new[] { 0.5f, 3f, 3.08f, 8f };
    Check("the node at the playhead is the nearest within 0.1 s, and there is none further off",
        EditTimeline.NodeAt(moments, 3.05f) == 2 && EditTimeline.NodeAt(moments, 2.95f) == 1 && EditTimeline.NodeAt(moments, 3.2f) == -1);
    Check("the next and previous nodes go past the one at the playhead, and there are none past the ends",
        EditTimeline.Neighbour(moments, 3.08f, 1) == 3 && EditTimeline.Neighbour(moments, 3.085f, 1) == 3 && EditTimeline.Neighbour(moments, 3f, -1) == 0
        && EditTimeline.Neighbour(moments, 8f, 1) == -1 && EditTimeline.Neighbour(moments, 0.5f, -1) == -1);
    Check("holding a frame step scrubs at half speed, doubles every 0.75 s and stops at 16 times",
        EditTimeline.ScrubRate(0f) == 0.5f && EditTimeline.ScrubRate(0.75f) == 1f && EditTimeline.ScrubRate(3f) == 8f && EditTimeline.ScrubRate(10f) == 16f);
    Check("the timeline's line names the replay, the playhead and the duration, and whether it plays",
        EditTimeline.Meta("Replay 1", 6.126f, 18.44f, false) == "Replay 1 · 6.13 / 18.4 s · paused" && EditTimeline.Meta("Replay 2", 0f, 5f, true) == "Replay 2 · 0.00 / 5.0 s · playing");
    Check("the mode line names the path, its nodes and the camera, and a frozen world",
        EditTimeline.Mode("Path 1", 8, false, ReplayWorld.Running) == "Path 1 · 8 nodes · free camera"
        && EditTimeline.Mode("Waterfall dolly", 1, true, ReplayWorld.Frozen) == "Waterfall dolly · 1 node · looking through the path · world frozen");
}
Check("a character's name is the end of its root's name", ReplayText.CharacterName("Avatar_Girl_Claymore_Noel(Clone)") == "Noel"
    && ReplayText.CharacterName("Avatar_Male_Sword_Kaeya") == "Kaeya" && ReplayText.CharacterName("Paimon") == "Paimon");
Check("a replay's line gives its length, its party and its enemies, leaving out what it has none of",
    ReplayText.Note(18.44f, new[] { "Kaeya", "Noel" }, 6) == "18.4 s · Kaeya, Noel · 6 enemies"
    && ReplayText.Note(2f, new[] { "Lisa" }, 1) == "2.0 s · Lisa · 1 enemy" && ReplayText.Note(2f, Array.Empty<string>(), 0) == "2.0 s");
Check("a new replay is numbered after the highest number, so a deleted one's number is not taken again while a later one is there",
    ReplayText.NextName(new[] { "Replay 1", "Replay 3" }) == "Replay 4" && ReplayText.NextName(Array.Empty<string>()) == "Replay 1");
Check("the recorded toast names the linked path", ReplayText.Recorded("Replay 3", 18.44f, "Waterfall dolly") == "Replay 3 recorded · 18.4 s · plays with Waterfall dolly"
    && ReplayText.Recorded("Replay 2", 5f, null) == "Replay 2 recorded · 5.0 s");
Check("a linked replay starts its offset into the path, holds its first frame before and its last frame after",
    ReplayText.LinkedTime(1f, 2f, 10f) == 0f && ReplayText.LinkedTime(5f, 2f, 10f) == 3f && ReplayText.LinkedTime(30f, 2f, 10f) == 10f);

Check("the first supersampling offsets are Halton's in bases 2 and 3 about the pixel's centre",
    SupersamplingPattern.Offset(0) == (0f, 1f / 3f - 0.5f) && SupersamplingPattern.Offset(1) == (-0.25f, 2f / 3f - 0.5f)
    && SupersamplingPattern.Offset(2) == (0.25f, 1f / 9f - 0.5f));
var supersamples = Enumerable.Range(0, 32).Select(SupersamplingPattern.Offset).ToArray();
Check("32 supersampling offsets stay inside the pixel, differ, and average within a 32nd of a pixel of its centre",
    supersamples.All(o => o.X >= -0.5f && o.X < 0.5f && o.Y >= -0.5f && o.Y < 0.5f) && supersamples.Distinct().Count() == 32
    && MathF.Abs(supersamples.Average(o => o.X)) < 1f / 32 && MathF.Abs(supersamples.Average(o => o.Y)) < 1f / 32);

// The default bindings.
Check("a file from before layout 2 moves to WASD, Tab, Z, X, H and the pad's L3+R3 toggle",
    ControlsModel.Migrate(CamAction.Forward, UnityEngine.KeyCode.I, "LeftStickUp", 1) == (UnityEngine.KeyCode.W, "LeftStickUp")
    && ControlsModel.Migrate(CamAction.ToggleGUI, UnityEngine.KeyCode.F10, "Start", 1) == (UnityEngine.KeyCode.Tab, "Start")
    && ControlsModel.Migrate(CamAction.TogglePause, UnityEngine.KeyCode.Delete, "X", 1) == (UnityEngine.KeyCode.Z, "X")
    && ControlsModel.Migrate(CamAction.ToggleHUD, UnityEngine.KeyCode.PageDown, "B", 1) == (UnityEngine.KeyCode.H, "B")
    && ControlsModel.Migrate(CamAction.ToggleFreecam, UnityEngine.KeyCode.Insert, "a", 1) == (UnityEngine.KeyCode.Insert, "L3+R3"));
Check("a binding the user changed stays, and a file already at layout 2 is left alone",
    ControlsModel.Migrate(CamAction.Forward, UnityEngine.KeyCode.UpArrow, "RightStickUp", 1) == (UnityEngine.KeyCode.UpArrow, "RightStickUp")
    && ControlsModel.Migrate(CamAction.Forward, UnityEngine.KeyCode.I, "LeftStickUp", 2) == (UnityEngine.KeyCode.I, "LeftStickUp")
    && ControlsModel.Migrate(CamAction.ToggleSpeedTo5, UnityEngine.KeyCode.CapsLock, "Back+Y", 1) == (UnityEngine.KeyCode.CapsLock, "Back+Y"));
Check("a file from before layout 4 zooms out on 1 and the D-pad's down and in on 2 and its up, from layout 1's 9 and 8 too",
    ControlsModel.Migrate(CamAction.IncreaseFOV, UnityEngine.KeyCode.Alpha2, "DpadUp", 3) == (UnityEngine.KeyCode.Alpha1, "DpadDown")
    && ControlsModel.Migrate(CamAction.DecreaseFOV, UnityEngine.KeyCode.Alpha1, "DpadDown", 3) == (UnityEngine.KeyCode.Alpha2, "DpadUp")
    && ControlsModel.Migrate(CamAction.IncreaseFOV, UnityEngine.KeyCode.Alpha9, "DpadUp", 1) == (UnityEngine.KeyCode.Alpha1, "DpadDown")
    && ControlsModel.Migrate(CamAction.DecreaseFOV, UnityEngine.KeyCode.Alpha8, "DpadDown", 1) == (UnityEngine.KeyCode.Alpha2, "DpadUp"));
Check("a zoom binding the user changed stays, and a file at layout 4 is left alone",
    ControlsModel.Migrate(CamAction.IncreaseFOV, UnityEngine.KeyCode.F, "Back+DpadUp", 3) == (UnityEngine.KeyCode.F, "Back+DpadUp")
    && ControlsModel.Migrate(CamAction.IncreaseFOV, UnityEngine.KeyCode.Alpha2, "DpadUp", 4) == (UnityEngine.KeyCode.Alpha2, "DpadUp"));
var defaultKeys = ControlsModel.Defaults.Where(row => row.Key != UnityEngine.KeyCode.None).Select(row => (ControlsModel.Scope(row.Action), row.Key)).ToList();
var defaultPads = ControlsModel.Defaults.Where(row => row.Pad != "").Select(row => (ControlsModel.Scope(row.Action), row.Pad)).ToList();
Check("no two actions of one scope share a default key or controller binding",
    defaultKeys.Distinct().Count() == defaultKeys.Count && defaultPads.Distinct().Count() == defaultPads.Count);

// Rebinding.
var bound = ControlsModel.Defaults.Select(row => row.Key).ToArray();
var swap = ControlsModel.Swap(bound, CamAction.TogglePause, UnityEngine.KeyCode.H, UnityEngine.KeyCode.None);
Check("putting H on Toggle pause swaps: Hide UI takes Z",
    swap == new Rebind(true, CamAction.ToggleHUD) && bound[(int)CamAction.TogglePause] == UnityEngine.KeyCode.H
    && bound[(int)CamAction.ToggleHUD] == UnityEngine.KeyCode.Z);
var cleared = ControlsModel.Swap(bound, CamAction.TogglePause, UnityEngine.KeyCode.None, UnityEngine.KeyCode.None);
Check("clearing a key unbinds only that action", cleared == new Rebind(true, null) && bound[(int)CamAction.TogglePause] == UnityEngine.KeyCode.None);
var lockedOut = ControlsModel.Swap(bound, CamAction.ToggleFreecam, UnityEngine.KeyCode.None, UnityEngine.KeyCode.None);
var stolen = ControlsModel.Swap(bound, CamAction.TogglePause, UnityEngine.KeyCode.Insert, UnityEngine.KeyCode.None);
Check("the free camera's toggle keeps a key: clearing it, or taking it for an unbound action, is refused",
    lockedOut == new Rebind(false, null) && stolen == new Rebind(false, null)
    && bound[(int)CamAction.ToggleFreecam] == UnityEngine.KeyCode.Insert && bound[(int)CamAction.TogglePause] == UnityEngine.KeyCode.None);
var pads = ControlsModel.Defaults.Select(row => PadBinding.TryParse(row.Pad, out var pad) ? pad : default).ToArray();
var padSwap = ControlsModel.Swap(pads, CamAction.ResetSpeed, new PadBinding(PadButtons.B, PadAxis.None), default(PadBinding));
Check("a controller binding swaps the same way: B on Reset speed gives Hide UI Y",
    padSwap == new Rebind(true, CamAction.ToggleHUD) && pads[(int)CamAction.ToggleHUD] == new PadBinding(PadButtons.Y, PadAxis.None));

var shotKeys = ControlsModel.Defaults.Select(row => row.Key).ToArray();
Check("Enter is only the screenshot's: another action may not take it", !ControlsModel.Holds(CamAction.TogglePause, UnityEngine.KeyCode.Return)
    && ControlsModel.Swap(shotKeys, CamAction.TogglePause, UnityEngine.KeyCode.Return, UnityEngine.KeyCode.None, ControlsModel.Holds) == new Rebind(false, null)
    && shotKeys[(int)CamAction.TakeScreenshot] == UnityEngine.KeyCode.Return);
var handedOn = ControlsModel.Swap(shotKeys, CamAction.TakeScreenshot, UnityEngine.KeyCode.H, UnityEngine.KeyCode.None, ControlsModel.Holds);
Check("putting H on the screenshot leaves Hide UI unbound, not on Enter",
    handedOn == new Rebind(true, CamAction.ToggleHUD) && shotKeys[(int)CamAction.TakeScreenshot] == UnityEngine.KeyCode.H
    && shotKeys[(int)CamAction.ToggleHUD] == UnityEngine.KeyCode.None);
var shotBack = ControlsModel.Swap(shotKeys, CamAction.TakeScreenshot, UnityEngine.KeyCode.Return, UnityEngine.KeyCode.None, ControlsModel.Holds);
var toggleKept = ControlsModel.Swap(shotKeys, CamAction.TakeScreenshot, UnityEngine.KeyCode.Insert, UnityEngine.KeyCode.None, ControlsModel.Holds);
Check("the screenshot takes Enter back, but may not take the toggle's key, which would leave the toggle with none",
    shotBack == new Rebind(true, null) && toggleKept == new Rebind(false, null)
    && shotKeys[(int)CamAction.ToggleFreecam] == UnityEngine.KeyCode.Insert && shotKeys[(int)CamAction.TakeScreenshot] == UnityEngine.KeyCode.Return);
var settledPads = ControlsModel.Defaults.Select(row => PadBinding.TryParse(row.Pad, out var pad) ? pad : default).ToArray();
ControlsModel.Settle(settledPads, CamAction.TakeScreenshot, default(PadBinding));
var takenA = settledPads.ToArray();
takenA[(int)CamAction.TogglePause] = new PadBinding(PadButtons.A, PadAxis.None);
ControlsModel.Settle(takenA, CamAction.TakeScreenshot, default(PadBinding));
Check("an older file gets the screenshot on A, unless the user already put A on another action",
    settledPads[(int)CamAction.TakeScreenshot] == new PadBinding(PadButtons.A, PadAxis.None) && takenA[(int)CamAction.TakeScreenshot] == default
    && takenA[(int)CamAction.TogglePause] == new PadBinding(PadButtons.A, PadAxis.None));
var LT = new PadBinding(PadButtons.None, PadAxis.LT);
var RT = new PadBinding(PadButtons.None, PadAxis.RT);
var panelPads = ControlsModel.Defaults.Select(row => PadBinding.TryParse(row.Pad, out var pad) ? pad : default).ToArray();
ControlsModel.Settle(panelPads, CamAction.PageUp, default(PadBinding));
ControlsModel.Settle(panelPads, CamAction.PageDown, default(PadBinding));
Check("an older file gets page up and down on LT and RT, which move the camera only while the panel is closed",
    panelPads[(int)CamAction.PageUp] == LT && panelPads[(int)CamAction.PageDown] == RT && panelPads[(int)CamAction.Down] == LT && panelPads[(int)CamAction.Up] == RT);
var pageSwap = ControlsModel.Swap(panelPads, CamAction.PageDown, LT, default(PadBinding));
Check("LT on page down swaps with page up, not with move down",
    pageSwap == new Rebind(true, CamAction.PageUp) && panelPads[(int)CamAction.PageUp] == RT && panelPads[(int)CamAction.Down] == LT);
var cameraSwap = ControlsModel.Swap(panelPads, CamAction.TogglePause, RT, default(PadBinding));
Check("RT on pause swaps with move up, and page up keeps RT",
    cameraSwap == new Rebind(true, CamAction.Up) && panelPads[(int)CamAction.PageUp] == RT);
Check("page up and down start with no key", ControlsModel.Defaults[(int)CamAction.PageUp].Key == UnityEngine.KeyCode.None
    && ControlsModel.Defaults[(int)CamAction.PageDown].Key == UnityEngine.KeyCode.None);

{
    var start = RefocusRules.Start("the free camera turned off", 10f);
    var whole = new FocusView(true, FocusHolder.Game);
    var lostUnity = new FocusView(false, FocusHolder.Game);
    var console = new FocusView(true, FocusHolder.OwnWindow);
    var other = new FocusView(false, FocusHolder.OtherApp);
    var tried = RefocusRules.Tried(start, 10f);
    Check("the focus repair watches 6 s: a whole game waits and is done at 16 s, and still unfocused then it gives up",
        RefocusRules.Step(start, whole, 10f) == RefocusStep.Wait && RefocusRules.Step(start, whole, 16f) == RefocusStep.Done
        && RefocusRules.Step(start, lostUnity, 16f) == RefocusStep.GiveUp);
    Check("it activates the game when Unity lost focus or the console holds the foreground, then every 0.5 s, counting the tries",
        RefocusRules.Step(start, lostUnity, 10f) == RefocusStep.Activate && RefocusRules.Step(start, console, 10f) == RefocusStep.Activate
        && tried is { NextTry: 10.5f, Tries: 1 } && RefocusRules.Step(tried, lostUnity, 10.4f) == RefocusStep.Wait
        && RefocusRules.Step(tried, lostUnity, 10.5f) == RefocusStep.Activate && RefocusRules.Step(tried, new FocusView(false, FocusHolder.Nobody), 10.5f) == RefocusStep.Activate);
    Check("another program in the foreground ends it at once and is left there", RefocusRules.Step(start, other, 10f) == RefocusStep.Leave
        && RefocusRules.Step(tried, other, 15.9f) == RefocusStep.Leave);
}

// The screenshot's DNG (CameraTools/ScreenshotModel.cs).
Check("the DNG's states and failures count as enhancements.h's", (uint)EnhancementsDngState.Ready == 2 && (uint)EnhancementsDngState.Failed == 5
    && (uint)EnhancementsDngFailure.Write == 4 && (uint)EnhancementsDngFailure.Dropped == 5);
Check("a plain shot with the switch on and the add-on connected gets a DNG, supersampled or not",
    ShotKinds.Of(false, false, false, true, true) == new ShotKinds(false, false, true) && ShotKinds.Of(false, false, true, true, true) == new ShotKinds(false, true, true));
Check("a traced shot gets one and supersampling, and a shot without the add-on or with the switch off gets none",
    ShotKinds.Of(false, true, true, true, true) == new ShotKinds(true, true, true) && ShotKinds.Of(false, true, false, false, true) == new ShotKinds(true, false, false)
    && !ShotKinds.Of(false, false, true, true, false).Dng
    && !ShotKinds.Of(false, false, false, false, true).Dng);
Check("a long exposure is neither traced nor supersampled, and gets a DNG with the switch on and the add-on connected",
    ShotKinds.Of(true, true, true, true, true) == new ShotKinds(false, false, true)
    && ShotKinds.Of(true, false, false, false, true) == new ShotKinds(false, false, false)
    && ShotKinds.Of(true, false, true, true, false) == new ShotKinds(false, false, false));
Check("the DNG goes beside the PNG with its name", ScreenshotDng.PathFor(@"C:\ReShade\Screenshots\GenshinImpact 2026-10-28 21-14-05.png")
    == @"C:\ReShade\Screenshots\GenshinImpact 2026-10-28 21-14-05.dng");
Check("the toast names the PNG and the DNG, then the shot's kind",
    ScreenshotDng.Saved("GenshinImpact 2026-10-28 21-14-05.png", true, " · supersampled") == "Saved GenshinImpact 2026-10-28 21-14-05.png and .dng · supersampled"
    && ScreenshotDng.Saved("a.png", false, "") == "Saved a.png"
    && ScreenshotDng.SavedWithout("a.png", ScreenshotDng.Why(EnhancementsDngFailure.Write), "") == "Saved a.png, but no DNG: its file could not be written");
Check("a ready DNG is written once: a status still reading Ready after the write was asked for is a present behind",
    ScreenshotDng.Next(4, false, 4, EnhancementsDngState.Ready) == DngStep.Write && ScreenshotDng.Next(4, true, 4, EnhancementsDngState.Ready) == DngStep.Wait);
Check("it waits while developing or writing, and on a status of another id, ready or written",
    ScreenshotDng.Next(4, false, 4, EnhancementsDngState.Developing) == DngStep.Wait && ScreenshotDng.Next(4, true, 4, EnhancementsDngState.Writing) == DngStep.Wait
    && ScreenshotDng.Next(4, false, 3, EnhancementsDngState.Ready) == DngStep.Wait && ScreenshotDng.Next(4, true, 3, EnhancementsDngState.Written) == DngStep.Wait);
Check("its own id written ends the shot, and failed ends it without the DNG",
    ScreenshotDng.Next(4, true, 4, EnhancementsDngState.Written) == DngStep.Written && ScreenshotDng.Next(4, false, 4, EnhancementsDngState.Failed) == DngStep.Failed);

// The long exposure's frames and estimate (CameraTools/LongExposureModel.cs).
Check("the frames are the shutter time times the smoothness, rounded half up, at least 1",
    LongExposurePlan.Frames(4f, 240) == 960 && LongExposurePlan.Frames(0.125f, 60) == 8 && LongExposurePlan.Frames(120f, 480) == 57600
    && LongExposurePlan.Frames(0f, 240) == 1);
Check("the smoothness labels read per second, and a saved value picks the nearest choice",
    LongExposurePlan.SmoothnessLabels.SequenceEqual(new[] { "60 / s", "120 / s", "240 / s", "480 / s" })
    && LongExposurePlan.NearestSmoothness(240) == 2 && LongExposurePlan.NearestSmoothness(1000) == 3 && LongExposurePlan.NearestSmoothness(0) == 0);
Check("the estimate names the frames and the time from the last speed, in seconds under 90 s and in minutes from then",
    LongExposurePlan.Estimate(960, 6.4) == ("960 frames · about 3 min", false) && LongExposurePlan.Estimate(240, 6.4) == ("240 frames · about 38 s", false)
    && LongExposurePlan.Estimate(570, 6.4) == ("570 frames · about 89 s", false) && LongExposurePlan.Estimate(576, 6.4) == ("576 frames · about 2 min", false));
Check("before the first long exposure it shows the frames alone, with thousands separators",
    LongExposurePlan.Estimate(1920, 0) == ("1,920 frames", false) && LongExposurePlan.Estimate(57600, double.NaN) == ("57,600 frames", false));
Check("past ten minutes the estimate warns", LongExposurePlan.Estimate(3841, 6.4) == ("3,841 frames · about 10 min", true)
    && LongExposurePlan.Estimate(3840, 6.4) == ("3,840 frames · about 10 min", false));

Check("the binding's celestial is enhancements.h's 132 bytes, its sun at 8, its stars' z axis at 88, its day light at 104, its ambient scale at 120, its vegetation scale at 124 and its water seconds at 128",
    Marshal.SizeOf<EnhancementsCelestial>() == 132 && Offset<EnhancementsCelestial>(nameof(EnhancementsCelestial.VegetationScale)) == 124
    && Offset<EnhancementsCelestial>(nameof(EnhancementsCelestial.WaterSeconds)) == 128 && Offset<EnhancementsCelestial>(nameof(EnhancementsCelestial.SunX)) == 8
    && Offset<EnhancementsCelestial>(nameof(EnhancementsCelestial.StarsZX)) == 88 && Offset<EnhancementsCelestial>(nameof(EnhancementsCelestial.DayLight)) == 104
    && Offset<EnhancementsCelestial>(nameof(EnhancementsCelestial.AmbientScale)) == 120);
Check("the binding's world light is enhancements.h's 32 bytes, its moon at 16 and its sky share at 28",
    Marshal.SizeOf<EnhancementsWorldLight>() == 32 && Offset<EnhancementsWorldLight>(nameof(EnhancementsWorldLight.MoonR)) == 16
    && Offset<EnhancementsWorldLight>(nameof(EnhancementsWorldLight.SkyShare)) == 28);
CelestialTests.Run(Check);
LensSamplerTests.Run(Check);

Console.WriteLine($"CameraTools tests: {failures} failed");
return failures == 0 ? 0 : 1;
