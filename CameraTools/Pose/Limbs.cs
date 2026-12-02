using System.Numerics;

namespace CameraTools
{
    // The arms and legs that Arms and legs pins, in the order Place arms and legs steps through them.
    public enum PoseLimb
    {
        LeftArm,
        RightArm,
        LeftLeg,
        RightLeg,
    }

    // A limb's two turning joints and the hand or foot at its end. Pole is the way the elbow or knee points when the pose
    // gives no way of its own, such as a straight arm or one raised along the line it hung on, and Out is the character's
    // side the limb is on, both in the character's frame. Lift is how far the hand's or foot's bone sits above a surface it rests on.
    public sealed record LimbInfo(PoseLimb Limb, string Name, string End, string Bend, PoseJoint Upper, PoseJoint Lower, PoseJoint EndJoint,
        Vector3 Pole, Vector3 Out, PoseLimb Mirror, float Lift)
    {
        // A hand turns with its forearm; a foot keeps its pin's turn in the scene.
        public bool FollowsLimb => Limb is PoseLimb.LeftArm or PoseLimb.RightArm;
    }

    public static class Limbs
    {
        private const float HandLift = 0.03f;
        private const float FootLift = 0.08f;
        // Elbows point down, a little back and out; knees point forward, a little out.
        private static readonly Vector3 LeftElbow = Vector3.Normalize(new Vector3(-0.3f, -1f, -0.4f));
        private static readonly Vector3 RightElbow = Vector3.Normalize(new Vector3(0.3f, -1f, -0.4f));
        private static readonly Vector3 LeftKnee = Vector3.Normalize(new Vector3(-0.15f, 0f, 1f));
        private static readonly Vector3 RightKnee = Vector3.Normalize(new Vector3(0.15f, 0f, 1f));

        public static readonly LimbInfo[] All =
        {
            new(PoseLimb.LeftArm, "Left arm", "Left hand", "Elbow", PoseJoint.LeftUpperArm, PoseJoint.LeftForearm, PoseJoint.LeftHand,
                LeftElbow, -Vector3.UnitX, PoseLimb.RightArm, HandLift),
            new(PoseLimb.RightArm, "Right arm", "Right hand", "Elbow", PoseJoint.RightUpperArm, PoseJoint.RightForearm, PoseJoint.RightHand,
                RightElbow, Vector3.UnitX, PoseLimb.LeftArm, HandLift),
            new(PoseLimb.LeftLeg, "Left leg", "Left foot", "Knee", PoseJoint.LeftThigh, PoseJoint.LeftKnee, PoseJoint.LeftFoot,
                LeftKnee, -Vector3.UnitX, PoseLimb.RightLeg, FootLift),
            new(PoseLimb.RightLeg, "Right leg", "Right foot", "Knee", PoseJoint.RightThigh, PoseJoint.RightKnee, PoseJoint.RightFoot,
                RightKnee, Vector3.UnitX, PoseLimb.LeftLeg, FootLift),
        };

        public static LimbInfo Of(PoseLimb limb) => All[(int)limb];

        // The limb whose pin sets this joint's turn, if the joint is one of a limb's two turning joints.
        public static LimbInfo Moving(PoseJoint joint) => All.FirstOrDefault(limb => limb.Upper == joint || limb.Lower == joint);
    }

    // A pinned hand or foot. At is where it stays, in the character's frame, from where the character froze, like the
    // Position rows. Turn is its rotation there in the character's frame, before its own joint's turn, which goes on top.
    // Swing turns the elbow or knee about the line from the shoulder or hip, in degrees, positive away from the body.
    public readonly record struct LimbPin(Vector3 At, Quaternion Turn, float Swing)
    {
        public const float MaxSwing = 180f;

        public LimbPin Clamped() => this with { Swing = float.IsFinite(Swing) ? Math.Clamp(Swing, -MaxSwing, MaxSwing) : 0f };
    }

    // Two-bone IK for an arm or a leg, in world space. The elbow or knee stays in the plane the posed limb has, turned by
    // the swing about the line from the shoulder or hip to the target, and the limb straightens toward a target it cannot
    // reach. Upper turns the upper bone, carrying the lower one; Lower then turns the lower bone about the elbow or knee.
    // Short is how far the target lies beyond reach.
    public readonly record struct LimbSolution(Quaternion Upper, Quaternion Lower, float Short);

    public static class TwoBoneIk
    {
        private const float Radians = MathF.PI / 180f;
        private const float Slack = 1e-4f;

        // root, middle and end are the shoulder or hip, the elbow or knee, and the wrist or ankle as posed. pole is the way
        // the elbow points when the posed limb is straight, and outward is the character's side, both in world space.
        public static LimbSolution Solve(Vector3 root, Vector3 middle, Vector3 end, Vector3 target, float swing, Vector3 pole, Vector3 outward)
        {
            float upper = Vector3.Distance(root, middle), lower = Vector3.Distance(middle, end);
            var toTarget = target - root;
            float distance = toTarget.Length();
            if (upper < Slack || lower < Slack || distance < Slack)
                return new LimbSolution(Quaternion.Identity, Quaternion.Identity, 0f);
            var aim = toTarget / distance;
            float reach = Math.Clamp(distance, MathF.Abs(upper - lower) + Slack, upper + lower - Slack);

            var posedAim = Unit(end - root, aim);
            var posedPole = Across(middle - root, posedAim) ?? Across(pole, posedAim) ?? Any(posedAim);
            // The posed way, as long as it still stands clear of the new line, fading into the default way as it lines up
            // with it, so the elbow never flips while the hand moves.
            float clear = (posedPole - aim * Vector3.Dot(posedPole, aim)).Length();
            float keep = Smooth((clear - 0.3f) / 0.4f);
            var bend = Across(posedPole * keep + (Across(pole, aim) ?? Any(aim)) * (1f - keep), aim) ?? Across(pole, aim) ?? Any(aim);
            float side = Vector3.Dot(Vector3.Cross(aim, bend), outward) < 0f ? -1f : 1f;
            bend = Vector3.Transform(bend, Quaternion.CreateFromAxisAngle(aim, swing * side * Radians));

            // The law of cosines puts the elbow this far along the line and this far off it.
            float along = (upper * upper - lower * lower + reach * reach) / (2f * reach);
            float off = MathF.Sqrt(MathF.Max(0f, upper * upper - along * along));
            var newMiddle = root + aim * along + bend * off;
            var newEnd = root + aim * reach;

            var turnUpper = Basis(Vector3.Normalize(newMiddle - root), Vector3.Normalize(Vector3.Cross(aim, bend)))
                * Quaternion.Inverse(Basis(Vector3.Normalize(middle - root), Vector3.Normalize(Vector3.Cross(posedAim, posedPole))));
            var carried = Vector3.Transform(end - middle, turnUpper);
            var turnLower = FromTo(Vector3.Normalize(carried), Vector3.Normalize(newEnd - newMiddle));
            return new LimbSolution(Quaternion.Normalize(turnUpper), Quaternion.Normalize(turnLower), MathF.Max(0f, distance - upper - lower));
        }

        // The rotation that takes the forward axis to forward and the up axis to up; up must be square to forward.
        private static Quaternion Basis(Vector3 forward, Vector3 up)
        {
            var right = Vector3.Cross(up, forward);
            var matrix = new Matrix4x4(right.X, right.Y, right.Z, 0f, up.X, up.Y, up.Z, 0f, forward.X, forward.Y, forward.Z, 0f, 0f, 0f, 0f, 1f);
            return Quaternion.CreateFromRotationMatrix(matrix);
        }

        private static Quaternion FromTo(Vector3 from, Vector3 to)
        {
            float dot = Vector3.Dot(from, to);
            if (dot < -1f + 1e-6f)
                return Quaternion.CreateFromAxisAngle(Any(from), MathF.PI);
            var cross = Vector3.Cross(from, to);
            return Quaternion.Normalize(new Quaternion(cross, 1f + dot));
        }

        // The part of a direction square to a unit axis, or null when it lies along it.
        private static Vector3? Across(Vector3 direction, Vector3 axis)
        {
            var square = direction - axis * Vector3.Dot(direction, axis);
            return square.LengthSquared() > 1e-8f * MathF.Max(1f, direction.LengthSquared()) ? Vector3.Normalize(square) : null;
        }

        private static float Smooth(float t)
        {
            t = Math.Clamp(t, 0f, 1f);
            return t * t * (3f - 2f * t);
        }

        private static Vector3 Any(Vector3 axis) => Across(Vector3.UnitY, axis) ?? Across(Vector3.UnitX, axis).Value;

        private static Vector3 Unit(Vector3 direction, Vector3 otherwise) => direction.LengthSquared() > 1e-12f ? Vector3.Normalize(direction) : otherwise;
    }
}
