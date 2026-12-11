using MelonLoader;
using UnityEngine;

namespace CameraTools
{
    // The Pose tab's runtime. Posing is either off or a session on the active character, which Start and End alone begin
    // and finish. A session freezes the character and writes the pose over the frozen game pose every frame. It needs the
    // free camera, so leaving the free camera ends it, and so does switching character. Ending keeps the pose for Bring
    // back last pose. Inside a session, Pose joints closes the panel while the sticks turn one joint at a time, Move
    // character closes it while they move and turn the whole character, and Place arms and legs closes it while they move
    // a hand or foot and the arm or leg follows.
    internal static class Posing
    {
        // Degrees a second at full stick, on unscaled time so a paused game still poses.
        private const float TurnSpeed = 90f;
        // Move character's meters a second at full stick or trigger, and degrees a second on a held bumper.
        private const float MoveSpeed = 0.5f;
        private const float RiseSpeed = 0.3f;
        private const float SpinSpeed = 60f;
        // Place arms and legs' meters a second at full stick or trigger, and degrees a second of swing on a held bumper.
        private const float ReachSpeed = 0.3f;
        private const float SwingSpeed = 90f;
        // Screen heights a second the right stick moves the crosshair at full tilt.
        private const float CrosshairSpeed = 0.6f;
        // How far Place at the crosshair looks, and how near a pin counts as reached.
        private const float CrosshairReach = 50f;
        private const float Reached = 0.005f;
        // A click this far from a marker, as a share of the screen's height, picks its joint: 24 units of the 800 tall canvas.
        private const float PickRadius = 0.03f;
        // How often, and how many times a session, the log says how many frames had a canvases callback.
        private const float CountEvery = 10f;
        private const int CountReports = 6;

        private static readonly PadBinding PadA = new(PadButtons.A, PadAxis.None);
        private static readonly PadBinding PadB = new(PadButtons.B, PadAxis.None);
        private static readonly PadBinding PadX = new(PadButtons.X, PadAxis.None);
        private static readonly PadBinding PadY = new(PadButtons.Y, PadAxis.None);
        private static readonly PadBinding PadLB = new(PadButtons.LB, PadAxis.None);
        private static readonly PadBinding PadRB = new(PadButtons.RB, PadAxis.None);
        private static readonly PadBinding PadL3 = new(PadButtons.L3, PadAxis.None);
        private static readonly PadBinding PadR3 = new(PadButtons.R3, PadAxis.None);
        private static readonly PadBinding DpadUp = new(PadButtons.DpadUp, PadAxis.None);
        private static readonly PadBinding DpadDown = new(PadButtons.DpadDown, PadAxis.None);
        private static readonly PadBinding DpadLeft = new(PadButtons.DpadLeft, PadAxis.None);
        private static readonly PadBinding DpadRight = new(PadButtons.DpadRight, PadAxis.None);

        // What the rows show while posing is off; nothing edits it.
        private static readonly PoseSetup Blank = new();
        private static readonly string[] NoExpressions = { "Game's" };

        private static Session session;

        public static bool On => session != null;

        public static bool Editing => session?.Edit?.Mode == EditMode.Joints;

        public static bool Moving => session?.Edit?.Mode == EditMode.Place;

        public static bool Reaching => session?.Edit?.Mode == EditMode.Limbs;

        // The limb Place arms and legs moves, a position in Limbs.All.
        public static int Limb { get; private set; }

        public static LimbInfo SelectedLimb => Limbs.All[Limb];

        // While true, Place arms and legs' left stick and bumpers turn the picked hand or foot instead of moving it.
        public static bool LimbTurning { get; private set; }

        // Where Place at the crosshair aims, in viewport coordinates; it starts at the screen's center.
        public static Vector2 Crosshair { get; private set; } = Center;

        private static readonly Vector2 Center = new(0.5f, 0.5f);
        private static Vector3 lastMouse;

        // The pose has changes since it was last saved, loaded or reset.
        public static bool Changed { get; private set; }

        // Rises whenever the pose changes or posing starts or ends, so a traced scene knows the character it holds moved.
        public static int Revision { get; private set; }

        public static PoseSetup Current => session?.Pose ?? Blank;

        // The Joint row's and Pose joints' entry, a position in Targets, and the Finger row's finger.
        public static int Joint { get; private set; } = (int)PoseJoint.LeftUpperArm;

        public static int Finger { get; private set; } = 1;

        // Every body joint, then the active character's strands while posing.
        public static IReadOnlyList<JointInfo> Targets => session?.Rig.Targets ?? Joints.All;

        public static JointInfo Selected => Targets[Joint];

        // The selected entry's mirror, as a position in Targets, or null for one without.
        public static int? MirrorIndex
        {
            get
            {
                if (Selected.Mirror is not { } other)
                    return null;
                for (int i = 0; i < Targets.Count; i++)
                    if (Targets[i].Target == other)
                        return i;
                return null;
            }
        }

        public static string[] ExpressionNames => session?.Rig.ExpressionNames ?? NoExpressions;

        public static string[] Emotions => session?.Rig.Emotions ?? Array.Empty<string>();

        // While posing is off nothing is missing, since the rows are dimmed anyway.
        public static bool Has(PoseTarget target) => session?.Rig.Has(target) ?? true;

        public static bool HasHairStrands => session?.Rig.HasHairStrands ?? true;

        public static bool HasHairChains => session?.Rig.HasHairChains ?? true;

        public static bool HasHand(Side side) => session?.Rig.HasHand(side) ?? true;

        public static bool HasShape(string name) => session?.Rig.HasShape(name) ?? true;

        public static bool HasBrows(string pair) => session?.Rig.HasBrows(pair) ?? true;

        public static bool HasEyes => session?.Rig.HasEyes ?? true;

        public static bool CanMove => On && session.Rig.CanMove;

        // Where each found body joint is in the scene, for the dev bridge.
        internal static Dictionary<string, float[]> JointPositions() => session?.Rig.JointPositions() ?? new();

        public static bool CanShiftWeight => CanMove && session.Rig.HasLimb(PoseLimb.LeftLeg) && session.Rig.HasLimb(PoseLimb.RightLeg);

        // The head waits while it turns toward the camera.
        public static bool CanTurnJoint => On && Has(Selected.Target) && !(Selected.Target == PoseJoint.Head && Current.Gaze.HeadAtCamera)
            && PinnedBy(Selected) == null;

        // The pinned limb that sets this joint's turn, if any.
        public static LimbInfo PinnedBy(JointInfo info)
            => info.Target.Joint is { } joint && Limbs.Moving(joint) is { } limb && Current.Pins.ContainsKey(limb.Limb) ? limb : null;

        public static bool HasLimb(PoseLimb limb) => session?.Rig.HasLimb(limb) ?? true;

        public static bool Pinned(PoseLimb limb) => Current.Pins.ContainsKey(limb);

        public static string PinNote(PoseLimb limb)
        {
            var info = Limbs.Of(limb);
            if (!HasLimb(limb))
                return "Not on this character";
            if (!Current.Pins.TryGetValue(limb, out var pin))
                return $"Follows the {info.Name.Split(' ')[1]}";
            return $"Stays at its spot while the body moves · {info.Bend} swing {Whole(pin.Swing)}°{ShortNote(limb)}";
        }

        private static string ShortNote(PoseLimb limb)
        {
            float shortBy = session?.Rig.ShortBy(limb) ?? 0f;
            return shortBy > Reached ? $" · {shortBy:0.00} m out of reach" : "";
        }

        // Pinning holds the hand or foot where it is now; letting go gives the limb back to its joints, with the numbers
        // that keep it where the pin held it.
        public static void SetPinned(PoseLimb limb, bool on)
        {
            if (session == null || on == Pinned(limb))
                return;
            var info = Limbs.Of(limb);
            if (on)
            {
                if (session.Rig.PinNow(limb, session.Pose) is not { } pin)
                    return;
                Edit(pose => pose.Pins[limb] = pin);
                CameraUi.Toast($"{info.Name} pinned");
                return;
            }
            var turns = session.Rig.Unpinned(limb, session.Pose.Axes);
            Edit(pose =>
            {
                foreach (var (joint, turn) in turns)
                    pose.SetTurn(joint, turn);
                pose.Pins.Remove(limb);
            });
            CameraUi.Toast($"{info.Name} let go: its joints keep the pose");
        }

        // Every change to the pose goes through here, so it counts as unsaved.
        public static void Edit(Action<PoseSetup> change)
        {
            if (session == null)
                return;
            change(session.Pose);
            Changed = true;
            Revision++;
        }

        public static void SelectJoint(int index) => Joint = Math.Clamp(index, 0, Targets.Count - 1);

        public static void SelectFinger(int index) => Finger = Math.Clamp(index, 0, Fingers.Selectable - 1);

        // Redoing the numbers in the other axes needs the rig's, so it waits for posing.
        public static void SetAxes(JointAxes axes)
        {
            if (session == null || session.Pose.Axes == axes)
                return;
            var rig = session.Rig;
            Edit(pose => pose.SetAxes(axes, rig.Targets, rig.Frame));
        }

        public static void SetOn(bool on)
        {
            if (on == On)
                return;
            if (on && Start())
                CameraUi.Toast("Posing: the character holds still");
            else if (!on)
                End("Posing ended: the character moves again");
        }

        public static void ResetPose()
        {
            if (session == null)
                return;
            session.Pose = new PoseSetup();
            Changed = false;
            Revision++;
            CameraUi.Toast("The character is back in the game's pose");
        }

        public static void RestoreLast()
        {
            var last = Poses.Last;
            if (last == null || !Start())
                return;
            Poses.Last = null;
            int skipped = Use(last);
            Changed = true;
            CameraUi.Toast(WithSkipped("Last pose brought back", skipped));
        }

        public static void LoadSaved()
        {
            var saved = Poses.Current;
            if (saved == null || !Start())
                return;
            int skipped = Use(saved.Setup);
            Changed = false;
            CameraUi.Toast(WithSkipped($"Loaded {saved.Name}", skipped));
        }

        public static void SaveNew()
        {
            if (session == null)
                return;
            string name = Poses.Add(session.Pose.Clone());
            Changed = false;
            CameraUi.Toast($"Saved as {name}");
        }

        public static void SaveOver()
        {
            if (session == null || Poses.Overwrite(session.Pose.Clone()) is not { } name)
                return;
            Changed = false;
            CameraUi.Toast($"{name} saved");
        }

        public static void DeleteSaved()
        {
            if (Poses.Delete() is { } name)
                CameraUi.Toast($"{name} deleted");
        }

        public static void MirrorJoint()
        {
            if (MirrorIndex is not { } index)
                return;
            var (from, to) = (Selected, Targets[index]);
            Edit(pose => pose.SetTurn(to.Target, pose.Turn(from.Target)));
            CameraUi.Toast($"Copied to the {to.Name.ToLowerInvariant()}");
        }

        public static void ResetJoint()
        {
            var info = Selected;
            Edit(pose => pose.SetTurn(info.Target, default));
            CameraUi.Toast($"{info.Name} reset");
        }

        public static void StartEditing()
        {
            if (session == null)
                return;
            session.Edit = new PoseEdit(EditMode.Joints, session.Pose.Clone(), Changed, Time.frameCount);
            CameraUi.ClosePanel();
            // The mouse picks joints, so the cursor stays free.
            Freecam.Focused = false;
            CameraUi.Toast($"Posing the {Selected.Name.ToLowerInvariant()}");
        }

        public static void StartReaching()
        {
            if (session == null)
                return;
            session.Edit = new PoseEdit(EditMode.Limbs, session.Pose.Clone(), Changed, Time.frameCount);
            LimbTurning = false;
            Crosshair = Center;
            lastMouse = Input.mousePosition;
            CameraUi.ClosePanel();
            // The mouse picks hands and feet and moves the crosshair, so the cursor stays free.
            Freecam.Focused = false;
            CameraUi.Toast($"Placing the {SelectedLimb.End.ToLowerInvariant()}");
        }

        public static ScreenPoint? LimbPoint(int limb, Camera camera) => session?.Rig.LimbPoint(Limbs.All[limb].Limb, camera);

        // Where the pin of an arm or leg that falls short of it is, for its ring; null for one that reaches.
        public static ScreenPoint? ShortPinPoint(int limb, Camera camera)
        {
            var info = Limbs.All[limb];
            if (session == null || !Current.Pins.TryGetValue(info.Limb, out var pin) || session.Rig.ShortBy(info.Limb) <= Reached)
                return null;
            return ScreenPoint.Of(camera, session.Rig.WorldPoint(pin.At)) is { OnScreen: true } point ? point : null;
        }

        public static (string Name, string Detail) LimbReadout
        {
            get
            {
                var info = SelectedLimb;
                if (LimbTurning)
                {
                    var turn = Current.Turn(info.EndJoint);
                    return ($"Turning the {info.End.ToLowerInvariant()}", $"Bend {Whole(turn.Bend)}° · Turn {Whole(turn.Turn)}° · Twist {Whole(turn.Twist)}°");
                }
                return (info.End, Current.Pins.TryGetValue(info.Limb, out var pin)
                    ? $"Pinned · {info.Bend} swing {Whole(pin.Swing)}°{ShortNote(info.Limb)}"
                    : $"Follows the {info.Name.Split(' ')[1]} · move it to pin it");
            }
        }

        public static void StartMoving()
        {
            if (!CanMove)
                return;
            session.Edit = new PoseEdit(EditMode.Place, session.Pose.Clone(), Changed, Time.frameCount);
            CameraUi.ClosePanel();
            CameraUi.Toast("Moving the character");
        }

        public static void ResetPlace()
        {
            Edit(pose => pose.Place = default);
            CameraUi.Toast("The character is back where the game froze them");
        }

        public static ScreenPoint? JointPoint(int joint, Camera camera) => session?.Rig.Point(joint, camera);

        // Move character's numbers for its readout; the tilts are left to their rows.
        public static string PlaceReadout
        {
            get
            {
                var place = Current.Place;
                return $"Up {place.Up:0.00} m · Forward {place.Forward:0.00} m · Left {place.Left:0.00} m · Turn {Whole(place.Turn)}°";
            }
        }

        public static (string Name, string Angles) Readout
        {
            get
            {
                var turn = Current.Turn(Selected.Target);
                return (Selected.Name, $"Bend {Whole(turn.Bend)}° · Turn {Whole(turn.Turn)}° · Twist {Whole(turn.Twist)}°");
            }
        }

        // After the free camera has moved, so the head and the eyes aim where the camera is this frame.
        public static void Update()
        {
            try
            {
                if (session != null)
                    Tick(session);
            }
            catch (Exception e)
            {
                CameraTools.LogOnce($"Posing: updating the pose failed: {e}");
            }
            Poses.Update();
        }

        // The game's face system and eye controller write after the late update; a write here comes after theirs and shows.
        public static void OnWillRenderCanvases()
        {
            if (session == null)
                return;
            session.Canvases++;
            try
            {
                session.Rig.WriteFace(session.Pose.Face);
                var camera = Lights.Camera();
                session.Rig.WriteEyes(session.Pose.Gaze, camera ? camera.transform : null);
            }
            catch (Exception e)
            {
                CameraTools.LogOnce($"Posing: writing the face before the canvases failed: {e}");
            }
        }

        private static void Tick(Session current)
        {
            if (!CameraTools.freecamActive)
            {
                End("Posing ended with the free camera");
                return;
            }
            var avatar = Character.Active();
            if (!current.Rig.Avatar || !avatar || avatar.Pointer != current.Rig.Avatar.Pointer)
            {
                End("Posing ended: the character changed");
                return;
            }
            CountFrames(current);
            if (Editing)
                EditJoints(current);
            else if (Moving)
                MoveCharacter(current);
            else if (Reaching)
                ReachLimbs(current);
            var camera = Lights.Camera();
            var view = camera ? camera.transform : null;
            var pose = current.Pose;
            current.Rig.Apply(pose.Face);
            current.Rig.WriteBody(pose, view);
            current.Rig.WriteFace(pose.Face);
            current.Rig.WriteEyes(pose.Gaze, view);
        }

        // The face overrides and the eyes are written again in Canvas.willRenderCanvases, after the game's face system. If
        // the callback skips frames, those frames show the game's face; the count says whether it does.
        private static void CountFrames(Session current)
        {
            current.Frames++;
            if (current.Reports >= CountReports || Time.unscaledTime < current.CountFrom + CountEvery)
                return;
            Melon<CameraTools>.Logger.Msg($"Posing: {current.Canvases} canvases callbacks in {current.Frames} frames"
                + $" (UI {(CameraTools.uiHidden ? "hidden" : "shown")}, view {CameraUi.View}).");
            current.Reports++;
            current.Frames = 0;
            current.Canvases = 0;
            current.CountFrom = Time.unscaledTime;
        }

        private static bool Start()
        {
            if (session != null)
                return true;
            var avatar = CameraTools.freecamActive ? Character.Active() : null;
            if (!avatar)
            {
                CameraUi.Toast("No character to pose");
                return false;
            }
            try
            {
                session = new Session(new CharacterRig(avatar));
            }
            catch (Exception e)
            {
                Melon<CameraTools>.Logger.Error($"Posing: reading {avatar.name} failed: {e}");
                CameraUi.Toast("Posing failed, see the log");
                return false;
            }
            Changed = false;
            Revision++;
            return true;
        }

        private static void End(string toast)
        {
            var ending = session;
            if (ending == null)
                return;
            session = null;
            Changed = false;
            Revision++;
            // Strands belong to the character that was posed.
            if (Joint >= Joints.All.Length)
                Joint = (int)PoseJoint.Head;
            Poses.Last = ending.Pose;
            ending.Rig.Restore();
            CameraUi.Toast(toast);
        }

        private static int Use(PoseSetup pose)
        {
            session.Pose = session.Rig.Fit(pose, out int skipped);
            Revision++;
            return skipped;
        }

        private static string WithSkipped(string message, int skipped)
            => skipped == 0 ? message : $"{message}, without {skipped} part{(skipped == 1 ? "" : "s")} this character lacks";

        // The pad's buttons are fixed here, like the panel's. The keyboard turns with the free camera's movement keys, which
        // fire nothing else while Pose joints reads them.
        private static void EditJoints(Session current)
        {
            if (Time.frameCount == current.Edit.Frame)
                return;
            var now = Gamepad.Current;
            var before = Gamepad.Previous;
            bool pad = Controls.Owner == InputOwner.CameraTools;
            bool Pressed(PadBinding binding, KeyCode key) => pad && binding.Pressed(now, before) || Input.GetKeyDown(key);
            if (Pressed(PadA, KeyCode.Return) || Input.GetKeyDown(KeyCode.KeypadEnter))
            {
                FinishEditing(current, true);
                return;
            }
            if (Pressed(PadB, KeyCode.Escape))
            {
                FinishEditing(current, false);
                return;
            }
            int count = Targets.Count;
            if (Pressed(DpadUp, KeyCode.UpArrow))
                Joint = (Joint + count - 1) % count;
            else if (Pressed(DpadDown, KeyCode.DownArrow))
                Joint = (Joint + 1) % count;
            else if ((Pressed(DpadLeft, KeyCode.LeftArrow) || Pressed(DpadRight, KeyCode.RightArrow)) && MirrorIndex is { } other)
                Joint = other;
            if (Pressed(PadY, KeyCode.Backspace))
                ResetJoint();
            if (Pressed(PadX, KeyCode.M))
                MirrorJoint();
            if (Input.GetMouseButtonDown(0))
                Pick(current);
            if (!CanTurnJoint)
                return;
            float bend = (pad ? now.LeftY : 0f) + Key(CamAction.Forward) - Key(CamAction.Back);
            float turn = (pad ? now.LeftX : 0f) + Key(CamAction.Right) - Key(CamAction.Left);
            float twist = (pad && PadRB.Held(now) ? 1f : 0f) - (pad && PadLB.Held(now) ? 1f : 0f) + Key(CamAction.Up) - Key(CamAction.Down);
            if (bend == 0f && turn == 0f && twist == 0f)
                return;
            float step = TurnSpeed * Time.unscaledDeltaTime;
            var target = Selected.Target;
            Edit(pose =>
            {
                var was = pose.Turn(target);
                pose.SetTurn(target, new JointTurn(was.Bend + bend * step, was.Turn + turn * step, was.Twist + twist * step));
            });
        }

        // The left stick moves the character over their ground in the direction the camera looks, the triggers lower and
        // raise them, and the bumpers turn them. The keyboard uses the free camera's movement keys, and its roll keys turn.
        private static void MoveCharacter(Session current)
        {
            if (Time.frameCount == current.Edit.Frame)
                return;
            var now = Gamepad.Current;
            var before = Gamepad.Previous;
            bool pad = Controls.Owner == InputOwner.CameraTools;
            if (pad && PadA.Pressed(now, before) || Input.GetKeyDown(KeyCode.Return) || Input.GetKeyDown(KeyCode.KeypadEnter))
            {
                FinishEditing(current, true);
                return;
            }
            if (pad && PadB.Pressed(now, before) || Input.GetKeyDown(KeyCode.Escape))
            {
                FinishEditing(current, false);
                return;
            }
            float forward = (pad ? now.LeftY : 0f) + Key(CamAction.Forward) - Key(CamAction.Back);
            float sideways = (pad ? now.LeftX : 0f) + Key(CamAction.Right) - Key(CamAction.Left);
            float rise = (pad ? now.Axis(PadAxis.RT) - now.Axis(PadAxis.LT) : 0f) + Key(CamAction.Up) - Key(CamAction.Down);
            float spin = (pad && PadRB.Held(now) ? 1f : 0f) - (pad && PadLB.Held(now) ? 1f : 0f) + Key(CamAction.RollRight) - Key(CamAction.RollLeft);
            var camera = Lights.Camera();
            if (forward == 0f && sideways == 0f && rise == 0f && spin == 0f || !camera)
                return;
            // The camera's view along the character's ground; looking straight down, its up points the way it faces.
            var view = current.Rig.ToCharacter(camera.transform.forward);
            if (view.X * view.X + view.Z * view.Z < 0.01f)
                view = current.Rig.ToCharacter(camera.transform.up);
            float length = MathF.Sqrt(view.X * view.X + view.Z * view.Z);
            if (length < 1e-4f)
                return;
            float ahead = view.Z / length, across = view.X / length;
            float dt = Time.unscaledDeltaTime;
            float x = (across * forward + ahead * sideways) * MoveSpeed * dt;
            float z = (ahead * forward - across * sideways) * MoveSpeed * dt;
            Edit(pose => pose.Place = pose.Place with
            {
                Left = pose.Place.Left - x,
                Forward = pose.Place.Forward + z,
                Up = pose.Place.Up + rise * RiseSpeed * dt,
                Turn = pose.Place.Turn + spin * SpinSpeed * dt,
            });
        }

        // The left stick moves the hand or foot across the screen as the camera sees it, the triggers push it away from the
        // camera and bring it closer, and the bumpers swing the elbow or knee. Moving a limb pins it. L3 (T) switches the
        // stick and bumpers to bending, turning and twisting the hand or foot, as its joint rows do. The right stick and the
        // mouse pointer move the crosshair, R3 centers it, and a right click places the hand or foot under the pointer. The
        // keyboard uses the free camera's movement keys, Ctrl and Space for away and closer, and the roll keys to swing.
        private static void ReachLimbs(Session current)
        {
            if (Time.frameCount == current.Edit.Frame)
                return;
            var now = Gamepad.Current;
            var before = Gamepad.Previous;
            bool pad = Controls.Owner == InputOwner.CameraTools;
            bool Pressed(PadBinding binding, KeyCode key) => pad && binding.Pressed(now, before) || Input.GetKeyDown(key);
            if (Pressed(PadA, KeyCode.Return) || Input.GetKeyDown(KeyCode.KeypadEnter))
            {
                FinishEditing(current, true);
                return;
            }
            if (Pressed(PadB, KeyCode.Escape))
            {
                FinishEditing(current, false);
                return;
            }
            int count = Limbs.All.Length;
            if (Pressed(DpadUp, KeyCode.UpArrow))
                Limb = (Limb + count - 1) % count;
            else if (Pressed(DpadDown, KeyCode.DownArrow))
                Limb = (Limb + 1) % count;
            else if (Pressed(DpadLeft, KeyCode.LeftArrow) || Pressed(DpadRight, KeyCode.RightArrow))
                Limb = (int)SelectedLimb.Mirror;
            var info = SelectedLimb;
            if (Input.GetMouseButtonDown(0))
                PickLimb(current);
            if (!current.Rig.HasLimb(info.Limb))
                return;
            if (Pressed(PadY, KeyCode.Backspace))
                SetPinned(info.Limb, false);
            MoveCrosshair(pad, now, before);
            if (Pressed(PadX, KeyCode.F))
                PlaceAtCrosshair(current, info);
            if (Input.GetMouseButtonDown(1))
                PlaceAtCrosshair(current, info);
            if (Pressed(PadL3, KeyCode.T))
            {
                LimbTurning = !LimbTurning;
                CameraUi.Toast($"{(LimbTurning ? "Turning" : "Moving")} the {info.End.ToLowerInvariant()}");
            }
            if (LimbTurning)
            {
                TurnLimbEnd(info, pad, now);
                return;
            }
            float across = (pad ? now.LeftX : 0f) + Key(CamAction.Right) - Key(CamAction.Left);
            float up = (pad ? now.LeftY : 0f) + Key(CamAction.Forward) - Key(CamAction.Back);
            float closer = (pad ? now.Axis(PadAxis.RT) - now.Axis(PadAxis.LT) : 0f) + Key(CamAction.Up) - Key(CamAction.Down);
            float swing = (pad && PadRB.Held(now) ? 1f : 0f) - (pad && PadLB.Held(now) ? 1f : 0f) + Key(CamAction.RollRight) - Key(CamAction.RollLeft);
            var camera = Lights.Camera();
            if (across == 0f && up == 0f && closer == 0f && swing == 0f || !camera)
                return;
            if (!Pinned(info.Limb))
                SetPinned(info.Limb, true);
            var view = camera.transform;
            float dt = Time.unscaledDeltaTime;
            var move = current.Rig.ToCharacter((view.right * across + view.up * up - view.forward * closer) * (ReachSpeed * dt));
            Edit(pose =>
            {
                if (pose.Pins.TryGetValue(info.Limb, out var pin))
                    pose.Pins[info.Limb] = (pin with { At = pin.At + move, Swing = pin.Swing + swing * SwingSpeed * dt }).Clamped();
            });
        }

        // Like Pose joints on the hand's or foot's own joint: the stick bends and turns it and the bumpers twist it.
        private static void TurnLimbEnd(LimbInfo info, bool pad, PadState now)
        {
            float bend = (pad ? now.LeftY : 0f) + Key(CamAction.Forward) - Key(CamAction.Back);
            float turn = (pad ? now.LeftX : 0f) + Key(CamAction.Right) - Key(CamAction.Left);
            float twist = (pad && PadRB.Held(now) ? 1f : 0f) - (pad && PadLB.Held(now) ? 1f : 0f) + Key(CamAction.RollRight) - Key(CamAction.RollLeft);
            if (bend == 0f && turn == 0f && twist == 0f)
                return;
            float step = TurnSpeed * Time.unscaledDeltaTime;
            Edit(pose =>
            {
                var was = pose.Turn(info.EndJoint);
                pose.SetTurn(info.EndJoint, new JointTurn(was.Bend + bend * step, was.Turn + turn * step, was.Twist + twist * step));
            });
        }

        // The mouse pointer takes the crosshair wherever it moves, and the right stick moves it at an even speed across the
        // screen's width and height.
        private static void MoveCrosshair(bool pad, PadState now, PadState before)
        {
            var mouse = Input.mousePosition;
            if ((mouse - lastMouse).sqrMagnitude > 0.25f && Screen.width > 0 && Screen.height > 0)
                Crosshair = new Vector2(Math.Clamp(mouse.x / Screen.width, 0f, 1f), Math.Clamp(mouse.y / Screen.height, 0f, 1f));
            lastMouse = mouse;
            if (!pad)
                return;
            if (PadR3.Pressed(now, before))
                Crosshair = Center;
            if (now.RightX == 0f && now.RightY == 0f)
                return;
            float aspect = Screen.height > 0 ? (float)Screen.width / Screen.height : 16f / 10f;
            float step = CrosshairSpeed * Time.unscaledDeltaTime;
            Crosshair = new Vector2(Math.Clamp(Crosshair.x + now.RightX * step / aspect, 0f, 1f), Math.Clamp(Crosshair.y + now.RightY * step, 0f, 1f));
        }

        // The pin goes where a ray from the free camera through the crosshair meets the game's collision, lifted off
        // the surface by the hand's or foot's own depth. The ray passes through the character's own capsules.
        private static void PlaceAtCrosshair(Session current, LimbInfo info)
        {
            var camera = Lights.Camera();
            if (!camera)
                return;
            var hits = Physics.RaycastAll(camera.ViewportPointToRay(new Vector3(Crosshair.x, Crosshair.y, 0f)), CrosshairReach, -1L, QueryTriggerInteraction.Ignore);
            RaycastHit nearest = null;
            for (int i = 0; i < hits.Length; i++)
                if (hits[i].collider && !hits[i].collider.transform.IsChildOf(current.Rig.Avatar) && (nearest == null || hits[i].distance < nearest.distance))
                    nearest = hits[i];
            if (nearest == null)
            {
                CameraUi.Toast($"Nothing under the crosshair within {CrosshairReach:0} m");
                return;
            }
            if (!Pinned(info.Limb))
                SetPinned(info.Limb, true);
            var at = current.Rig.CharacterPoint(nearest.point + nearest.normal * info.Lift);
            Edit(pose =>
            {
                if (pose.Pins.TryGetValue(info.Limb, out var pin))
                    pose.Pins[info.Limb] = pin with { At = at };
            });
            CameraUi.Toast($"{info.End} placed at the crosshair, {nearest.distance:0.00} m away");
        }

        private static void PickLimb(Session current)
        {
            var camera = Lights.Camera();
            if (!camera)
                return;
            var mouse = Input.mousePosition;
            float width = Screen.width, height = Screen.height;
            float best = PickRadius * height;
            for (int i = 0; i < Limbs.All.Length; i++)
            {
                if (current.Rig.LimbPoint(Limbs.All[i].Limb, camera) is not { } point)
                    continue;
                float dx = point.U * width - mouse.x, dy = (1f - point.V) * height - mouse.y;
                float distance = MathF.Sqrt(dx * dx + dy * dy);
                if (distance >= best)
                    continue;
                best = distance;
                Limb = i;
            }
        }

        private static float Key(CamAction action) => Input.GetKey(Controls.Binding(action).Key) ? 1f : 0f;

        // Keeping leaves the pose as it is; cancelling puts back the pose from before Pose joints or Move character.
        private static void FinishEditing(Session current, bool keep)
        {
            var edit = current.Edit;
            current.Edit = null;
            if (!keep)
            {
                current.Pose = edit.Before;
                Changed = edit.Changed;
                Revision++;
            }
            CameraUi.OpenPanel();
            bool place = edit.Mode == EditMode.Place;
            CameraUi.Toast(keep ? place ? "Position kept" : "Pose kept" : place ? "Move cancelled" : "Pose change cancelled");
        }

        private static void Pick(Session current)
        {
            var camera = Lights.Camera();
            if (!camera)
                return;
            var mouse = Input.mousePosition;
            float width = Screen.width, height = Screen.height;
            float best = PickRadius * height;
            for (int i = 0; i < current.Rig.Targets.Length; i++)
            {
                if (current.Rig.Point(i, camera) is not { } point)
                    continue;
                float dx = point.U * width - mouse.x, dy = (1f - point.V) * height - mouse.y;
                float distance = MathF.Sqrt(dx * dx + dy * dy);
                if (distance >= best)
                    continue;
                best = distance;
                Joint = i;
            }
        }

        private static int Whole(float degrees) => (int)MathF.Round(degrees);

        private sealed class Session
        {
            public readonly CharacterRig Rig;
            public PoseSetup Pose = new();
            public PoseEdit Edit;
            public int Frames;
            public int Canvases;
            public int Reports;
            public float CountFrom = Time.unscaledTime;

            public Session(CharacterRig rig)
            {
                Rig = rig;
            }
        }

        private enum EditMode
        {
            Joints,
            Place,
            Limbs,
        }

        // Before is the pose Pose joints, Move character or Place arms and legs started from, which cancelling puts back with its unsaved state.
        // Frame is the frame it started on, whose A press must not also finish it.
        private sealed record PoseEdit(EditMode Mode, PoseSetup Before, bool Changed, int Frame);
    }
}
