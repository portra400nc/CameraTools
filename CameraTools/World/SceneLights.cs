using Il2CppInterop.Runtime.InteropTypes.Arrays;
using UnityEngine;

namespace CameraTools
{
    // The game's point and spot lights that light anything, without CameraTools' own lights and the far lights, and where each
    // stood, found again every two seconds for the night's lamp light. Object.FindObjectsOfType walks every object in the
    // scene and took 18 ms on the Deck while the free camera ran, for under a thousand lights. Light.GetLights reads Unity's
    // list of enabled lights, those whose culling mask takes one layer: a pass asks for each layer and type in turn, a slice a
    // frame, and keeps each light once. The far-light test, a walk up the light's parents, runs once for each light.
    internal static class SceneLights
    {
        public readonly record struct Found(Light Light, Vector3 Position, float Range);

        private const float Every = 2f;
        private const double SliceMs = 1.0;
        private static readonly LightType[] Types = { LightType.Point, LightType.Spot };
        private const int Layers = 32;

        private static readonly System.Diagnostics.Stopwatch slice = new();
        // The pass under way: the next layer and type to ask for, the lights of the last asked, and the next of those.
        private static int query = -1, next;
        private static Il2CppReferenceArray<Light> batch;
        private static float passAt;
        private static readonly HashSet<IntPtr> met = new();
        private static List<Found> found = new(), building = new();
        // Whether each light is a far light, by instance ID: kept for the lights the last pass met.
        private static Dictionary<int, bool> far = new(), farNext = new();

        // The last finished pass.
        public static IReadOnlyList<Found> Current => found;

        public static void Update()
        {
            if (query < 0)
            {
                if (Time.unscaledTime < passAt)
                    return;
                passAt = Time.unscaledTime + Every;
                query = 0;
                batch = null;
                met.Clear();
                building.Clear();
                farNext.Clear();
            }
            slice.Restart();
            while (slice.Elapsed.TotalMilliseconds < SliceMs)
            {
                if (batch == null || next >= batch.Length)
                {
                    if (query == Layers * Types.Length)
                    {
                        (found, building) = (building, found);
                        (far, farNext) = (farNext, far);
                        query = -1;
                        batch = null;
                        return;
                    }
                    batch = Light.GetLights(Types[query % Types.Length], query / Types.Length);
                    query++;
                    next = 0;
                    continue;
                }
                var light = batch[next++];
                // Most lights take every layer, so each is met many times; one destroyed since its batch was asked for is passed over.
                if (light is null || !met.Add(light.Pointer) || light == null || Lights.IsOurs(light))
                    continue;
                int id = light.GetInstanceID();
                if (!far.TryGetValue(id, out bool isFar))
                    isFar = EnhancementsShot.IsFarLight(light);
                farNext[id] = isFar;
                if (!isFar)
                    building.Add(new Found(light, light.transform.position, light.range));
            }
        }
    }
}
