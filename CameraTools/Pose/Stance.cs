using System.Numerics;

namespace CameraTools
{
    // How much of the weight one leg takes, in percent: positive on the left leg and negative on the right, as the
    // Position rows count the character's left positive. At 0 the character stands as posed.
    public readonly record struct PoseStance(float Weight)
    {
        public const float MaxWeight = 100f;

        public bool IsZero => Weight == 0f;

        public PoseLimb Standing => Weight >= 0f ? PoseLimb.LeftLeg : PoseLimb.RightLeg;

        public PoseLimb Free => Weight >= 0f ? PoseLimb.RightLeg : PoseLimb.LeftLeg;

        public PoseStance Clamped() => new(float.IsFinite(Weight) ? MathF.Round(Math.Clamp(Weight, -MaxWeight, MaxWeight)) : 0f);
    }

    // Contrapposto: the standing leg's hip rises and the hips move over its foot, the waist and chest tilt the shoulders
    // the other way, and the head comes back level. Both feet stay where they stood, so the free knee bends; the stance
    // only says where the hips go, and the legs reach back to their feet.
    public static class Contrapposto
    {
        private const float Radians = MathF.PI / 180f;

        // At 100%, in degrees each joint tilts the standing side up. The shoulders end 8° the other way and the head level.
        private const float HipTilt = 10f;
        private const float WaistTilt = -8f;
        private const float ChestTilt = -10f;
        private const float HeadTilt = 8f;
        // How far the hips move toward the standing foot at 100%, in meters.
        private const float HipShift = 0.06f;
        // How far the free knee swings in toward the other leg at 100%, in degrees.
        private const float FreeKneeIn = 20f;

        public static readonly PoseJoint[] Tilted = { PoseJoint.Hips, PoseJoint.Waist, PoseJoint.Chest, PoseJoint.Head };

        // A joint's tilt in the character's frame, about the forward axis. legsFrom is the joint the thighs hang from: when
        // it is the waist, a counter-tilt there would level the hips again, so the chest takes the waist's share.
        public static Quaternion Tilt(PoseJoint joint, PoseStance stance, PoseJoint legsFrom)
        {
            float degrees = joint switch
            {
                PoseJoint.Hips => HipTilt,
                PoseJoint.Waist => legsFrom == PoseJoint.Waist ? 0f : WaistTilt,
                PoseJoint.Chest => legsFrom == PoseJoint.Waist ? WaistTilt + ChestTilt : ChestTilt,
                PoseJoint.Head => HeadTilt,
                _ => 0f,
            };
            // A turn about the forward axis lifts the character's right side, which is +X.
            return Quaternion.CreateFromAxisAngle(Vector3.UnitZ, -degrees * stance.Weight / 100f * Radians);
        }

        // The hips' move in the character's frame, toward the standing side.
        public static Vector3 Shift(PoseStance stance) => new(-HipShift * stance.Weight / 100f, 0f, 0f);

        // Degrees the free knee swings, positive away from the body as a pin's swing is.
        public static float FreeSwing(PoseStance stance) => -FreeKneeIn * MathF.Abs(stance.Weight) / 100f;

        // How far to lower the hip along up so it lies length from the foot; below 0 raises it. A foot out of reach from
        // anywhere on that line gets the hip's nearest point to it.
        public static float Drop(Vector3 hip, Vector3 foot, Vector3 up, float length)
        {
            var reach = hip - foot;
            float along = Vector3.Dot(reach, up);
            float square = along * along - reach.LengthSquared() + length * length;
            return along - MathF.Sqrt(MathF.Max(0f, square));
        }
    }
}
