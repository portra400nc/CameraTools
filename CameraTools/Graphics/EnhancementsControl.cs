using CameraToolsEnhancements;
using MelonLoader;
using UnityEngine;

namespace CameraTools
{
    // The Graphics tab's Enhancements category, and the only owner of the add-on's settings, CameraTools' own depth of
    // field's among them, whose rows DepthOfField has. Each switch and value is an entry of the CameraToolsEnhancements
    // preferences: a change goes to the add-on at once and is saved a moment later, and the add-on gets the saved values
    // whenever ReShade loads it, which is some time after the game starts. EnhancementsModel holds the rows and the rules.
    internal static class EnhancementsControl
    {
        private const string Category = "CameraToolsEnhancements";
        // How long after the last change the preferences are written and the log names the values: a dragged slider
        // changes them every frame.
        private const float SaveDelay = 1f;

        // By field: writes a value to the field's entry.
        private static readonly Action<float>[] writers = new Action<float>[EnhancementsModel.Fields.Length];
        private static MelonPreferences_Entry<bool> folded, experimentalFolded;
        // The user's own values, which the preferences keep, and a screenshot's preset's while it runs them.
        private static EnhancementRun run = new(EnhancementValues.Defaults);
        private static int connections;
        // What the depth of field's block was last made for.
        private static LensView lens;
        private static EnhancementsView view;
        private static bool volume;
        private static int probeRdrMix;
        private static float? probeCoverage;
        private static float? saveAt;
        // While the weather's look blends, the add-on gets it again at most this often, in real seconds.
        private const float WeatherEvery = 0.25f;
        private static float weatherSentAt;
        private static bool unsaved;
        // The heading's text for the values it was made from.
        private static (EnhancementValues Of, string Text) summary;

        // The user's own values.
        public static EnhancementValues Values => run.Own;

        private static EnhancementValues Running => run.Running;

        // What the add-on runs now: the user's own values, or those a screenshot holds.
        public static EnhancementValues RunningValues => run.Running;

        public static bool Folded => folded.Value;

        public static bool ExperimentalFolded => experimentalFolded.Value;

        // The right of the heading: why the add-on cannot run the effects, or whether anything is switched on.
        private static string State
        {
            get
            {
                if (Enhancements.Missing is { } missing)
                    return missing;
                if (!ReferenceEquals(summary.Of, Values))
                    summary = (Values, EnhancementsModel.Summary(Values));
                return summary.Text;
            }
        }

        // The category's rows, as the mockup lists them: the heading that folds them, the master switch, each effect's
        // switch with the effect's own rows under it, and the reset.
        public static IEnumerable<Row> Rows()
        {
            yield return new FoldRow("Enhancements", () => !Folded, () => SetFolded(folded, !Folded), () => State);
            foreach (var field in EnhancementsModel.Fields.Where(field => !field.Lens))
            {
                if (field.Id == Enhancement.PhysicalSky)
                    yield return new FoldRow("Experimental features", () => !ExperimentalFolded, () => SetFolded(experimentalFolded, !ExperimentalFolded),
                        () => EnhancementsModel.ExperimentalSummary(ExperimentalFolded)) { Shown = () => !Folded };
                Func<bool> shown = () => EnhancementsModel.Shown(field, Values, Folded, ExperimentalFolded);
                Func<bool> usable = field.Id == Enhancement.Enabled ? null : () => EnhancementsModel.Usable(field, Values);
                if (field.Kind == EnhancementKind.Switch)
                {
                    // The line that says what the presets set a switch to comes with a saved preset and makes the row
                    // taller, so each switch has a row without the line and a row with it.
                    string detail = EnhancementsModel.Detail(field, Values);
                    // A switch under an effect's switch, as Grass's custom texture, starts further in, and its line can change.
                    bool sub = field.Effect != Enhancement.Enabled && !field.IsEffect && field.Id != Enhancement.Enabled;
                    var plain = new ToggleRow(field.Label, () => Values.On(field.Id), on => Change(field.Id, on ? 1f : 0f), usable)
                    {
                        Shown = () => shown() && !Graphics.PresetsEnhance, Sub = sub,
                        Detail = sub ? () => EnhancementsModel.Detail(field, Values) : detail != null ? () => detail : null,
                    };
                    yield return plain;
                    yield return plain with { Shown = () => shown() && Graphics.PresetsEnhance, Note = () => Graphics.SwitchNote(field.Id) };
                    if (field.Id == Enhancement.Weather)
                        yield return new InfoRow("Now", () => WeatherFollow.Now, usable) { Shown = () => shown() && Values.On(Enhancement.Weather), Sub = true };
                    continue;
                }
                // Type's row shows its options in their own order, Layered first, while presets keep each one's value.
                if (field.Id == Enhancement.CloudType)
                {
                    int[] order = EnhancementsModel.CloudTypeOrder;
                    yield return new ChoiceRow(field.Label, order.Select(value => field.Options[value]).ToArray(), () => Array.IndexOf(order, (int)Values[field.Id]),
                        position => Change(field.Id, order[position]), null, usable) { Shown = shown, Sub = true };
                    Func<bool> layered = () => shown() && (int)Values[Enhancement.CloudType] == EnhancementsModel.LayeredClouds;
                    yield return new InfoRow("Today's sky", () => LayeredSky.Name, usable) { Shown = layered, Sub = true };
                    yield return new ActionRow("New sky", LayeredSky.Roll, "Roll", usable) { Shown = layered, Sub = true };
                    continue;
                }
                yield return field.Kind switch
                {
                    EnhancementKind.Choice => new ChoiceRow(field.Label, field.Options, () => (int)Values[field.Id], position => Change(field.Id, position), null, usable)
                    {
                        Shown = shown, Sub = true, Detail = EnhancementsModel.Detail(field, Values) != null ? () => EnhancementsModel.Detail(field, Values) : null,
                    },
                    _ => new SliderRow(field.Label, field.Min, field.Max, field.Step, field.Format, () => Values[field.Id], value => Change(field.Id, value),
                        Display: EnhancementsModel.ValueText(field), Enabled: usable)
                    {
                        Shown = shown, Sub = true,
                    },
                };
                // Last in Experimental features, once the live path tracing row is unlocked.
                if (field.Id == Enhancement.WeatherRain)
                    yield return new ToggleRow("Live path tracing", () => LiveTrace.On, on => { if (on != LiveTrace.On) LiveTrace.Toggle(); })
                    {
                        Shown = () => !Folded && !ExperimentalFolded && EnhancementsShot.LiveTraceShown,
                        Detail = () => LiveTrace.On ? "Traced light that follows the camera" : "Pause the game to start",
                    };
                if (field.Id == Enhancement.NightBrightness)
                    yield return new StepperRow("Moon day", () => NightSky.MoonDays, () => NightSky.MoonDay, NightSky.SetMoonDay, NightSky.MoonPhase, usable)
                    {
                        Shown = shown, Sub = true, Display = () => $"Day {NightSky.MoonDay + 1}", Icon = () => Shapes.Moon(NightSky.MoonDay),
                    };
            }
            yield return new ActionRow("Reset enhancements", Reset, "Reset") { Shown = () => !Folded };
        }

        public static void Load()
        {
            var category = MelonPreferences.CreateCategory(Category);
            folded = category.CreateEntry("Folded", false, description: "Fold the Graphics tab's Enhancements category away, so only its heading shows.");
            experimentalFolded = category.CreateEntry("ExperimentalFolded", true,
                description: "Fold the Enhancements category's Experimental features group away, so only its heading shows.");
            bool oldPhysical = OldSkyWasPhysical(category);
            var readers = new Func<float?>[writers.Length];
            foreach (var field in EnhancementsModel.Fields)
                (readers[(int)field.Id], writers[(int)field.Id]) = Entry(category, field);
            // The hidden LightGammaFix preference became the Sunlight row: off was the bright sun.
            var gammaFix = category.CreateEntry("LightGammaFix", true, is_hidden: true);
            if (!gammaFix.Value)
            {
                writers[(int)Enhancement.Sunlight](EnhancementsModel.SunBright);
                Log("LightGammaFix was off, so Sunlight is Bright.");
            }
            category.DeleteEntry("LightGammaFix");
            if (oldPhysical && readers[(int)Enhancement.AmbientLight]() == 1f)
            {
                writers[(int)Enhancement.PhysicalSky](1f);
                Log("Ambient light's Sky was Physical, so Physical sky is on.");
            }
            // Light through leaves came after the user's settings: the first time, it is on where the enhancements are.
            var leavesSeen = category.CreateEntry("LightThroughLeavesSeen", false, is_hidden: true);
            if (!leavesSeen.Value)
            {
                leavesSeen.Value = true;
                if (readers[(int)Enhancement.Enabled]() == 1f)
                    writers[(int)Enhancement.LightThroughLeaves](1f);
            }
            EnhancementsModel.CustomGrassFound = () => CustomGrass.Found;
            // So did Leaf shading.
            var leavesShadingSeen = category.CreateEntry("LeafShadingSeen", false, is_hidden: true);
            if (!leavesShadingSeen.Value)
            {
                leavesShadingSeen.Value = true;
                if (readers[(int)Enhancement.Enabled]() == 1f)
                    writers[(int)Enhancement.LeafShading](1f);
            }
            // So did Skill light.
            var skillLightSeen = category.CreateEntry("SkillLightSeen", false, is_hidden: true);
            if (!skillLightSeen.Value)
            {
                skillLightSeen.Value = true;
                if (readers[(int)Enhancement.Enabled]() == 1f)
                    writers[(int)Enhancement.SkillLight](1f);
            }
            // So did Grass depth.
            var grassSeen = category.CreateEntry("GrassDepthSeen", false, is_hidden: true);
            if (!grassSeen.Value)
            {
                grassSeen.Value = true;
                if (readers[(int)Enhancement.Enabled]() == 1f)
                    writers[(int)Enhancement.GrassDepth](1f);
            }
            run = new EnhancementRun(EnhancementValues.From(field => readers[(int)field.Id]()));
            // An entry may hold what its row cannot, such as a number past the row's range, and then says what was read.
            foreach (var field in EnhancementsModel.Fields)
                writers[(int)field.Id](Values[field.Id]);
            MelonPreferences.Save();
            Log($"the preferences hold {Describe(Values)}.");
        }

        // Once a frame, after Enhancements.Update. An add-on that ReShade loaded has none of the settings yet. The depth
        // of field's block follows the free camera, the picture's shape, the miniature scale and the screenshot.
        public static void Update()
        {
            // The physical sky draws its own sun, which the game's flare would double.
            GameFlare.Update(Enhancements.Connected && (EnhancementsModel.FlareRuns(Running) || EnhancementsModel.SkyDrawn(Running)));
            // The depth of field and the lens flare of a shot draw over the finished frame, toast and all: they leave the
            // toast as it was.
            Enhancements.SetKeepRect(CameraUi.ToastScreenRect);
            // The game's clouds go while CameraTools' own run; under the physical sky alone the add-on draws them in its light.
            GameClouds.Update(Enhancements.Connected && EnhancementsModel.CloudsRun(Running), Enhancements.Connected && EnhancementsModel.SkyDrawn(Running),
                Running.On(Enhancement.HideGameMist));
            WeatherFollow.Update(Enhancements.Connected && EnhancementsModel.WeatherRuns(Running), Running);
            if (EnhancementsModel.CloudsRun(Running) && (int)Running[Enhancement.CloudType] == EnhancementsModel.LayeredClouds)
                // A traced shot holds the sky as its scene caught it: a blend going on changed the sun the clouds let through,
                // which built the trace's sky map again and started its samples over.
                LayeredSky.Update(NightSky.Days, WeatherFollow.Kind, EnhancementsShot.HoldsSky ? 0f : RealClock.Delta);
            GameRain.Update(WeatherFollow.Current?.Rain > 0f && Running.On(Enhancement.WeatherRain));
            var now = DepthOfField.Frame;
            if (connections != Enhancements.Connections)
            {
                connections = Enhancements.Connections;
                lens = now;
                ulong generation = Enhancements.Apply(EnhancementsModel.Settings(Running, lens, WeatherFollow.Current));
                Log($"the add-on connected and runs {Describe(Running)}, as its settings {generation}.");
            }
            else if (now != lens || view != EnhancementsModel.ProbeView || volume != EnhancementsModel.ProbePaintedClouds || LayeredSky.Changed || probeRdrMix != EnhancementsModel.ProbeRdrMix || probeCoverage != EnhancementsModel.ProbeCoverage || WeatherFollow.Changed && Time.unscaledTime >= weatherSentAt + WeatherEvery)
            {
                lens = now;
                view = EnhancementsModel.ProbeView;
                volume = EnhancementsModel.ProbePaintedClouds;
                probeRdrMix = EnhancementsModel.ProbeRdrMix;
                probeCoverage = EnhancementsModel.ProbeCoverage;
                weatherSentAt = Time.unscaledTime;
                if (Enhancements.Connected)
                    Enhancements.Apply(EnhancementsModel.Settings(Running, lens, WeatherFollow.Current));
            }
            if (saveAt is not float at || Time.unscaledTime < at)
                return;
            saveAt = null;
            if (unsaved)
                MelonPreferences.Save();
            unsaved = false;
            Log($"now {Describe(Running)}{(Enhancements.Connected ? "" : ", which wait for the add-on")}: {Running}.");
        }

        // Sets the user's own values: has the add-on run them and writes the ones that changed to their entries, which
        // Update saves. Returns whether any changed.
        public static bool Set(EnhancementValues values)
        {
            if (values.Equals(Values))
                return false;
            foreach (var field in EnhancementsModel.Fields)
                if (values[field.Id] != Values[field.Id])
                    writers[(int)field.Id](values[field.Id]);
            run = run with { Own = values };
            unsaved = true;
            Push();
            return true;
        }

        private static void Change(Enhancement id, float value) => Set(EnhancementsModel.Edit(Values, id, value));

        // The Sunlight row from an A/B switch for tests.
        public static void SetSunlight(int choice) => Change(Enhancement.Sunlight, choice);

        // Every switch and value of the category back to its default: everything off. The depth of field has no row here
        // and stays.
        private static void Reset()
        {
            Set(EnhancementValues.Defaults.WithLensOf(Values));
            Log("every switch and value is back at its default.");
            CameraUi.Toast("Enhancements are back to their defaults");
        }

        private static void SetFolded(MelonPreferences_Entry<bool> entry, bool on)
        {
            entry.Value = on;
            MelonPreferences.Save();
        }

        // Before the physical sky had its own switch, Ambient light's Sky choice switched it on, with Ambient light on. Its
        // entry is read once and goes; Haze moves to Haziness by its entry's rename.
        private static bool OldSkyWasPhysical(MelonPreferences_Category category)
        {
            var sky = category.CreateEntry("AmbientSky", "", is_hidden: true);
            bool physical = sky.Value == "Physical";
            category.DeleteEntry("AmbientSky");
            return physical;
        }

        // A screenshot's preset holds these values: the add-on runs them until Release, and the user's own stay as they
        // are. Returns whether the add-on runs other values for it; a preset that holds none changes nothing.
        public static bool Hold(EnhancementValues values) => Run(run.Hold(values));

        // Returns whether the add-on ran a screenshot's values, which the user's own now replace.
        public static bool Release() => Run(run.Release());

        private static bool Run(EnhancementRun next)
        {
            if (ReferenceEquals(next, run))
                return false;
            run = next;
            Push();
            return true;
        }

        private static void Push()
        {
            saveAt = Time.unscaledTime + SaveDelay;
            if (Enhancements.Connected)
                Enhancements.Apply(EnhancementsModel.Settings(Running, lens, WeatherFollow.Current));
        }

        // A field's entry: a switch is true or false, a choice its option's label, and a slider its number.
        private static (Func<float?> Read, Action<float> Write) Entry(MelonPreferences_Category category, EnhancementField field)
        {
            string effect = EnhancementsModel.Field(field.Effect).Label;
            switch (field.Kind)
            {
                case EnhancementKind.Switch:
                    var on = category.CreateEntry(field.Name, field.Default != 0f, description: field.Id == Enhancement.Enabled
                        ? "The Enhancements switch. While it is off, no effect runs but the depth of field."
                        : field.Id == Enhancement.DepthOfField ? "CameraTools' own depth of field, which runs in the free camera whatever Enabled says."
                        : field.IsEffect ? $"The {field.Label} effect, which runs while Enabled is on."
                        : $"{effect}: {field.Label}, on or off.");
                    return (() => on.Value ? 1f : 0f, value => on.Value = value != 0f);
                case EnhancementKind.Choice:
                    string fallback = field.Options[(int)field.Default];
                    var label = category.CreateEntry(field.Name, fallback, description: $"{effect}: {field.Label}: {string.Join(", ", field.Options)}.");
                    return (() =>
                    {
                        float? position = field.Option(label.Value);
                        if (position == null)
                            Melon<CameraTools>.Logger.Warning($"{Category} {field.Name} = \"{label.Value}\" is not one of the choices; using {fallback}.");
                        return position;
                    }, value => label.Value = field.Options[(int)value]);
                default:
                    var number = category.CreateEntry(field.Name, field.Default,
                        description: $"{effect}: {field.Label}, from {field.Min.ToString(field.Format)} to {field.Max.ToString(field.Format)}.",
                        oldIdentifier: field.Id == Enhancement.SkyHaziness ? "AmbientHaze" : null);
                    return (() => number.Value, value => number.Value = value);
            }
        }

        private static string Describe(EnhancementValues values) => $"{EnhancementsModel.Summary(values)}, with {EnhancementsModel.Names(values)} switched on";

        private static void Log(string message) => Melon<CameraTools>.Logger.Msg($"Enhancements: {message}");
    }
}
