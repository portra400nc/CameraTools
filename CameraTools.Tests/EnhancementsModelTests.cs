using CameraTools;
using CameraToolsEnhancements;
using Vec3 = System.Numerics.Vector3;

internal static class EnhancementsModelTests
{
    public static void Run(Action<string, bool> check)
    {
        // The Enhancements category: its table, its values, and what the add-on gets for them. Outside the free camera the depth of
        // field does not run; in it, on a 16:10 picture at real size.
        EnhancementField Field(Enhancement id) => EnhancementsModel.Field(id);
        var fresh = EnhancementValues.Defaults;
        var outside = new LensView(false, 1.6f, 1, ShotStage.None);
        var inside = new LensView(true, 1.6f, 1, ShotStage.None);
        EnhancementsSettings Settings(EnhancementValues values) => EnhancementsModel.Settings(values, outside);
        check("the table holds 122 fields, each at its own id's place, with the master switch and sixteen effects' switches, and 23 of the depth of field",
            EnhancementsModel.Fields.Length == 122 && EnhancementsModel.Fields.Select((field, at) => (int)field.Id == at).All(ok => ok)
            && EnhancementsModel.Fields.Count(field => field.Lens) == 23
            && string.Join(",", EnhancementsModel.Effects.Select(field => field.Label)) == "Ambient light,Contact shadows,Light through leaves,Leaf shading,Skill light,Grass,Soft sun shadows,Haze,Light shafts,Wet surfaces,Tone map,Lens flare,Physical sky,Physical water,Clouds,Weather");
        {
            var cloudLens = new LensView(false, 1.6f, 1, ShotStage.None);
            var cloudFresh = EnhancementValues.Defaults;
            var cloudOff = EnhancementsModel.Settings(cloudFresh, cloudLens).Clouds;
            check("the clouds are off by default, Layered, with Altocumulus's rows, the RDR2 style's, sunlight 1, sky light 1, wind 8 m/s toward 30 degrees and 48 steps",
                cloudOff is { Enabled: 0, Coverage: 0.5f, Base: 3600f, Thickness: 500f, Size: 260f, Stretch: 1f, Density: 0.1f, Detail: 1f, Sun: 1f, Ambient: 1f,
                    WindSpeed: 8f, WindDirection: 30f, Steps: 48, Type: EnhancementsCloudType.RdrAltocumulus }
                && (int)cloudFresh[Enhancement.CloudType] == EnhancementsModel.LayeredClouds && EnhancementsModel.Detail(EnhancementsModel.Field(Enhancement.CloudType), cloudFresh) == null);
            var cloudOn = EnhancementsModel.Edit(EnhancementsModel.Edit(cloudFresh, Enhancement.Enabled, 1f), Enhancement.Clouds, 1f);
            var cloudCirrus = EnhancementsModel.Edit(cloudOn, Enhancement.CloudType, 5f);
            var cloudStreaks = EnhancementsModel.Settings(cloudCirrus, cloudLens).Clouds;
            check("Cirrus sets the shape rows and runs Azurite's painted streaks 8000 m up, stretched 3 times along the wind",
                EnhancementsModel.Settings(cloudCirrus, cloudLens).CloudPattern.Pattern == EnhancementsCloudPatternKind.Streaks && cloudStreaks is { Enabled: 1, Coverage: 0.55f, Base: 8000f, Thickness: 300f, Size: 800f, Density: 0.002f, Detail: 1f, Stretch: 3f, Type: EnhancementsCloudType.RdrStratus }
                && EnhancementsModel.CloudsRun(cloudCirrus) && !EnhancementsModel.CloudsRun(EnhancementsModel.Edit(cloudCirrus, Enhancement.Enabled, 0f)));
            var cloudCustom = EnhancementsModel.Edit(cloudCirrus, Enhancement.CloudHeight, 9000f);
            check("moving a shape row makes Type Custom and keeps the last type's streaks",
                (int)cloudCustom[Enhancement.CloudType] == EnhancementsModel.CustomClouds && EnhancementsModel.Settings(cloudCustom, cloudLens).Clouds is { Base: 9000f, Stretch: 3f, Type: EnhancementsCloudType.RdrStratus });
            var cloudStratus = EnhancementsModel.Edit(cloudCustom, Enhancement.CloudType, 2f);
            check("Stratus after Custom sets its own rows and draws volume stratus",
                EnhancementsModel.Settings(cloudStratus, cloudLens).CloudPattern.Pattern == EnhancementsCloudPatternKind.Noise
                && EnhancementsModel.Settings(cloudStratus, cloudLens).Clouds is { Coverage: 0.55f, Base: 1100f, Size: 800f, Detail: 1f, Type: EnhancementsCloudType.RdrStratus }
                && (int)cloudStratus[Enhancement.CloudType] == 2);
            EnhancementsModel.ProbePaintedClouds = true;
            check("the probe's painted fallback brings Stratus's Azurite overcast back, and Cirrus stays painted either way",
                EnhancementsModel.Settings(cloudStratus, cloudLens) is { CloudPattern.Pattern: EnhancementsCloudPatternKind.Overcast, Clouds.Type: EnhancementsCloudType.RdrStratus }
                && EnhancementsModel.Settings(cloudCirrus, cloudLens).CloudPattern.Pattern == EnhancementsCloudPatternKind.Streaks);
            EnhancementsModel.ProbePaintedClouds = false;
            EnhancementsModel.ProbeRdrMix = 3;
            check("the probe's RDR2 storm cell stands 1300 to 8300 m high, alone, under the painted cirrus",
                EnhancementsModel.Settings(cloudStratus, cloudLens) is { CloudPattern.Pattern: EnhancementsCloudPatternKind.Noise,
                    Clouds: { Type: EnhancementsCloudType.RdrCumulonimbus, Base: 1300f, Thickness: 7000f, Coverage: 0.35f }, CloudLayers: { Middle: 0, Cirrus: 0.5f } });
            EnhancementsModel.ProbeRdrMix = 0;
            EnhancementsModel.ProbeCoverage = null;
            check("moving Sunlight or Wind leaves Type as it is",
                (int)EnhancementsModel.Edit(cloudStratus, Enhancement.CloudSunlight, 3f)[Enhancement.CloudType] == 2 && (int)EnhancementsModel.Edit(cloudStratus, Enhancement.CloudWind, 20f)[Enhancement.CloudType] == 2);
            check("the wind stops while the game is paused and halves at half speed",
                EnhancementsModel.Settings(cloudOn, cloudLens with { GameSpeed = 0f }).Clouds.WindSpeed == 0f && EnhancementsModel.Settings(cloudOn, cloudLens with { GameSpeed = 0.5f }).Clouds.WindSpeed == 4f);
            check("Quality Low and High march 32 and 64 steps",
                EnhancementsModel.Settings(cloudOn.With(Enhancement.CloudQuality, 0f), cloudLens).Clouds.Steps == 32 && EnhancementsModel.Settings(cloudOn.With(Enhancement.CloudQuality, 2f), cloudLens).Clouds.Steps == 64);
            check("the clouds' rows show under their switch, the shape rows not while Layered rolls the layers, and the last type never shows",
                EnhancementsModel.Shown(EnhancementsModel.Field(Enhancement.CloudCoverage), cloudCirrus, false, false) && !EnhancementsModel.Shown(EnhancementsModel.Field(Enhancement.CloudCoverage), cloudFresh, false, false)
                && !EnhancementsModel.Shown(EnhancementsModel.Field(Enhancement.CloudCoverage), cloudOn, false, false) && EnhancementsModel.Shown(EnhancementsModel.Field(Enhancement.CloudSunlight), cloudOn, false, false)
                && !EnhancementsModel.Shown(EnhancementsModel.Field(Enhancement.CloudKind), cloudOn, false, false));
            check("Type keeps Custom at 6, as presets saved it, puts Layered and Storm cell after it, and shows Layered first and Custom last",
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
            check("a layered mix sends its low layer as the main one and its middle layer above, a clear sky no clouds, and cirrus alone as painted streaks",
                mixed.Clouds is { Enabled: 1, Type: EnhancementsCloudType.RdrCumulus, Base: 1400f } && mixed.CloudLayers is { Middle: 1, MiddleLayer: { Base: 4300f, Type: EnhancementsCloudType.RdrAltocumulus } }
                && clearSky.Clouds.Enabled == 0 && cirrusOnly.CloudPattern.Pattern == EnhancementsCloudPatternKind.Streaks && cirrusOnly.Clouds.Coverage == 0.6f && cirrusOnly.CloudLayers.Middle == 0);
            var rainy = Enumerable.Range(0, 200).Select(day => LayeredSky.Mixes[LayeredSky.Pick(day, 0, WeatherKind.Rain)].Name).Distinct().OrderBy(name => name).ToArray();
            var anyDay = Enumerable.Range(0, 400).Select(day => LayeredSky.Pick(day, 0, null)).ToArray();
            check("a day keeps its mix, New sky rolls another, rain rolls only nimbostratus, and clear or nearly clear skies come up often without weather",
                LayeredSky.Pick(12, 0, null) == LayeredSky.Pick(12, 0, null) && Enumerable.Range(0, 20).Any(roll => LayeredSky.Pick(12, roll, null) != LayeredSky.Pick(12, 0, null))
                && string.Join(",", rainy) == "Nimbostratus"
                && anyDay.Count(i => i < 4) > 400 / 5 && anyDay.Distinct().Count() == LayeredSky.Mixes.Length);
            var scaleDays = Enumerable.Range(0, 50).Select(day => LayeredSky.Scales(day + 0.5, day, 0)).ToArray();
            check("each layer's coverage is its own random 0.45 to 1.75 times the mix's each day, a day keeps it, and New sky rolls it again",
                scaleDays.All(s => s.Low is >= 0.45f and <= 1.75f && s.Middle is >= 0.45f and <= 1.75f) && scaleDays.Count(s => s.Low != s.Middle) > 45
                && scaleDays.Select(s => s.Low).Distinct().Count() > 30 && LayeredSky.Scales(3.5, 3, 0) == LayeredSky.Scales(3.5, 3, 0)
                && LayeredSky.Scales(3.5, 3, 1) != LayeredSky.Scales(3.5, 3, 0));
            check("an overcast lets an eighth of the direct light through, broken cumulus all of it",
                Math.Abs(LayeredSky.SunShare(LayeredSky.Of(LayeredSky.Mixes.First(mix => mix.Name == "Nimbostratus"), new SkyScales(0.7f, 1f, 1f))) - 0.12f) < 1e-3f
                && LayeredSky.SunShare(LayeredSky.Of(LayeredSky.Mixes.First(mix => mix.Name == "Cumulus"), SkyScales.One)) == 1f);
            var from = LayeredSky.Mixes[4];
            var to = LayeredSky.Mixes[9];
            var half = LayeredSky.Between(LayeredSky.Of(from, SkyScales.One), LayeredSky.Of(to, SkyScales.One), 0.5f);
            check("blending to another type, half way both mixes' clouds show at half their coverage, the coming one in the first layer",
                half.Low is { Kind: 1 } coming && Math.Abs(coming.Coverage - to.Low.Value.Coverage * 0.5f) < 1e-6f
                && half.Middle is { Kind: 3 } going && Math.Abs(going.Coverage - from.Low.Value.Coverage * 0.5f) < 1e-6f
                && LayeredSky.Between(LayeredSky.Of(from, SkyScales.One), LayeredSky.Of(to, SkyScales.One), 1f).Middle == null);
            var few = LayeredSky.Mixes.First(mix => mix.Name == "A few cumulus");
            var many = LayeredSky.Mixes.First(mix => mix.Name == "Cumulus");
            check("blending between two cumulus mixes, the cumulus stay and their coverage goes the share of the way",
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
            check("New sky shows the mix its row names in the same frame, every press, and a different one on most presses", matched == 20 && newSkies >= 14);
            int change = Enumerable.Range(10, 200).First(d => LayeredSky.Pick(d, 20, null) != LayeredSky.Pick(d + 1, 20, null)
                && LayeredSky.Mixes[LayeredSky.Pick(d + 1, 20, null)].Low != null);
            LayeredSky.Update(change + 0.999, null, 0.016f);
            var lastNight = LayeredSky.Current;
            LayeredSky.Update(change + 1.001, null, 1f);
            var dawnTarget = LayeredSky.Of(LayeredSky.Mixes[LayeredSky.Pick(change + 1, 20, null)], LayeredSky.Scales(change + 1.001, change + 1, 20));
            var firstSecond = LayeredSky.Current;
            for (int second = 0; second < 200; second++)
                LayeredSky.Update(change + 1.001, null, 1f);
            check("a new day's mix blends in over minutes from the sky shown, and is shown whole after",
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
            check("rain's deck blends in over the weather's three seconds, not a day's minutes", rainSecond != deck && LayeredSky.Current == deck);
            var overcast = LayeredSky.Mixes.First(mix => mix.Name == "Overcast stratus");
            check("the overcast keeps its whole coverage whatever the day's scale", LayeredSky.Of(overcast, new SkyScales(0.5f, 0.5f, 0.5f)).Low?.Coverage == 0.95f);
            var keptDays = Enumerable.Range(1, 300).Count(day => LayeredSky.Pick(day, 0, null) == LayeredSky.Pick(day - 1, 0, null));
            check("about half the days keep the day before's mix", keptDays > 120 && keptDays < 220);
            check("the depth of field alone draws no clouds",
                EnhancementsModel.Settings(cloudOn.With(Enhancement.Enabled, 0f).With(Enhancement.DepthOfField, 1f), cloudLens with { FreeCamera = true }).Clouds.Enabled == 0);
        }
        {
            var off = Settings(fresh);
            check("everything is off by default, the add-on's master switch too, and the path tracer has no part",
                !fresh.On(Enhancement.Enabled) && EnhancementsModel.Effects.All(field => !fresh.On(field.Id)) && off.Enabled == 0 && off.Ambient.Enabled == 0
                && off.ContactShadows.Enabled == 0 && off.SunShadows.Enabled == 0 && off.Atmosphere.Enabled == 0 && off.LightShafts.Enabled == 0 && off.Wetness.Enabled == 0
                && off.Tonemap.Enabled == 0 && off.Trace.Enabled == 0 && off.Gather.Enabled == 0 && off.View == EnhancementsView.Off && off.Flip == 1);
            check("the defaults are the mockup's: the add-on's own, but for the AgX curve",
                off.Ambient is { Level: 0.6f, AoStrength: 0.5f, AoRadius: 1f, FoliageAoStrength: 0.5f } && off.ContactShadows is { Length: 0.6f, Strength: 1f, FoliageStrength: 0f }
                && off.SunShadows is { LightSize: 0.03f, Strength: 1f } && off.Atmosphere is { Density: 0.000325f, HeightFalloff: 0.02f, SunScatter: 1f, Anisotropy: 0.7f }
                && off.LightShafts is { Strength: 3f, Density: 0.006f, Height: 5f, Anisotropy: 0.6f, Distance: 150f, Patchiness: 1f, PatchSize: 6f, Ambient: 0.3f, Steps: 48 }
                && off.Wetness is { Wetness: 0f, Darkening: 0.35f, Puddles: 0.3f }
                && off.Tonemap is { Curve: EnhancementsCurve.AgX, ExposureEv: 0f, BloomStrength: 1f, Saturation: 1f, Contrast: 1f });
            check("the lens flare is off, from the sun, at the user's tuning: everything 1 but glare and filled arcs 0.5, and its manual light where the add-on puts it",
                off.LensFlare is { Enabled: 0, Source: EnhancementsFlareSource.Sun, Strength: 1f, Arcs: 1f, Rainbow: 1f, FilledArcs: 0.5f, Ghosts: 1f, Streaks: 1f, Glare: 0.5f, Size: 1f,
                    Warmth: 0.5f, Chromatic: 1f, VisibilitySeconds: 0.15f, Texture: 1f }
                && MathF.Abs(off.LensFlare.X - 0.8f) < 1e-6f && MathF.Abs(off.LensFlare.Y - 0.12f) < 1e-6f && !EnhancementsModel.FlareRuns(fresh));
            check("a field without a row keeps the add-on's default", off.ContactShadows.Thickness == 0.25f && off.SunShadows.MinPenumbra == 0.02f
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
            check("the master switch and Ambient light's rows reach the add-on's ambient block",
                on.Enabled == 1 && on.Ambient is { Enabled: 1, Level: 1.25f, AoStrength: 0.8f, AoRadius: 2.5f, FoliageAoStrength: 0.2f });
        check("Ambient light's Color is the game's at 1 and gray at 0, and the tone map's Shadows and Highlights reach the tones block",
            on.AmbientColor.Neutral == 0.75f && Settings(fresh).AmbientColor.Neutral == 0f && Settings(fresh.With(Enhancement.AmbientColor, 0f)).AmbientColor.Neutral == 1f
            && on.Tones is { Shadows: 0.5f, Highlights: -0.75f } && Settings(fresh).Tones is { Shadows: 0f, Highlights: 0f });
        {
            var physical = fresh.With(Enhancement.Enabled, 1).With(Enhancement.PhysicalSky, 1).With(Enhancement.SkyHaziness, 0.25f);
            check("Physical sky reaches the sky block with its haziness, off by default and while the master switch is off, and no longer needs Ambient light",
                Settings(physical).Sky is { Physical: 1u, Haze: 0.25f } && Settings(fresh).Sky.Physical == 0 && Settings(physical.With(Enhancement.Enabled, 0)).Sky.Physical == 0
                && Settings(physical).Ambient is { Enabled: 1u, Level: 1f, AoStrength: 0f, FoliageAoStrength: 0f } && Settings(physical).AmbientColor.Neutral == 0f
                && Settings(physical.With(Enhancement.AmbientLight, 1)).Ambient is { Enabled: 1u, Level: 0.6f, AoStrength: 0.5f });
            check("Physical water reaches the water block only with the physical sky, its clarity in meters and its waves as a share",
                Settings(physical.With(Enhancement.PhysicalWater, 1).With(Enhancement.WaterClarity, 2.5f).With(Enhancement.WaterWaves, 150f).With(Enhancement.WaterSize, 200f)).Water
                    is { Enabled: 1u, Clarity: 2.5f, Waves: 1.5f, Size: 2f }
                && Settings(fresh.With(Enhancement.Enabled, 1).With(Enhancement.PhysicalWater, 1)).Water.Enabled == 0u && Settings(physical).Water.Enabled == 0u);
            check("Sparkles is on by default under Physical water, and off sends the smooth sheen",
                Field(Enhancement.WaterSparkles) is { Kind: EnhancementKind.Switch, Effect: Enhancement.PhysicalWater, Default: 1f, Label: "Sparkles" }
                && Settings(physical).WaterSparkles.Smooth == 0u && Settings(physical.With(Enhancement.WaterSparkles, 0)).WaterSparkles.Smooth == 1u);
            check("Distance haze reaches the aerial block while the physical sky runs, at 8 by default, and shows Off at 0",
                Settings(physical).Aerial.Distance == 8f && Settings(physical.With(Enhancement.DistanceHaze, 20f)).Aerial.Distance == 20f
                && Settings(fresh.With(Enhancement.DistanceHaze, 20f)).Aerial.Distance == 0f
                && EnhancementsModel.ValueText(Field(Enhancement.DistanceHaze))(0f) == "Off" && EnhancementsModel.ValueText(Field(Enhancement.DistanceHaze))(8f) == "8×"
                && EnhancementsModel.ValueText(Field(Enhancement.SkyHaziness)) == null);
            check("Ambient light's Color shows only for the game's sky, and Physical sky says what it does",
                !EnhancementsModel.Shown(Field(Enhancement.AmbientColor), physical.With(Enhancement.AmbientLight, 1), false, false)
                && EnhancementsModel.Shown(Field(Enhancement.AmbientColor), fresh.With(Enhancement.AmbientLight, 1), false, false)
                && EnhancementsModel.Detail(Field(Enhancement.PhysicalSky), fresh) == "Real sky, sun, moon and stars that light the world"
                && EnhancementsModel.Detail(Field(Enhancement.AmbientLevel), fresh) == null);
            check("the Experimental features group holds Physical sky and Clouds, folds them away, and counts its sections while folded",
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
                check("the sky's weather presets read as ours by their names, a clear sky and an unknown one as Sunny",
                    WeatherLooks.OfPreset("BigWorld/Weather_ClearSky") == WeatherKind.Sunny && WeatherLooks.OfPreset("BigWorld/Weather_Rain_Light") == WeatherKind.Rain
                    && WeatherLooks.OfPreset("BigWorld/Weather_Storm") == WeatherKind.Thunderstorm && WeatherLooks.OfPreset("BigWorld/Weather_Snow_Heavy") == WeatherKind.Snow
                    && WeatherLooks.OfPreset("BigWorld/Weather_Foggy") == WeatherKind.Mist && WeatherLooks.OfPreset("BigWorld/Weather_Cloudy") == WeatherKind.Cloudy
                    && WeatherLooks.OfPreset(null) == WeatherKind.Sunny && WeatherLooks.OfPreset("Desert/Weather_Sandstorm") == WeatherKind.Mist);
                check("a cloudy climate over a clear-sky preset looks Cloudy, and over rain still rains",
                    WeatherLooks.Of("BigWorld/Weather_ClearSky", true) == WeatherKind.Cloudy && WeatherLooks.Of("BigWorld/Weather_ClearSky", false) == WeatherKind.Sunny
                    && WeatherLooks.Of("BigWorld/Weather_Rain_Light", true) == WeatherKind.Rain);
                check("Sunny is the user's clouds and haziness, its sun whole; Rain a low stratus with most of the sun held back",
                    sunny.Coverage == user[Enhancement.CloudCoverage] && sunny.Height == user[Enhancement.CloudHeight] && sunny.Haziness == user[Enhancement.SkyHaziness] && sunny.Sun == 1f
                    && rain.Kind == 2 && rain.Coverage > 90f && rain.Height < 1000f && rain.Sun < 0.2f && rain.Mist > 0f);
                var half = WeatherLooks.Between(sunny, rain, 0.5f);
                var quarter = WeatherLooks.Between(sunny, rain, 0.25f);
                check("blending, the numbers go the share of the way and the clouds' shape changes half way",
                    quarter.Kind == sunny.Kind && half.Kind == rain.Kind && Math.Abs(half.Height - (sunny.Height + rain.Height) / 2f) < 1e-3f && Math.Abs(quarter.Sun - (1f - 0.25f * (1f - rain.Sun))) < 1e-5f);
                var clear = WeatherLooks.Between(WeatherLooks.Look(WeatherKind.Sunny, user.With(Enhancement.Clouds, 0)), rain, 0.2f);
                check("from a sky without clouds the cover grows from nothing", clear.Clouds && Math.Abs(clear.Coverage - 0.2f * rain.Coverage) < 1e-3f);
                var weathered = EnhancementsModel.Settings(user, weatherLens, rain);
                var halfMist = EnhancementsModel.Settings(user.With(Enhancement.WeatherMist, 50), weatherLens, rain);
                check("with Weather on, Rain's look goes to the add-on: stratus at its height, its haziness, its mist as the Haze effect, which Mist scales, +1.5 EV, and its deck and mist 2.3 stops brighter",
                    weathered.Clouds is { Enabled: 1, Base: 900f, Type: EnhancementsCloudType.RdrStratus } && weathered.CloudPattern.Pattern == EnhancementsCloudPatternKind.Noise
                    && weathered.Sky.Haze == 0.3f && weathered.Atmosphere.Enabled == 1 && weathered.Atmosphere.Density > 0f && weathered.Rain.Amount == 0.5f
                    && EnhancementsModel.Settings(user, weatherLens, WeatherLooks.Look(WeatherKind.Thunderstorm, user)).Rain.Amount == 1f && EnhancementsModel.Settings(user, weatherLens, WeatherLooks.Look(WeatherKind.Thunderstorm, user)).Rain.Lightning == 1f && weathered.Rain.Lightning == 0f && weathered.Mist.Patchiness == 0.1f && weathered.SceneLight.ExposureEv == -0.7f && weathered.OvercastLight.SkyEv == 0f && EnhancementsModel.Settings(user, weatherLens, sunny).OvercastLight.SkyEv == 0f && EnhancementsModel.Settings(user, weatherLens, WeatherLooks.Look(WeatherKind.Snow, user)).SceneLight.ExposureEv == 1.5f && weathered.Mist.Size == 80f && EnhancementsModel.Settings(user, weatherLens, sunny).Mist.Patchiness == 0f && EnhancementsModel.Settings(user, weatherLens, sunny).Rain.Amount == 0f
                    && Math.Abs(halfMist.Atmosphere.Density - weathered.Atmosphere.Density / 2f) < 1e-9f);
                check("with Weather off, or the physical sky off, the user's own clouds go",
                    EnhancementsModel.Settings(user.With(Enhancement.Weather, 0), weatherLens, rain).Clouds.Base == user[Enhancement.CloudHeight]
                    && EnhancementsModel.Settings(user.With(Enhancement.PhysicalSky, 0), weatherLens, rain).Clouds.Base == user[Enhancement.CloudHeight]);
                var storm = WeatherLooks.Look(WeatherKind.Thunderstorm, user);
                var layered = user.With(Enhancement.CloudType, EnhancementsModel.LayeredClouds);
                var stormDay = Enumerable.Range(10, 200).First(d => LayeredSky.Mixes[LayeredSky.Pick(d, 0, WeatherKind.Thunderstorm)].Name == "Storm deck");
                LayeredSky.Update(stormDay + 0.5, WeatherKind.Thunderstorm, 10f);
                var layeredStorm = EnhancementsModel.Settings(layered, weatherLens, storm);
                check("rain's and a storm's decks have scud under them, and the Layered sky keeps the storm's darker light",
                    weathered.CloudLayers.Middle == 1 && weathered.CloudLayers.MiddleLayer.Base < weathered.Clouds.Base
                    && layeredStorm.Clouds.Sun == 0.4f && layeredStorm.Clouds.Ambient == 0.6f && layeredStorm.Clouds.Thickness == 2500f
                    && layeredStorm.CloudLayers.Middle == 1 && layeredStorm.CloudLayers.MiddleLayer.Base < layeredStorm.Clouds.Base
                    && EnhancementsModel.Settings(user, weatherLens, sunny).CloudLayers.Middle == 0);
                check("Weather's rows need the physical sky", !EnhancementsModel.Usable(Field(Enhancement.Weather), user.With(Enhancement.PhysicalSky, 0))
                    && EnhancementsModel.Usable(Field(Enhancement.WeatherMist), user) && EnhancementsModel.Experimental(Field(Enhancement.WeatherMist)));
            }
            check("a preset saved with Ambient light's Sky and Haze reads them as Physical sky and Haziness",
                EnhancementsModel.Parse("AmbientSky=1;AmbientHaze=0.3", new List<string>()) is { } old && old.On(Enhancement.PhysicalSky) && old[Enhancement.SkyHaziness] == 0.3f);
        }
        check("the tone map's Auto exposure reaches its block as a share of 1, and is off by default",
            MathF.Abs(on.AutoExposure.Strength - 0.6f) < 1e-6f && Settings(fresh).AutoExposure.Strength == 0f
            && Field(Enhancement.ToneMapAutoExposure).Format == "0'%'");
            check("Contact shadows' and Soft sun shadows' rows reach theirs", on.ContactShadows is { Enabled: 1, Length: 1.5f, Strength: 0.75f, FoliageStrength: 0.25f, Thickness: 0.25f }
                && on.SunShadows is { Enabled: 1, LightSize: 0.125f, Strength: 0.5f, MinPenumbra: 0.02f });
            check("Haze's Density counts in multiples of the default 0.000325",
                on.Atmosphere is { Enabled: 1, Density: 0.00065f, HeightFalloff: 0.125f, SunScatter: 4.5f, Anisotropy: 0.25f }
                && MathF.Abs(Settings(fresh.With(Enhancement.HazeDensity, 10f)).Atmosphere.Density - 0.00325f) < 1e-9f
                && Settings(fresh.With(Enhancement.HazeDensity, 0f)).Atmosphere.Density == 0f);
            check("Light shafts' rows reach theirs, the mist's among them", on.LightShafts is
                { Enabled: 1, Strength: 7.5f, Density: 0.032f, Height: 12.5f, Anisotropy: 0.75f, Distance: 600f, Patchiness: 0.5f, PatchSize: 40f, Ambient: 2.25f, Steps: 96 });
            check("Quality is Low, Medium or High: 24, 48 or 96 steps",
                string.Join(",", Field(Enhancement.LightShaftQuality).Options) == "Low,Medium,High"
                && string.Join(",", new[] { 0, 1, 2 }.Select(quality => Settings(fresh.With(Enhancement.LightShaftQuality, quality)).LightShafts.Steps)) == "24,48,96");
            check("Wetness follows the weather at 0, then 25%, 50%, 75% and soaked at 1",
                string.Join(",", Field(Enhancement.Wetness).Options) == "Follows the weather,25%,50%,75%,Soaked" && on.Wetness is { Enabled: 1, Wetness: 0.75f, Darkening: 0.5f, Puddles: 0.75f }
                && new[] { 0f, 0.25f, 0.5f, 0.75f, 1f }.Select((level, at) => Settings(fresh.With(Enhancement.Wetness, at)).Wetness.Wetness == level).All(ok => ok));
            check("Tone map's Curve is the game's, AgX or Neutral, and its rows reach the tone map block",
                on.Tonemap is { Enabled: 1, Curve: EnhancementsCurve.Neutral, ExposureEv: -1.5f, BloomStrength: 0f, Saturation: 1.25f, Contrast: 1.75f }
                && Settings(fresh.With(Enhancement.ToneMapCurve, 0)).Tonemap.Curve == EnhancementsCurve.Game
                && string.Join(",", Field(Enhancement.ToneMapCurve).Options) == "Game,AgX,Neutral");
            check("the trace and the gather stay off whatever is switched on", on.Trace.Enabled == 0 && on.Gather.Enabled == 0);
            check("with the master switch off the add-on's is off, and an effect's switch stays as it is for when it comes back",
                Settings(set.With(Enhancement.Enabled, 0)) is { Enabled: 0 } idle && idle.Atmosphere.Enabled == 1 && idle.Tonemap.BloomStrength == 0f);
        }
        check("a value stays within its row's range, at the decimals the row shows",
            fresh.With(Enhancement.ToneMapExposure, 7f)[Enhancement.ToneMapExposure] == 3f && fresh.With(Enhancement.ToneMapExposure, -7f)[Enhancement.ToneMapExposure] == -3f
            && fresh.With(Enhancement.AmbientLevel, 0.6234f)[Enhancement.AmbientLevel] == 0.62f && fresh.With(Enhancement.LightShaftDistance, 437.4f)[Enhancement.LightShaftDistance] == 437f
            && fresh.With(Enhancement.SunShadowSoftness, 0f)[Enhancement.SunShadowSoftness] == 0.005f && fresh.With(Enhancement.MistDensity, 0.0126f)[Enhancement.MistDensity] == 0.013f
            && fresh.With(Enhancement.AmbientLevel, 0.6f + 0.05f)[Enhancement.AmbientLevel] == 0.65f);
        check("a switch is on or off, a choice one of its options, and a number that is none the default",
            fresh.With(Enhancement.Haze, 5f)[Enhancement.Haze] == 1f && fresh.With(Enhancement.LightShaftQuality, 9f)[Enhancement.LightShaftQuality] == 2f
            && fresh.With(Enhancement.Wetness, -1f)[Enhancement.Wetness] == 0f && fresh.With(Enhancement.ToneMapBloom, float.NaN)[Enhancement.ToneMapBloom] == 1f);
        check("a value set to what it is leaves the same values, and another value makes other ones",
            ReferenceEquals(fresh.With(Enhancement.Haze, 0f), fresh) && !fresh.With(Enhancement.Haze, 1f).Equals(fresh) && fresh.With(Enhancement.Haze, 1f).With(Enhancement.Haze, 0f).Equals(fresh));
        check("the rows' formats are the mockup's", Field(Enhancement.AmbientLevel).Format == "0.00" && Field(Enhancement.AmbientOcclusionRadius).Format == "0.0' m'"
            && Field(Enhancement.SunShadowSoftness).Format == "0.000" && Field(Enhancement.HazeDensity).Format == "0.0'×'" && Field(Enhancement.LightShaftDistance).Format == "0' m'"
            && Field(Enhancement.ToneMapExposure).Format == "0.0' EV'");

        // The preferences: one entry a field, by the field's name.
        check("preferences that hold nothing give the defaults", EnhancementValues.From(_ => null).Equals(fresh));
        {
            var stored = new Dictionary<string, float> { ["Enabled"] = 1f, ["Haze"] = 1f, ["HazeDensity"] = 25f, ["LightShaftQuality"] = 2f, ["ToneMapExposure"] = 0.5f };
            var read = EnhancementValues.From(field => stored.TryGetValue(field.Name, out float value) ? value : null);
            check("each entry is read by its field's name, and a number past the row's range stops at its end",
                read.On(Enhancement.Enabled) && read.On(Enhancement.Haze) && !read.On(Enhancement.LightShafts) && read[Enhancement.HazeDensity] == 10f
                && read[Enhancement.LightShaftQuality] == 2f && read[Enhancement.ToneMapExposure] == 0.5f && read[Enhancement.AmbientLevel] == 0.6f);
        }
        check("a choice's entry holds its option's label", Field(Enhancement.LightShaftQuality).Option("High") == 2f && Field(Enhancement.LightShaftQuality).Option("Ultra") == null
            && Field(Enhancement.Wetness).Option("Follows the weather") == 0f && Field(Enhancement.ToneMapCurve).Option("AgX") == 1f && Field(Enhancement.Haze).Option("On") == null);
        {
            string text = fresh.With(Enhancement.Haze, 1f).With(Enhancement.HazeDensity, 2.5f).ToString();
            var skipped = new List<string>();
            check("the values write as name=number pairs and read back the same",
                text.StartsWith("Enabled=0;AmbientLight=0;AmbientLevel=0.6;AmbientColor=1;AmbientOcclusion=0.5;AmbientOcclusionRadius=1;") && text.Contains(";Haze=1;HazeDensity=2.5;")
                && text.Contains(";ToneMap=0;ToneMapCurve=1;ToneMapExposure=0;ToneMapAutoExposure=0;ToneMapBloom=1;ToneMapSaturation=1;ToneMapContrast=1;ToneMapShadows=0;ToneMapHighlights=0;LensFlare=0;LensFlareSource=0;")
                && text.Contains(";LensFlareWarmth=0.5;LensFlareRedFringe=1;LensFlareTexture=1;PhysicalSky=0;Sunlight=0;SkyHaziness=0.1;SunsetColor=0;DistanceHaze=8;NightBrightness=85;HideGameMist=1;PhysicalWater=0;WaterClarity=6;WaterWaves=100;WaterSize=100;WaterSparkles=1;Clouds=0;")
                && text.EndsWith(";HighlightDiscs=0;HighlightBoost=2;HighlightThreshold=2;BokehContrast=0;LensSoftness=0;LensGlare=0;DiffusionFilter=0")
                && EnhancementsModel.Parse(text, skipped).Equals(fresh.With(Enhancement.Haze, 1f).With(Enhancement.HazeDensity, 2.5f)) && skipped.Count == 0);
            var partial = EnhancementsModel.Parse("Haze=1; nonsense; Fog=3; HazeDensity=x; ToneMapBloom=0", skipped);
            check("a text that leaves fields out takes their defaults, and names what is no field's",
                partial.Equals(fresh.With(Enhancement.Haze, 1f).With(Enhancement.ToneMapBloom, 0f)) && skipped.OrderBy(part => part).SequenceEqual(new[] { "Fog=3", "HazeDensity=x", "nonsense" }));
            check("an empty text holds no values", EnhancementsModel.Parse("", skipped) == null && EnhancementsModel.Parse("7=1", new List<string>()) == null);
        }

        // What shows, what is greyed, and the heading's text.
        {
            var haze = fresh.With(Enhancement.Haze, 1f);
            var running = haze.With(Enhancement.Enabled, 1f);
            check("an effect's own rows show only while its switch is on, whatever the master switch says",
                !EnhancementsModel.Shown(Field(Enhancement.HazeDensity), fresh, false, false) && EnhancementsModel.Shown(Field(Enhancement.HazeDensity), haze, false, false)
                && EnhancementsModel.Shown(Field(Enhancement.HazeDensity), running, false, false) && !EnhancementsModel.Shown(Field(Enhancement.MistDensity), running, false, false));
            check("every effect's switch shows while the category is open, and Grass's custom texture switch and its height only while Grass is on",
                EnhancementsModel.Fields.Where(field => field.Kind == EnhancementKind.Switch && field.Effect == Enhancement.Enabled)
                    .All(field => EnhancementsModel.Shown(field, fresh, false, false))
                && !EnhancementsModel.Shown(Field(Enhancement.GrassCustomTexture), fresh, false, false)
                && EnhancementsModel.Shown(Field(Enhancement.GrassCustomTexture), fresh.With(Enhancement.GrassDepth, 1), false, false)
                && !EnhancementsModel.Shown(Field(Enhancement.GrassCustomHeight), fresh.With(Enhancement.GrassCustomTexture, 1), false, false)
                && EnhancementsModel.Shown(Field(Enhancement.GrassCustomHeight), fresh.With(Enhancement.GrassDepth, 1).With(Enhancement.GrassCustomTexture, 1), false, false));
            EnhancementsSettings GrassOf(EnhancementValues values) => EnhancementsModel.Settings(values, outside);
            var grassy = running.With(Enhancement.GrassDepth, 1).With(Enhancement.GrassDensity, 500);
            check("Grass at Density 500% multiplies the game's grass five times; with the custom texture it draws that, at Height 200% twice as tall; off, neither",
                GrassOf(grassy).Grass.Port == 1 && GrassOf(grassy).Grass.Copies == 5 && GrassOf(grassy.With(Enhancement.GrassCustomTexture, 1)).Grass.Port == 2
                && GrassOf(grassy.With(Enhancement.GrassCustomTexture, 1)).Grass.Height == 2 && GrassOf(grassy.With(Enhancement.GrassDepth, 0)).Grass.Port == 0
                && GrassOf(grassy.With(Enhancement.GrassDensity, 100)).Grass.Port == 0);
            check("Leaf shading at 60% sends 0.6, and off or under a master switch that is off, none",
                Settings(running.With(Enhancement.LeafShading, 1).With(Enhancement.LeafShadingStrength, 60)).Leaves.Shading == 0.6f
                && Settings(running.With(Enhancement.LeafShading, 0)).Leaves.Shading == 0f);
            check("Skill light at 250% runs at 2.5, and off or under a master switch that is off, not at all",
                EnhancementsModel.SkillLightStrength(running.With(Enhancement.SkillLight, 1).With(Enhancement.SkillLightStrength, 250)) == 2.5f
                && EnhancementsModel.SkillLightStrength(running.With(Enhancement.SkillLight, 0)) == 0f
                && EnhancementsModel.SkillLightStrength(running.With(Enhancement.SkillLight, 1).With(Enhancement.Enabled, 0)) == 0f);
            check("folded, none of the category's rows show", EnhancementsModel.Fields.All(field => !EnhancementsModel.Shown(field, running, true, false)));
            var flaring = fresh.With(Enhancement.Enabled, 1).With(Enhancement.LensFlare, 1);
            var manual = flaring.With(Enhancement.LensFlareSource, EnhancementsModel.FlareManual);
            check("the lens flare's position shows only for its manual light", EnhancementsModel.Shown(Field(Enhancement.LensFlareStrength), flaring, false, false)
                && !EnhancementsModel.Shown(Field(Enhancement.LensFlareX), flaring, false, false) && !EnhancementsModel.Shown(Field(Enhancement.LensFlareY), flaring, false, false)
                && EnhancementsModel.Shown(Field(Enhancement.LensFlareX), manual, false, false) && EnhancementsModel.Shown(Field(Enhancement.LensFlareY), manual, false, false));
            var placed = Settings(manual.With(Enhancement.LensFlareX, -1f).With(Enhancement.LensFlareY, 2f).With(Enhancement.LensFlareRedFringe, 3f)).LensFlare;
            check("a manual light at the left edge and a height below the bottom goes to the add-on as 0 and 1.5, with the red fringe as the chromatic spread",
                placed is { Enabled: 1, Source: EnhancementsFlareSource.Manual, X: 0f, Y: 1.5f, Chromatic: 3f, Place: EnhancementsFlarePlace.Scene });
            check("the flare is drawn before the HUD and the panel live and through the countdown, and after ReShade's effects while a screenshot captures",
                EnhancementsModel.LensFlare(flaring, ShotStage.Countdown).Place == EnhancementsFlarePlace.Scene
                && EnhancementsModel.LensFlare(flaring, ShotStage.Capture).Place == EnhancementsFlarePlace.Display);
            check("the lens flare runs with the master switch, and not without it, also beside the depth of field",
                EnhancementsModel.FlareRuns(flaring) && !EnhancementsModel.FlareRuns(flaring.With(Enhancement.Enabled, 0))
                && EnhancementsModel.Settings(flaring.With(Enhancement.Enabled, 0).With(Enhancement.DepthOfField, 1), inside).LensFlare.Enabled == 0);
            check("every row but the master switch is greyed while the master switch is off",
                EnhancementsModel.Usable(Field(Enhancement.Enabled), fresh) && !EnhancementsModel.Usable(Field(Enhancement.Haze), haze)
                && !EnhancementsModel.Usable(Field(Enhancement.HazeDensity), haze)
                && EnhancementsModel.Fields.All(field => EnhancementsModel.Usable(field, running.With(Enhancement.PhysicalSky, 1))));
            check("Physical water's rows are greyed while Physical sky is off, which it draws with",
                !EnhancementsModel.Usable(Field(Enhancement.PhysicalWater), running) && !EnhancementsModel.Usable(Field(Enhancement.WaterClarity), running)
                && EnhancementsModel.Usable(Field(Enhancement.Haze), running));
            check("the heading says Off, or On with the effects that are switched on",
                EnhancementsModel.Summary(fresh) == "Off" && EnhancementsModel.Summary(haze) == "Off" && EnhancementsModel.Summary(fresh.With(Enhancement.Enabled, 1f)) == "On · 0 effects"
                && EnhancementsModel.Summary(running) == "On · 1 effect" && EnhancementsModel.Summary(running.With(Enhancement.LightShafts, 1f).With(Enhancement.ToneMap, 1f)) == "On · 3 effects");
            check("the log names the effects that are switched on", EnhancementsModel.Names(fresh) == "no effect"
                && EnhancementsModel.Names(running.With(Enhancement.ToneMap, 1f)) == "Haze, Tone map");
            var leaves = running.With(Enhancement.LightThroughLeaves, 1f);
            check("Light through leaves sends its strength in hundredths while it is on, and nothing while it is off",
                EnhancementsModel.Settings(leaves, outside).Transmission.Strength == 1f && EnhancementsModel.Settings(leaves.With(Enhancement.LightThroughLeavesStrength, 50f), outside).Transmission.Strength == 0.5f
                && EnhancementsModel.Settings(running, outside).Transmission.Strength == 0f);
        }

        // CameraTools' own depth of field: its rows' values and the add-on's depth of field block.
        {
            var dof = EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfField, 1f), inside);
            check("by default the depth of field is off, and on it is f/2.8 at the autofocus in the center settling in 0.5 s, a disc of at most 3% of the height, round "
                + "with soap bubble 0.6, highlight discs off with their threshold at 2x the average and boost 2, and the bokeh contrast off",
                !fresh.On(Enhancement.DepthOfField) && EnhancementsModel.DepthOfField(fresh, inside).Enabled == 0
                && dof is { Enabled: 1, FNumber: 2.8f, FocusDistance: 0f, FocusX: 0.5f, FocusY: 0.5f, FocusSeconds: 0.5f, MaxBlur: 0.03f, Blades: 0, BladeRoundness: 0.5f,
                    BladeRotation: 0f, SphericalAberration: 0.6f, Chromatic: 0f, CatEye: 0f, Swirl: 0f, Anamorphic: 1f, Scatter: 0, HighlightGain: 2f, HighlightThreshold: 2f,
                    BokehContrast: 0f, Samples: 49 });
            check("the sensor is a full-frame diagonal's in the picture's shape: 22.949 mm at 16:10 and 21.228 mm at 16:9",
                MathF.Abs(dof.SensorHeightMm - 22.94895f) < 1e-3f
                && MathF.Abs(EnhancementsModel.DepthOfField(fresh, inside with { Aspect = 16f / 9f }).SensorHeightMm - 21.22831f) < 1e-3f);
            check("so the add-on's focal length, half the sensor times the projection's P11, is the readout's: 42.82 mm at a 30 degree field of view",
                MathF.Abs(dof.SensorHeightMm * 0.5f / MathF.Tan(15f * MathF.PI / 180f) - 42.8233f) < 1e-2f && MathF.Abs(Lens.FocalLength(30f, 1.6f) - 42.8233f) < 1e-2f);
            check("the Focal length row's rail runs from 160 to 1 degree, grows the focal length by the same ratio over equal steps, and comes back to the field of view it was given",
                MathF.Abs(Lens.ZoomRail(160f, 160f, 1f)) < 1e-5f && MathF.Abs(Lens.ZoomRail(1f, 160f, 1f) - 1f) < 1e-5f
                && MathF.Abs(Lens.FocalLength(Lens.ZoomFieldOfView(0.6f, 160f, 1f), 1.6f) / Lens.FocalLength(Lens.ZoomFieldOfView(0.5f, 160f, 1f), 1.6f)
                    - Lens.FocalLength(Lens.ZoomFieldOfView(0.3f, 160f, 1f), 1.6f) / Lens.FocalLength(Lens.ZoomFieldOfView(0.2f, 160f, 1f), 1.6f)) < 1e-3f
                && MathF.Abs(Lens.ZoomFieldOfView(Lens.ZoomRail(45f, 160f, 1f), 160f, 1f) - 45f) < 1e-3f);
            check("a 1:N miniature makes the sensor N times taller: 229.49 mm at 1:10 and 11474.5 mm at 1:500",
                MathF.Abs(EnhancementsModel.DepthOfField(fresh, inside with { Miniature = 10 }).SensorHeightMm - 229.4895f) < 1e-2f
                && MathF.Abs(EnhancementsModel.DepthOfField(fresh, inside with { Miniature = 500 }).SensorHeightMm - 11474.48f) < 0.5f);
            check("a screenshot gathers 289 samples a pixel, from its countdown on", EnhancementsModel.DepthOfField(fresh, inside with { Shot = ShotStage.Countdown }).Samples == 289
                && EnhancementsModel.DepthOfField(fresh, inside with { Shot = ShotStage.Capture }).Samples == 289);
            check("live play and the countdown blur in the scene, and the capture after ReShade's effects",
                EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfField, 1f), inside).Place == EnhancementsDofPlace.Scene
                && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfField, 1f), inside with { Shot = ShotStage.Countdown }).Place == EnhancementsDofPlace.Scene
                && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfField, 1f), inside with { Shot = ShotStage.Capture }).Place == EnhancementsDofPlace.Display
                && EnhancementsModel.Settings(fresh.With(Enhancement.DepthOfField, 1f), inside with { Shot = ShotStage.Capture }).DepthOfField is { Enabled: 1, Place: EnhancementsDofPlace.Display });
            check("a lens-sampled capture before its samples runs the autofocus alone, and with them the gap fill in the scene",
                EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfField, 1f), inside with { Shot = ShotStage.Capture, LensPending = true }) is
                    { Enabled: 1, Place: EnhancementsDofPlace.Focus }
                && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfField, 1f), inside with { Shot = ShotStage.Countdown, LensPending = true }).Place
                    == EnhancementsDofPlace.Scene
                && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfField, 1f), inside with { Shot = ShotStage.Capture, LensSampled = true, LensFill = 0.5f })
                    .Place == EnhancementsDofPlace.Scene);
            check("outside the free camera the depth of field does not run", EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfField, 1f), outside).Enabled == 0);
            var softened = fresh.With(Enhancement.LensSoftness, 0.8f);
            check("the lens softness sends its radius in the free camera, with the depth of field and the master switch off, which the add-on's switch then holds on with every effect off",
                EnhancementsModel.Settings(softened, inside) is { Enabled: 1, LensSoftness.Radius: 0.8f, DepthOfField.Enabled: 0, Ambient.Enabled: 0, Tonemap.Enabled: 0, LensFlare.Enabled: 0 });
            check("outside the free camera the lens softness is off too, and the add-on's switch with it",
                EnhancementsModel.Settings(softened, outside) is { Enabled: 0, LensSoftness.Radius: 0f });
            var glaring = fresh.With(Enhancement.LensGlare, 1.5f).With(Enhancement.DiffusionFilter, 2f);
            check("the lens glare and the diffusion filter send their strength and Black mist 1/4 in the free camera, with the depth of field and the master switch off, which the add-on's switch then holds on with every effect off",
                EnhancementsModel.Settings(glaring, inside) is { Enabled: 1, LensGlare.Strength: 1.5f, LensGlare.Diffusion: EnhancementsDiffusion.BlackMistQuarter, DepthOfField.Enabled: 0, Ambient.Enabled: 0, Tonemap.Enabled: 0 }
                && EnhancementsModel.Settings(fresh.With(Enhancement.DiffusionFilter, 1f), inside) is { Enabled: 1, LensGlare.Strength: 0f, LensGlare.Diffusion: EnhancementsDiffusion.BlackMistEighth }
                && string.Join(",", Field(Enhancement.DiffusionFilter).Options) == "None,Black mist 1/8,Black mist 1/4,Black mist 1/2" && Field(Enhancement.LensGlare) is { Max: 2f, Step: 0.1f, Default: 0f });
            check("outside the free camera the lens glare and the diffusion filter are off too, and the add-on's switch with them",
                EnhancementsModel.Settings(glaring, outside) is { Enabled: 0, LensGlare.Strength: 0f, LensGlare.Diffusion: EnhancementsDiffusion.None });

            var manual = fresh.With(Enhancement.DepthOfFieldFocusMode, EnhancementsModel.ManualFocus).With(Enhancement.DepthOfFieldFocusDistance, 3.5f);
            check("Manual distance focuses at the Focus distance in meters, and Focus point at 0, the add-on's autofocus",
                EnhancementsModel.DepthOfField(manual, inside).FocusDistance == 3.5f
                && EnhancementsModel.DepthOfField(manual.With(Enhancement.DepthOfFieldFocusMode, EnhancementsModel.FocusPoint), inside).FocusDistance == 0f
                && string.Join(",", Field(Enhancement.DepthOfFieldFocusMode).Options) == "Focus point,Manual distance,Eyes");
            check("the focus point's -1 to 1 from the left and the top is the add-on's 0 to 1 from the top left",
                EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldFocusX, -1f).With(Enhancement.DepthOfFieldFocusY, -1f), inside) is { FocusX: 0f, FocusY: 0f }
                && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldFocusX, 1f).With(Enhancement.DepthOfFieldFocusY, 0.5f), inside) is { FocusX: 1f, FocusY: 0.75f });
            var stops = Field(Enhancement.DepthOfFieldAperture).Options;
            check("Aperture runs in third stops from f/1 to f/22, the add-on's range",
                stops[0] == "f/1" && stops[^1] == "f/22" && stops.Length == 28 && stops[(int)Field(Enhancement.DepthOfFieldAperture).Default] == "f/2.8"
                && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldAperture, 0f), inside).FNumber == 1f
                && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldAperture, 27f), inside).FNumber == 22f);
            check("Max blur is the largest disc's radius in hundredths of the height: 1 is 0.01 and 8 is 0.08",
                EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldMaxBlur, 1f), inside).MaxBlur == 0.01f
                && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldMaxBlur, 8f), inside).MaxBlur == 0.08f);
            check("Aperture shape is round or 5 to 9 blades",
                string.Join(",", Field(Enhancement.BokehShape).Options) == "Round,5 blades,6 blades,7 blades,8 blades,9 blades"
                && string.Join(",", Enumerable.Range(0, 6).Select(shape => EnhancementsModel.DepthOfField(fresh.With(Enhancement.BokehShape, shape), inside).Blades)) == "0,5,6,7,8,9");
            var bokeh = fresh.With(Enhancement.BladeRoundness, 0.25f).With(Enhancement.BladeRotation, 45f).With(Enhancement.SoapBubble, -1f)
                .With(Enhancement.BokehChromaticAberration, 2f).With(Enhancement.CatsEye, 1f).With(Enhancement.Swirl, 0.5f).With(Enhancement.AnamorphicRatio, 2f)
                .With(Enhancement.HighlightDiscs, 1f).With(Enhancement.HighlightBoost, 4f).With(Enhancement.HighlightThreshold, 3.5f).With(Enhancement.BokehContrast, 0.75f);
            check("the bokeh and highlight rows reach the block as they read: soap bubble is the spherical aberration, discs the scatter and boost the gain",
                EnhancementsModel.DepthOfField(bokeh, inside) is { BladeRoundness: 0.25f, BladeRotation: 45f, SphericalAberration: -1f, Chromatic: 2f, CatEye: 1f, Swirl: 0.5f,
                    Anamorphic: 2f, Scatter: 1, HighlightGain: 4f, HighlightThreshold: 3.5f, BokehContrast: 0.75f });
            check("the rows keep to the mockup's ranges", fresh.With(Enhancement.HighlightThreshold, 1f)[Enhancement.HighlightThreshold] == 1.5f
                && fresh.With(Enhancement.AnamorphicRatio, 3f)[Enhancement.AnamorphicRatio] == 2f && fresh.With(Enhancement.BokehContrast, 2f)[Enhancement.BokehContrast] == 1f
                && fresh.With(Enhancement.BokehChromaticAberration, 7f)[Enhancement.BokehChromaticAberration] == 5f
                && fresh.With(Enhancement.DepthOfFieldFocusDistance, 0.1f)[Enhancement.DepthOfFieldFocusDistance] == 0.3f
                && fresh.With(Enhancement.DepthOfFieldFocusDistance, 77f)[Enhancement.DepthOfFieldFocusDistance] == 50f
                && fresh.With(Enhancement.DepthOfFieldFocusX, 0.1234f)[Enhancement.DepthOfFieldFocusX] == 0.123f);
            check("the Focus distance row's rail is logarithmic: 0 is 0.3 m, 1 is 50 m, the middle 3.873 m, and 2 m sits at 0.3708",
                MathF.Abs(Lens.Meters(0f, 0.3f, 50f) - 0.3f) < 1e-5f && MathF.Abs(Lens.Meters(1f, 0.3f, 50f) - 50f) < 1e-3f
                && MathF.Abs(Lens.Meters(0.5f, 0.3f, 50f) - 3.87298f) < 1e-3f && MathF.Abs(Lens.Rail(2f, 0.3f, 50f) - 0.370821f) < 1e-4f);
            check("Focus speed is the add-on's seconds to cover 99% of the way, 0 to 3 in tenths: 0 jumps, 7 is 3 and 0.123 is 0.1",
                EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldFocusSpeed, 0f), inside).FocusSeconds == 0f
                && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldFocusSpeed, 1.5f), inside).FocusSeconds == 1.5f
                && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldFocusSpeed, 7f), inside).FocusSeconds == 3f
                && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldFocusSpeed, 0.123f), inside).FocusSeconds == 0.1f);
            var onEyes = fresh.With(Enhancement.DepthOfFieldFocusMode, EnhancementsModel.EyeFocus).With(Enhancement.DepthOfFieldFocusSpeed, 1f);
            var iris = new EyeSight(1.234f, 0.5f, -0.25f);
            check("Eyes autofocuses at the iris, 0.75 across and 0.375 down, from 1.234 m at the Focus speed, and with no iris at the focus point, as fast",
                EnhancementsModel.DepthOfField(onEyes, inside with { Eye = iris }) is { FocusDistance: 0f, EyeDistance: 1.234f, FocusX: 0.75f, FocusY: 0.375f, FocusSeconds: 1f }
                && EnhancementsModel.DepthOfField(onEyes.With(Enhancement.DepthOfFieldFocusX, -0.5f), inside) is { FocusDistance: 0f, EyeDistance: 0f, FocusX: 0.25f, FocusY: 0.5f, FocusSeconds: 1f });
            check("Focus point and Manual distance leave an iris alone",
                EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldFocusX, -0.5f), inside with { Eye = iris }) is { FocusDistance: 0f, EyeDistance: 0f, FocusX: 0.25f, FocusY: 0.5f }
                && EnhancementsModel.DepthOfField(fresh.With(Enhancement.DepthOfFieldFocusMode, EnhancementsModel.ManualFocus).With(Enhancement.DepthOfFieldFocusDistance, 3f),
                    inside with { Eye = iris }) is { FocusDistance: 3f, EyeDistance: 0f, FocusX: 0.5f, FocusSeconds: 0f });
            check("an eye bone's axis out of the face is the one nearest the character's forward in its frame: -Z, +X and -Y, named so",
                Lens.FacingAxis(new Vec3(0.1f, -0.2f, -0.97f)) == -Vec3.UnitZ && Lens.FacingAxis(new Vec3(0.8f, 0.5f, -0.3f)) == Vec3.UnitX
                && Lens.FacingAxis(new Vec3(0.3f, -0.9f, 0.4f)) == -Vec3.UnitY && Lens.AxisName(-Vec3.UnitZ) == "-Z" && Lens.AxisName(Vec3.UnitX) == "+X"
                && Lens.AxisName(-Vec3.UnitY) == "-Y");
            var irisAhead = Lens.Iris(new Vec3(1f, 1.5f, 3f), new Vec3(0f, 0f, -2f), 0.06f);
            check("the iris lies 0.4 of the eyes' 6 cm out along the gaze: 2.4 cm from a bone at z 3 looking along -Z, and at the bone with one eye",
                MathF.Abs(irisAhead.X - 1f) < 1e-6f && MathF.Abs(irisAhead.Y - 1.5f) < 1e-6f && MathF.Abs(irisAhead.Z - 2.976f) < 1e-6f
                && Lens.Iris(new Vec3(1f, 1.5f, 3f), new Vec3(0f, 0f, -2f), 0f) == new Vec3(1f, 1.5f, 3f));
            check("the distance to an eye is along the view axis: 2 m ahead and 1 m aside is 2 m, 4 m ahead of a moved camera 4 m, and behind it -1 m",
                Lens.AlongView(new Vec3(1f, 0f, 2f), Vec3.Zero, Vec3.UnitZ) == 2f
                && Lens.AlongView(new Vec3(3f, 1f, 5f), new Vec3(3f, 1f, 1f), new Vec3(0f, 0f, 4f)) == 4f
                && Lens.AlongView(new Vec3(0f, 0f, -1f), Vec3.Zero, Vec3.UnitZ) == -1f);
            EyeSight eyeAt100 = new(1.00f, 0.1f, 0f), eyeAt102 = new(1.02f, 0.2f, 0f), eyeAt105 = new(1.05f, 0.2f, 0f);
            check("Eyes picks the nearer eye, and keeps the one in focus until the other is 3 cm nearer",
                Lens.NearerEye(eyeAt100, eyeAt102, -1) == 0 && Lens.NearerEye(eyeAt102, eyeAt100, -1) == 1
                && Lens.NearerEye(eyeAt102, eyeAt100, 0) == 0 && Lens.NearerEye(eyeAt100, eyeAt102, 1) == 1
                && Lens.NearerEye(eyeAt105, eyeAt100, 0) == 1 && Lens.NearerEye(eyeAt100, eyeAt105, 1) == 0);
            check("Eyes falls back to the focus point with no eyes, both behind the camera or both off the screen, and takes the one eye still seen",
                Lens.NearerEye(null, null, 0) == -1
                && Lens.NearerEye(new EyeSight(-0.5f, 0f, 0f), new EyeSight(-0.4f, 0f, 0f), 1) == -1
                && Lens.NearerEye(new EyeSight(1f, 1.2f, 0f), new EyeSight(1f, 0f, -1.1f), -1) == -1
                && Lens.NearerEye(null, eyeAt102, 0) == 1 && Lens.NearerEye(new EyeSight(0.9f, -1.01f, 0f), eyeAt102, 0) == 1
                && Lens.NearerEye(eyeAt105, new EyeSight(0f, 0f, 0f), 1) == 0);
            check("a manual distance jumps whatever the Focus speed", EnhancementsModel.DepthOfField(manual.With(Enhancement.DepthOfFieldFocusSpeed, 2f), inside).FocusSeconds == 0f);
            check("Focus speed reads Instant at 0 and else the seconds: 0.1 s, 0.5 s and 3 s",
                Lens.Settle(0f) == "Instant" && Lens.Settle(0.00001f) == "Instant" && Lens.Settle(0.1f) == "0.1 s" && Lens.Settle(0.5f) == "0.5 s" && Lens.Settle(3f) == "3 s");
            check("iMMERSE's AUTOFOCUS_SPEED 0 is 2 s, 0.75 is 0.5 s and 1 is Instant, and 0.5 s back is 0.75, 5 s 0",
                Lens.ImmerseSeconds(0f) == 2f && Lens.ImmerseSeconds(0.75f) == 0.5f && Lens.ImmerseSeconds(1f) == 0f
                && Lens.ImmerseSpeed(0.5f) == 0.75f && Lens.ImmerseSpeed(0f) == 1f && Lens.ImmerseSpeed(5f) == 0f);

            var haze = fresh.With(Enhancement.Haze, 1f).With(Enhancement.ToneMap, 1f).With(Enhancement.DepthOfField, 1f);
            var alone = EnhancementsModel.Settings(haze, inside);
            check("with the master switch off the depth of field runs alone: the add-on's switch is on and every effect's off",
                alone.Enabled == 1 && alone.DepthOfField.Enabled == 1 && alone.Atmosphere.Enabled == 0 && alone.Tonemap.Enabled == 0 && alone.Ambient.Enabled == 0
                && alone.ContactShadows.Enabled == 0 && alone.SunShadows.Enabled == 0 && alone.LightShafts.Enabled == 0 && alone.Wetness.Enabled == 0
                && alone.Trace.Enabled == 0 && alone.Gather.Enabled == 0 && alone.View == EnhancementsView.Off);
            check("outside the free camera, or with it off, nothing runs under the master switch off",
                EnhancementsModel.Settings(haze, outside) is { Enabled: 0, DepthOfField.Enabled: 0 }
                && EnhancementsModel.Settings(haze.With(Enhancement.DepthOfField, 0f), inside) is { Enabled: 0, DepthOfField.Enabled: 0 });
            check("with the master switch on the effects run beside it",
                EnhancementsModel.Settings(haze.With(Enhancement.Enabled, 1f), inside) is { Enabled: 1, Atmosphere.Enabled: 1, Tonemap.Enabled: 1, DepthOfField.Enabled: 1 });
            check("the depth of field's switch is no effect of the Graphics tab's",
                EnhancementsModel.Summary(fresh.With(Enhancement.Enabled, 1f).With(Enhancement.DepthOfField, 1f)) == "On · 0 effects"
                && EnhancementsModel.Effects.All(field => !field.Lens));

            var lens = fresh.With(Enhancement.DepthOfField, 1f).With(Enhancement.DepthOfFieldAperture, 3f).With(Enhancement.SoapBubble, 1f);
            check("Reset's values keep the depth of field's: everything else back at its default",
                fresh.WithLensOf(lens.With(Enhancement.Haze, 1f)).Equals(lens) && ReferenceEquals(fresh.WithLensOf(fresh), fresh));
            var run = new EnhancementRun(lens);
            var preset = fresh.With(Enhancement.Enabled, 1f).With(Enhancement.Haze, 1f);
            check("a screenshot runs its preset's enhancements with the user's own depth of field",
                run.Hold(preset).Running.Equals(preset.WithLensOf(lens)) && run.Hold(preset).Running.On(Enhancement.DepthOfField)
                && run.Hold(preset).Running[Enhancement.SoapBubble] == 1f);
            check("a preset that differs only in the depth of field changes nothing in a shot", ReferenceEquals(run.Hold(fresh.WithLensOf(fresh)), run));

            var skipped = new List<string>();
            var saved = Presets.Saved(PresetSlot.Highest, new Dictionary<int, int>(), Overrides.None, null, lens);
            string text = Presets.Text(saved);
            check("a saved preset holds none of the depth of field's values: it ends with Weather's",
                !text.Contains("DepthOfField") && !text.Contains("SoapBubble") && !text.Contains("BokehContrast") && text.EndsWith(";CloudKind=0;Weather=0;WeatherMist=100;WeatherRain=1")
                && skipped.Count == 0);
            var userLens = fresh.With(Enhancement.DepthOfField, 1f).With(Enhancement.DepthOfFieldFocusMode, EnhancementsModel.EyeFocus)
                .With(Enhancement.DepthOfFieldFocusSpeed, 1.5f).With(Enhancement.DepthOfFieldAperture, 5f).With(Enhancement.SoapBubble, 0.2f);
            var shafted = saved with { Enhancements = lens.With(Enhancement.Enabled, 1f).With(Enhancement.LightShafts, 1f) };
            var roundTrip = Presets.Parse(PresetSlot.Highest, Presets.Text(shafted), skipped);
            check("a preset round trip leaves the depth of field as the user has it: on, Eyes, 1.5 s, the sixth stop and soap bubble 0.2, with the preset's light shafts",
                Presets.Enhance(roundTrip, userLens, null) is var (applied, keptForRestore) && applied.On(Enhancement.LightShafts) && applied.On(Enhancement.Enabled)
                && applied.On(Enhancement.DepthOfField) && applied[Enhancement.DepthOfFieldFocusMode] == 2f && applied[Enhancement.DepthOfFieldFocusSpeed] == 1.5f
                && applied[Enhancement.DepthOfFieldAperture] == 5f && applied[Enhancement.SoapBubble] == 0.2f && ReferenceEquals(keptForRestore, userLens) && skipped.Count == 0);
            var old316 = Presets.Parse(PresetSlot.Highest, "Enabled=1;Haze=1;DepthOfField=1;DepthOfFieldAperture=3;SoapBubble=1", skipped);
            check("a preset that builds 314 to 316 saved with the depth of field's keys applies without them, warns of nothing and saves without them",
                Presets.Enhance(old316, userLens, null) is var (fromOld, _) && fromOld.On(Enhancement.Haze) && fromOld[Enhancement.DepthOfFieldAperture] == 5f
                && fromOld[Enhancement.SoapBubble] == 0.2f && fromOld.On(Enhancement.DepthOfField) && skipped.Count == 0 && !Presets.Text(old316).Contains("DepthOfField")
                && Presets.Text(old316) == "Enabled=1;Haze=1");
            var beforeWater = Presets.Parse(PresetSlot.Highest, "Enabled=1;Haze=1;PhysicalSky=1", skipped);
            var userWater = fresh.With(Enhancement.Enabled, 1f).With(Enhancement.PhysicalSky, 1f).With(Enhancement.PhysicalWater, 1f).With(Enhancement.WaterWaves, 2f);
            check("a preset saved before Physical water keeps the user's water and its waves, says Keep under its switch, and saves only the keys it named",
                beforeWater.EnhancementsOver(userWater) is { } shot && shot.On(Enhancement.PhysicalWater) && shot[Enhancement.WaterWaves] == 2f && shot.On(Enhancement.Haze)
                && Presets.Enhance(beforeWater, userWater, null) is var (switched, _) && switched.On(Enhancement.PhysicalWater) && switched.On(Enhancement.Haze)
                && Presets.SwitchNote(beforeWater, Enhancement.PhysicalWater) == "Keep" && Presets.SwitchNote(beforeWater, Enhancement.Haze) == "On"
                && Presets.Text(beforeWater) == "Enabled=1;Haze=1;PhysicalSky=1" && skipped.Count == 0);
            check("a preset that differs only in the depth of field changes nothing, says Keep under its switch, and Restore keeps the depth of field as it is",
                Presets.Enhance(roundTrip with { Enhancements = userLens.WithLensOf(fresh) }, userLens, null) is var (same, none) && ReferenceEquals(same, userLens) && none == null
                && Presets.SwitchNote(roundTrip, Enhancement.DepthOfField) == "Keep" && Presets.SwitchNote(roundTrip, Enhancement.LightShafts) == "On"
                && Presets.Restored(fresh.With(Enhancement.Haze, 1f), userLens) is { } restored && restored.On(Enhancement.Haze) && restored[Enhancement.DepthOfFieldAperture] == 5f
                && restored[Enhancement.DepthOfFieldFocusMode] == 2f);
            check("a preset saved before the depth of field reads with its defaults, off",
                Presets.Parse(PresetSlot.Highest, "Enabled=1;Haze=1", skipped).Enhancements is { } old && !old.On(Enhancement.DepthOfField)
                && old[Enhancement.SoapBubble] == 0.6f && old[Enhancement.BokehContrast] == 0f && skipped.Count == 0);
        }
    }
}
