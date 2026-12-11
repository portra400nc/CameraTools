using System.Collections;
using CameraToolsEnhancements;
using MelonLoader;
using UnityEngine;

namespace CameraTools
{
    // GenshinDevBridge finds these commands by this attribute's name, so CameraTools needs no reference to it. Without the
    // bridge nothing calls them.
    [AttributeUsage(AttributeTargets.Method)]
    internal sealed class DevCommandAttribute(string name, string help = "") : Attribute
    {
        public string Name { get; } = name;
        public string Help { get; } = help;
    }

    internal static class DevCommands
    {
        [DevCommand("camera.get", "The free camera's pose while it is on, otherwise the game camera's, with the game's speed.")]
        private static object CameraGet()
        {
            // CameraTools finds the game camera only when the free camera first starts.
            Camera game = CameraTools.maincam ? CameraTools.maincam : Camera.main;
            (Vector3 position, Quaternion rotation, float fov) = CameraTools.freecamActive ? CameraTools.freecam.Pose
                : game ? (game.transform.position, game.transform.rotation, game.fieldOfView)
                : throw new InvalidOperationException("no game camera yet: the player is not in the world");
            Vector3 euler = rotation.eulerAngles;
            return new
            {
                free_camera = CameraTools.freecamActive,
                position = new[] { position.x, position.y, position.z },
                euler = new[] { euler.x, euler.y, euler.z },
                fov,
                speed = Time.timeScale,
            };
        }

        [DevCommand("camera.set", "Places the free camera: position [x, y, z], euler [pitch, yaw, roll] in degrees, fov. Parts left out stay.")]
        private static IEnumerator CameraSet(float[] position = null, float[] euler = null, float fov = float.NaN)
        {
            RequireFreecam();
            var pose = CameraTools.freecam.Pose;
            Quaternion rotation = euler == null ? pose.Rotation : Quaternion.Euler(Vector(euler));
            CameraTools.freecam.Snap(position == null ? pose.Position : Vector(position), rotation, float.IsNaN(fov) ? pose.Fov : fov);
            // The camera takes the pose in the next frame.
            yield return null;
            yield return CameraGet();
        }

        [DevCommand("pose.set", "Turns posing on or off, and sets Weight shift in percent, positive on the left leg. Parts left out stay.")]
        private static IEnumerator PoseSet(string on = null, float weight = float.NaN)
        {
            if (on != null)
                Posing.SetOn(bool.Parse(on));
            if (!float.IsNaN(weight))
                Posing.Edit(pose => pose.Stance = new PoseStance(weight));
            // The rig writes the pose in the next late update.
            yield return null;
            yield return null;
            yield return PoseGet();
        }

        [DevCommand("pose.get", "Whether posing is on, Weight shift, and where each body joint is in the scene.")]
        private static object PoseGet() => new { on = Posing.On, weight = Posing.Current.Stance.Weight, joints = Posing.JointPositions() };

        [DevCommand("freecam.set", "Turns the free camera on or off.")]
        private static object FreecamSet(bool on)
        {
            Melon<CameraTools>.Instance.SetFreecam(on);
            if (CameraTools.freecamActive != on)
                throw new InvalidOperationException("the free camera did not start: no game camera yet");
            return CameraGet();
        }

        [DevCommand("game.pause", "Pauses or resumes the game. It sets the state and never toggles it.")]
        private static object GamePause(bool paused)
        {
            CameraTools.SetPaused(paused);
            return new { speed = Time.timeScale };
        }

        [DevCommand("game.speed", "Sets the game speed, as the speed keys do.")]
        private static object GameSpeed(float speed)
        {
            CameraTools.SetGameSpeed(speed);
            return new { speed = Time.timeScale };
        }

        [DevCommand("time.set", "Locks the time of day at hour (0 to 24), as the World tab does.")]
        private static object TimeSet(float hour)
        {
            TimeOfDay.SetHour(hour);
            return new { hour, locked = TimeOfDay.Locked };
        }

        [DevCommand("paths.list", "The camera paths, the active one and its selected node, numbered from 1.")]
        private static object PathsList() => new
        {
            active = CameraPaths.Active + 1,
            node = CameraPaths.Node + 1,
            paths = CameraPaths.Paths.Select((path, index) => new { number = index + 1, name = CameraPaths.Label(index), nodes = path.Nodes.Count, duration = path.Duration }).ToList(),
        };

        [DevCommand("paths.goto", "Moves the free camera to a node of a path, both numbered from 1, as Go to node does.")]
        private static object PathsGoto(int path, int node)
        {
            RequireFreecam();
            if (path < 1 || path > CameraPaths.Paths.Count)
                throw new ArgumentException($"no path {path}; there are {CameraPaths.Paths.Count}");
            CameraPaths.SelectPath(path - 1);
            if (node < 1 || node > CameraPaths.Current.Nodes.Count)
                throw new ArgumentException($"path {path} has no node {node}; it has {CameraPaths.Current.Nodes.Count}");
            CameraPaths.SelectNode(node - 1);
            CameraPaths.GoToNode();
            return PathsList();
        }

        [DevCommand("paths.new", "Starts a new camera path and makes it active.")]
        private static object PathsNew()
        {
            CameraPaths.NewPath();
            return PathsList();
        }

        [DevCommand("paths.add_node", "Adds the free camera's view to the active path.")]
        private static object PathsAddNode()
        {
            RequireFreecam();
            CameraPaths.AddNode();
            return PathsList();
        }

        [DevCommand("paths.delete", "Deletes the active camera path.")]
        private static object PathsDelete()
        {
            CameraPaths.DeletePath();
            return PathsList();
        }

        [DevCommand("enh.get", "An Enhancements row's value by name, or every row's.")]
        private static object EnhGet(string row = null)
        {
            EnhancementValues values = EnhancementsControl.Values;
            if (row != null)
                return new { row = Row(row).ToString(), value = values[Row(row)] };
            return Enum.GetValues<Enhancement>().ToDictionary(id => id.ToString(), id => values[id]);
        }

        [DevCommand("enh.set", "Sets an Enhancements row, as its row in the panel does.")]
        private static object EnhSet(string row, float value)
        {
            Enhancement id = Row(row);
            float was = EnhancementsControl.Values[id];
            EnhancementsControl.Set(EnhancementsModel.Edit(EnhancementsControl.Values, id, value));
            return new { row = id.ToString(), value = EnhancementsControl.Values[id], was };
        }

        [DevCommand("enh.status", "Whether the Enhancements add-on is connected, and its report of the last frame.")]
        private static object EnhStatus() => new
        {
            connected = Enhancements.Connected,
            missing = Enhancements.Missing,
            connections = Enhancements.Connections,
            frame = Enhancements.Describe(),
        };

        [DevCommand("enh.view", "Shows an add-on debug view by name (Off, Normals, Albedo, Stencil, AmbientDiffuse, HdrScene and others).")]
        private static object EnhView(string view)
        {
            if (!Enum.TryParse(view, true, out EnhancementsView parsed))
                throw new ArgumentException($"no view {view}; views are {string.Join(", ", Enum.GetNames<EnhancementsView>())}");
            EnhancementsModel.ProbeView = parsed;
            return new { view = parsed.ToString() };
        }

        [DevCommand("enh.reload", "Loads the add-on again from its file, and returns once the new copy has connected.")]
        private static IEnumerator EnhReload()
        {
            int before = Enhancements.Connections;
            if (!Enhancements.Reload())
                throw new InvalidOperationException("the add-on's stub cannot reload it: is the Enhancements add-on loaded?");
            while (Enhancements.Connections == before)
                yield return null;
            yield return EnhStatus();
        }

        [DevCommand("video.get", "The Video row's settings and its estimate for the active path.")]
        private static object VideoGet() => new
        {
            size = $"{Video.Size.Width}x{Video.Size.Height}",
            rate = Video.Rate,
            fps = VideoModel.Rates[Video.Rate],
            quality = Video.Quality,
            shutter = Video.Shutter,
            smoothness = Video.Smoothness,
            estimate = Video.Estimate,
        };

        [DevCommand("video.set", "Video settings: size as \"2560x1600\", and rate, quality, shutter and smoothness as the index of their row's choice.")]
        private static object VideoSet(string size = null, int rate = -1, int quality = -1, int shutter = -1, int smoothness = -1)
        {
            if (size != null)
                Video.SetSize(size);
            if (rate >= 0)
                Video.SetRate(rate);
            if (quality >= 0)
                Video.SetQuality(quality);
            if (shutter >= 0)
                Video.SetShutter(shutter);
            if (smoothness >= 0)
                Video.SetSmoothness(smoothness);
            return VideoGet();
        }

        [DevCommand("video.render", "Renders the active camera path to a video, and returns once the file is written.")]
        private static IEnumerator VideoRender()
        {
            float started = Time.unscaledTime;
            Video.Render();
            if (Screenshot.State is ShotState.Idle)
                throw new InvalidOperationException($"the render did not start: {CameraUi.LastToast ?? "see the log"}");
            while (Screenshot.State is not ShotState.Idle)
                yield return null;
            yield return new { seconds = Time.unscaledTime - started };
        }

        [DevCommand("shot.take", "Takes a screenshot as the screenshot key does, and returns once it is saved. The reply's log names the file.")]
        private static IEnumerator ShotTake()
        {
            RequireFreecam();
            float started = Time.unscaledTime;
            Screenshot.Take();
            if (Screenshot.State is ShotState.Idle)
                throw new InvalidOperationException($"the screenshot did not start: {ReShade.Missing ?? CameraUi.LastToast ?? "see the log"}");
            while (Screenshot.State is not ShotState.Idle)
                yield return null;
            yield return new { seconds = Time.unscaledTime - started };
        }

        private static void RequireFreecam()
        {
            if (!CameraTools.freecamActive)
                throw new InvalidOperationException("the free camera is off; freecam.set on=true starts it");
        }

        private static Enhancement Row(string name)
            => Enum.TryParse(name, true, out Enhancement id) ? id : throw new ArgumentException($"no Enhancements row {name}; enh.get lists them");

        private static Vector3 Vector(float[] values)
            => values.Length == 3 ? new Vector3 { x = values[0], y = values[1], z = values[2] } : throw new ArgumentException("a vector needs 3 numbers");
    }
}
