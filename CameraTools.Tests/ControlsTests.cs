using CameraTools;

internal static class ControlsTests
{
    public static void Run(Action<string, bool> check)
    {
        // The default bindings.
        check("a file from before layout 2 moves to WASD, Tab, Z, X, H and the pad's L3+R3 toggle",
            ControlsModel.Migrate(CamAction.Forward, UnityEngine.KeyCode.I, "LeftStickUp", 1) == (UnityEngine.KeyCode.W, "LeftStickUp")
            && ControlsModel.Migrate(CamAction.ToggleGUI, UnityEngine.KeyCode.F10, "Start", 1) == (UnityEngine.KeyCode.Tab, "Start")
            && ControlsModel.Migrate(CamAction.TogglePause, UnityEngine.KeyCode.Delete, "X", 1) == (UnityEngine.KeyCode.Z, "X")
            && ControlsModel.Migrate(CamAction.ToggleHUD, UnityEngine.KeyCode.PageDown, "B", 1) == (UnityEngine.KeyCode.H, "B")
            && ControlsModel.Migrate(CamAction.ToggleFreecam, UnityEngine.KeyCode.Insert, "a", 1) == (UnityEngine.KeyCode.Insert, "L3+R3"));
        check("a binding the user changed stays, and a file already at layout 2 is left alone",
            ControlsModel.Migrate(CamAction.Forward, UnityEngine.KeyCode.UpArrow, "RightStickUp", 1) == (UnityEngine.KeyCode.UpArrow, "RightStickUp")
            && ControlsModel.Migrate(CamAction.Forward, UnityEngine.KeyCode.I, "LeftStickUp", 2) == (UnityEngine.KeyCode.I, "LeftStickUp")
            && ControlsModel.Migrate(CamAction.ToggleSpeedTo5, UnityEngine.KeyCode.CapsLock, "Back+Y", 1) == (UnityEngine.KeyCode.CapsLock, "Back+Y"));
        check("a file from before layout 4 zooms out on 1 and the D-pad's down and in on 2 and its up, from layout 1's 9 and 8 too",
            ControlsModel.Migrate(CamAction.IncreaseFOV, UnityEngine.KeyCode.Alpha2, "DpadUp", 3) == (UnityEngine.KeyCode.Alpha1, "DpadDown")
            && ControlsModel.Migrate(CamAction.DecreaseFOV, UnityEngine.KeyCode.Alpha1, "DpadDown", 3) == (UnityEngine.KeyCode.Alpha2, "DpadUp")
            && ControlsModel.Migrate(CamAction.IncreaseFOV, UnityEngine.KeyCode.Alpha9, "DpadUp", 1) == (UnityEngine.KeyCode.Alpha1, "DpadDown")
            && ControlsModel.Migrate(CamAction.DecreaseFOV, UnityEngine.KeyCode.Alpha8, "DpadDown", 1) == (UnityEngine.KeyCode.Alpha2, "DpadUp"));
        check("a zoom binding the user changed stays, and a file at layout 4 is left alone",
            ControlsModel.Migrate(CamAction.IncreaseFOV, UnityEngine.KeyCode.F, "Back+DpadUp", 3) == (UnityEngine.KeyCode.F, "Back+DpadUp")
            && ControlsModel.Migrate(CamAction.IncreaseFOV, UnityEngine.KeyCode.Alpha2, "DpadUp", 4) == (UnityEngine.KeyCode.Alpha2, "DpadUp"));
        var defaultKeys = ControlsModel.Defaults.Where(row => row.Key != UnityEngine.KeyCode.None).Select(row => (ControlsModel.Scope(row.Action), row.Key)).ToList();
        var defaultPads = ControlsModel.Defaults.Where(row => row.Pad != "").Select(row => (ControlsModel.Scope(row.Action), row.Pad)).ToList();
        check("no two actions of one scope share a default key or controller binding",
            defaultKeys.Distinct().Count() == defaultKeys.Count && defaultPads.Distinct().Count() == defaultPads.Count);

        // Rebinding.
        var bound = ControlsModel.Defaults.Select(row => row.Key).ToArray();
        var swap = ControlsModel.Swap(bound, CamAction.TogglePause, UnityEngine.KeyCode.H, UnityEngine.KeyCode.None);
        check("putting H on Toggle pause swaps: Hide UI takes Z",
            swap == new Rebind(true, CamAction.ToggleHUD) && bound[(int)CamAction.TogglePause] == UnityEngine.KeyCode.H
            && bound[(int)CamAction.ToggleHUD] == UnityEngine.KeyCode.Z);
        var cleared = ControlsModel.Swap(bound, CamAction.TogglePause, UnityEngine.KeyCode.None, UnityEngine.KeyCode.None);
        check("clearing a key unbinds only that action", cleared == new Rebind(true, null) && bound[(int)CamAction.TogglePause] == UnityEngine.KeyCode.None);
        var lockedOut = ControlsModel.Swap(bound, CamAction.ToggleFreecam, UnityEngine.KeyCode.None, UnityEngine.KeyCode.None);
        var stolen = ControlsModel.Swap(bound, CamAction.TogglePause, UnityEngine.KeyCode.Insert, UnityEngine.KeyCode.None);
        check("the free camera's toggle keeps a key: clearing it, or taking it for an unbound action, is refused",
            lockedOut == new Rebind(false, null) && stolen == new Rebind(false, null)
            && bound[(int)CamAction.ToggleFreecam] == UnityEngine.KeyCode.Insert && bound[(int)CamAction.TogglePause] == UnityEngine.KeyCode.None);
        var pads = ControlsModel.Defaults.Select(row => PadBinding.TryParse(row.Pad, out var pad) ? pad : default).ToArray();
        var padSwap = ControlsModel.Swap(pads, CamAction.ResetSpeed, new PadBinding(PadButtons.B, PadAxis.None), default(PadBinding));
        check("a controller binding swaps the same way: B on Reset speed gives Hide UI Y",
            padSwap == new Rebind(true, CamAction.ToggleHUD) && pads[(int)CamAction.ToggleHUD] == new PadBinding(PadButtons.Y, PadAxis.None));

        var shotKeys = ControlsModel.Defaults.Select(row => row.Key).ToArray();
        check("Enter is only the screenshot's: another action may not take it", !ControlsModel.Holds(CamAction.TogglePause, UnityEngine.KeyCode.Return)
            && ControlsModel.Swap(shotKeys, CamAction.TogglePause, UnityEngine.KeyCode.Return, UnityEngine.KeyCode.None, ControlsModel.Holds) == new Rebind(false, null)
            && shotKeys[(int)CamAction.TakeScreenshot] == UnityEngine.KeyCode.Return);
        var handedOn = ControlsModel.Swap(shotKeys, CamAction.TakeScreenshot, UnityEngine.KeyCode.H, UnityEngine.KeyCode.None, ControlsModel.Holds);
        check("putting H on the screenshot leaves Hide UI unbound, not on Enter",
            handedOn == new Rebind(true, CamAction.ToggleHUD) && shotKeys[(int)CamAction.TakeScreenshot] == UnityEngine.KeyCode.H
            && shotKeys[(int)CamAction.ToggleHUD] == UnityEngine.KeyCode.None);
        var shotBack = ControlsModel.Swap(shotKeys, CamAction.TakeScreenshot, UnityEngine.KeyCode.Return, UnityEngine.KeyCode.None, ControlsModel.Holds);
        var toggleKept = ControlsModel.Swap(shotKeys, CamAction.TakeScreenshot, UnityEngine.KeyCode.Insert, UnityEngine.KeyCode.None, ControlsModel.Holds);
        check("the screenshot takes Enter back, but may not take the toggle's key, which would leave the toggle with none",
            shotBack == new Rebind(true, null) && toggleKept == new Rebind(false, null)
            && shotKeys[(int)CamAction.ToggleFreecam] == UnityEngine.KeyCode.Insert && shotKeys[(int)CamAction.TakeScreenshot] == UnityEngine.KeyCode.Return);
        var settledPads = ControlsModel.Defaults.Select(row => PadBinding.TryParse(row.Pad, out var pad) ? pad : default).ToArray();
        ControlsModel.Settle(settledPads, CamAction.TakeScreenshot, default(PadBinding));
        var takenA = settledPads.ToArray();
        takenA[(int)CamAction.TogglePause] = new PadBinding(PadButtons.A, PadAxis.None);
        ControlsModel.Settle(takenA, CamAction.TakeScreenshot, default(PadBinding));
        check("an older file gets the screenshot on A, unless the user already put A on another action",
            settledPads[(int)CamAction.TakeScreenshot] == new PadBinding(PadButtons.A, PadAxis.None) && takenA[(int)CamAction.TakeScreenshot] == default
            && takenA[(int)CamAction.TogglePause] == new PadBinding(PadButtons.A, PadAxis.None));
        var LT = new PadBinding(PadButtons.None, PadAxis.LT);
        var RT = new PadBinding(PadButtons.None, PadAxis.RT);
        var panelPads = ControlsModel.Defaults.Select(row => PadBinding.TryParse(row.Pad, out var pad) ? pad : default).ToArray();
        ControlsModel.Settle(panelPads, CamAction.PageUp, default(PadBinding));
        ControlsModel.Settle(panelPads, CamAction.PageDown, default(PadBinding));
        check("an older file gets page up and down on LT and RT, which move the camera only while the panel is closed",
            panelPads[(int)CamAction.PageUp] == LT && panelPads[(int)CamAction.PageDown] == RT && panelPads[(int)CamAction.Down] == LT && panelPads[(int)CamAction.Up] == RT);
        var pageSwap = ControlsModel.Swap(panelPads, CamAction.PageDown, LT, default(PadBinding));
        check("LT on page down swaps with page up, not with move down",
            pageSwap == new Rebind(true, CamAction.PageUp) && panelPads[(int)CamAction.PageUp] == RT && panelPads[(int)CamAction.Down] == LT);
        var cameraSwap = ControlsModel.Swap(panelPads, CamAction.TogglePause, RT, default(PadBinding));
        check("RT on pause swaps with move up, and page up keeps RT",
            cameraSwap == new Rebind(true, CamAction.Up) && panelPads[(int)CamAction.PageUp] == RT);
        check("page up and down start with no key", ControlsModel.Defaults[(int)CamAction.PageUp].Key == UnityEngine.KeyCode.None
            && ControlsModel.Defaults[(int)CamAction.PageDown].Key == UnityEngine.KeyCode.None);
    }
}
