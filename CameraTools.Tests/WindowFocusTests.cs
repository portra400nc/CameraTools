using CameraTools;

internal static class WindowFocusTests
{
    public static void Run(Action<string, bool> check)
    {
        {
            var start = RefocusRules.Start("the free camera turned off", 10f);
            var whole = new FocusView(true, FocusHolder.Game);
            var lostUnity = new FocusView(false, FocusHolder.Game);
            var console = new FocusView(true, FocusHolder.OwnWindow);
            var other = new FocusView(false, FocusHolder.OtherApp);
            var tried = RefocusRules.Tried(start, 10f);
            check("the focus repair watches 6 s: a whole game waits and is done at 16 s, and still unfocused then it gives up",
                RefocusRules.Step(start, whole, 10f) == RefocusStep.Wait && RefocusRules.Step(start, whole, 16f) == RefocusStep.Done
                && RefocusRules.Step(start, lostUnity, 16f) == RefocusStep.GiveUp);
            check("it activates the game when Unity lost focus or the console holds the foreground, then every 0.5 s, counting the tries",
                RefocusRules.Step(start, lostUnity, 10f) == RefocusStep.Activate && RefocusRules.Step(start, console, 10f) == RefocusStep.Activate
                && tried is { NextTry: 10.5f, Tries: 1 } && RefocusRules.Step(tried, lostUnity, 10.4f) == RefocusStep.Wait
                && RefocusRules.Step(tried, lostUnity, 10.5f) == RefocusStep.Activate && RefocusRules.Step(tried, new FocusView(false, FocusHolder.Nobody), 10.5f) == RefocusStep.Activate);
            check("another program in the foreground ends it at once and is left there", RefocusRules.Step(start, other, 10f) == RefocusStep.Leave
                && RefocusRules.Step(tried, other, 15.9f) == RefocusStep.Leave);
        }
    }
}
