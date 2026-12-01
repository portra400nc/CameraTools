using CameraTools;

internal static class SupersamplingTests
{
    public static void Run(Action<string, bool> check)
    {
        check("the first supersampling offsets are Halton's in bases 2 and 3 about the pixel's centre",
            SupersamplingPattern.Offset(0) == (0f, 1f / 3f - 0.5f) && SupersamplingPattern.Offset(1) == (-0.25f, 2f / 3f - 0.5f)
            && SupersamplingPattern.Offset(2) == (0.25f, 1f / 9f - 0.5f));
        var supersamples = Enumerable.Range(0, 32).Select(SupersamplingPattern.Offset).ToArray();
        check("32 supersampling offsets stay inside the pixel, differ, and average within a 32nd of a pixel of its centre",
            supersamples.All(o => o.X >= -0.5f && o.X < 0.5f && o.Y >= -0.5f && o.Y < 0.5f) && supersamples.Distinct().Count() == 32
            && MathF.Abs(supersamples.Average(o => o.X)) < 1f / 32 && MathF.Abs(supersamples.Average(o => o.Y)) < 1f / 32);
    }
}
