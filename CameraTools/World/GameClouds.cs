using MelonLoader;
using UnityEngine;

namespace CameraTools
{
    // The game's own clouds, the renderers under EnviroSystem whose names hold "Cloud" (the painted layer and the three
    // emitters' sprites), hidden while the Enhancements add-on draws CameraTools' clouds, and back once that stops: under the
    // physical sky alone they draw.
    // So are the clouds the world places as effects, low cloud planes and puffs such as Eff_Stages_Cloud_Soft_02 and
    // Eff_Stages_Dq_Lidao_Cloud_04's CloudBall: lit by the game's sky colors, they stood as pink smoke under the physical
    // sky. The far cloud impostors stay. So is the wind's drifting dust, EffectPool's Eff_Wind_Dust, which stood as a patch
    // of light smoke on the ground.
    internal static class GameClouds
    {
        private const string SkyPath = "/StageRoot/EnviroSystem(Clone)";
        private const string WorldPath = "/BigWorld(Clone)";
        private const string DustPath = "/EffectPool/Eff_Wind_Dust";
        // How often a missing sky is looked for again, as after a scene change.
        private const float LookEvery = 1f;
        // How often the world's streamed-in chunks are looked through for new cloud effects.
        private const float WorldEvery = 2f;
        // How long a frame may spend walking them.
        private const double SliceMs = 1.0;

        private static readonly List<Renderer> held = new();
        private static readonly List<Renderer> world = new();
        private static readonly HashSet<IntPtr> seenEffects = new();
        private static float lookAt, worldAt;
        private static readonly System.Diagnostics.Stopwatch slice = new();
        // The pass under way: the world's chunks, the next one to look in, and how many renderers were held when it began.
        private static Transform chunks;
        private static int nextChunk, passStart;
        // Each chunk's RenderRoot and how many effects it held when last walked, by the chunk: those the last pass met, and
        // those this one has.
        private static Dictionary<IntPtr, (Transform Render, int Count)> walked = new(), walkedNext = new();

        private static bool WorldCloud(string name) =>
            name.StartsWith("Eff_Stages_", StringComparison.Ordinal) && name.Contains("Cloud", StringComparison.Ordinal) && !name.Contains("CloudImpostor", StringComparison.Ordinal);

        // The world's cloud effects, under each chunk's RenderRoot: hidden and kept, those already looked at passed over. The
        // world holds over a thousand chunks, and walking them all at once stalled a frame for 40 to 70 ms on the Deck while
        // the free camera ran, so a pass walks them a slice at a time.
        private static void HideWorldClouds()
        {
            world.RemoveAll(renderer => renderer == null);
            foreach (var renderer in world)
                if (renderer.enabled)
                    renderer.enabled = false;
            if (chunks == null || !chunks)
            {
                chunks = null;
                if (Time.unscaledTime < worldAt)
                    return;
                worldAt = Time.unscaledTime + WorldEvery;
                passStart = world.Count;
                var dust = ScenePath.Find(DustPath);
                if (dust != null && seenEffects.Add(dust.Pointer))
                    foreach (var renderer in dust.GetComponentsInChildren<Renderer>(true))
                    {
                        renderer.enabled = false;
                        world.Add(renderer);
                    }
                var root = ScenePath.Find(WorldPath);
                if (root == null)
                    return;
                chunks = root.transform;
                nextChunk = 0;
                walkedNext.Clear();
            }
            slice.Restart();
            // Chunks that stream in or out during a pass can shift the rest by one: one passed over is found by the next pass.
            while (nextChunk < chunks.childCount && slice.Elapsed.TotalMilliseconds < SliceMs)
            {
                var chunk = chunks.GetChild(nextChunk++);
                // Each child the walk touches costs an interop object, and the world holds over ten thousand effects, so a
                // chunk is walked again only once its effect count has changed.
                if (walked.TryGetValue(chunk.Pointer, out var known) && known.Render && known.Render.childCount == known.Count)
                {
                    walkedNext[chunk.Pointer] = known;
                    continue;
                }
                var render = chunk.Find("RenderRoot");
                if (render == null)
                    continue;
                walkedNext[chunk.Pointer] = (render, render.childCount);
                for (int e = 0; e < render.childCount; e++)
                {
                    var effect = render.GetChild(e);
                    if (!seenEffects.Add(effect.Pointer) || !WorldCloud(effect.name))
                        continue;
                    foreach (var renderer in effect.GetComponentsInChildren<Renderer>(true))
                    {
                        renderer.enabled = false;
                        world.Add(renderer);
                    }
                }
            }
            if (nextChunk < chunks.childCount)
                return;
            chunks = null;
            (walked, walkedNext) = (walkedNext, walked);
            walkedNext.Clear();
            if (world.Count > passStart)
                Melon<CameraTools>.Logger.Msg($"Enhancements: hid {world.Count - passStart} more of the world's cloud effect renderers, {world.Count} in all.");
        }

        private static void ShowWorldClouds()
        {
            foreach (var renderer in world)
                if (renderer != null)
                    renderer.enabled = true;
            world.Clear();
            seenEffects.Clear();
            walked.Clear();
            worldAt = 0f;
            chunks = null;
        }

        // Once a frame: whether CameraTools' clouds run, whether the physical sky does, and whether the world's cloud effects
        // and the wind's dust go under the physical sky (Hide game mist).
        public static void Update(bool ours, bool physical, bool mist)
        {
            if (physical && mist)
                HideWorldClouds();
            else if (world.Count > 0 || seenEffects.Count > 0)
                ShowWorldClouds();
            if (!ours)
            {
                foreach (var renderer in held)
                    if (renderer != null)
                        renderer.enabled = true;
                held.Clear();
                lookAt = 0f;
                return;
            }
            held.RemoveAll(renderer => renderer == null);
            foreach (var renderer in held)
                if (renderer.enabled)
                    renderer.enabled = false;
            if (held.Count > 0 || Time.unscaledTime < lookAt)
                return;
            lookAt = Time.unscaledTime + LookEvery;
            var sky = ScenePath.Find(SkyPath);
            if (sky == null)
                return;
            foreach (var renderer in sky.GetComponentsInChildren<Renderer>(true))
                if (renderer.gameObject.name.Contains("Cloud", StringComparison.OrdinalIgnoreCase))
                {
                    held.Add(renderer);
                    renderer.enabled = false;
                }
            Melon<CameraTools>.Logger.Msg($"Enhancements: hid {held.Count} of the game's cloud renderers while CameraTools' clouds run.");
        }
    }
}
