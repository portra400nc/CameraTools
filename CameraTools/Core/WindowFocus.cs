using System.Runtime.InteropServices;
using MelonLoader;
using UnityEngine;

namespace CameraTools
{
    // The game window's focus. On the Deck, after screenshots resized the window past the screen and back and the free
    // camera turned off, the game ignored the controller while gamescope still showed it focused, until a click on the
    // window activated it again: Wine had moved Windows' activation off the game's window. After its own resize or the free
    // camera turning off, CameraTools activates the game's window again from the game's thread, which Wine lets a process do
    // for its own window. The log never names another program's window, since players share their logs.
    internal static class WindowFocus
    {
        private static IntPtr window;
        private static bool searched;
        private static Refocus? refocus;

        // Once a frame, on the game's main thread.
        public static void Update()
        {
            if (refocus is not { } current)
                return;
            var view = Read();
            float now = Time.unscaledTime;
            var step = RefocusRules.Step(current, view, now);
            switch (step)
            {
                case RefocusStep.Activate:
                    refocus = RefocusRules.Tried(current, now);
                    Activate();
                    return;
                case RefocusStep.Done:
                case RefocusStep.Leave:
                    break;
                case RefocusStep.GiveUp:
                    Melon<CameraTools>.Logger.Warning($"Focus: after {current.Reason}, {current.Tries} activations in {RefocusRules.Seconds:0} s left Unity "
                        + $"{(view.Focused ? "focused" : "unfocused")} with the foreground held by {view.Holder}.");
                    break;
                default:
                    return;
            }
            refocus = null;
        }

        // After CameraTools' own change that may have moved the activation off the game's window.
        public static void Repair(string reason)
        {
            refocus = RefocusRules.Start(reason, Time.unscaledTime);
        }

        private static FocusView Read() => new(Application.isFocused, Holder(GetForegroundWindow()));

        private static FocusHolder Holder(IntPtr foreground)
        {
            if (foreground == IntPtr.Zero)
                return FocusHolder.Nobody;
            if (foreground == Game)
                return FocusHolder.Game;
            GetWindowThreadProcessId(foreground, out uint process);
            return process == (uint)Environment.ProcessId || foreground == GetConsoleWindow() ? FocusHolder.OwnWindow : FocusHolder.OtherApp;
        }

        // The process's Unity window, found once by its class.
        private static IntPtr Game
        {
            get
            {
                if (searched)
                    return window;
                searched = true;
                for (IntPtr each = FindWindowExW(IntPtr.Zero, IntPtr.Zero, "UnityWndClass", null); each != IntPtr.Zero;
                    each = FindWindowExW(IntPtr.Zero, each, "UnityWndClass", null))
                {
                    GetWindowThreadProcessId(each, out uint process);
                    if (process != (uint)Environment.ProcessId)
                        continue;
                    window = each;
                    break;
                }
                if (window == IntPtr.Zero)
                    Melon<CameraTools>.Logger.Warning("Focus: no UnityWndClass window of this process was found.");
                return window;
            }
        }

        private static void Activate()
        {
            var game = Game;
            if (game == IntPtr.Zero)
                return;
            BringWindowToTop(game);
            SetForegroundWindow(game);
            SetActiveWindow(game);
            SetFocus(game);
        }

        [DllImport("user32")]
        private static extern IntPtr GetForegroundWindow();

        [DllImport("user32")]
        private static extern bool SetForegroundWindow(IntPtr window);

        [DllImport("user32")]
        private static extern IntPtr SetActiveWindow(IntPtr window);

        [DllImport("user32")]
        private static extern IntPtr SetFocus(IntPtr window);

        [DllImport("user32")]
        private static extern bool BringWindowToTop(IntPtr window);

        [DllImport("user32")]
        private static extern uint GetWindowThreadProcessId(IntPtr window, out uint process);

        [DllImport("user32", CharSet = CharSet.Unicode, ExactSpelling = true)]
        private static extern IntPtr FindWindowExW(IntPtr parent, IntPtr after, string kind, string title);

        [DllImport("kernel32")]
        private static extern IntPtr GetConsoleWindow();
    }
}
