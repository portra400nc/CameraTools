// CameraTools' tests that need no game, no ReShade and no add-on, one class a feature: run with dotnet run.

int failures = 0;

void Check(string name, bool ok)
{
    Console.WriteLine($"{(ok ? "PASS" : "FAIL")} {name}");
    failures += ok ? 0 : 1;
}

BindingTests.Run(Check);
TracedShotTests.Run(Check);
EnhancementsModelTests.Run(Check);
GraphicsPresetTests.Run(Check);
CameraPathTests.Run(Check);
LongExposureTests.Run(Check);
ReplayTests.Run(Check);
SupersamplingTests.Run(Check);
ControlsTests.Run(Check);
WindowFocusTests.Run(Check);
ScreenshotTests.Run(Check);
CelestialTests.Run(Check);
LensSamplerTests.Run(Check);
LimbTests.Run(Check);
StanceTests.Run(Check);
VideoTests.Run(Check);

Console.WriteLine($"CameraTools tests: {failures} failed");
return failures == 0 ? 0 : 1;
