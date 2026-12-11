using System.Numerics;
using CameraTools;

internal static class StanceTests
{
    // The hip joints sit 10 cm to each side of the pelvis; +X is the character's right.
    private static readonly Vector3 LeftHip = new(-0.1f, 0f, 0f);
    private static readonly Vector3 RightHip = new(0.1f, 0f, 0f);

    public static void Run(Action<string, bool> check)
    {
        var left = new PoseStance(100f);
        var hips = Contrapposto.Tilt(PoseJoint.Hips, left, PoseJoint.Hips);
        var leftHip = Vector3.Transform(LeftHip, hips);
        var rightHip = Vector3.Transform(RightHip, hips);
        check("weight on the left leg raises the left hip 10° and drops the right", Near(leftHip.Y, 0.1f * MathF.Sin(10f * MathF.PI / 180f)) && Near(rightHip.Y, -leftHip.Y));

        var shoulders = Tilted(left, PoseJoint.Hips, PoseJoint.Hips, PoseJoint.Waist, PoseJoint.Chest);
        check("the shoulders tilt 8° the other way", Near(Vector3.Transform(LeftHip, shoulders).Y, -0.1f * MathF.Sin(8f * MathF.PI / 180f)));
        var head = Tilted(left, PoseJoint.Hips, PoseJoint.Hips, PoseJoint.Waist, PoseJoint.Chest, PoseJoint.Head);
        check("the head comes back level", Near(Vector3.Transform(LeftHip, head).Y, 0f));

        var fromWaist = Tilted(left, PoseJoint.Waist, PoseJoint.Hips, PoseJoint.Waist);
        check("thighs hanging from the waist keep the hips' tilt", Near(Vector3.Transform(LeftHip, fromWaist).Y, leftHip.Y));
        var shouldersFromWaist = Tilted(left, PoseJoint.Waist, PoseJoint.Hips, PoseJoint.Waist, PoseJoint.Chest);
        check("and the chest takes the whole counter-tilt", Near(Vector3.Transform(LeftHip, shouldersFromWaist).Y, Vector3.Transform(LeftHip, shoulders).Y));

        var right = new PoseStance(-50f);
        check("weight on the right leg at 50% raises the right hip 5°",
            Near(Vector3.Transform(RightHip, Contrapposto.Tilt(PoseJoint.Hips, right, PoseJoint.Hips)).Y, 0.1f * MathF.Sin(5f * MathF.PI / 180f)));
        check("the hips move toward the standing leg", Contrapposto.Shift(left) == new Vector3(-0.06f, 0f, 0f) && Contrapposto.Shift(right) == new Vector3(0.03f, 0f, 0f));
        check("the standing and free legs follow the weight's side",
            left.Standing == PoseLimb.LeftLeg && left.Free == PoseLimb.RightLeg && right.Standing == PoseLimb.RightLeg && right.Free == PoseLimb.LeftLeg);
        check("the free knee swings in", Contrapposto.FreeSwing(left) == -20f && Contrapposto.FreeSwing(right) == -10f);
        check("no weight shift tilts nothing", Contrapposto.Tilt(PoseJoint.Chest, new PoseStance(0f), PoseJoint.Hips) == Quaternion.Identity);
        check("weight is whole percent within ±100", new PoseStance(130.4f).Clamped().Weight == 100f && new PoseStance(-12.6f).Clamped().Weight == -13f
            && new PoseStance(float.NaN).Clamped().Weight == 0f);

        // A hip 6 cm to the side of the foot and 80 cm above it, on a leg 80 cm long, lowers until the leg reaches.
        var hip = new Vector3(0.06f, 0.8f, 0f);
        float drop = Contrapposto.Drop(hip, Vector3.Zero, Vector3.UnitY, 0.8f);
        check("the hip lowers until the standing leg keeps its length", drop > 0f && Near(Vector3.Distance(hip - Vector3.UnitY * drop, Vector3.Zero), 0.8f));
        check("a hip lower than the leg is long rises", Contrapposto.Drop(new Vector3(0f, 0.7f, 0f), Vector3.Zero, Vector3.UnitY, 0.8f) < 0f);
        check("a foot out of reach gets the hip's nearest point", Near(Contrapposto.Drop(new Vector3(1f, 0.5f, 0f), Vector3.Zero, Vector3.UnitY, 0.8f), 0.5f));
    }

    // Each joint's tilt carried by the ones before it, as parents carry their children.
    private static Quaternion Tilted(PoseStance stance, PoseJoint legsFrom, params PoseJoint[] chain)
        => chain.Aggregate(Quaternion.Identity, (carried, joint) => carried * Contrapposto.Tilt(joint, stance, legsFrom));

    private static bool Near(float a, float b) => MathF.Abs(a - b) < 1e-4f;
}
