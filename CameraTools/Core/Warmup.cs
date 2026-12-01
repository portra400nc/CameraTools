using System.Runtime.CompilerServices;
using Cinemachine;
using miHoYoCamera;
using MoleMole;
using UnityEngine;

namespace CameraTools
{
    // The first free camera stalled the Deck for about 9 s of one-time work: registering the camera callbacks, the first
    // calls into the interop wrappers its first frames use, and the character light's first read from inside the camera
    // callback. This does that work one step a frame while the game loads, from the login page (StartupGate) or, for steps that read
    // the world, from the frame the world appears, under the loading screen that stays up after it.
    internal static class Warmup
    {
        private static readonly (string Name, bool NeedsWorld, Action Run)[] Steps =
        {
            ("the camera callbacks", false, CameraTools.RegisterCallbacks),
            ("the free camera's wrappers", false, () =>
            {
                foreach (var type in new[]
                {
                    typeof(Mathf), typeof(Matrix4x4), typeof(Vector2), typeof(Cursor), typeof(GL), typeof(CinemachineBrain),
                    typeof(MiHoYoLodLoader), typeof(CameraStateMgr), typeof(BGMCJLBBGJF),
                })
                    RuntimeHelpers.RunClassConstructor(type.TypeHandle);
            }),
            // The character light's globals, each written back unchanged.
            ("the character light", true, () =>
            {
                int direction = CharacterSun.LightDirectionId;
                Shader.SetGlobalVector(direction, Shader.GetGlobalVector(direction));
                var sky = EnviroSky.Instance;
                if (sky)
                    Shader.SetGlobalColor(sky.characterMainLightColorId, Shader.GetGlobalColor(sky.characterMainLightColorId));
            }),
        };

        private static int next;

        public static void Update()
        {
            if (next >= Steps.Length || !StartupGate.Open || Steps[next].NeedsWorld && !Graphics.WorldLoaded)
                return;
            var (name, _, run) = Steps[next++];
            try
            {
                run();
            }
            catch (Exception e)
            {
                CameraTools.LogOnce($"Warm-up: preparing {name} failed; the free camera does it when it starts. {e.Message}");
            }
        }
    }
}
