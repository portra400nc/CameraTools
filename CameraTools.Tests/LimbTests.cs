using System.Numerics;
using CameraTools;

internal static class LimbTests
{
    // An arm hanging from a shoulder at the origin, its elbow bent a little forward.
    private static readonly Vector3 Shoulder = Vector3.Zero;
    private static readonly Vector3 Elbow = new(0f, -0.3f, 0.02f);
    private static readonly Vector3 Wrist = new(0f, -0.55f, 0.08f);
    private static readonly Vector3 Back = -Vector3.UnitZ;
    private static readonly Vector3 Left = -Vector3.UnitX;
    private static readonly float UpperArm = Vector3.Distance(Shoulder, Elbow);
    private static readonly float Forearm = Vector3.Distance(Elbow, Wrist);

    public static void Run(Action<string, bool> check)
    {
        var (elbow, wrist) = Apply(TwoBoneIk.Solve(Shoulder, Elbow, Wrist, new Vector3(0.1f, -0.2f, 0.3f), 0f, Back, Left));
        check("a reachable pin puts the wrist on it and keeps both bones' lengths",
            Near(wrist, new Vector3(0.1f, -0.2f, 0.3f)) && Near(Vector3.Distance(Shoulder, elbow), UpperArm) && Near(Vector3.Distance(elbow, wrist), Forearm));

        var stay = TwoBoneIk.Solve(Shoulder, Elbow, Wrist, Wrist, 0f, Back, Left);
        var (stayElbow, stayWrist) = Apply(stay);
        check("pinning the wrist where it is leaves the arm as posed", Near(stayElbow, Elbow) && Near(stayWrist, Wrist) && stay.Short == 0f);

        var far = TwoBoneIk.Solve(Shoulder, Elbow, Wrist, new Vector3(0f, -1f, 0f), 0f, Back, Left);
        var (farElbow, farWrist) = Apply(far);
        check("a pin out of reach straightens the arm toward it and reports how far short it falls",
            Near(farWrist, new Vector3(0f, -(UpperArm + Forearm), 0f), 1e-3f) && MathF.Abs(farElbow.Z) < 0.01f && Near(far.Short, 1f - UpperArm - Forearm));

        // Raised to the front at shoulder height, the hanging arm's own elbow way lines up with the new line, so the elbow
        // takes the default way, down; a swing of 90° moves it out to the left.
        var ahead = new Vector3(0f, 0f, 0.4f);
        var down = -Vector3.UnitY;
        var (plain, _) = Apply(TwoBoneIk.Solve(Shoulder, Elbow, Wrist, ahead, 0f, down, Left));
        var (swung, swungWrist) = Apply(TwoBoneIk.Solve(Shoulder, Elbow, Wrist, ahead, 90f, down, Left));
        check("an arm raised along the line it hung on bends its elbow the default way, down", plain.Y < -0.1f && MathF.Abs(plain.X) < 1e-3f);
        check("a positive swing turns the elbow away from the body, to the left arm's left", swung.X < -0.1f && MathF.Abs(swung.Y) < 1e-3f && Near(swungWrist, ahead));
        // To the side at shoulder height, the posed elbow way (back) stands clear of the line and is kept.
        var (side, _) = Apply(TwoBoneIk.Solve(Shoulder, Elbow, Wrist, new Vector3(-0.4f, 0f, 0f), 0f, down, Left));
        check("an arm raised to the side keeps the way the pose bent its elbow, back", side.Z < -0.1f);

        var straight = new Vector3(0f, -0.3f, 0f);
        var (bent, _) = Apply(TwoBoneIk.Solve(Shoulder, straight, new Vector3(0f, -0.55f, 0f), new Vector3(0f, -0.4f, 0f), 0f, Back, Left), straight, new Vector3(0f, -0.55f, 0f));
        check("a straight arm pinned closer bends its elbow toward the pole, the character's back", bent.Z < -0.1f);

        check("a pin keeps its swing within ±180°", new LimbPin(Vector3.Zero, Quaternion.Identity, 400f).Clamped().Swing == 180f
            && new LimbPin(Vector3.Zero, Quaternion.Identity, float.NaN).Clamped().Swing == 0f);
        var (glance, _) = GazePose.EyesToward(30.9f, 0.7f);
        check("a camera 31° to the side turns the eyes about 9°, and one beside or behind the face the full 17°", MathF.Abs(glance - 8.6f) < 0.1f
            && MathF.Abs(GazePose.EyesToward(-90f, 0f).Side + 17f) < 0.01f && MathF.Abs(GazePose.EyesToward(150f, 0f).Side - 17f) < 0.01f);
        check("the eyes stop at 6.5° up", GazePose.EyesToward(0f, 60f).Up == 6.5f);
        check("an arm's joints are moved by its pin and the hand is not", Limbs.Moving(PoseJoint.LeftForearm)?.Limb == PoseLimb.LeftArm
            && Limbs.Moving(PoseJoint.RightKnee)?.Limb == PoseLimb.RightLeg && Limbs.Moving(PoseJoint.LeftHand) == null);
    }

    private static (Vector3 Elbow, Vector3 Wrist) Apply(LimbSolution solution) => Apply(solution, Elbow, Wrist);

    private static (Vector3 Elbow, Vector3 Wrist) Apply(LimbSolution solution, Vector3 elbow, Vector3 wrist)
    {
        var newElbow = Shoulder + Vector3.Transform(elbow - Shoulder, solution.Upper);
        var newWrist = newElbow + Vector3.Transform(wrist - elbow, solution.Lower * solution.Upper);
        return (newElbow, newWrist);
    }

    private static bool Near(Vector3 a, Vector3 b, float within = 1e-4f) => Vector3.Distance(a, b) < within;

    private static bool Near(float a, float b) => MathF.Abs(a - b) < 1e-4f;
}
