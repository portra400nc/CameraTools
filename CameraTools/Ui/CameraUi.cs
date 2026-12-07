using UnityEngine;
using UnityEngine.UI;
using static CameraTools.Builder;
using Object = UnityEngine.Object;

namespace CameraTools
{
    // CameraTools draws its UI itself, from its own shapes and the game's font, on a canvas of its own that survives scene
    // changes. Genshin cannot run custom MonoBehaviours, so the canvas holds only plain graphics and layout components:
    // CameraTools reads the mouse and the pad itself, and writes each setting's value, the selection, and every animation
    // frame to the UI.
    internal static class CameraUi
    {
        private const string WaitHint = "The CameraTools UI appears once the game has loaded its font";
        private const string ReloadHint = "The CameraTools UI failed; it reloads in a few seconds";
        private const float RepeatDelay = 0.4f;
        private const float RepeatInterval = 0.08f;
        private const float RetryInterval = 10f;
        private const float ConfirmTime = 3f;
        private const int SortingOrder = 30000;
        private const float ReferenceWidth = 1280f;
        private const float ReferenceHeight = 800f;
        // Wider than any legend, which packs its hints against one end.
        private const float LegendWidth = 1200f;
        // "16384x16384", the largest size a slot takes.
        private const int MaxTyped = 11;
        // Lights past this many have no marker.
        private const int MarkerCount = 16;
        // A controller rebind that sees no button for this long gives up.
        private const float CaptureTimeout = 5f;

        private static readonly PadBinding PadA = new(PadButtons.A, PadAxis.None);
        private static readonly PadBinding PadB = new(PadButtons.B, PadAxis.None);
        private static readonly PadBinding PadY = new(PadButtons.Y, PadAxis.None);
        private static readonly PadBinding PadLB = new(PadButtons.LB, PadAxis.None);
        private static readonly PadBinding PadRB = new(PadButtons.RB, PadAxis.None);
        private static readonly PadBinding DpadUp = new(PadButtons.DpadUp, PadAxis.None);
        private static readonly PadBinding DpadDown = new(PadButtons.DpadDown, PadAxis.None);
        private static readonly PadBinding DpadLeft = new(PadButtons.DpadLeft, PadAxis.None);
        private static readonly PadBinding DpadRight = new(PadButtons.DpadRight, PadAxis.None);
        private static readonly PadBinding StickUp = new(PadButtons.None, PadAxis.LeftStickUp);
        private static readonly PadBinding StickDown = new(PadButtons.None, PadAxis.LeftStickDown);

        // The game's build has no Input.inputString, so typing is read key by key: digits from both rows, and x or the keypad's
        // * between the width and the height.
        private static readonly (KeyCode Key, char Typed)[] TypedKeys = Enumerable.Range(0, 10)
            .SelectMany(digit => new[] { (KeyCode.Alpha0 + digit, (char)('0' + digit)), (KeyCode.Keypad0 + digit, (char)('0' + digit)) })
            .Append((KeyCode.X, 'x'))
            .Append((KeyCode.KeypadMultiply, 'x'))
            .ToArray();

        private static readonly Repeater up = new(), down = new(), left = new(), right = new(), pageUp = new(), pageDown = new();
        private static readonly Dictionary<string, (KeyCode Key, char Typed)[]> typedKeys = new();
        private static Live live;
        private static int failures;
        private static int builds;
        private static float nextBuild;
        private static bool hintPending;
        private static bool panelOpen;
        private static int tab;
        private static int selected;
        private static string toast;
        private static string toastDetail;
        private static float? toastProgress;
        private static float toastUntil;
        private static bool toastWhileHidden;
        private static Vector2 lastMouse;
        private static SliderView dragging;
        private static FieldView editing;
        private static ActionView armed;
        private static float armedUntil;
        // A click on the timeline's rail drags the playhead until the button comes up.
        private static bool seeking;
        // The frame the panel last opened on, whose pad presses opened it: Edit replay's B both closes the edit and
        // reopens the panel, and must not also close the panel.
        private static int openedOn = -1;
        private static Capture capture;
        // A rebind changes what the HUD's legends name, and they are built once, so the UI is built again once the panel closes.
        private static bool hintsStale;
        // Esc cancels and Backspace clears, and Enter stays the Done and Play key of Move light, Pose joints and Edit replay.
        private static readonly KeyCode[] BindableKeys = Enum.GetValues<KeyCode>()
            .Where(key => key > KeyCode.None && key < KeyCode.Mouse0 && key is not (KeyCode.Escape or KeyCode.Backspace or KeyCode.Return))
            .Distinct()
            .ToArray();

        // A recording shows its bar with the free camera off too, since recording turns it off.
        public static View View => CameraTools.uiHidden ? View.Hidden
            : ReplayRecorder.Active ? View.Playing
            : !CameraTools.freecamActive ? View.Hidden
            : Lights.Moving ? View.Moving
            : Posing.Editing ? View.Joints
            : Posing.Moving ? View.Placing
            : Posing.Reaching ? View.Reaching
            : ReplayPlayer.Editing != null ? View.Editing
            : panelOpen ? View.Panel
            : PathPlayback.State is PlaybackState.Playing || ReplayPlayer.Solo != null ? View.Playing
            : View.Hud;

        // Drawn with IMGUI until the UI has been built.
        // The last toast's text, shown or not, for callers that report why an action did nothing.
        internal static string LastToast => toast;

        public static string FallbackToast => live == null && Time.unscaledTime < toastUntil ? toast + (toastDetail != null ? $" · {toastDetail}" : "") : null;

        // whileHidden: shown even while the UI is hidden, as the screenshot countdown is. detail: a smaller line under the
        // message. progress: a bar under both, from 0 to 1.
        public static void Toast(string message, bool whileHidden = false, string detail = null, float? progress = null)
        {
            toast = message;
            toastDetail = detail;
            toastProgress = progress;
            toastUntil = Time.unscaledTime + Style.ToastTime;
            toastWhileHidden = whileHidden;
        }

        public static void ClearToast() => toastUntil = 0f;

        // The toast's pill on screen, as shares of the screen from its top left with a canvas unit to spare for its ring, while
        // it shows: from its layout, in the canvas's units, as Unity's world corners of the canvas's rectangles read zero
        // during a shot. Ten units to spare left a band of sharp scene around it.
        public static (float Left, float Top, float Right, float Bottom)? ToastScreenRect
        {
            get
            {
                if (live == null || !live.Toast.Visible || live.Canvas == null || live.ToastWidth == null)
                    return null;
                float canvasWidth = live.Canvas.rect.width, canvasHeight = live.Canvas.rect.height;
                if (canvasWidth <= 0f || canvasHeight <= 0f)
                    return null;
                const float spare = 1f;
                float half = live.ToastWidth.preferredWidth / 2f + Style.ToastPadding + spare, height = live.ToastRow.sizeDelta.y;
                return (0.5f - half / canvasWidth, (Style.ToastY - spare) / canvasHeight, 0.5f + half / canvasWidth, (Style.ToastY + height + spare) / canvasHeight);
            }
        }

        // Whether anything of CameraTools' is on screen, a part that is still fading out included.
        public static bool OnScreen => live != null
            ? live.Hud.Visible || live.Guide.Visible || live.Focus.Visible || live.PlayBar.Visible || live.Panel.Visible || live.Toast.Visible
                || live.Move.Visible || live.Markers.Visible || live.JointLayer.Visible || live.PlaceLayer.Visible || live.Timeline.Visible
            : FallbackToast != null;

        public static bool PanelOpen => panelOpen;

        public static bool OverPanel(Vector2 point) => panelOpen && Contains(live.PanelArea, point);

        private static string MissingHint => Time.unscaledTime < nextBuild ? ReloadHint : WaitHint;

        public static void FreecamChanged(bool active)
        {
            StopEditing();
            StopCapture();
            panelOpen = false;
            hintPending = active;
        }

        public static void Update()
        {
            string step = "build";
            try
            {
                if (!Ensure())
                {
                    if (hintPending || CameraTools.freecamActive && Controls.Pressed(CamAction.ToggleGUI))
                        Toast(MissingHint);
                    hintPending = false;
                    return;
                }
                hintPending = false;
                if (hintsStale && !panelOpen)
                {
                    step = "rebuild";
                    hintsStale = false;
                    Rebuild();
                }
                step = "input";
                HandleInput();
                step = "render";
                Render();
            }
            catch (Exception e)
            {
                failures++;
                CameraTools.LogOnce($"UI: {step} failed (failure {failures}); CameraTools rebuilds its UI in {RetryInterval:0} s. {e}");
                if (live != null && live.Root)
                    Object.Destroy(live.Root);
                live = null;
                ClosePanel();
                nextBuild = Time.unscaledTime + RetryInterval;
                Toast(ReloadHint);
            }
        }

        private static bool Ensure()
        {
            if (live != null)
                return live.Root && live.Font ? true : throw new InvalidOperationException("The CameraTools canvas or its font was destroyed.");
            if (Time.unscaledTime < nextBuild || !StartupGate.Open && !CameraTools.freecamActive)
                return false;
            var font = Assets.Font(CameraTools.freecamActive);
            if (!font)
                return false;
            live = Build(font);
            builds++;
            CameraTools.LogOnce($"UI: built the CameraTools UI (build {builds}).");
            return true;
        }

        private static Live Build(Font font)
        {
            Shapes.Load();
            var ui = new Builder(font);
            var root = new GameObject("CameraTools UI");
            try
            {
                Object.DontDestroyOnLoad(root);
                var canvas = root.AddComponent<Canvas>();
                canvas.renderMode = RenderMode.ScreenSpaceOverlay;
                // Text placed between pixels is sampled soft; snapping keeps it sharp at the Deck's 1:1 scale.
                canvas.pixelPerfect = true;
                canvas.sortingOrder = SortingOrder;
                // CameraTools hit-tests the mouse itself. The raycaster only tells the game's EventSystem that the pointer is over
                // UI, so a click on the panel is not also a click in the world.
                root.AddComponent<GraphicRaycaster>();
                // Canvas units are the mockup's pixels at 1280x800, and any other screen scales them to fit.
                var scaler = root.AddComponent<CanvasScaler>();
                scaler.uiScaleMode = CanvasScaler.ScaleMode.ScaleWithScreenSize;
                scaler.referenceResolution = V(ReferenceWidth, ReferenceHeight);
                scaler.screenMatchMode = CanvasScaler.ScreenMatchMode.Expand;
                scaler.referencePixelsPerUnit = 100f;
                var built = new Live
                {
                    Root = root, Canvas = root.GetComponent<RectTransform>(), Font = font, MissingSettings = !Graphics.HasSettings,
                };
                var model = UiModel.Tabs();
                BuildGuide(ui, built, root.transform);
                BuildFocus(built, root.transform);
                BuildMarkers(ui, built, root.transform);
                BuildHud(ui, built, root.transform);
                BuildMove(ui, built, root.transform);
                BuildJoints(ui, built, root.transform);
                BuildPlace(ui, built, root.transform);
                BuildLimbs(ui, built, root.transform);
                BuildPlayBar(ui, built, root.transform);
                BuildTimeline(ui, built, root.transform);
                BuildPanel(ui, built, root.transform, model);
                BuildToast(ui, built, root.transform);
                ShowTab(Math.Min(tab, model.Length - 1), built);
                built.ShownTab = tab;
                foreach (var view in built.Tabs)
                    Relayout(view);
                for (int index = 0; index < built.Tabs.Length; index++)
                {
                    built.Tabs[index].Rows.SetActive(index == tab);
                    built.Tabs[index].Show(index == tab, 1f);
                }
                return built;
            }
            catch
            {
                Object.Destroy(root);
                throw;
            }
        }

        // Each side of the frame guide: where it sits on the frame, and the pivot that puts its line inside the frame.
        private static readonly (float X0, float Y0, float X1, float Y1, float PivotX, float PivotY)[] GuideEdges =
        {
            (0f, 1f, 1f, 1f, 0.5f, 1f), (0f, 0f, 1f, 0f, 0.5f, 0f), (0f, 0f, 0f, 1f, 0f, 0.5f), (1f, 0f, 1f, 1f, 1f, 0.5f),
        };

        // The frame guide: the crop's frame with its ratio's name, shade over what the crop cuts off, and a rule of thirds
        // grid. It is under everything else, the focus point included. Each side has a light line inside the frame and a
        // dark one outside it, so it shows on a bright picture and a dark one.
        private static void BuildGuide(Builder ui, Live target, Transform root)
        {
            var guide = Node("Guide", root);
            Fill(guide);
            target.Guide = new Fader(guide, V(0f, 0f), Style.HudFade);
            target.GuideShade = new[] { "Top", "Bottom", "Left", "Right" }
                .Select(name => Picture(guide, name, null, Style.GuideShade))
                .ToArray();
            var frame = Node("Frame", guide);
            target.GuideFrame = frame;
            foreach (var (x0, y0, x1, y1, pivotX, pivotY) in GuideEdges)
            {
                bool across = y0 == y1;
                var outline = Picture(frame, "Outline", null, Style.GuideOutline).rectTransform;
                Place(outline, V(x0, y0), V(x1, y1), V(1f - pivotX, 1f - pivotY), V(0f, 0f), across ? V(2f, 1f) : V(1f, 2f));
                var line = Picture(frame, "Line", null, Style.GuideLine).rectTransform;
                Place(line, V(x0, y0), V(x1, y1), V(pivotX, pivotY), V(0f, 0f), across ? V(0f, 1f) : V(1f, 0f));
            }
            var thirds = Node("Thirds", frame);
            Fill(thirds);
            foreach (float at in new[] { 1f / 3f, 2f / 3f })
            {
                Place(Picture(thirds, "Column", null, Style.GuideGrid).rectTransform, V(at, 0f), V(at, 1f), V(0.5f, 0.5f), V(0f, 0f), V(1f, 0f));
                Place(Picture(thirds, "Row", null, Style.GuideGrid).rectTransform, V(0f, at), V(1f, at), V(0.5f, 0.5f), V(0f, 0f), V(0f, 1f));
            }
            target.GuideThirds = thirds.gameObject;
            target.GuideLabel = ui.Label(frame, "Ratio", "", Style.GuideLabelSize, Style.Text, TextAnchor.UpperLeft);
            TopLeft(target.GuideLabel.rectTransform, Style.GuideLabelX, Style.GuideLabelY, Style.GuideLabelWidth, Style.HintHeight);
            DropShadow(target.GuideLabel, Style.TextShadow);
        }

        // The depth of field's focus point: brackets at the corners of the window its autofocus samples, and a cross in
        // the middle. It is under everything else, so the panel covers it.
        private static void BuildFocus(Live target, Transform root)
        {
            var focus = Node("Focus", root);
            Fill(focus);
            target.Focus = new Fader(focus, V(0f, 0f), Style.HudFade);
            target.FocusWindow = Picture(focus, "Window", Shapes.FocusWindow, Style.White).rectTransform;
            var cross = Picture(target.FocusWindow, "Cross", Shapes.FocusCross, Style.White).rectTransform;
            Pin(cross, 0.5f, 0.5f, 0f, 0f, Shapes.FocusCross.Width, Shapes.FocusCross.Height);
        }

        // Under the HUD and the panel. ReLight draws a sphere's own outline; this dot sits at its middle.
        private static void BuildMarkers(Builder ui, Live target, Transform root)
        {
            var layer = Node("Markers", root);
            Fill(layer);
            target.Markers = new Fader(layer, V(0f, 0f), Style.HudFade);
            for (int index = 0; index < MarkerCount; index++)
            {
                var marker = Node("Marker", layer);
                Place(marker, V(0f, 0f), V(0f, 0f), V(0.5f, 0.5f), V(0f, 0f), V(Style.MarkerRingSize, Style.MarkerRingSize));
                var aim = Picture(marker, "Aim", Shapes.Bar, Style.Handle).rectTransform;
                Place(aim, V(0.5f, 0.5f), V(0.5f, 0.5f), V(0f, 0.5f), V(0f, 0f), V(Style.MarkerAimLength, Style.MarkerAimWidth));
                var ring = Picture(marker, "Ring", Shapes.Disc, Style.MarkerRing);
                Fill(ring.rectTransform);
                var dot = Picture(marker, "Dot", Shapes.Disc, Style.White);
                Pin(dot.rectTransform, 0.5f, 0.5f, 0f, 0f, Style.MarkerDot, Style.MarkerDot);
                var number = ui.Label(marker, "Number", "", Style.MarkerNumberSize, Style.LightInk, TextAnchor.MiddleCenter);
                Fill(number.rectTransform);
                marker.gameObject.SetActive(false);
                target.MarkerViews.Add(new MarkerView(marker, ring, dot, number, aim));
            }
        }

        // Move light: a spot's cone over the scene, the camera's middle, the light's settings and place at the bottom left, and
        // legends for the free camera's controls that fly it, in place of the free camera's.
        private static void BuildMove(Builder ui, Live target, Transform root)
        {
            var move = Node("Move", root);
            Fill(move);
            target.Move = new Fader(move, V(0f, 0f), Style.HudFade);

            var cone = Node("Cone", move);
            Fill(cone);
            target.ConeHole = Centered(Picture(cone, "Hole", Shapes.Hole, Style.ConeShade).rectTransform, 0f);
            target.ConeShade = new[] { "Top", "Bottom", "Left", "Right" }
                .Select(name => Centered(Picture(cone, name, null, Style.ConeShade).rectTransform, 0f))
                .ToArray();
            target.ConeOuter = Enumerable.Range(0, Style.ConePieces)
                .Select(_ => Centered(Picture(cone, "Outer", null, Style.Cream).rectTransform, Style.ConeRingWidth))
                .ToArray();
            target.ConeInner = Enumerable.Range(0, Style.ConeDashes)
                .Select(_ => Centered(Picture(cone, "Inner", null, Style.ConeInner).rectTransform, Style.ConeInnerWidth))
                .ToArray();
            target.ConeAngle = ui.Label(cone, "Angle", "", Style.ValueSize, Style.Text, TextAnchor.MiddleLeft);
            Place(target.ConeAngle.rectTransform, V(0.5f, 0.5f), V(0.5f, 0.5f), V(0f, 0f), V(0f, 0f), V(Style.ConeLabelWidth, Style.HintHeight));
            DropShadow(target.ConeAngle, Style.TextShadow);
            target.Cone = cone.gameObject;
            var middle = Picture(move, "Middle", Shapes.FocusCross, Style.White).rectTransform;
            Pin(middle, 0.5f, 0.5f, 0f, 0f, Shapes.FocusCross.Width, Shapes.FocusCross.Height);

            var readout = Node("Readout", move);
            Pin(readout, 0f, 0f, Style.Margin, Style.Margin + Style.HintHeight + Style.MoveDepthGap, LegendWidth, Style.HintHeight);
            Flow(readout.gameObject, Style.ReadoutGap, TextAnchor.MiddleLeft);
            target.MoveName = ui.Label(readout, "Light", "", Style.HintSize, Style.Text, TextAnchor.MiddleLeft);
            target.MoveValues = ui.Label(readout, "Values", "", Style.ValueSize, Style.Dim, TextAnchor.MiddleLeft);
            target.MoveDepth = ui.Label(move, "Depth", "", Style.ValueSize, Style.Text, TextAnchor.MiddleLeft);
            Pin(target.MoveDepth.rectTransform, 0f, 0f, Style.Margin, Style.Margin, LegendWidth, Style.HintHeight);
            foreach (var label in new[] { target.MoveName, target.MoveValues })
                label.rectTransform.sizeDelta = V(0f, Style.HintHeight);
            foreach (var label in new[] { target.MoveName, target.MoveValues, target.MoveDepth })
                DropShadow(label, Style.TextShadow);

            var pad = Node("Pad", move);
            Fill(pad);
            var (padTop, padBottom) = LegendRows(pad);
            ui.GlyphHint(padTop, PadButtons.L3, "Move");
            ui.GlyphHint(padTop, PadButtons.R3, "Aim");
            ui.PadHint(padTop, Controls.Binding(CamAction.Down).Pad, "Lower");
            ui.PadHint(padTop, Controls.Binding(CamAction.Up).Pad, "Raise");
            var padSpot = ui.PadPairHint(padTop, Lights.PadNarrower, Lights.PadWider, "Spot angle");
            ui.PadPairHint(padTop, Controls.Binding(CamAction.RollLeft).Pad, Controls.Binding(CamAction.RollRight).Pad, "Intensity");
            ui.PadHint(padBottom, PadA, "Place");
            ui.PadHint(padBottom, PadB, "Cancel");
            var keys = Node("Keys", move);
            Fill(keys);
            var (keysTop, keysBottom) = LegendRows(keys);
            ui.KeysHint(keysTop, BoundKeys(CamAction.Forward, CamAction.Left, CamAction.Back, CamAction.Right), "Move");
            ui.KeysHint(keysTop, new[] { "Mouse" }, "Aim");
            ui.KeyHint(keysTop, Controls.Binding(CamAction.Down).Key, "Lower");
            ui.KeyHint(keysTop, Controls.Binding(CamAction.Up).Key, "Raise");
            var keysSpot = ui.KeysHint(keysTop, new[] { KeyName(Lights.KeyNarrower), KeyName(Lights.KeyWider) }, "Spot angle");
            ui.KeysHint(keysTop, BoundKeys(CamAction.RollLeft, CamAction.RollRight), "Intensity");
            ui.KeyHint(keysBottom, KeyCode.Return, "Place");
            ui.KeyHint(keysBottom, KeyCode.Escape, "Cancel");
            target.MovePad = pad.gameObject;
            target.MoveKeys = keys.gameObject;
            target.MoveSpot = new[] { padSpot.Root, keysSpot.Root };
        }

        // Anchored and pivoted at the canvas's middle, the height given and the width set later.
        private static RectTransform Centered(RectTransform rect, float height)
        {
            Place(rect, V(0.5f, 0.5f), V(0.5f, 0.5f), V(0.5f, 0.5f), V(0f, 0f), V(0f, height));
            return rect;
        }

        // Pose joints: a marker on each of the character's joints, the selected joint's name in a pill beside its marker, its
        // angles at the bottom left, and legends for the sticks and keys that turn it in place of the free camera's.
        private static void BuildJoints(Builder ui, Live target, Transform root)
        {
            var layer = Node("Joints", root);
            Fill(layer);
            target.JointLayer = new Fader(layer, V(0f, 0f), Style.HudFade);
            // Markers past the body joints are the strands'.
            for (int index = 0; index < Joints.All.Length + CharacterRig.MaxStrands; index++)
            {
                float size = index < Joints.All.Length ? Style.JointDot : Style.StrandDot;
                var marker = Node("Joint", layer);
                Place(marker, V(0f, 0f), V(0f, 0f), V(0.5f, 0.5f), V(0f, 0f), V(size + Style.JointRing, size + Style.JointRing));
                Fill(Picture(marker, "Ring", Shapes.Disc, Style.MarkerRing).rectTransform);
                var dot = Picture(marker, "Dot", Shapes.Disc, Style.Handle);
                Pin(dot.rectTransform, 0.5f, 0.5f, 0f, 0f, size, size);
                marker.gameObject.SetActive(false);
                target.JointMarkers.Add(new JointMarker(marker, dot, size));
            }

            // Laid out like the toast: the pill is as wide as its name, which NamePill sets, since layout groups never sized it.
            target.JointName = Node("Name", layer);
            Place(target.JointName, V(0f, 0f), V(0f, 0f), V(0f, 0f), V(Style.PillX, Style.PillY), V(0f, Style.PillHeight));
            target.JointNamePill = Picture(target.JointName, "Pill", Shapes.Pill, Style.White).rectTransform;
            Pin(target.JointNamePill, 0f, 0f, 0f, 0f, Style.PillHeight, Style.PillHeight);
            target.JointNameText = ui.Label(target.JointNamePill, "Label", "", Style.PillTextSize, Style.Text, TextAnchor.MiddleCenter);
            Fill(target.JointNameText.rectTransform);

            var readout = Node("Readout", layer);
            Pin(readout, 0f, 0f, Style.Margin, Style.Margin, LegendWidth, Style.HintHeight);
            Flow(readout.gameObject, Style.ReadoutGap, TextAnchor.MiddleLeft);
            target.ReadoutName = ui.Label(readout, "Joint", "", Style.HintSize, Style.Text, TextAnchor.MiddleLeft);
            target.ReadoutAngles = ui.Label(readout, "Angles", "", Style.ValueSize, Style.Dim, TextAnchor.MiddleLeft);
            foreach (var label in new[] { target.ReadoutName, target.ReadoutAngles })
            {
                label.rectTransform.sizeDelta = V(0f, Style.HintHeight);
                DropShadow(label, Style.TextShadow);
            }

            var pad = Node("Pad", layer);
            Fill(pad);
            var (padTop, padBottom) = LegendRows(pad);
            ui.GlyphHint(padTop, PadButtons.L3, "Bend and turn");
            ui.GlyphHint(padTop, PadButtons.LB, "Twist left");
            ui.GlyphHint(padTop, PadButtons.RB, "Twist right");
            ui.GlyphHint(padTop, PadButtons.DpadUp | PadButtons.DpadDown, "Joint");
            ui.GlyphHint(padTop, PadButtons.DpadLeft | PadButtons.DpadRight, "Other side");
            ui.GlyphHint(padBottom, PadButtons.Y, "Reset joint");
            ui.GlyphHint(padBottom, PadButtons.X, "Copy to other side");
            ui.PadHint(padBottom, PadA, "Done");
            ui.PadHint(padBottom, PadB, "Cancel");
            var keys = Node("Keys", layer);
            Fill(keys);
            var (keysTop, keysBottom) = LegendRows(keys);
            ui.KeysHint(keysTop, new[] { "Mouse" }, "Pick joint");
            ui.KeysHint(keysTop, BoundKeys(CamAction.Forward, CamAction.Left, CamAction.Back, CamAction.Right), "Bend and turn");
            ui.KeysHint(keysTop, BoundKeys(CamAction.Down, CamAction.Up), "Twist");
            ui.KeysHint(keysTop, new[] { KeyName(KeyCode.UpArrow), KeyName(KeyCode.DownArrow) }, "Joint");
            ui.KeyHint(keysBottom, KeyCode.Backspace, "Reset joint");
            ui.KeyHint(keysBottom, KeyCode.M, "Copy to other side");
            ui.KeyHint(keysBottom, KeyCode.Return, "Done");
            ui.KeyHint(keysBottom, KeyCode.Escape, "Cancel");
            target.JointsPad = pad.gameObject;
            target.JointsKeys = keys.gameObject;
        }

        // Place arms and legs: a marker on each hand and foot, a ring on a pin the limb cannot reach, the crosshair Place at
        // the crosshair aims with, the picked one's name and pin at the bottom left, and the legends.
        private static void BuildLimbs(Builder ui, Live target, Transform root)
        {
            var layer = Node("Limbs", root);
            Fill(layer);
            target.LimbLayer = new Fader(layer, V(0f, 0f), Style.HudFade);
            for (int index = 0; index < Limbs.All.Length; index++)
            {
                var pin = Node("Pin", layer);
                Place(pin, V(0f, 0f), V(0f, 0f), V(0.5f, 0.5f), V(0f, 0f), V(Style.JointDot + Style.JointRing, Style.JointDot + Style.JointRing));
                Fill(Picture(pin, "Ring", Shapes.Disc, Style.Cream).rectTransform);
                Pin(Picture(pin, "Hole", Shapes.Disc, Style.MarkerRing).rectTransform, 0.5f, 0.5f, 0f, 0f, Style.JointDot - Style.JointRing, Style.JointDot - Style.JointRing);
                pin.gameObject.SetActive(false);
                target.LimbPins.Add(pin);
            }
            for (int index = 0; index < Limbs.All.Length; index++)
            {
                float size = Style.JointDot;
                var marker = Node("Limb", layer);
                Place(marker, V(0f, 0f), V(0f, 0f), V(0.5f, 0.5f), V(0f, 0f), V(size + Style.JointRing, size + Style.JointRing));
                Fill(Picture(marker, "Ring", Shapes.Disc, Style.MarkerRing).rectTransform);
                var dot = Picture(marker, "Dot", Shapes.Disc, Style.Handle);
                Pin(dot.rectTransform, 0.5f, 0.5f, 0f, 0f, size, size);
                marker.gameObject.SetActive(false);
                target.LimbMarkers.Add(new JointMarker(marker, dot, size));
            }
            target.LimbCross = Node("Crosshair", layer);
            Place(target.LimbCross, V(0.5f, 0.5f), V(0.5f, 0.5f), V(0.5f, 0.5f), V(0f, 0f), V(Style.CrossLength, Style.CrossLength));
            foreach (var (width, height) in new[] { (Style.CrossLength, Style.CrossWidth), (Style.CrossWidth, Style.CrossLength) })
            {
                var bar = Picture(target.LimbCross, "Bar", Shapes.Bar, Style.Cream);
                Place(bar.rectTransform, V(0.5f, 0.5f), V(0.5f, 0.5f), V(0.5f, 0.5f), V(0f, 0f), V(width, height));
                bar.raycastTarget = false;
            }

            target.LimbName = Node("Name", layer);
            Place(target.LimbName, V(0f, 0f), V(0f, 0f), V(0f, 0f), V(Style.PillX, Style.PillY), V(0f, Style.PillHeight));
            target.LimbNamePill = Picture(target.LimbName, "Pill", Shapes.Pill, Style.White).rectTransform;
            Pin(target.LimbNamePill, 0f, 0f, 0f, 0f, Style.PillHeight, Style.PillHeight);
            target.LimbNameText = ui.Label(target.LimbNamePill, "Label", "", Style.PillTextSize, Style.Text, TextAnchor.MiddleCenter);
            Fill(target.LimbNameText.rectTransform);

            var readout = Node("Readout", layer);
            Pin(readout, 0f, 0f, Style.Margin, Style.Margin, LegendWidth, Style.HintHeight);
            Flow(readout.gameObject, Style.ReadoutGap, TextAnchor.MiddleLeft);
            target.LimbReadoutName = ui.Label(readout, "Limb", "", Style.HintSize, Style.Text, TextAnchor.MiddleLeft);
            target.LimbReadoutDetail = ui.Label(readout, "Pin", "", Style.ValueSize, Style.Dim, TextAnchor.MiddleLeft);
            foreach (var label in new[] { target.LimbReadoutName, target.LimbReadoutDetail })
            {
                label.rectTransform.sizeDelta = V(0f, Style.HintHeight);
                DropShadow(label, Style.TextShadow);
            }

            // One legend set for moving and one for turning, each for the controller and the keyboard.
            foreach (bool turning in new[] { false, true })
            {
                var pad = Node(turning ? "PadTurn" : "Pad", layer);
                Fill(pad);
                var (padTop, padBottom) = LegendRows(pad);
                if (turning)
                {
                    ui.GlyphHint(padTop, PadButtons.L3, "Bend and turn");
                    ui.GlyphHint(padTop, PadButtons.LB, "Twist left");
                    ui.GlyphHint(padTop, PadButtons.RB, "Twist right");
                    ui.GlyphHint(padTop, PadButtons.L3, "Click to move");
                }
                else
                {
                    ui.GlyphHint(padTop, PadButtons.L3, "Move");
                    ui.GlyphHint(padTop, PadButtons.LT, "Away");
                    ui.GlyphHint(padTop, PadButtons.RT, "Closer");
                    ui.GlyphHint(padTop, PadButtons.LB, "Swing in");
                    ui.GlyphHint(padTop, PadButtons.RB, "Swing out");
                    ui.GlyphHint(padTop, PadButtons.L3, "Click to turn");
                }
                ui.GlyphHint(padTop, PadButtons.R3, "Crosshair, click to center");
                ui.GlyphHint(padTop, PadButtons.DpadUp | PadButtons.DpadDown, "Hand or foot");
                ui.GlyphHint(padTop, PadButtons.DpadLeft | PadButtons.DpadRight, "Other side");
                ui.GlyphHint(padBottom, PadButtons.X, "Place at the crosshair");
                ui.GlyphHint(padBottom, PadButtons.Y, "Let go");
                ui.PadHint(padBottom, PadA, "Done");
                ui.PadHint(padBottom, PadB, "Cancel");
                var keys = Node(turning ? "KeysTurn" : "Keys", layer);
                Fill(keys);
                var (keysTop, keysBottom) = LegendRows(keys);
                if (turning)
                {
                    ui.KeysHint(keysTop, BoundKeys(CamAction.Forward, CamAction.Left, CamAction.Back, CamAction.Right), "Bend and turn");
                    ui.KeysHint(keysTop, BoundKeys(CamAction.RollLeft, CamAction.RollRight), "Twist");
                    ui.KeyHint(keysTop, KeyCode.T, "Move");
                }
                else
                {
                    ui.KeysHint(keysTop, BoundKeys(CamAction.Forward, CamAction.Left, CamAction.Back, CamAction.Right), "Move");
                    ui.KeyHint(keysTop, Controls.Binding(CamAction.Down).Key, "Away");
                    ui.KeyHint(keysTop, Controls.Binding(CamAction.Up).Key, "Closer");
                    ui.KeysHint(keysTop, BoundKeys(CamAction.RollLeft, CamAction.RollRight), "Swing");
                    ui.KeyHint(keysTop, KeyCode.T, "Turn");
                }
                ui.KeysHint(keysTop, new[] { "Mouse" }, "Crosshair");
                ui.KeysHint(keysTop, new[] { KeyName(KeyCode.UpArrow), KeyName(KeyCode.DownArrow) }, "Hand or foot");
                ui.KeyHint(keysBottom, KeyCode.F, "Place");
                ui.KeysHint(keysBottom, new[] { "Right click" }, "Place here");
                ui.KeyHint(keysBottom, KeyCode.Backspace, "Let go");
                ui.KeyHint(keysBottom, KeyCode.Return, "Done");
                ui.KeyHint(keysBottom, KeyCode.Escape, "Cancel");
                if (turning)
                {
                    target.LimbsPadTurn = pad.gameObject;
                    target.LimbsKeysTurn = keys.gameObject;
                }
                else
                {
                    target.LimbsPad = pad.gameObject;
                    target.LimbsKeys = keys.gameObject;
                }
            }
        }

        // Move character: one marker at the hips, the position at the bottom left, and legends for the sticks and keys that
        // move the character in place of the free camera's.
        private static void BuildPlace(Builder ui, Live target, Transform root)
        {
            var layer = Node("Place", root);
            Fill(layer);
            target.PlaceLayer = new Fader(layer, V(0f, 0f), Style.HudFade);
            float size = Style.JointDotSelected;
            target.PlaceMarker = Node("Hips", layer);
            Place(target.PlaceMarker, V(0f, 0f), V(0f, 0f), V(0.5f, 0.5f), V(0f, 0f), V(size + Style.JointRing, size + Style.JointRing));
            Fill(Picture(target.PlaceMarker, "Ring", Shapes.Disc, Style.MarkerRing).rectTransform);
            Pin(Picture(target.PlaceMarker, "Dot", Shapes.Disc, Style.Cream).rectTransform, 0.5f, 0.5f, 0f, 0f, size, size);

            var readout = Node("Readout", layer);
            Pin(readout, 0f, 0f, Style.Margin, Style.Margin, LegendWidth, Style.HintHeight);
            Flow(readout.gameObject, Style.ReadoutGap, TextAnchor.MiddleLeft);
            var name = ui.Label(readout, "Name", "Position", Style.HintSize, Style.Text, TextAnchor.MiddleLeft);
            target.PlaceNumbers = ui.Label(readout, "Numbers", "", Style.ValueSize, Style.Dim, TextAnchor.MiddleLeft);
            foreach (var label in new[] { name, target.PlaceNumbers })
            {
                label.rectTransform.sizeDelta = V(0f, Style.HintHeight);
                DropShadow(label, Style.TextShadow);
            }

            var pad = Node("Pad", layer);
            Fill(pad);
            var (padTop, padBottom) = LegendRows(pad);
            ui.GlyphHint(padTop, PadButtons.L3, "Move");
            ui.GlyphHint(padTop, PadButtons.LT, "Lower");
            ui.GlyphHint(padTop, PadButtons.RT, "Raise");
            ui.GlyphHint(padTop, PadButtons.LB, "Turn left");
            ui.GlyphHint(padTop, PadButtons.RB, "Turn right");
            ui.PadHint(padBottom, PadA, "Done");
            ui.PadHint(padBottom, PadB, "Cancel");
            var keys = Node("Keys", layer);
            Fill(keys);
            var (keysTop, keysBottom) = LegendRows(keys);
            ui.KeysHint(keysTop, BoundKeys(CamAction.Forward, CamAction.Left, CamAction.Back, CamAction.Right), "Move");
            ui.KeyHint(keysTop, Controls.Binding(CamAction.Down).Key, "Lower");
            ui.KeyHint(keysTop, Controls.Binding(CamAction.Up).Key, "Raise");
            ui.KeysHint(keysTop, BoundKeys(CamAction.RollLeft, CamAction.RollRight), "Turn");
            ui.KeyHint(keysBottom, KeyCode.Return, "Done");
            ui.KeyHint(keysBottom, KeyCode.Escape, "Cancel");
            target.PlacePad = pad.gameObject;
            target.PlaceKeys = keys.gameObject;
        }

        // Where the HUD's legends go: one row at the top right and one at the bottom right.
        private static (RectTransform Top, RectTransform Bottom) LegendRows(Transform parent)
        {
            var top = HintRow(parent, "Top", TextAnchor.MiddleRight);
            Pin(top, 1f, 1f, -Style.Margin, -Style.TopLegendY, LegendWidth, Style.HintHeight);
            var bottom = HintRow(parent, "Bottom", TextAnchor.MiddleRight);
            Pin(bottom, 1f, 0f, -Style.Margin, Style.Margin, LegendWidth, Style.HintHeight);
            return (top, bottom);
        }

        private static string[] BoundKeys(params CamAction[] actions) => actions.Select(action => KeyName(Controls.Binding(action).Key)).ToArray();

        // "35 MM | F 2.8" on the bottom legends' line; the aperture and its divider show while the depth of field is on.
        private static void BuildLens(Builder ui, Live target, Transform hud)
        {
            var lens = Node("Lens", hud);
            Pin(lens, 0f, 0f, Style.Margin, Style.Margin, Style.LensWidth, Style.HintHeight);
            Flow(lens.gameObject, Style.LensGap, TextAnchor.MiddleLeft);
            target.Lens = lens.gameObject;
            target.LensFocal = LensValue(ui, lens, null, "MM");
            var bar = Picture(lens, "Divider", null, Style.LensBar);
            bar.rectTransform.sizeDelta = V(1f, Style.LensBarHeight);
            var element = bar.gameObject.AddComponent<LayoutElement>();
            element.preferredWidth = 1f;
            target.LensDivider = bar.gameObject;
            target.LensAperture = LensValue(ui, lens, "F", null);
        }

        // A number with a small unit before or after it, sitting low as a camera's screen sets it.
        private static Text LensValue(Builder ui, Transform parent, string before, string after)
        {
            var group = Node("Value", parent);
            group.sizeDelta = V(0f, Style.HintHeight);
            Flow(group.gameObject, Style.LensUnitGap, TextAnchor.MiddleLeft);
            if (before != null)
                LensUnit(ui, group, before);
            var number = ui.Label(group, "Number", "", Style.LensNumberSize, Style.Text, TextAnchor.MiddleLeft);
            number.rectTransform.sizeDelta = V(0f, Style.HintHeight);
            DropShadow(number, Style.TextShadow);
            if (after != null)
                LensUnit(ui, group, after);
            return number;
        }

        private static void LensUnit(Builder ui, Transform group, string text)
        {
            var unit = ui.Label(group, "Unit", text, Style.LensUnitSize, Style.Dim, TextAnchor.LowerLeft);
            unit.rectTransform.sizeDelta = V(0f, Style.HintHeight - Style.LensUnitDrop);
            DropShadow(unit, Style.TextShadow);
        }

        private static void BuildHud(Builder ui, Live target, Transform root)
        {
            var hud = Node("Hud", root);
            Fill(hud);
            target.Hud = new Fader(hud, V(0f, 0f), Style.HudFade);
            var bottom = HintRow(hud, "Bottom", TextAnchor.MiddleRight);
            Pin(bottom, 1f, 0f, -Style.Margin, Style.Margin, LegendWidth, Style.HintHeight);
            target.HudBottom = bottom.gameObject;
            var top = HintRow(hud, "Top", TextAnchor.MiddleRight);
            Pin(top, 1f, 1f, -Style.Margin, -Style.TopLegendY, LegendWidth, Style.HintHeight);
            target.Legends = UiModel.BottomHints.Select(hint => BuildLegend(ui, bottom, hint))
                .Concat(UiModel.TopHints.Select(hint => BuildLegend(ui, top, hint)))
                .ToArray();

            BuildLens(ui, target, hud);

            var fov = Node("Fov", hud);
            Pin(fov, 0f, 0.5f, Style.FovX, 0f, Style.FovWidth, Style.FovHeight);
            // The track's image carries a one unit ring outside the track.
            var track = Picture(fov, "Track", Shapes.FovTrack, Style.White).rectTransform;
            Place(track, V(0.5f, 0f), V(0.5f, 1f), V(0.5f, 0.5f), V(0f, 0f), V(5f, 2f - 2f * Style.FovInset));
            var plus = Picture(fov, "Plus", Shapes.Plus, Style.Text);
            Place(plus.rectTransform, V(0.5f, 1f), V(0.5f, 1f), V(0.5f, 0.5f), V(0f, -Style.FovEndY), V(Shapes.Plus.Width, Shapes.Plus.Height));
            DropShadow(plus, Style.FovEndShadow);
            var minus = Picture(fov, "Minus", Shapes.Minus, Style.Text);
            Place(minus.rectTransform, V(0.5f, 0f), V(0.5f, 0f), V(0.5f, 0.5f), V(0f, Style.FovEndY), V(Shapes.Minus.Width, Shapes.Minus.Height));
            DropShadow(minus, Style.FovEndShadow);
            target.FovHandle = Picture(fov, "Handle", Shapes.Handle, Style.White).rectTransform;
            Place(target.FovHandle, V(0.5f, 1f), V(0.5f, 1f), V(0.5f, 0.5f), V(0f, -Style.FovInset), V(Shapes.Handle.Width, Shapes.Handle.Height));
        }

        // Across the top, like the mockup's: the path and its time, a rail with a tick per node, and the Stop hint. A
        // recording and a replay playing on its own use it too, each with its own Stop hint.
        private static void BuildPlayBar(Builder ui, Live target, Transform root)
        {
            var bar = Node("PlayBar", root);
            Place(bar, V(0f, 1f), V(1f, 1f), V(0.5f, 1f), V(0f, -Style.PlayBarY), V(-2f * Style.Margin, Style.HintHeight));
            Flow(bar.gameObject, Style.PlayBarGap, TextAnchor.MiddleLeft);
            target.PlayBar = new Fader(bar, V(0f, 0f), Style.HudFade);
            target.PlayMeta = ui.Label(bar, "Meta", "", Style.HintSize, Style.Text, TextAnchor.MiddleLeft);
            target.PlayMeta.rectTransform.sizeDelta = V(0f, Style.HintHeight);
            DropShadow(target.PlayMeta, Style.TextShadow);
            target.PlayMetaWidth = target.PlayMeta.gameObject.AddComponent<LayoutElement>();
            // The rail's image carries a one unit ring outside the track, like the field of view track's.
            target.PlayRail = Picture(bar, "Rail", Shapes.FovTrack, Style.White).rectTransform;
            target.PlayRail.sizeDelta = V(0f, Style.RailHeight + 2f);
            target.PlayRail.gameObject.AddComponent<LayoutElement>().flexibleWidth = 1f;
            target.PlayFillImage = Picture(target.PlayRail, "Fill", Shapes.Bar, Style.Cream);
            target.PlayFill = target.PlayFillImage.rectTransform;
            Place(target.PlayFill, V(0f, 0.5f), V(0f, 0.5f), V(0f, 0.5f), V(0f, 0f), V(0f, Style.RailHeight));
            // Esc stops playing a path or a replay, and the free camera's toggle stops a recording.
            target.PlayStops = new[] { CamAction.PlayPath, CamAction.ToggleFreecam, CamAction.PlayReplay }
                .Select(action => (action, action == CamAction.ToggleFreecam ? BuildLegend(ui, bar, new Hint(action, "Stop"))
                    : new Legend(ui.PadHint(bar, Controls.Binding(action).Pad, "Stop"), Controls.Binding(action).Pad != default,
                        ui.KeyHint(bar, KeyCode.Escape, "Stop"), true)))
                .ToArray();
        }

        // Edit replay's timeline along the bottom, as in the mockup: the replay's line and the path's, a rail with the
        // playhead, a gold node where the path reaches each node and a blue tick at each party switch, and the controls.
        private static void BuildTimeline(Builder ui, Live target, Transform root)
        {
            var timeline = Node("Timeline", root);
            Place(timeline, V(0f, 0f), V(1f, 0f), V(0.5f, 0f), V(0f, Style.Margin), V(-2f * Style.Margin, Style.TimelineHeight));
            target.Timeline = new Fader(timeline, V(0f, 0f), Style.HudFade);
            target.TimelineMeta = ui.Label(timeline, "Meta", "", Style.HintSize, Style.Text, TextAnchor.MiddleLeft);
            Place(target.TimelineMeta.rectTransform, V(0f, 0f), V(0.5f, 0f), V(0f, 0f), V(0f, Style.TimelineHeadY), V(0f, Style.HintHeight));
            target.TimelineMode = ui.Label(timeline, "Mode", "", Style.HintSize, Style.Dim, TextAnchor.MiddleRight);
            Place(target.TimelineMode.rectTransform, V(0.5f, 0f), V(1f, 0f), V(1f, 0f), V(0f, Style.TimelineHeadY), V(0f, Style.HintHeight));
            foreach (var label in new[] { target.TimelineMeta, target.TimelineMode })
                DropShadow(label, Style.TextShadow);

            // The rail's image carries a one unit ring outside the track, like the play bar's.
            var rail = Picture(timeline, "Rail", Shapes.FovTrack, Style.White).rectTransform;
            Place(rail, V(0f, 0f), V(1f, 0f), V(0.5f, 0f), V(0f, Style.TimelineRailY - 1f), V(0f, Style.TimelineRail + 2f));
            target.TimelineRail = rail;
            target.TimelineHit = Node("Hit", rail);
            Place(target.TimelineHit, V(0f, 0.5f), V(1f, 0.5f), V(0.5f, 0.5f), V(0f, 0f), V(Style.TimelineNodeSize, Style.TimelineHitHeight));
            target.TimelineFill = Picture(rail, "Fill", Shapes.Bar, Style.TimelineFill).rectTransform;
            Place(target.TimelineFill, V(0f, 0.5f), V(0f, 0.5f), V(0f, 0.5f), V(0f, 0f), V(0f, Style.TimelineRail));
            target.TimelineSwitches = Node("Switches", rail);
            Fill(target.TimelineSwitches);
            var playhead = Picture(rail, "Playhead", Shapes.Bar, Style.Text);
            target.TimelinePlayhead = playhead.rectTransform;
            Place(target.TimelinePlayhead, V(0f, 0.5f), V(0f, 0.5f), V(0.5f, 0.5f), V(0f, 0f), V(Style.PlayheadWidth, Style.PlayheadHeight));
            DropShadow(playhead, Style.TextShadow);
            target.TimelineGlow = Picture(rail, "Glow", Shapes.TimelineGlow, Style.TimelineNode).rectTransform;
            target.TimelineNodes = Node("Nodes", rail);
            Fill(target.TimelineNodes);

            var pad = HintRow(timeline, "Pad", TextAnchor.MiddleLeft);
            Pin(pad, 0f, 0f, 0f, 0f, LegendWidth, Style.HintHeight);
            ui.GlyphHint(pad, PadButtons.DpadLeft | PadButtons.DpadRight, "Frame (hold to scrub)");
            ui.PadHint(pad, new PadBinding(PadButtons.Back | PadButtons.DpadLeft | PadButtons.DpadRight, PadAxis.None), "Previous / next node");
            var padPlay = ui.GlyphHint(pad, PadButtons.X, "Play");
            var padPlace = ui.GlyphHint(pad, PadButtons.Y, "Place node");
            ui.PadHint(pad, new PadBinding(PadButtons.Back | PadButtons.Y, PadAxis.None), "Delete node");
            ui.GlyphHint(pad, PadButtons.A, "Look through path");
            ui.GlyphHint(pad, PadButtons.B, "Done");
            var keys = HintRow(timeline, "Keys", TextAnchor.MiddleLeft);
            Pin(keys, 0f, 0f, 0f, 0f, LegendWidth, Style.HintHeight);
            ui.KeysHint(keys, new[] { KeyName(KeyCode.LeftArrow), KeyName(KeyCode.RightArrow) }, "Frame (hold to scrub)");
            ui.KeysHint(keys, new[] { "Shift", "+", KeyName(KeyCode.LeftArrow), KeyName(KeyCode.RightArrow) }, "Previous / next node");
            var keysPlay = ui.KeyHint(keys, KeyCode.Return, "Play");
            var keysPlace = ui.KeyHint(keys, KeyCode.N, "Place node");
            ui.KeyHint(keys, KeyCode.Backspace, "Delete node");
            ui.KeyHint(keys, KeyCode.V, "Look through path");
            ui.KeyHint(keys, KeyCode.Escape, "Done");
            target.TimelinePad = pad.gameObject;
            target.TimelineKeys = keys.gameObject;
            target.TimelinePlay = new[] { padPlay.Label, keysPlay.Label };
            target.TimelinePlace = new[] { padPlace.Label, keysPlace.Label };
        }

        private static Legend BuildLegend(Builder ui, Transform row, Hint hint)
        {
            var (key, pad) = Controls.Binding(hint.Action);
            return new Legend(ui.PadHint(row, pad, hint.Label), pad != default, ui.KeyHint(row, key, hint.Label), key != KeyCode.None, hint.Shown);
        }

        private static void BuildPanel(Builder ui, Live target, Transform root, Tab[] model)
        {
            var panel = Node("Panel", root);
            Place(panel, V(0f, 0f), V(0f, 1f), V(0f, 0.5f), V(0f, 0f), V(Style.PanelWidth, 0f));
            target.Panel = new Fader(panel, V(-Style.PanelSlide, 0f), Style.PanelFade);
            target.PanelArea = panel;
            var shadow = Picture(panel, "Shadow", Shapes.PanelShadow, Style.White);
            Place(shadow.rectTransform, V(1f, 0f), V(1f, 1f), V(0f, 0.5f), V(0f, 0f), V(Style.PanelShadowWidth, 0f));
            var edge = Picture(panel, "Edge", null, Style.PanelEdge);
            Place(edge.rectTransform, V(1f, 0f), V(1f, 1f), V(0f, 0.5f), V(0f, 0f), V(1f, 0f));
            Fill(Picture(panel, "Fill", Shapes.PanelFill, Style.White).rectTransform);

            var bar = Picture(panel, "Tabs", null, Style.TabBar).rectTransform;
            Place(bar, V(0f, 1f), V(1f, 1f), V(0.5f, 1f), V(0f, 0f), V(0f, Style.TabBarHeight));
            var line = Picture(bar, "Line", null, Style.PanelEdge).rectTransform;
            Place(line, V(0f, 0f), V(1f, 0f), V(0.5f, 0f), V(0f, 0f), V(0f, 1f));
            var lb = ui.Glyph(bar, PadButtons.LB);
            Pin(lb, 0f, 0.5f, Style.TabBarPadding, 0f, Shapes.Bumper.Width, Shapes.Bumper.Height);
            var rb = ui.Glyph(bar, PadButtons.RB);
            Pin(rb, 1f, 0.5f, -Style.TabBarPadding, 0f, Shapes.Bumper.Width, Shapes.Bumper.Height);
            target.TabKeys = new[] { lb.gameObject, rb.gameObject };
            target.Back = Picture(bar, "Back", Shapes.Back, Style.White).rectTransform;
            Pin(target.Back, 0f, 0.5f, Style.TabBarPadding, 0f, Style.BackSize, Style.BackSize);
            // The tabs are a viewport like the list: more tabs than fit between the glyphs scroll sideways, clipped to it.
            target.TabClip = Node("Clip", bar);
            Fill(target.TabClip);
            target.TabClip.gameObject.AddComponent<RectMask2D>();
            target.Strip = Node("Strip", target.TabClip);
            Place(target.Strip, V(0f, 0f), V(0f, 1f), V(0f, 0.5f), V(0f, 0f), V(Style.StripWidth, 0f));
            Flow(target.Strip.gameObject, Style.TabGap, TextAnchor.MiddleLeft);

            // The list is a viewport: a tab taller than the panel scrolls inside it, clipped to it.
            target.List = Node("List", panel);
            Place(target.List, V(0f, 0f), V(1f, 1f), V(0.5f, 0.5f), V(0f, (Style.FooterHeight - Style.TabBarHeight) / 2f),
                V(0f, -Style.FooterHeight - Style.TabBarHeight));
            target.List.gameObject.AddComponent<RectMask2D>();
            var rows = Node("Rows", target.List);
            TopLeft(rows, 0f, Style.ListPadding, Style.PanelWidth, 0f);
            target.Rows = rows.gameObject.AddComponent<CanvasGroup>();
            target.Tabs = model.Select(tabModel =>
            {
                var view = ui.Tab(target.Strip, tabModel.Name);
                var tabRows = Node(tabModel.Name, rows);
                TopLeft(tabRows, 0f, 0f, Style.PanelWidth, 0f);
                view.Rows = tabRows.gameObject;
                view.RowsRect = tabRows;
                float y = 0f;
                foreach (var row in tabModel.Rows)
                {
                    RowView built = row switch
                    {
                        Section section => ui.Section(tabRows, section, y),
                        FoldRow fold => ui.Fold(tabRows, fold, y),
                        SliderRow slider => ui.Slider(tabRows, slider, y),
                        ToggleRow toggle => ui.Toggle(tabRows, toggle, y),
                        ChoiceRow choice => ui.Choice(tabRows, choice, y),
                        StepperRow stepper => ui.Stepper(tabRows, stepper, y),
                        ActionRow action => ui.Action(tabRows, action, y),
                        ResolutionRow resolution => ui.Resolution(tabRows, resolution, y),
                        TextRow text => ui.TextField(tabRows, text, y),
                        BindingRow binding => ui.Binding(tabRows, binding, y),
                        InfoRow info => ui.Info(tabRows, info, y),
                        _ => throw new InvalidOperationException($"No widget for {row.GetType().Name}."),
                    };
                    built.Top = y;
                    built.Height = built.Rect.sizeDelta.y;
                    y += built.Height;
                    view.RowViews.Add(built);
                }
                view.Height = y;
                return view;
            }).ToArray();
            target.Thumb = Picture(target.List, "Thumb", Shapes.Bar, Style.Thumb).rectTransform;
            target.Thumb.gameObject.SetActive(false);

            var footer = HintRow(panel, "Footer", TextAnchor.MiddleCenter);
            Place(footer, V(0f, 0f), V(1f, 0f), V(0.5f, 0f), V(0f, Style.FooterBottom), V(0f, Style.HintHeight));
            target.Footer = footer.gameObject;
            target.Change = ui.PadHint(footer, PadA, "On");
            target.Steps = ui.GlyphHint(footer, PadButtons.DpadLeft | PadButtons.DpadRight, "Change");
            target.Edit = ui.PadHint(footer, PadY, "Edit");
            target.Return = ui.PadHint(footer, PadB, "Return");
            ui.Credit(panel, MelonLoader.Melon<CameraTools>.Instance.Info.Version);
        }

        private static void BuildToast(Builder ui, Live target, Transform root)
        {
            var toastRow = Node("Toast", root);
            Place(toastRow, V(0f, 1f), V(1f, 1f), V(0.5f, 1f), V(0f, -Style.ToastY), V(0f, Style.ToastHeight));
            Flow(toastRow.gameObject, 0f, TextAnchor.MiddleCenter);
            target.Toast = new Fader(toastRow, V(0f, 8f), Style.ToastFade);
            target.ToastRow = toastRow;
            var pill = Picture(toastRow, "Pill", Shapes.Toast, Style.White);
            pill.rectTransform.sizeDelta = V(0f, Style.ToastHeight);
            target.ToastPill = pill.rectTransform;
            var group = Flow(pill.gameObject, 0f, TextAnchor.MiddleCenter);
            group.padding.left = Style.ToastPadding;
            group.padding.right = Style.ToastPadding;
            // The lines and the bar sit in a column RenderToast sizes, since a horizontal flow cannot stack them.
            var column = Node("Column", pill.rectTransform);
            column.sizeDelta = V(0f, Style.ToastHeight);
            target.ToastColumn = column;
            target.ToastWidth = column.gameObject.AddComponent<LayoutElement>();
            target.ToastLabel = ui.Label(column, "Label", "", Style.ToastSize, Style.Text, TextAnchor.MiddleCenter);
            target.ToastDetail = ui.Label(column, "Detail", "", Style.ToastDetailSize, Style.Dim, TextAnchor.MiddleCenter);
            var track = Picture(column, "Track", Shapes.Bar, Style.Track);
            target.ToastTrack = track.rectTransform;
            target.ToastFill = Picture(track.rectTransform, "Fill", Shapes.Bar, Style.Cream).rectTransform;
        }

        // Stacks the toast's lines and bar, and sizes its pill and row to them.
        private static void LayOutToast(Live target, string detail, float? progress)
        {
            bool two = !string.IsNullOrEmpty(detail);
            float height = progress != null ? Style.ToastWithBar : two ? Style.ToastTwoLines : Style.ToastHeight;
            float width = Math.Max(target.ToastLabel.preferredWidth, two ? target.ToastDetail.preferredWidth : 0f);
            if (progress != null)
                width = Math.Max(width, Style.ToastBarMinWidth);
            target.ToastWidth.preferredWidth = width;
            target.ToastColumn.sizeDelta = V(width, height);
            target.ToastPill.sizeDelta = V(target.ToastPill.sizeDelta.x, height);
            target.ToastRow.sizeDelta = V(0f, height);
            Pin(target.ToastLabel.rectTransform, 0.5f, 1f, 0f, two || progress != null ? Style.ToastHeight / 2f - Style.ToastTitleY : -height / 2f + Style.ToastHeight / 2f,
                width, Style.ToastHeight);
            target.ToastDetail.gameObject.SetActive(two);
            Pin(target.ToastDetail.rectTransform, 0.5f, 1f, 0f, Style.ToastHeight / 2f - Style.ToastDetailY, width, Style.ToastHeight);
            target.ToastTrack.gameObject.SetActive(progress != null);
            Pin(target.ToastTrack, 0.5f, 1f, 0f, -Style.ToastBarY, width, Style.ToastBarHeight);
            Pin(target.ToastFill, 0f, 0.5f, 0f, 0f, width * Math.Clamp(progress ?? 0f, 0f, 1f), Style.ToastBarHeight);
        }

        private static void ShowTab(int index, Live target)
        {
            StopEditing();
            StopCapture();
            tab = index;
            target.StripReveal = true;
            dragging = null;
            Relayout(target.Tabs[index]);
            selected = target.Tabs[index].RowViews.FindIndex(view => view.Row is not Section && view.Visible);
            ScrollTo(target, target.Tabs[index], 0f);
        }

        // Stacks the rows that are shown, top to bottom, when which rows are shown has changed.
        private static void Relayout(TabView view)
        {
            bool changed = !view.LaidOut;
            foreach (var row in view.RowViews)
                changed |= row.Row.Visible != row.Visible;
            if (!changed)
                return;
            view.LaidOut = true;
            float y = 0f;
            foreach (var row in view.RowViews)
            {
                row.Visible = row.Row.Visible;
                row.Rect.gameObject.SetActive(row.Visible);
                if (!row.Visible)
                    continue;
                row.Top = y;
                TopLeft(row.Rect, 0f, y, Style.PanelWidth, row.Height);
                y += row.Height;
            }
            view.Height = y;
        }

        private static float ViewHeight(Live target) => target.List.rect.height - 2f * Style.ListPadding;

        private static void ScrollTo(Live target, TabView view, float scroll)
        {
            scroll = Math.Clamp(scroll, 0f, Math.Max(view.Height - ViewHeight(target), 0f));
            if (scroll == view.Scroll)
                return;
            view.Scroll = scroll;
            TopLeft(view.RowsRect, 0f, -scroll, Style.PanelWidth, 0f);
        }

        // The section header right above the selected row comes into view with it.
        private static void Reveal()
        {
            if (selected < 0)
                return;
            var view = live.Tabs[tab];
            var rows = view.RowViews;
            var row = rows[selected];
            float top = selected > 0 && rows[selected - 1].Row is Section ? rows[selected - 1].Top : row.Top;
            float bottom = row.Top + row.Height;
            float height = ViewHeight(live);
            if (top < view.Scroll)
                ScrollTo(live, view, top);
            else if (bottom > view.Scroll + height)
                ScrollTo(live, view, bottom - height);
        }

        private static List<RowView> CurrentRows => live.Tabs[tab].RowViews;

        private static void HandleInput()
        {
            if (!CameraTools.freecamActive)
                return;
            // Edit replay keeps the panel closed; its own keys and buttons are read by ReplayEditor.
            if (View == View.Editing)
            {
                SeekOnTimeline();
                return;
            }
            seeking = false;
            bool padOwned = Controls.Owner == InputOwner.CameraTools;
            if (Controls.Pressed(CamAction.ToggleGUI)
                || panelOpen && padOwned && capture == null && Controls.Binding(CamAction.ToggleGUI).Pad.Pressed(Gamepad.Current, Gamepad.Previous))
            {
                // Opening the panel brings back a hidden UI.
                if (CameraTools.uiHidden)
                    CameraTools.SetUiHidden(false);
                if (!panelOpen)
                    BuildSettingRows();
                SetPanel(!panelOpen);
                return;
            }
            if (panelOpen && CameraTools.uiHidden)
                SetPanel(false);
            if (editing != null)
                Type();
            if (capture != null)
                ReadCapture();
            if (panelOpen && padOwned && capture == null)
                Navigate();
            if (panelOpen && !Freecam.Focused)
                HandleMouse();
        }

        // The game's option lists may not be readable yet when its font first loads, so the UI is built again once they are.
        private static void BuildSettingRows()
        {
            if (!live.MissingSettings || !Graphics.HasSettings)
                return;
            Rebuild();
            CameraTools.LogOnce("UI: rebuilt the CameraTools UI now that the game's settings can be read.");
        }

        private static void Rebuild()
        {
            var font = live.Font;
            live.Root.SetActive(false);
            Object.Destroy(live.Root);
            live = Build(font);
        }

        private static void SetPanel(bool open)
        {
            StopEditing();
            StopCapture();
            panelOpen = open;
            dragging = null;
            Freecam.Focused = !open;
        }

        public static void ClosePanel()
        {
            if (panelOpen)
                SetPanel(false);
        }

        // On the tab and row it was closed on.
        public static void OpenPanel()
        {
            if (panelOpen)
                return;
            SetPanel(true);
            openedOn = Time.frameCount;
        }

        // The panel reads the pad with fixed buttons, so rebinding camera actions cannot strand it.
        private static void Navigate()
        {
            if (Time.frameCount == openedOn)
                return;
            var now = Gamepad.Current;
            var before = Gamepad.Previous;
            if (editing != null)
            {
                if (PadA.Pressed(now, before))
                    Commit();
                else if (PadB.Pressed(now, before))
                    StopEditing();
                return;
            }
            if (PadB.Pressed(now, before))
            {
                SetPanel(false);
                return;
            }
            int tabs = live.Tabs.Length;
            if (PadLB.Pressed(now, before))
                ShowTab((tab + tabs - 1) % tabs, live);
            if (PadRB.Pressed(now, before))
                ShowTab((tab + 1) % tabs, live);

            int move = down.Fire(Taps(DpadDown, now), DpadDown.Held(now) || StickDown.Held(now))
                - up.Fire(Taps(DpadUp, now), DpadUp.Held(now) || StickUp.Held(now));
            if (move != 0)
            {
                for (int step = 0; step < Math.Abs(move); step++)
                    selected = NextRow(Math.Sign(move));
                Reveal();
            }
            int page = pageUp.Fire(0, Controls.PanelHeld(CamAction.PageUp)) > 0 ? -1 : pageDown.Fire(0, Controls.PanelHeld(CamAction.PageDown)) > 0 ? 1 : 0;
            if (page != 0)
                Page(page);

            int steps = right.Fire(Taps(DpadRight, now), DpadRight.Held(now)) - left.Fire(Taps(DpadLeft, now), DpadLeft.Held(now));
            // Choices and slots change once per press: each game setting change is saved, and each slot change is written
            // to MelonPreferences.cfg.
            int presses = Taps(DpadRight, now) - Taps(DpadLeft, now);
            bool pressRight = DpadRight.Pressed(now, before);
            bool pressLeft = DpadLeft.Pressed(now, before);
            bool pressA = PadA.Pressed(now, before);
            if (selected < 0)
                return;
            var view = CurrentRows[selected];
            if (!view.Row.Usable)
                return;
            switch (view.Row)
            {
                case FoldRow fold when pressA:
                    fold.Toggle();
                    break;
                case ToggleRow toggle when pressA || pressLeft || pressRight:
                    toggle.Set(!toggle.Get());
                    break;
                case SliderRow slider when steps != 0:
                    Step(slider, steps);
                    break;
                case ChoiceRow choice when presses != 0:
                    Choose(choice, presses);
                    break;
                case StepperRow stepper when presses != 0:
                    Browse(stepper, presses);
                    break;
                case ActionRow when pressA:
                    Run((ActionView)view);
                    break;
                case ResolutionRow slot when pressA:
                    Graphics.ApplySlot(slot.Slot);
                    break;
                case ResolutionRow slot when pressLeft != pressRight:
                    Graphics.CycleSlot(slot.Slot, pressRight ? 1 : -1);
                    break;
                case ResolutionRow when PadY.Pressed(now, before):
                    StartEditing((ResolutionView)view);
                    break;
                case TextRow when pressA || PadY.Pressed(now, before):
                    StartEditing((TextView)view);
                    break;
                case BindingRow when pressA:
                    StartCapture((BindingView)view, InputDevice.Pad);
                    break;
            }
        }

        public static void RestoreKeybinds()
        {
            Controls.RestoreDefaults();
            hintsStale = true;
            Toast("Keybinds restored to defaults");
        }

        private static void StartCapture(BindingView view, InputDevice device)
        {
            StopEditing();
            StopCapture();
            capture = new Capture { View = view, Device = device };
            view.Waiting = device;
            if (device == InputDevice.Keyboard)
                Controls.TextCapture = true;
            else
                Controls.PadCapture = true;
            Toast(device == InputDevice.Keyboard ? "Press a key · Esc cancels · Backspace clears" : "Press the buttons · wait 5 s to cancel");
        }

        private static void StopCapture()
        {
            if (capture == null)
                return;
            capture.View.Waiting = null;
            Controls.TextCapture = false;
            Controls.PadCapture = false;
            capture = null;
        }

        // A key binds at once. Buttons bind when the last is let go, as the chord of all that were held, so Back+X works;
        // a lone trigger binds as its axis, for actions that read how far it is pulled. The button that started the rebind
        // is let go first.
        private static void ReadCapture()
        {
            if (Input.GetKeyDown(KeyCode.Escape))
            {
                StopCapture();
                ClearToast();
                return;
            }
            if (capture.Device == InputDevice.Keyboard)
            {
                if (Input.GetKeyDown(KeyCode.Backspace))
                    Bind(KeyCode.None, default);
                else if (Input.GetKeyDown(KeyCode.Return) && ControlsModel.Holds(((BindingRow)capture.View.Row).Action, KeyCode.Return))
                    Bind(KeyCode.Return, default);
                else if (Input.GetKeyDown(KeyCode.Return))
                    Toast("Enter is kept for Done, Play and the screenshot");
                else if (BindableKeys.FirstOrDefault(Input.GetKeyDown) is var key and not KeyCode.None)
                    Bind(key, default);
                return;
            }
            var state = Gamepad.Current;
            var stick = Stick(state);
            bool idle = state.Buttons == PadButtons.None && stick == PadAxis.None;
            if (!capture.Armed)
            {
                capture.Armed = idle;
                capture.Since = Time.unscaledTime;
                return;
            }
            if (capture.Peak == PadButtons.None && capture.Stick == PadAxis.None && idle)
            {
                if (Time.unscaledTime - capture.Since > CaptureTimeout)
                {
                    StopCapture();
                    Toast("Rebinding cancelled");
                }
                return;
            }
            capture.Peak |= state.Buttons;
            if (capture.Peak == PadButtons.None && stick != PadAxis.None)
                capture.Stick = stick;
            if (!idle)
                return;
            var peak = capture.Peak;
            Bind(KeyCode.None, peak switch
            {
                PadButtons.LT => new PadBinding(PadButtons.None, PadAxis.LT),
                PadButtons.RT => new PadBinding(PadButtons.None, PadAxis.RT),
                PadButtons.None => new PadBinding(PadButtons.None, capture.Stick),
                _ => new PadBinding(peak, PadAxis.None),
            });
        }

        // The left stick pushed past halfway, along its stronger direction. The right stick always aims the camera.
        private static PadAxis Stick(PadState state)
        {
            float x = state.LeftX, y = state.LeftY;
            if (Math.Max(Math.Abs(x), Math.Abs(y)) < 0.5f)
                return PadAxis.None;
            return Math.Abs(x) > Math.Abs(y) ? (x > 0f ? PadAxis.LeftStickRight : PadAxis.LeftStickLeft)
                : y > 0f ? PadAxis.LeftStickUp : PadAxis.LeftStickDown;
        }

        private static void Bind(KeyCode key, PadBinding pad)
        {
            var device = capture.Device;
            var action = ((BindingRow)capture.View.Row).Action;
            StopCapture();
            var result = device == InputDevice.Keyboard ? Controls.SetKey(action, key) : Controls.SetPad(action, pad);
            if (!result.Done)
            {
                Toast(device == InputDevice.Keyboard ? "The free camera's toggle needs a key" : "The free camera's toggle needs a controller binding");
                return;
            }
            hintsStale = true;
            if (result.Swapped is not { } other)
            {
                ClearToast();
                return;
            }
            var (otherKey, otherPad) = Controls.Binding(other);
            string now = device == InputDevice.Keyboard ? (otherKey == KeyCode.None ? "unbound" : KeyName(otherKey))
                : otherPad == default ? "unbound" : otherPad.ToString();
            string moved = device == InputDevice.Keyboard ? KeyName(key) : pad.ToString();
            Toast($"{moved} moved from {UiModel.ActionLabel(other)}, which is now {now}");
        }

        private static int NextRow(int direction)
        {
            var rows = CurrentRows;
            for (int index = selected + direction; index >= 0 && index < rows.Count; index += direction)
                if (rows[index].Row is not Section && rows[index].Visible)
                    return index;
            return selected;
        }

        // The list scrolls a whole view in direction, and the selection goes to the first row wholly in view, its section header
        // shown above it. At either end the selection goes to the first or the last row instead.
        private static void Page(int direction)
        {
            var view = live.Tabs[tab];
            var rows = view.RowViews;
            float before = view.Scroll;
            ScrollTo(live, view, before + direction * ViewHeight(live));
            int target = -1;
            if (view.Scroll != before)
                target = rows.FindIndex(row => row.Row is not Section && row.Visible && row.Top >= view.Scroll);
            // A short scroll at the end would put the selection back the other way.
            if (target < 0 || (target - selected) * direction <= 0)
                target = direction > 0 ? rows.FindLastIndex(row => row.Row is not Section && row.Visible)
                    : rows.FindIndex(row => row.Row is not Section && row.Visible);
            if (target < 0)
                return;
            selected = target;
            Reveal();
        }

        // A selected row that was just hidden hands the selection to the nearest shown row, the one above first.
        private static void KeepSelectionShown()
        {
            if (selected < 0 || CurrentRows[selected].Visible)
                return;
            int above = NextRow(-1), below = NextRow(1);
            selected = above != selected ? above : below != selected ? below
                : CurrentRows.FindIndex(view => view.Row is not Section && view.Visible);
        }

        private static void Step(SliderRow slider, int direction)
            => slider.Set(Math.Clamp(slider.Get() + direction * slider.Step, slider.Min, slider.Top));

        private static void Choose(ChoiceRow choice, int direction)
        {
            int now = choice.Get();
            int next = Math.Clamp(now + direction, 0, choice.Choices.Length - 1);
            if (next != now)
                choice.Set(next);
        }

        private static void Browse(StepperRow stepper, int direction)
        {
            int now = stepper.Get();
            int next = Math.Clamp(now + direction, 0, stepper.Count() - 1);
            if (next != now)
                stepper.Set(next);
        }

        // Each press of a one-button binding since the last frame, while nothing such as Back silences it.
        private static int Taps(PadBinding binding, PadState state) => binding.Held(state) ? Gamepad.Presses(binding.Chord) : 0;

        private static void Change(Row row, int direction)
        {
            if (row is ChoiceRow choice)
                Choose(choice, direction);
            else if (row is StepperRow stepper)
                Browse(stepper, direction);
        }

        // A row that asks for confirmation runs on a second press within ConfirmTime; the first only arms it.
        private static void Run(ActionView view)
        {
            var action = (ActionRow)view.Row;
            if (action.Confirm != null && armed != view)
            {
                Disarm();
                armed = view;
                armed.Armed = true;
                armedUntil = Time.unscaledTime + ConfirmTime;
                return;
            }
            Disarm();
            action.Run();
        }

        private static void Disarm()
        {
            if (armed == null)
                return;
            armed.Armed = false;
            armed = null;
        }

        // Moving the selection, switching tabs, closing the panel, or waiting too long cancels a confirmation.
        private static void ExpireConfirm()
        {
            if (armed != null && (!panelOpen || Time.unscaledTime >= armedUntil || selected < 0 || CurrentRows[selected] != armed))
                Disarm();
        }

        private static void StartEditing(FieldView view)
        {
            if (editing == view)
                return;
            StopEditing();
            editing = view;
            view.Buffer = view.Row is TextRow { StartsWithValue: { } start } ? start() ?? "" : "";
            Controls.TextCapture = true;
        }

        private static void StopEditing()
        {
            if (editing == null)
                return;
            editing.Buffer = null;
            editing = null;
            Controls.TextCapture = false;
        }

        private static void Type()
        {
            var (keys, max) = editing.Row is TextRow field ? (KeysFor(field.Allowed), field.MaxLength) : (TypedKeys, MaxTyped);
            bool shift = Input.GetKey(KeyCode.LeftShift) || Input.GetKey(KeyCode.RightShift);
            foreach (var (key, typed) in keys)
                if (Input.GetKeyDown(key) && editing.Buffer.Length < max)
                    editing.Buffer += shift && char.IsLetter(typed) ? char.ToUpperInvariant(typed) : typed;
            if (Input.GetKeyDown(KeyCode.Backspace) && editing.Buffer.Length > 0)
                editing.Buffer = editing.Buffer[..^1];
            if (Input.GetKeyDown(KeyCode.Return) || Input.GetKeyDown(KeyCode.KeypadEnter))
                Commit();
            else if (Input.GetKeyDown(KeyCode.Escape))
                StopEditing();
        }

        // The keys that type each allowed character: digits from both rows, a point from either, letters from their keys,
        // and a space, hyphen or apostrophe from theirs. A field that allows only capitals types them; Type adds capitals
        // to the others with Shift.
        private static (KeyCode Key, char Typed)[] KeysFor(string allowed)
        {
            if (typedKeys.TryGetValue(allowed, out var keys))
                return keys;
            keys = allowed.SelectMany(typed => typed switch
                {
                    >= '0' and <= '9' => new[] { (KeyCode.Alpha0 + (typed - '0'), typed), (KeyCode.Keypad0 + (typed - '0'), typed) },
                    '.' => new[] { (KeyCode.Period, typed), (KeyCode.KeypadPeriod, typed) },
                    // Shift and ; on a US keyboard, which Unity reports as Semicolon.
                    ':' => new[] { (KeyCode.Semicolon, typed) },
                    ' ' => new[] { (KeyCode.Space, typed) },
                    '-' => new[] { (KeyCode.Minus, typed), (KeyCode.KeypadMinus, typed) },
                    '\'' => new[] { (KeyCode.Quote, typed) },
                    _ => new[] { (KeyCode.A + (char.ToLowerInvariant(typed) - 'a'), typed) },
                })
                .ToArray();
            typedKeys[allowed] = keys;
            return keys;
        }

        // An empty field keeps the value as it was.
        private static void Commit()
        {
            var view = editing;
            string text = view.Buffer;
            StopEditing();
            if (text.Length == 0 && view.Row is not TextRow { CommitsEmpty: true })
                return;
            if (view.Row is TextRow field)
            {
                field.Commit(text);
                return;
            }
            int slot = ((ResolutionRow)view.Row).Slot;
            if (!ScreenSize.TryParse(text, out var size))
            {
                Toast($"Type a size like 2560x1600, from {ScreenSize.MinWidth}x{ScreenSize.MinHeight} to {ScreenSize.MaxSide}x{ScreenSize.MaxSide}");
                return;
            }
            Graphics.SetSlot(slot, size);
            Toast($"Slot {slot}: {size.Display}");
        }

        // Nothing on the canvas is visible to the game's EventSystem, so CameraTools hit-tests the mouse itself. An overlay
        // canvas maps screen points without a camera.
        private static void HandleMouse()
        {
            var mouse = Input.mousePosition;
            var point = V(mouse.x, mouse.y);
            bool moved = point.x != lastMouse.x || point.y != lastMouse.y;
            lastMouse = point;

            int row = RowAt(point);
            if (moved && row >= 0 && dragging == null)
                selected = row;
            // The wheel scrolls the list, even over a slider, so scrolling never changes a value.
            float wheel = Input.mouseScrollDelta.y;
            if (wheel != 0f && live.ShownTab == tab && Contains(live.List, point))
                ScrollTo(live, live.Tabs[tab], live.Tabs[tab].Scroll - wheel * Style.WheelStep);
            else if (wheel != 0f && Contains(live.TabClip, point))
                live.StripScroll -= wheel * Style.WheelStep;
            if (Input.GetMouseButtonDown(0))
                Click(point, row);
            if (dragging == null)
                return;
            if (Input.GetMouseButton(0) && dragging.Row.Usable)
                Drag(dragging, point);
            else
                dragging = null;
        }

        private static bool Contains(RectTransform rect, Vector2 point) => RectTransformUtility.RectangleContainsScreenPoint(rect, point, null);

        // Only the shown tab's rows count, and not while they fade to another tab.
        private static int RowAt(Vector2 point)
            => live.ShownTab == tab && Contains(live.List, point)
                ? CurrentRows.FindIndex(view => view.Row is not Section && view.Visible && Contains(view.Rect, point))
                : -1;

        private static void Click(Vector2 point, int row)
        {
            // Clicking anywhere but the field being typed in saves it, as leaving a text field does.
            if (editing != null && !Contains(editing.Value.rectTransform, point))
                Commit();
            // A tab scrolled out of the strip's viewport is not there to click.
            int tabIndex = Contains(live.TabClip, point) ? Array.FindIndex(live.Tabs, view => Contains(view.Button, point)) : -1;
            bool back = live.Layout == InputDevice.Keyboard && Contains(live.Back, point);
            if (tabIndex < 0 && !back && row < 0)
                return;
            CameraTools.LogOnce("UI: CameraTools handled a mouse click on its panel.");
            if (tabIndex >= 0)
            {
                if (tabIndex != tab)
                    ShowTab(tabIndex, live);
                return;
            }
            if (back)
            {
                SetPanel(false);
                return;
            }
            selected = row;
            if (CurrentRows[row] is BindingView binding && (Contains(binding.KeyCell, point) || Contains(binding.PadCell, point)))
            {
                StartCapture(binding, Contains(binding.KeyCell, point) ? InputDevice.Keyboard : InputDevice.Pad);
                return;
            }
            if (!CurrentRows[row].Row.Usable)
                return;
            // A slot's label only selects it: its size starts typing, and its button applies it.
            switch (CurrentRows[row])
            {
                case FoldView { Row: FoldRow fold }:
                    fold.Toggle();
                    break;
                case ToggleView { Row: ToggleRow toggle }:
                    toggle.Set(!toggle.Get());
                    break;
                case SliderView slider when Contains(slider.Track, point):
                    dragging = slider;
                    break;
                case ActionView action:
                    Run(action);
                    break;
                case ArrowsView arrows when Contains(arrows.Previous.rectTransform, point):
                    Change(arrows.Row, -1);
                    break;
                case ArrowsView arrows when Contains(arrows.Next.rectTransform, point):
                    Change(arrows.Row, 1);
                    break;
                case ResolutionView { Row: ResolutionRow slot } resolution when Contains(resolution.Apply, point):
                    Graphics.ApplySlot(slot.Slot);
                    break;
                case ResolutionView resolution when Contains(resolution.Value.rectTransform, point):
                    StartEditing(resolution);
                    break;
                case TextView text:
                    StartEditing(text);
                    break;
            }
        }

        // The interop passes ScreenPointToLocalPointInRectangle's out value by value, so the slider's ends are projected to
        // the screen instead.
        private static void Drag(SliderView view, Vector2 point)
        {
            if (Along(view.Track, point) is not float t)
                return;
            var slider = (SliderRow)view.Row;
            slider.Set(slider.Min + (slider.Top - slider.Min) * t);
        }

        // How far along a rect a screen point is, from 0 at its left end to 1 at its right, or null for a rect of no width.
        private static float? Along(RectTransform rect, Vector2 point)
        {
            var area = rect.rect;
            float from = RectTransformUtility.WorldToScreenPoint(null, rect.TransformPoint(new Vector3 { x = area.xMin })).x;
            float to = RectTransformUtility.WorldToScreenPoint(null, rect.TransformPoint(new Vector3 { x = area.xMax })).x;
            return to > from ? Math.Clamp((point.x - from) / (to - from), 0f, 1f) : null;
        }

        // With the cursor free, clicking a node jumps to it, and clicking or dragging on the rail seeks.
        private static void SeekOnTimeline()
        {
            if (ReplayPlayer.Editing is not { } editing || Freecam.Focused || !live.Timeline.Visible)
            {
                seeking = false;
                return;
            }
            var mouse = Input.mousePosition;
            var point = V(mouse.x, mouse.y);
            if (Input.GetMouseButtonDown(0))
            {
                for (int index = live.TimelineNodeViews.Count - 1; index >= 0; index--)
                    if (live.TimelineNodeViews[index].gameObject.activeSelf && Contains(live.TimelineNodeViews[index].rectTransform, point))
                    {
                        ReplayEditor.JumpTo(index);
                        return;
                    }
                seeking = Contains(live.TimelineHit, point);
            }
            if (!seeking)
                return;
            if (!Input.GetMouseButton(0))
                seeking = false;
            else if (Along(live.TimelineRail, point) is float t)
                ReplayEditor.Seek(t * editing.Replay.Duration);
        }

        private static void Render()
        {
            ExpireConfirm();
            var view = View;
            float deltaTime = Time.unscaledDeltaTime;
            // Values that changed while the panel or their tab was hidden show without animating.
            bool opened = view == View.Panel && live.Shown != View.Panel;
            live.Shown = view;
            RenderGuide(view, deltaTime);
            RenderFocus(view, deltaTime);
            RenderMarkers(view, deltaTime);
            RenderJoints(view, deltaTime);
            RenderPlace(view, deltaTime);
            RenderLimbs(view, deltaTime);
            // Edit replay keeps the free camera's legends at the top and the field of view bar; the timeline takes the bottom.
            live.Hud.Update(view is View.Hud or View.Editing, deltaTime);
            if (live.HudBottom.activeSelf != (view != View.Editing))
            {
                live.HudBottom.SetActive(view != View.Editing);
                live.Lens.SetActive(view != View.Editing);
            }
            RenderTimeline(view, deltaTime);
            live.Move.Update(view == View.Moving, deltaTime);
            if (live.Move.Visible)
                RenderMove();
            live.PlayBar.Update(view == View.Playing, deltaTime);
            live.Panel.Update(view == View.Panel, deltaTime);
            var layout = Controls.Layout;
            if (live.Layout != layout)
            {
                live.Layout = layout;
                RenderLayout(layout == InputDevice.Pad);
            }
            if (live.Hud.Visible)
            {
                RenderLegends(layout == InputDevice.Pad);
                RenderFov();
                RenderLens();
            }
            if (live.PlayBar.Visible)
                RenderPlayBar();
            if (live.Panel.Visible)
                RenderPanel(opened, deltaTime);
            RenderToast(deltaTime);
        }

        // The frame guide shows wherever CameraTools' UI does, and Hide UI hides it. Like the focus point, it is placed by
        // its fractions of the canvas, so it frames the same part of the picture at any screen size.
        private static void RenderGuide(View view, float deltaTime)
        {
            var area = live.Canvas.rect;
            var frame = view != View.Hidden && area.height > 0f ? FrameGuide.Frame : null;
            live.Guide.Update(frame != null, deltaTime);
            if (frame is not { } guide)
                return;
            var shown = (CropFrame.Box(guide.Ratio, area.width / area.height), guide.Label, FrameGuide.Shade, FrameGuide.Thirds);
            if (live.GuideShown == shown)
                return;
            live.GuideShown = shown;
            var (box, _, shade, thirds) = shown;
            float left = box.Left, right = box.Right, top = 1f - box.Top, bottom = 1f - box.Bottom;
            Place(live.GuideFrame, V(left, bottom), V(right, top), V(0.5f, 0.5f), V(0f, 0f), V(0f, 0f));
            var spans = new[] { (V(0f, top), V(1f, 1f)), (V(0f, 0f), V(1f, bottom)), (V(0f, bottom), V(left, top)), (V(right, bottom), V(1f, top)) };
            for (int index = 0; index < spans.Length; index++)
            {
                var piece = live.GuideShade[index];
                Place(piece.rectTransform, spans[index].Item1, spans[index].Item2, V(0.5f, 0.5f), V(0f, 0f), V(0f, 0f));
                piece.color = Style.WithAlpha(Style.GuideShade, shade);
            }
            live.GuideLabel.text = guide.Label;
            live.GuideThirds.SetActive(thirds);
        }

        // The focus point also shows beside the open panel, so the Focus point rows can be seen to move it. The window is
        // placed by its fractions of the canvas, which are its fractions of the screen at any canvas scale.
        private static void RenderFocus(View view, float deltaTime)
        {
            var area = live.Canvas.rect;
            var window = view is View.Hud or View.Panel && area.height > 0f ? DepthOfField.FocusWindow(area.width / area.height) : null;
            live.Focus.Update(window != null, deltaTime);
            if (window is not { } box || live.FocusShown == box)
                return;
            live.FocusShown = box;
            Place(live.FocusWindow, V(box.Left, 1f - box.Bottom), V(box.Right, 1f - box.Top), V(0.5f, 0.5f), V(0f, 0f), V(0f, 0f));
        }

        // Like Genshin on PC, the keyboard layout has a back button and no key hints in the panel.
        private static void RenderLayout(bool pad)
        {
            foreach (var key in live.TabKeys)
                key.SetActive(pad);
            live.Back.gameObject.SetActive(!pad);
            live.Footer.SetActive(pad);
            live.MovePad.SetActive(pad);
            live.MoveKeys.SetActive(!pad);
            live.JointsPad.SetActive(pad);
            live.JointsKeys.SetActive(!pad);
            live.PlacePad.SetActive(pad);
            live.PlaceKeys.SetActive(!pad);
            live.LimbsUsePad = pad;
            live.ShownTurning = null;
            live.TimelinePad.SetActive(pad);
            live.TimelineKeys.SetActive(!pad);
            float glyph = Style.TabBarPadding + Shapes.Bumper.Width + Style.TabClipGap;
            live.TabClip.offsetMin = V(pad ? glyph : Style.TabsAfterBack, 0f);
            live.TabClip.offsetMax = V(pad ? -glyph : -Style.TabBarPadding, 0f);
        }

        // Every frame the HUD shows, since a legend's Shown can change any time, as the screenshot's does when ReShade loads.
        private static void RenderLegends(bool pad)
        {
            foreach (var legend in live.Legends)
            {
                bool shown = legend.Shown?.Invoke() != false;
                legend.Pad.Root.SetActive(shown && pad && legend.HasPad);
                legend.Key.Root.SetActive(shown && !pad && legend.HasKey);
            }
        }

        // Each light's marker at its place on screen; a light off screen or behind the camera has none.
        private static void RenderMarkers(View view, float deltaTime)
        {
            var camera = Lights.Camera();
            bool show = Lights.Markers && Lights.All.Count > 0 && camera && view is View.Hud or View.Panel or View.Moving;
            live.Markers.Update(show, deltaTime);
            if (!live.Markers.Visible || !camera)
                return;
            var area = live.Canvas.rect;
            int used = 0;
            for (int index = 0; index < Lights.All.Count && used < live.MarkerViews.Count; index++)
            {
                if (Lights.Marker(index, camera) is not var (point, aim))
                    continue;
                var marker = live.MarkerViews[used++];
                marker.Root.gameObject.SetActive(true);
                var anchor = V(point.U, 1f - point.V);
                marker.Root.anchorMin = anchor;
                marker.Root.anchorMax = anchor;
                marker.Root.anchoredPosition = V(0f, 0f);
                var light = Lights.All[index];
                var color = light.Color;
                marker.Dot.color = light.On ? new Color(color.X, color.Y, color.Z, 1f) : Style.Dim;
                marker.Ring.color = index == Lights.Active ? Style.Cream : Style.MarkerRing;
                marker.SetNumber(index + 1);
                marker.Aim.gameObject.SetActive(aim.HasValue);
                if (aim is { } toward)
                {
                    float dx = (toward.U - point.U) * area.width, dy = (point.V - toward.V) * area.height;
                    marker.Aim.localRotation = Quaternion.Euler(0f, 0f, MathF.Atan2(dy, dx) * 180f / MathF.PI);
                }
            }
            for (int index = used; index < live.MarkerViews.Count; index++)
                live.MarkerViews[index].Root.gameObject.SetActive(false);
        }

        private static void RenderMove()
        {
            var camera = Lights.Camera();
            var cone = camera ? Lights.Cone(camera) : null;
            bool spot = cone.HasValue;
            if (live.Cone.activeSelf != spot)
                live.Cone.SetActive(spot);
            foreach (var hint in live.MoveSpot)
            {
                if (hint.activeSelf != spot)
                    hint.SetActive(spot);
            }
            var area = live.Canvas.rect;
            if (cone is { } radii)
            {
                float half = area.height / 2f;
                var shown = (radii.Outer * half, radii.Inner * half, area.width, area.height);
                if (shown != live.ShownCone)
                {
                    live.ShownCone = shown;
                    LayoutCone(shown.Item1, shown.Item2, area.width, area.height);
                }
                string angle = $"{radii.Angle:0}°";
                if (live.ConeAngle.text != angle)
                    live.ConeAngle.text = angle;
            }
            var readout = Lights.MoveReadout;
            if (readout != live.ShownMove)
            {
                live.ShownMove = readout;
                live.MoveName.text = readout.Name;
                live.MoveValues.text = readout.Values;
                live.MoveDepth.text = readout.Depth;
            }
        }

        // The shade covers the screen outside the outer ring: the hole's square around the ring, and four bands around that.
        private static void LayoutCone(float outer, float inner, float width, float height)
        {
            live.ConeHole.sizeDelta = V(2f * outer, 2f * outer);
            float band = height / 2f - outer, side = width / 2f - outer, sideHeight = Math.Min(2f * outer, height);
            Band(live.ConeShade[0], 0f, outer + band / 2f, width, band);
            Band(live.ConeShade[1], 0f, -outer - band / 2f, width, band);
            Band(live.ConeShade[2], -outer - side / 2f, 0f, side, sideHeight);
            Band(live.ConeShade[3], outer + side / 2f, 0f, side, sideHeight);
            Ring(live.ConeOuter, outer, 1.04f);
            bool showInner = inner >= Style.ConeInnerWidth * 2f && inner < outer - Style.ConeRingWidth;
            foreach (var dash in live.ConeInner)
                dash.gameObject.SetActive(showInner);
            if (showInner)
                Ring(live.ConeInner, inner, Style.ConeDashShare);
            float corner = outer * MathF.Sqrt(0.5f) + Style.ConeLabelGap;
            live.ConeAngle.rectTransform.anchoredPosition = V(Math.Min(corner, width / 2f - Style.ConeLabelWidth),
                Math.Min(corner, height / 2f - Style.TopLegendY - 2f * Style.HintHeight));
        }

        private static void Band(RectTransform rect, float x, float y, float width, float height)
        {
            bool shown = width > 0f && height > 0f;
            rect.gameObject.SetActive(shown);
            if (!shown)
                return;
            rect.anchoredPosition = V(x, y);
            rect.sizeDelta = V(width, height);
        }

        // Each piece is a chord of the circle, Share of its length drawn, turned along the circle.
        private static void Ring(RectTransform[] pieces, float radius, float share)
        {
            float chord = 2f * radius * MathF.Sin(MathF.PI / pieces.Length);
            for (int i = 0; i < pieces.Length; i++)
            {
                float angle = 2f * MathF.PI * (i + 0.5f) / pieces.Length;
                var piece = pieces[i];
                piece.anchoredPosition = V(radius * MathF.Cos(angle), radius * MathF.Sin(angle));
                piece.sizeDelta = V(chord * share, piece.sizeDelta.y);
                piece.localRotation = Quaternion.Euler(0f, 0f, angle * 180f / MathF.PI + 90f);
            }
        }

        // Each joint's marker where it is on screen; a joint off screen or behind the camera has none.
        private static void RenderJoints(View view, float deltaTime)
        {
            live.JointLayer.Update(view == View.Joints, deltaTime);
            if (!live.JointLayer.Visible)
                return;
            var camera = Lights.Camera();
            ScreenPoint? chosen = null;
            for (int index = 0; index < live.JointMarkers.Count; index++)
            {
                var marker = live.JointMarkers[index];
                var point = camera ? Posing.JointPoint(index, camera) : null;
                marker.Root.gameObject.SetActive(point.HasValue);
                if (point is not { } at)
                    continue;
                Anchor(marker.Root, at);
                marker.Select(index == Posing.Joint);
                if (index == Posing.Joint)
                    chosen = at;
            }
            live.JointName.gameObject.SetActive(chosen.HasValue);
            if (chosen is { } selected)
                Anchor(live.JointName, selected);
            var (name, angles) = Posing.Readout;
            if (name != live.ShownJoint)
            {
                NamePill(live.JointNamePill, live.JointNameText, name);
                live.ReadoutName.text = name;
                live.ShownJoint = name;
            }
            if (angles != live.ShownAngles)
            {
                live.ReadoutAngles.text = angles;
                live.ShownAngles = angles;
            }
        }

        private static void RenderLimbs(View view, float deltaTime)
        {
            live.LimbLayer.Update(view == View.Reaching, deltaTime);
            if (!live.LimbLayer.Visible)
                return;
            var camera = Lights.Camera();
            ScreenPoint? chosen = null;
            for (int index = 0; index < live.LimbMarkers.Count; index++)
            {
                var marker = live.LimbMarkers[index];
                var point = camera ? Posing.LimbPoint(index, camera) : null;
                marker.Root.gameObject.SetActive(point.HasValue);
                if (point is { } at)
                {
                    Anchor(marker.Root, at);
                    marker.Select(index == Posing.Limb);
                    if (index == Posing.Limb)
                        chosen = at;
                }
                var pin = camera ? Posing.ShortPinPoint(index, camera) : null;
                live.LimbPins[index].gameObject.SetActive(pin.HasValue);
                if (pin is { } spot)
                    Anchor(live.LimbPins[index], spot);
            }
            live.LimbName.gameObject.SetActive(chosen.HasValue);
            if (chosen is { } selected)
                Anchor(live.LimbName, selected);
            var cross = Posing.Crosshair;
            Anchor(live.LimbCross, new ScreenPoint(cross.x, 1f - cross.y, 1f, 1f));
            bool turning = Posing.LimbTurning, pad = live.LimbsUsePad;
            if (turning != live.ShownTurning)
            {
                live.LimbsPad.SetActive(pad && !turning);
                live.LimbsPadTurn.SetActive(pad && turning);
                live.LimbsKeys.SetActive(!pad && !turning);
                live.LimbsKeysTurn.SetActive(!pad && turning);
                live.ShownTurning = turning;
            }
            var (name, detail) = Posing.LimbReadout;
            string tag = Posing.Pinned(Posing.SelectedLimb.Limb) ? $"{name} · pinned" : name;
            if (tag != live.ShownLimb)
            {
                NamePill(live.LimbNamePill, live.LimbNameText, tag);
                live.LimbReadoutName.text = name;
                live.ShownLimb = tag;
            }
            if (detail != live.ShownLimbDetail)
            {
                live.LimbReadoutDetail.text = detail;
                live.ShownLimbDetail = detail;
            }
        }

        private static void NamePill(RectTransform pill, Text label, string text)
        {
            label.text = text;
            pill.sizeDelta = V(label.preferredWidth + 2f * Style.PillPadding, Style.PillHeight);
        }

        private static void RenderPlace(View view, float deltaTime)
        {
            live.PlaceLayer.Update(view == View.Placing, deltaTime);
            if (!live.PlaceLayer.Visible)
                return;
            var camera = Lights.Camera();
            var point = camera ? Posing.JointPoint((int)PoseJoint.Hips, camera) : null;
            live.PlaceMarker.gameObject.SetActive(point.HasValue);
            if (point is { } at)
                Anchor(live.PlaceMarker, at);
            var numbers = Posing.PlaceReadout;
            if (numbers != live.ShownPlace)
            {
                live.PlaceNumbers.text = numbers;
                live.ShownPlace = numbers;
            }
        }

        private static void Anchor(RectTransform rect, ScreenPoint point)
        {
            var anchor = V(point.U, 1f - point.V);
            rect.anchorMin = anchor;
            rect.anchorMax = anchor;
        }

        // The + end is at the top, so a wide field of view moves the handle up.
        private static void RenderLens()
        {
            if (CameraTools.freecam == null)
                return;
            var shown = (MathF.Round(DepthOfField.ViewFocalLength), DepthOfField.Aperture);
            if (live.LensShown == shown)
                return;
            live.LensShown = shown;
            live.LensFocal.text = shown.Item1.ToString("0");
            bool aperture = shown.Aperture != null;
            live.LensDivider.SetActive(aperture);
            live.LensAperture.transform.parent.gameObject.SetActive(aperture);
            if (aperture)
                live.LensAperture.text = shown.Aperture.Value.ToString("0.##");
        }

        private static void RenderFov()
        {
            var fov = CameraTools.settings.Fov;
            if (live.FovShown == fov.Value)
                return;
            // "+" at the top zooms in, so a narrow field of view sits at the top, like Genshin's zoom bar.
            float t = (fov.Value - fov.Min) / (fov.Max - fov.Min);
            live.FovHandle.anchoredPosition = V(0f, -(Style.FovInset + t * (Style.FovHeight - 2f * Style.FovInset)));
            live.FovShown = fov.Value;
        }

        // What the play bar shows. Key is what is playing or recording, and a new one lays the bar out again: Widest is its
        // longest text, which sets the label's width so the rail does not move as the seconds count up.
        private sealed record Bar(object Key, CamAction Stop, bool Recording, string Text, string Widest, float Fill, Func<float[]> Ticks);

        private static Bar CurrentBar()
        {
            if (ReplayRecorder.Session is { } recording)
                return new Bar(recording, CamAction.ToggleFreecam, true, ReplayText.Recording(recording.Elapsed, Replays.PathLabel(recording.Path)),
                    ReplayText.Recording(Replays.Limit, Replays.PathLabel(recording.Path)), recording.Elapsed / Replays.Limit, Array.Empty<float>);
            if (PathPlayback.State is PlaybackState.Playing playing)
                return new Bar(playing.Sampler, CamAction.PlayPath, false, PlayText(playing.Number, playing.Clock, playing.Shown),
                    PlayText(playing.Number, playing.Shown, playing.Shown), playing.Clock / playing.Shown,
                    () => playing.Sampler.NodeTimes().Select(t => t * playing.Duration / playing.Shown).ToArray());
            if (ReplayPlayer.Solo is { } solo)
            {
                var replay = solo.Replay;
                return new Bar(solo, CamAction.PlayReplay, false, ReplayText.Playing(replay.Name, Math.Min(solo.Elapsed, replay.Duration), replay.Duration, replay.World),
                    ReplayText.Playing(replay.Name, replay.Duration, replay.Duration, replay.World), solo.Elapsed / replay.Duration, Array.Empty<float>);
            }
            return null;
        }

        // The fill follows time, and each tick marks when the camera reaches a node. The bar keeps its last frame while it
        // fades out after playback.
        private static void RenderPlayBar()
        {
            if (CurrentBar() is not { } bar)
                return;
            if (live.PlayShown != bar.Key)
            {
                live.PlayShown = bar.Key;
                var times = bar.Ticks();
                while (live.Ticks.Count < times.Length)
                    live.Ticks.Add(Picture(live.PlayRail, "Tick", null, Style.Tick).rectTransform);
                for (int index = 0; index < live.Ticks.Count; index++)
                {
                    var tick = live.Ticks[index];
                    tick.gameObject.SetActive(index < times.Length);
                    if (index < times.Length)
                        Place(tick, V(times[index], 0.5f), V(times[index], 0.5f), V(0.5f, 0.5f), V(0f, 0f), V(Style.TickWidth, Style.TickHeight));
                }
                live.PlayMeta.text = bar.Widest;
                live.PlayMetaWidth.preferredWidth = live.PlayMeta.preferredWidth + Style.PlayMetaSlack;
                live.PlayMeta.color = bar.Recording ? Style.Recording : Style.Text;
                live.PlayFillImage.color = bar.Recording ? Style.Recording : Style.Cream;
                live.PlayText = null;
            }
            // While recording the game owns input, and the free camera's toggle that takes it back stops the recording.
            var layout = bar.Recording ? Controls.LastUsed : live.Layout;
            var stop = (bar.Stop, layout);
            if (live.PlayStopShown != stop)
            {
                live.PlayStopShown = stop;
                bool pad = layout == InputDevice.Pad;
                foreach (var (action, legend) in live.PlayStops)
                {
                    legend.Pad.Root.SetActive(action == bar.Stop && pad && legend.HasPad);
                    legend.Key.Root.SetActive(action == bar.Stop && !pad && legend.HasKey);
                }
            }
            if (bar.Text != live.PlayText)
            {
                live.PlayMeta.text = bar.Text;
                live.PlayText = bar.Text;
            }
            live.PlayFill.anchorMax = V(Math.Clamp(bar.Fill, 0f, 1f), 0.5f);
        }

        private static void RenderTimeline(View view, float deltaTime)
        {
            live.Timeline.Update(view == View.Editing, deltaTime);
            if (!live.Timeline.Visible || ReplayPlayer.Editing is not { } editing || ReplayEditor.PathOf(editing.Replay) is not { } path)
                return;
            var replay = editing.Replay;
            float duration = Math.Max(replay.Duration, 1e-3f);
            float Share(float seconds) => Math.Clamp(seconds / duration, 0f, 1f);
            if (!ReferenceEquals(live.TimelineShown, editing))
            {
                live.TimelineShown = editing;
                for (int index = live.TimelineSwitchViews.Count; index < editing.Switches.Length; index++)
                    live.TimelineSwitchViews.Add(Picture(live.TimelineSwitches, "Switch", null, Style.TimelineSwitch).rectTransform);
                for (int index = 0; index < live.TimelineSwitchViews.Count; index++)
                {
                    var tick = live.TimelineSwitchViews[index];
                    tick.gameObject.SetActive(index < editing.Switches.Length);
                    if (index < editing.Switches.Length)
                    {
                        float at = Share(editing.Switches[index]);
                        Place(tick, V(at, 1f), V(at, 1f), V(0.5f, 1f), V(0f, -1f - Style.PartySwitchY), V(Style.TickWidth, Style.PartySwitchHeight));
                    }
                }
            }
            var moments = ReplayEditor.Moments(editing, path);
            int here = EditTimeline.NodeAt(moments, editing.T);
            SetText(live.TimelineMeta, EditTimeline.Meta(replay.Name, editing.T, replay.Duration, editing.Plays));
            SetText(live.TimelineMode, EditTimeline.Mode(CameraPaths.Label(CameraPaths.Paths.IndexOf(path)), path.Nodes.Count, editing.Look, replay.World));
            float playhead = Share(editing.T);
            live.TimelineFill.anchorMax = V(playhead, 0.5f);
            live.TimelinePlayhead.anchorMin = V(playhead, 0.5f);
            live.TimelinePlayhead.anchorMax = V(playhead, 0.5f);
            while (live.TimelineNodeViews.Count < moments.Length)
                live.TimelineNodeViews.Add(Picture(live.TimelineNodes, "Node", Shapes.TimelineNode, Style.TimelineNode));
            for (int index = 0; index < live.TimelineNodeViews.Count; index++)
            {
                var node = live.TimelineNodeViews[index];
                bool shown = index < moments.Length;
                if (node.gameObject.activeSelf != shown)
                    node.gameObject.SetActive(shown);
                if (!shown)
                    continue;
                var at = V(Share(moments[index]), 0.5f);
                node.rectTransform.anchorMin = at;
                node.rectTransform.anchorMax = at;
                node.color = index == here ? Style.TimelineNodeHere : Style.TimelineNode;
            }
            live.TimelineGlow.gameObject.SetActive(here >= 0);
            if (here >= 0)
            {
                var at = V(Share(moments[here]), 0.5f);
                live.TimelineGlow.anchorMin = at;
                live.TimelineGlow.anchorMax = at;
            }
            foreach (var label in live.TimelinePlay)
                SetText(label, editing.Plays ? "Pause" : "Play");
            foreach (var label in live.TimelinePlace)
                SetText(label, here >= 0 ? "Update node" : "Place node");
        }

        // Setting a Text's text rebuilds its mesh, so an unchanged text is left alone.
        private static void SetText(Text label, string text)
        {
            if (label.text != text)
                label.text = text;
        }

        private static string PlayText(int number, float seconds, float duration) => $"{CameraPaths.Label(number - 1)} · {seconds:0.0} / {duration:0.0} s";

        // A tab switch fades the shown rows out, swaps in the selected tab's, and fades them in.
        private static void RenderPanel(bool opened, float deltaTime)
        {
            for (int index = 0; index < live.Tabs.Length; index++)
                live.Tabs[index].Show(index == tab, opened ? 1f : deltaTime / Style.TabFade);
            RenderStrip(opened, deltaTime);
            float fade = opened ? 1f : deltaTime / Style.RowsFade;
            bool swapped = false;
            if (live.ShownTab != tab)
            {
                live.RowsFade.Toward(false, fade);
                swapped = live.RowsFade.Value == 0f;
            }
            if (swapped)
            {
                live.Tabs[live.ShownTab].Rows.SetActive(false);
                live.Tabs[tab].Rows.SetActive(true);
                live.ShownTab = tab;
                live.ShownSelected = -1;
            }
            if (live.ShownTab == tab)
                live.RowsFade.Toward(true, fade);
            float alpha = live.RowsFade.Eased;
            if (alpha != live.RowsAlpha)
            {
                live.Rows.alpha = alpha;
                live.RowsAlpha = alpha;
            }

            var shownTab = live.Tabs[live.ShownTab];
            Relayout(shownTab);
            if (live.ShownTab == tab)
                KeepSelectionShown();
            ScrollTo(live, shownTab, shownTab.Scroll);
            RenderThumb(shownTab);
            var rows = shownTab.RowViews;
            float step = opened || swapped ? 1f : deltaTime / Style.SwitchSlide;
            foreach (var row in rows)
                row.Sync(step);
            if (live.ShownTab == tab && live.ShownSelected != selected)
            {
                for (int index = 0; index < rows.Count; index++)
                    rows[index].Select(index == selected);
                live.ShownSelected = selected;
            }
            // The footer names what the buttons do to the selected row.
            var chosen = selected >= 0 ? CurrentRows[selected].Row : null;
            var footer = editing != null ? new Footer("Save", null, false, "Cancel")
                : capture?.Device == InputDevice.Pad ? new Footer(null, null, false, null)
                : (chosen is { Usable: true } ? chosen : null) switch
            {
                BindingRow => new Footer("Rebind", null, false, "Return"),
                FoldRow fold => new Footer(fold.Open() ? "Close" : "Open", null, false, "Return"),
                ToggleRow toggle => new Footer(toggle.Get() ? "Off" : "On", null, false, "Return"),
                ActionRow action => new Footer(action.Hint, null, false, "Return"),
                ChoiceRow => new Footer(null, "Change", false, "Return"),
                StepperRow => new Footer(null, "Browse", false, "Return"),
                ResolutionRow => new Footer("Apply", null, true, "Return"),
                TextRow => new Footer("Edit", null, false, "Return"),
                _ => new Footer(null, null, false, "Return"),
            };
            if (footer == live.FooterShown)
                return;
            live.Change.Root.SetActive(footer.A != null);
            if (footer.A != null)
                live.Change.Label.text = footer.A;
            live.Steps.Root.SetActive(footer.Steps != null);
            if (footer.Steps != null)
                live.Steps.Label.text = footer.Steps;
            live.Edit.Root.SetActive(footer.Edit);
            live.Return.Root.SetActive(footer.B != null);
            if (footer.B != null)
                live.Return.Label.text = footer.B;
            live.FooterShown = footer;
        }

        // Tabs that fit sit in the middle for the pad and after the back button for the keyboard. Tabs that do not fit
        // scroll, and a tab change brings the selected tab into view. The tabs' sizes come from the layout, which runs
        // after the panel is first shown, so the strip is placed from the frame after that.
        private static void RenderStrip(bool opened, float deltaTime)
        {
            float content = Right(live.Tabs[^1].Button);
            float room = live.TabClip.rect.width;
            if (content <= 0f || room <= 0f)
                return;
            bool resized = live.StripLaidOut != (content, room);
            if (resized || live.StripReveal)
            {
                live.StripLaidOut = (content, room);
                live.StripReveal = false;
                var button = live.Tabs[tab].Button;
                float left = Left(button) - Style.TabPeek;
                float right = Right(button) + Style.TabPeek;
                if (left < live.StripScroll)
                    live.StripScroll = left;
                else if (right > live.StripScroll + room)
                    live.StripScroll = right - room;
            }
            live.StripScroll = Math.Clamp(live.StripScroll, 0f, Math.Max(content - room, 0f));
            float target = MathF.Round(content > room ? -live.StripScroll : live.Layout == InputDevice.Pad ? (room - content) / 2f : 0f);
            float shown = opened || resized || Math.Abs(target - live.StripShown) < 0.5f ? target
                : live.StripShown + (target - live.StripShown) * Math.Min(deltaTime / Style.TabSlide, 1f);
            if (shown == live.StripShown)
                return;
            live.StripShown = shown;
            live.Strip.anchoredPosition = V(shown, 0f);
        }

        // A tab's edges from the strip's left edge.
        private static float Left(RectTransform button) => button.localPosition.x + button.rect.xMin;

        private static float Right(RectTransform button) => button.localPosition.x + button.rect.xMax;

        private static void RenderThumb(TabView view)
        {
            float height = ViewHeight(live);
            var shown = (view.Scroll, view.Height, height);
            if (live.ThumbShown == shown)
                return;
            live.ThumbShown = shown;
            bool scrolls = view.Height > height;
            live.Thumb.gameObject.SetActive(scrolls);
            if (!scrolls)
                return;
            float size = Math.Max(height * height / view.Height, Style.ThumbMin);
            float t = view.Scroll / (view.Height - height);
            Pin(live.Thumb, 1f, 1f, -Style.ThumbRight, -(Style.ListPadding + t * (height - size)), Style.ThumbWidth, size);
        }

        private static void RenderToast(float deltaTime)
        {
            bool show = (toastWhileHidden || !CameraTools.uiHidden) && Time.unscaledTime < toastUntil;
            if (show && (live.ToastText != toast || live.ToastDetailText != toastDetail || live.ToastProgress != toastProgress))
            {
                live.ToastLabel.text = toast;
                live.ToastDetail.text = toastDetail ?? "";
                live.ToastText = toast;
                live.ToastDetailText = toastDetail;
                live.ToastProgress = toastProgress;
                LayOutToast(live, toastDetail, toastProgress);
            }
            live.Toast.Update(show, deltaTime);
        }

        // Steps once per press, then repeats while held, on unscaled time so it works while the game is paused. A stick held
        // past its threshold has no presses and steps once as it gets there.
        private sealed class Repeater
        {
            private float? next;

            public int Fire(int presses, bool held)
            {
                float now = Time.unscaledTime;
                if (presses > 0)
                {
                    next = now + RepeatDelay;
                    return presses;
                }
                if (!held)
                {
                    next = null;
                    return 0;
                }
                if (next is null)
                {
                    next = now + RepeatDelay;
                    return 1;
                }
                if (now < next)
                    return 0;
                next = now + RepeatInterval;
                return 1;
            }
        }

        // A: what A does, or null. Steps: what D-pad left and right do to the row, or null. Edit: Y starts typing. B: what B
        // does, or null while a controller rebind reads B as a button to bind.
        private readonly record struct Footer(string A, string Steps, bool Edit, string B);

        private sealed class MarkerView
        {
            public readonly RectTransform Root;
            public readonly Image Ring;
            public readonly Image Dot;
            public readonly Text Number;
            public readonly RectTransform Aim;
            private int shown;

            public MarkerView(RectTransform root, Image ring, Image dot, Text number, RectTransform aim)
            {
                Root = root;
                Ring = ring;
                Dot = dot;
                Number = number;
                Aim = aim;
            }

            public void SetNumber(int number)
            {
                if (number == shown)
                    return;
                Number.text = number.ToString();
                shown = number;
            }
        }

        // A joint's marker: a light dot in a dark ring, larger and cream while its joint is selected.
        private sealed class JointMarker
        {
            public readonly RectTransform Root;
            private readonly Image dot;
            private readonly float unselected;
            private bool? selected;

            public JointMarker(RectTransform root, Image dot, float unselected)
            {
                Root = root;
                this.dot = dot;
                this.unselected = unselected;
            }

            public void Select(bool on)
            {
                if (selected == on)
                    return;
                selected = on;
                float size = on ? Style.JointDotSelected : unselected;
                Root.sizeDelta = V(size + Style.JointRing, size + Style.JointRing);
                dot.rectTransform.sizeDelta = V(size, size);
                dot.color = on ? Style.Cream : Style.Handle;
            }
        }

        // A hint's controller and keyboard versions; only one shows, and only if the action has a binding for it.
        private sealed record Legend(HintView Pad, bool HasPad, HintView Key, bool HasKey, Func<bool> Shown = null);

        // The keybind cell waiting for a new binding. For the controller: whether the button that started it has been let
        // go, since when nothing is held, and the buttons or stick direction held since.
        private sealed class Capture
        {
            public BindingView View;
            public InputDevice Device;
            public bool Armed;
            public float Since;
            public PadButtons Peak;
            public PadAxis Stick;
        }

        private sealed class Live
        {
            public GameObject Root;
            public RectTransform Canvas;
            public Font Font;
            public Fader Hud;
            public Fader Guide;
            public RectTransform GuideFrame;
            public Image[] GuideShade;
            public Text GuideLabel;
            public GameObject GuideThirds;
            public (ScreenBox Box, string Label, float Shade, bool Thirds)? GuideShown;
            public Fader Focus;
            public RectTransform FocusWindow;
            public ScreenBox? FocusShown;
            public Fader Panel;
            public RectTransform PanelArea;
            public Fader Toast;
            public Fader Markers;
            public readonly List<MarkerView> MarkerViews = new();
            public Fader Move;
            public GameObject MovePad;
            public GameObject MoveKeys;
            public GameObject[] MoveSpot;
            public GameObject Cone;
            public RectTransform ConeHole;
            public RectTransform[] ConeShade;
            public RectTransform[] ConeOuter;
            public RectTransform[] ConeInner;
            public Text ConeAngle;
            public (float Outer, float Inner, float Width, float Height) ShownCone;
            public Text MoveName;
            public Text MoveValues;
            public Text MoveDepth;
            public (string Name, string Values, string Depth) ShownMove;
            public Fader JointLayer;
            public readonly List<JointMarker> JointMarkers = new();
            public RectTransform JointName;
            public Text JointNameText;
            public RectTransform JointNamePill;
            public Text ReadoutName;
            public Text ReadoutAngles;
            public GameObject JointsPad;
            public GameObject JointsKeys;
            public string ShownJoint;
            public string ShownAngles;
            public Fader PlaceLayer;
            public RectTransform PlaceMarker;
            public Text PlaceNumbers;
            public GameObject PlacePad;
            public GameObject PlaceKeys;
            public string ShownPlace;
            public Fader LimbLayer;
            public readonly List<JointMarker> LimbMarkers = new();
            public readonly List<RectTransform> LimbPins = new();
            public RectTransform LimbName;
            public Text LimbNameText;
            public RectTransform LimbNamePill;
            public Text LimbReadoutName;
            public Text LimbReadoutDetail;
            public GameObject LimbsPad;
            public GameObject LimbsKeys;
            public GameObject LimbsPadTurn;
            public GameObject LimbsKeysTurn;
            public RectTransform LimbCross;
            public bool LimbsUsePad;
            public bool? ShownTurning;
            public string ShownLimb;
            public string ShownLimbDetail;
            public Legend[] Legends;
            public RectTransform FovHandle;
            public GameObject Lens;
            public Text LensFocal;
            public GameObject LensDivider;
            public Text LensAperture;
            public (float Focal, float? Aperture)? LensShown;
            public GameObject[] TabKeys;
            public RectTransform Back;
            public RectTransform TabClip;
            public RectTransform Strip;
            // How far the strip is scrolled, and where it is drawn while it slides there.
            public float StripScroll;
            public float StripShown;
            public bool StripReveal;
            // The tabs' width and the viewport's when the strip was last placed.
            public (float Content, float Room)? StripLaidOut;
            public TabView[] Tabs;
            public RectTransform List;
            public CanvasGroup Rows;
            public GameObject Footer;
            public HintView Change;
            public HintView Steps;
            public HintView Edit;
            public HintView Return;
            public RectTransform Thumb;
            public Fader PlayBar;
            public Text PlayMeta;
            public LayoutElement PlayMetaWidth;
            public RectTransform PlayRail;
            public RectTransform PlayFill;
            public Image PlayFillImage;
            public readonly List<RectTransform> Ticks = new();
            // What the play bar was laid out for, and the Stop hint and layout it shows.
            public object PlayShown;
            public (CamAction, InputDevice?)? PlayStopShown;
            public (CamAction Action, Legend Legend)[] PlayStops;
            public string PlayText;
            public GameObject HudBottom;
            public Fader Timeline;
            public Text TimelineMeta;
            public Text TimelineMode;
            public RectTransform TimelineRail;
            public RectTransform TimelineHit;
            public RectTransform TimelineFill;
            public RectTransform TimelinePlayhead;
            public RectTransform TimelineGlow;
            public RectTransform TimelineSwitches;
            public RectTransform TimelineNodes;
            public readonly List<RectTransform> TimelineSwitchViews = new();
            public readonly List<Image> TimelineNodeViews = new();
            public GameObject TimelinePad;
            public GameObject TimelineKeys;
            public Text[] TimelinePlay;
            public Text[] TimelinePlace;
            // The edit the switches were placed for.
            public PlayState.Editing TimelineShown;
            // The game's option lists could not be read when this UI was built, so its Graphics tab has no settings rows.
            public bool MissingSettings;
            public Text ToastLabel;
            public Text ToastDetail;
            public RectTransform ToastRow;
            public RectTransform ToastPill;
            public RectTransform ToastColumn;
            public LayoutElement ToastWidth;
            public RectTransform ToastTrack;
            public RectTransform ToastFill;
            public View? Shown;
            public InputDevice? Layout;
            public float FovShown = float.NaN;
            public int ShownTab;
            public Tween RowsFade = new() { Value = 1f };
            public float RowsAlpha = 1f;
            public int ShownSelected = -1;
            public Footer? FooterShown;
            public (float Scroll, float Height, float View)? ThumbShown;
            public string ToastText;
            public string ToastDetailText;
            public float? ToastProgress;
        }
    }
}
