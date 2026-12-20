using UnityEngine;

namespace CameraTools
{
    // CameraTools' one-time setup waits until the login page offers its start button, when the game waits for the player.
    // Done in the game's first frames, it stalled the logo, which lasts as many frames as it shows; done when the login
    // page opens, it stalled the game's data load behind it. The world loading or two minutes passing opens the gate too,
    // in case the button moves.
    internal static class StartupGate
    {
        // The official server first shows SwitchServer/BtnPressStart, which starts its verification, and BtnStart after it.
        // Solace verifies at once and shows only BtnStart.
        private static readonly string[] StartButtons =
        [
            "/Canvas/Pages/LoginMainPage/GrpLogin/Center/SwitchServer/BtnPressStart",
            "/Canvas/Pages/LoginMainPage/GrpLogin/Center/BtnStart",
        ];
        private const float LookInterval = 1f;
        private const float Fallback = 120f;

        private static float firstFrame = -1f;
        private static float nextLook;

        public static bool Open { get; private set; }

        public static void Update()
        {
            if (Open)
                return;
            float now = Time.realtimeSinceStartup;
            if (firstFrame < 0f)
                firstFrame = now;
            if (now < nextLook)
                return;
            nextLook = now + LookInterval;
            if (StartButtonShown() || Graphics.WorldLoaded || now - firstFrame >= Fallback)
            {
                Open = true;
                CameraTools.LogOnce($"Startup: preparing the UI and the free camera, {now - firstFrame:0} s after the first frame.");
            }
        }

        // GameObject.Find also returns the button while the panel holding it is still hidden.
        private static bool StartButtonShown()
        {
            foreach (string path in StartButtons)
                if (GameObject.Find(path) is { } button && button.activeInHierarchy)
                    return true;
            return false;
        }
    }
}
