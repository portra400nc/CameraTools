using System.Runtime.InteropServices;
using CameraTools;
using CameraToolsEnhancements;

internal static class BindingTests
{
    private static int Offset<T>(string field) => (int)Marshal.OffsetOf<T>(field);

    public static void Run(Action<string, bool> check)
    {
        // The binding: what enhancements.h's static_asserts say of version 19.
        check("the binding's status is enhancements.h's 184 bytes with the shutter's window at 172 and presents at 176, the trace's lens index at 168, with the restarts at 132, their reason at 136, the shot at 140, the saved frames at 144, the focus at 148, the flare's visibility at 152 and the DNG's id, state and failure at 156, 160 and 164",
            Marshal.SizeOf<EnhancementsStatus>() == 184 && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.ShutterWindow)) == 172
            && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.ShutterPresents)) == 176 && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.TraceLensIndex)) == 168
            && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.DngId)) == 156
            && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.DngState)) == 160 && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.DngFailure)) == 164
            && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.FlareVisibility)) == 152 && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.TraceTarget)) == 116
            && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.TraceLight)) == 128 && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.TraceRestarts)) == 132
            && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.TraceRestartReason)) == 136 && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.ShotActive)) == 140
            && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.FramesSaved)) == 144 && Offset<EnhancementsStatus>(nameof(EnhancementsStatus.DofFocusMeters)) == 148);
        check("the binding's shot is 40 bytes with its strength at 16, its outputs at 20 and its bounces at 36, its character lights 336 with the count at 36, the lights at 40 and the world light at 296, its settings 624 with the lens glare at 612 and 8 bytes long, the water's sparkles at 620, the cloud layers at 560, the grass at 536 with the depth of field at 236 and its highlights at 68, scatter at 76, bokeh contrast at 80, place at 84 and the eye at 88 in it, the lens flare at 332 and 68 bytes long, the ambient color at 400, the tones at 404, the lens softness at 412, the auto exposure at 416 and the sky at 420, and its scene request 20",
            Marshal.SizeOf<EnhancementsShotLight>() == 64 && Offset<EnhancementsShotLight>(nameof(EnhancementsShotLight.Reserved0)) == 48
            && Marshal.SizeOf<EnhancementsShot>() == 52 && Offset<EnhancementsShot>(nameof(EnhancementsShot.Method)) == 48 && Offset<EnhancementsShot>(nameof(EnhancementsShot.Bounces)) == 36 && Offset<EnhancementsShot>(nameof(EnhancementsShot.Live)) == 40
            && Offset<EnhancementsShot>(nameof(EnhancementsShot.Anchor)) == 44
            && Marshal.SizeOf<EnhancementsCharacterLights>() == 336 && Offset<EnhancementsCharacterLights>(nameof(EnhancementsCharacterLights.Count)) == 36
            && Offset<EnhancementsCharacterLights>(nameof(EnhancementsCharacterLights.World)) == 296
            && Offset<EnhancementsCharacterLights>(nameof(EnhancementsCharacterLights.Lights)) == 40
            && Offset<EnhancementsShot>(nameof(EnhancementsShot.BudgetMs)) == 12 && Offset<EnhancementsShot>(nameof(EnhancementsShot.Outputs)) == 20
            && Offset<EnhancementsShot>(nameof(EnhancementsShot.Strength)) == 16 && Marshal.SizeOf<EnhancementsSettings>() == 624 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.LensGlare)) == 612 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.WaterSparkles)) == 620 && Marshal.SizeOf<EnhancementsLensGlare>() == 8 && (uint)EnhancementsDiffusion.BlackMistHalf == 3 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.OvercastLight)) == 608 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.CloudLayers)) == 560 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.Grass)) == 536 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.Transmission)) == 532 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.SceneLight)) == 528 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.Mist)) == 520 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.CloudPattern)) == 508 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.Rain)) == 512 && Offset<EnhancementsSettings>(nameof(EnhancementsSettings.Aerial)) == 484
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
        check("the binding's DNG camera is enhancements.h's 44 bytes, with its date at 16, its shutter time at 36 and its ISO at 40",
            Marshal.SizeOf<EnhancementsDngInfo>() == 44 && Offset<EnhancementsDngInfo>(nameof(EnhancementsDngInfo.DateTime)) == 16
            && Offset<EnhancementsDngInfo>(nameof(EnhancementsDngInfo.ExposureTimeS)) == 36 && Offset<EnhancementsDngInfo>(nameof(EnhancementsDngInfo.Iso)) == 40);
        check("the binding's accumulation is enhancements.h's 56 bytes, with its gain at 20, its chromatic aberration at 24, its swirl at 32, its highlight lift at 36, its CoC at 44 and the shutter's window at 52",
            Marshal.SizeOf<EnhancementsAccumulate>() == 56 && Offset<EnhancementsAccumulate>(nameof(EnhancementsAccumulate.Window)) == 52 && Offset<EnhancementsAccumulate>(nameof(EnhancementsAccumulate.Lift)) == 36
            && Offset<EnhancementsAccumulate>(nameof(EnhancementsAccumulate.LiftCocPerDiopter)) == 44 && Offset<EnhancementsAccumulate>(nameof(EnhancementsAccumulate.Gain)) == 20
            && Offset<EnhancementsAccumulate>(nameof(EnhancementsAccumulate.ChromaticRed)) == 24 && Offset<EnhancementsAccumulate>(nameof(EnhancementsAccumulate.Swirl)) == 32);
        check("the restart reasons and the scene states count as enhancements.h's", (uint)EnhancementsTraceRestart.Scene == 1 && (uint)EnhancementsTraceRestart.Camera == 4
            && (uint)EnhancementsTraceRestart.Light == 6 && (uint)EnhancementsTraceState.Ready == 3 && (uint)EnhancementsTraceState.Failed == 5
            && (uint)EnhancementsSceneFlags.Release == 32 && (uint)EnhancementsSceneFlags.Light == 64);
        check("the shot's capture names all seven faces, the view among them, since a traced capture of no face is the self-test scene",
            TracedShot.AllFaces == 0x7F && (TracedShot.AllFaces & EnhancementsFaces.Bit(EnhancementsFace.View)) != 0);

        check("the binding's celestial is enhancements.h's 132 bytes, its sun at 8, its stars' z axis at 88, its day light at 104, its ambient scale at 120, its vegetation scale at 124 and its water seconds at 128",
            Marshal.SizeOf<EnhancementsCelestial>() == 132 && Offset<EnhancementsCelestial>(nameof(EnhancementsCelestial.VegetationScale)) == 124
            && Offset<EnhancementsCelestial>(nameof(EnhancementsCelestial.WaterSeconds)) == 128 && Offset<EnhancementsCelestial>(nameof(EnhancementsCelestial.SunX)) == 8
            && Offset<EnhancementsCelestial>(nameof(EnhancementsCelestial.StarsZX)) == 88 && Offset<EnhancementsCelestial>(nameof(EnhancementsCelestial.DayLight)) == 104
            && Offset<EnhancementsCelestial>(nameof(EnhancementsCelestial.AmbientScale)) == 120);
        check("the binding's world light is enhancements.h's 32 bytes, its moon at 16 and its sky share at 28",
            Marshal.SizeOf<EnhancementsWorldLight>() == 32 && Offset<EnhancementsWorldLight>(nameof(EnhancementsWorldLight.MoonR)) == 16
            && Offset<EnhancementsWorldLight>(nameof(EnhancementsWorldLight.SkyShare)) == 28);
    }
}
