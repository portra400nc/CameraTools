using CameraTools;
using Quat = System.Numerics.Quaternion;
using Vec3 = System.Numerics.Vector3;

internal static class CameraPathTests
{
    private static bool Fails(Action read)
    {
        try
        {
            read();
            return false;
        }
        catch (InvalidDataException)
        {
            return true;
        }
    }

    public static void Run(Action<string, bool> check)
    {
        // A camera path: how fast the camera moves and turns just before and just after a node, over a ten-thousandth of the path.
        {
            CameraNode Node(float x, float yaw) => new(new Vec3(x, 0, 0), Quat.CreateFromYawPitchRoll(yaw * MathF.PI / 180f, 0, 0), 45f);
            float Step(PathSampler path, float from, float to, bool turn)
            {
                var a = path.Sample(from);
                var b = path.Sample(to);
                // The turn's angle from atan2, since acos of a dot product near 1 has too few digits in a float for a frame's turn.
                var turned = Quat.Inverse(a.Rotation) * b.Rotation;
                float angle = 2f * MathF.Atan2(new Vec3(turned.X, turned.Y, turned.Z).Length(), MathF.Abs(turned.W));
                return (turn ? angle : Vec3.Distance(a.Position, b.Position)) / (to - from);
            }
            float Across(PathSampler path, int node, bool turn)
            {
                float at = path.NodeProgress(node), frame = 1e-4f;
                return Step(path, at, at + frame, turn) / Step(path, at - frame, at, turn);
            }
            bool Near(float value, float expected, float tolerance) => MathF.Abs(value - expected) <= tolerance;

            var uneven = new[] { Node(0, 0), Node(3, 20), Node(19, 40) };
            var timed = new PathSampler(uneven, constantSpeed: false, 10f);
            var even = new PathSampler(uneven, constantSpeed: true, 10f);
            check("with equal time a node, the camera reaches the middle node halfway, and keeps its speed into a segment five times longer",
                timed.NodeProgress(1) == 0.5f && Near(Across(timed, 1, turn: false), 1f, 0.02f));
            check("with equal time a node, the camera also keeps its turn rate across the node", Near(Across(timed, 1, turn: true), 1f, 0.02f));
            check("with constant speed, the camera reaches the middle node at 3/19 of the way, and keeps its speed",
                Near(even.NodeProgress(1), 3f / 19f, 1e-4f) && Near(Across(even, 1, turn: false), 1f, 0.02f));
            check("with constant speed, the camera keeps its turn rate across the node, though the segments' times differ fivefold",
                Near(Across(even, 1, turn: true), 1f, 0.02f));
            check("both ways, the camera is at each node at its progress",
                new[] { timed, even }.All(path => Enumerable.Range(0, 3).All(index => Vec3.Distance(path.Sample(path.NodeProgress(index)).Position, uneven[index].Position) < 1e-3f)));

            var turnFirst = new[] { Node(0, 0), Node(0, 30), Node(8, 30) };
            var samples = new[] { false, true }.SelectMany(constant => Enumerable.Range(0, 101).Select(step => new PathSampler(turnFirst, constant, 10f).Sample(step / 100f))).ToList();
            check("a path that turns in place before it moves samples to real numbers both ways",
                samples.All(node => float.IsFinite(node.Position.X) && float.IsFinite(node.Rotation.W) && float.IsFinite(node.Fov)));

            // The sampler's output before nodes could have times, for a path whose nodes have none.
            var four = new[] { new CameraNode(new Vec3(0, 0, 0), Quat.CreateFromYawPitchRoll(0f, 0, 0), 45f),
                new CameraNode(new Vec3(3, 1, 0), Quat.CreateFromYawPitchRoll(20f * MathF.PI / 180f, 0, 0), 50f),
                new CameraNode(new Vec3(19, 0, 0), Quat.CreateFromYawPitchRoll(40f * MathF.PI / 180f, 0, 0), 30f),
                new CameraNode(new Vec3(20, 5, 0), Quat.CreateFromYawPitchRoll(90f * MathF.PI / 180f, 0, 0), 60f) };
            bool Was(PathSampler path, float progress, float x, float y, float turn, float fov)
                => path.Sample(progress) is var node && Near(node.Position.X, x, 1e-4f) && Near(node.Position.Y, y, 1e-4f) && Near(node.Rotation.Y, turn, 1e-5f) && Near(node.Fov, fov, 1e-3f);
            var plain = new PathSampler(four, constantSpeed: false, 10f);
            var steady = new PathSampler(four, constantSpeed: true, 10f);
            check("a path without times samples as before, with equal time a node and with constant speed",
                !plain.Pinned && Was(plain, 0.1f, 0.76013625f, 0.30128196f, 0.05237828f, 47.287502f) && Was(plain, 0.37f, 3.9206607f, 1.0347897f, 0.19122072f, 48.619915f)
                && Was(plain, 0.8f, 19.861443f, 2.2447517f, 0.48254833f, 38.399998f) && Was(steady, 0.1f, 2.3000188f, 0.8720409f, 0.15074894f, 49.88515f)
                && Was(steady, 0.37f, 8.892317f, 0.39530164f, 0.23067355f, 41.425865f) && Was(steady, 0.8f, 19.235413f, 0.21760967f, 0.35228732f, 30.34957f));

            // Pinned nodes: the camera reaches each at its time.
            var two = new[] { Node(0, 0) with { Time = 2f }, Node(8, 30) with { Time = 6f } };
            bool At(PathSampler path, float progress, CameraNode node) => Vec3.Distance(path.Sample(progress).Position, node.Position) < 1e-3f;
            foreach (bool constant in new[] { false, true })
            {
                var pinned = new PathSampler(two, constant, 10f);
                check($"two nodes pinned at 2 s and 6 s of 10 s show the first from 0 to 0.2 and the second from 0.6 to 1{(constant ? ", with constant speed" : "")}",
                    pinned.Pinned && At(pinned, 0f, two[0]) && At(pinned, 0.1f, two[0]) && At(pinned, 0.2f, two[0]) && !At(pinned, 0.4f, two[0]) && !At(pinned, 0.4f, two[1])
                    && At(pinned, 0.6f, two[1]) && At(pinned, 0.8f, two[1]) && At(pinned, 1f, two[1]));
            }
            var between = new[] { Node(0, 0) with { Time = 2f }, Node(3, 0), Node(19, 0) with { Time = 6f } };
            check("an unpinned node between pins takes its share of their time by distance with constant speed, and evenly without",
                Near(new PathSampler(between, true, 10f).NodeProgress(1), 0.2f + 0.4f * 3f / 19f, 1e-4f) && Near(new PathSampler(between, false, 10f).NodeProgress(1), 0.4f, 1e-6f));
            var ends = new[] { Node(0, 0), Node(3, 0) with { Time = 2.5f }, Node(4, 0), Node(19, 0) };
            var spread = new PathSampler(ends, false, 10f);
            check("unpinned ends count as pinned at 0 and at the duration, and the nodes after a pin share what is left evenly",
                spread.NodeProgress(0) == 0f && spread.NodeProgress(1) == 0.25f && Near(spread.NodeProgress(2), 0.625f, 1e-6f) && spread.NodeProgress(3) == 1f);
            // Pinned moments 2 s, 3 s and 2 s apart, turning one way: speed, acceleration and turn all carry on through the nodes between them.
            var smooth = new PathSampler(new[] { Node(0, 0) with { Time = 0f }, Node(10, 10) with { Time = 2f }, Node(18, 20) with { Time = 5f }, Node(26, 35) with { Time = 7f } }, false, 7f);
            float X(PathSampler path, float seconds) => path.Sample(seconds / 7f).Position.X;
            float Speed(PathSampler path, float seconds) => (X(path, seconds + 0.05f) - X(path, seconds - 0.05f)) / 0.1f;
            float Accel(float from, float to) => (Speed(smooth, to) - Speed(smooth, from)) / (to - from);
            float Yaw(float seconds) => smooth.Sample(seconds / 7f).Rotation.Y;
            float TurnAccel(float seconds) => (Yaw(seconds + 0.02f) - 2f * Yaw(seconds) + Yaw(seconds - 0.02f)) / 0.0004f;
            check("a pinned path's acceleration and turn carry on through its nodes",
                Math.Abs(Accel(1.75f, 2f) - Accel(2f, 2.25f)) < 0.3f && Math.Abs(TurnAccel(4.95f) - TurnAccel(5.05f)) < 0.05f * Math.Abs(TurnAccel(4.95f)));
            // A node between a 0.5 m/s segment and an 18 m/s one, where the smooth curve alone would run the camera backward.
            var lurch = new PathSampler(new[] { Node(0, 0) with { Time = 0f }, Node(10, 0) with { Time = 2f }, Node(12, 0) with { Time = 6f }, Node(30, 0) with { Time = 7f } }, false, 7f);
            check("a pinned path never stops or runs backward: at a node it keeps at least half the slower segment's speed",
                Speed(lurch, 2f) >= 0.25f && Speed(lurch, 6f) >= 0.25f && Enumerable.Range(1, 69).All(step => Speed(lurch, step * 0.1f) > 0f));
            var eased = new PathSampler(two, false, 10f, easeIn: true, easeOut: true);
            var easedPlain = new PathSampler(four, false, 10f, easeIn: true, easeOut: true);
            check("easing keeps a pinned path's progress and ticks at its nodes' moments; a path without pins eases its progress",
                eased.Progress(0.25f) == 0.25f && eased.NodeTimes().SequenceEqual(new[] { 0.2f, 0.6f })
                && easedPlain.Progress(0.25f) == 0.15625f && easedPlain.NodeTimes()[0] == 0f && easedPlain.NodeTimes()[3] == 1f);
            // The pinned path above, eased at either end or neither: the camera's speed and turn rate just inside its first and last nodes.
            PathSampler Ends(bool easeIn, bool easeOut) => new(new[] { Node(0, 0) with { Time = 0f }, Node(10, 0) with { Time = 2f }, Node(18, 20) with { Time = 5f },
                Node(26, 0) with { Time = 7f } }, false, 7f, easeIn, easeOut);
            float Rate(PathSampler path, float seconds, bool turn) => Step(path, seconds / 7f, (seconds + 0.01f) / 7f, turn) / 7f;
            var stops = Ends(true, true);
            var runs = Ends(false, false);
            check("Ease in and Ease out start and stop a pinned path's camera at its first and last nodes, in speed and in turn",
                Rate(stops, 0f, false) < 0.1f && Rate(stops, 6.99f, false) < 0.1f && Rate(stops, 6.99f, true) < 0.005f
                && Rate(runs, 0f, false) > 3f && Rate(runs, 6.99f, false) > 3f);
            var outOnly = Ends(false, true);
            check("Ease out alone leaves the start at speed, and the eased path never runs backward",
                Rate(outOnly, 0f, false) > 3f && Rate(outOnly, 6.99f, false) < 0.1f
                && Enumerable.Range(1, 69).All(step => Speed(stops, step * 0.1f) > 0f && Speed(outOnly, step * 0.1f) > 0f));
            // An eased end node's moment moves only as far as a smooth stop needs; the nodes between keep theirs.
            var quickEnd = new PathSampler(new[] { Node(0, 0) with { Time = 0f }, Node(10, 0) with { Time = 2f }, Node(20, 0) with { Time = 4f },
                Node(22, 0) with { Time = 6f } }, false, 10f, easeIn: true, easeOut: true);
            check("a camera reaching a short last segment fast stops on its node before the node's moment, and rests there through it",
                quickEnd.NodeProgress(1) == 0.2f && quickEnd.NodeProgress(2) == 0.4f && quickEnd.NodeProgress(3) > 0.4f && quickEnd.NodeProgress(3) < 0.6f
                && Vec3.Distance(quickEnd.Sample(0.6f).Position, new Vec3(22, 0, 0)) < 1e-3f);
            check("the timeline shows an eased end node at the moment it was placed, though the camera rests on it from earlier",
                quickEnd.NodeTimes()[3] == 0.6f && quickEnd.NodeProgress(3) < 0.6f);
            // A route that turns a corner at node 1 and doubles back at node 2.
            CameraNode At3(float x, float z, float time) => new(new Vec3(x, 0, z), Quat.Identity, 45f) { Time = time };
            var corner = new PathSampler(new[] { At3(0, 0, 0f), At3(10, 0, 2f), At3(15, 5, 3.4f), At3(15, 15, 5.4f), At3(5, 15, 7.4f) }, false, 7.4f);
            Vec3 Velocity(PathSampler path, float duration, float seconds)
                => (path.Sample((seconds + 0.05f) / duration).Position - path.Sample((seconds - 0.05f) / duration).Position) / 0.1f;
            // A long straight segment into a short turn: the old route kept its direction through node 1 but bent sharply after it.
            var bend = new PathSampler(new[] { At3(0, 0, 0f), At3(20, 0, 2f), At3(22, 2, 3f), At3(22, 22, 5f), At3(0, 30, 7f) }, false, 7f);
            var bendBefore = (Velocity(bend, 7f, 2f) - Velocity(bend, 7f, 1.75f)) / 0.25f;
            var bendAfter = (Velocity(bend, 7f, 2.25f) - Velocity(bend, 7f, 2f)) / 0.25f;
            check("a pinned path's route bends as smoothly through a node as between nodes",
                Vec3.Distance(bendBefore, bendAfter) < 0.2f * Math.Max(bendBefore.Length(), bendAfter.Length()));
            var hairpin = new PathSampler(new[] { At3(0, 0, 0f), At3(10, 0, 2f), At3(0, 1, 4f) }, false, 4f);
            check("the camera slows almost to a stop where the route doubles back at a node, and keeps its speed through a right angle",
                Velocity(hairpin, 4f, 2f).Length() < 1f && Velocity(corner, 7.4f, 2f).Length() > 2.5f);
            // A small turn between nodes 2 and 3 before a big quick turn after node 3.
            var windUp = new PathSampler(new[] { Node(0, 0) with { Time = 0f }, Node(10, 10) with { Time = 2f }, Node(20, 20) with { Time = 4f },
                Node(25, 170) with { Time = 5f } }, false, 5f);
            float Apart(Quat a, Quat b) => 2f * MathF.Acos(Math.Min(1f, MathF.Abs(Quat.Dot(Quat.Normalize(a), Quat.Normalize(b))))) * 180f / MathF.PI;
            var (node2, node3) = (Quat.CreateFromYawPitchRoll(10f * MathF.PI / 180f, 0, 0), Quat.CreateFromYawPitchRoll(20f * MathF.PI / 180f, 0, 0));
            check("between two nodes the camera turns from one node's view toward the other's, never away to wind up for a big turn after",
                Enumerable.Range(1, 19).All(step => windUp.Sample((2f + step * 0.1f) / 5f).Rotation is var turn
                    && Apart(turn, node2) + Apart(turn, node3) - Apart(node2, node3) < 1f));
            var slowEnd = new PathSampler(new[] { Node(0, 0) with { Time = 0f }, Node(10, 0) with { Time = 2f }, Node(10.5f, 0) with { Time = 6f },
                Node(20, 0) with { Time = 7f } }, false, 10f, easeIn: false, easeOut: true);
            check("a camera reaching a long last segment slowly takes at most half as long again to ease onto its node",
                slowEnd.NodeProgress(2) == 0.6f && slowEnd.NodeProgress(3) > 0.7f && slowEnd.NodeProgress(3) <= 0.75f + 1e-6f);
        }

        // A camera path's pinned times as its duration changes, nodes placed at a time, and CameraPaths.json.
        {
            CameraNode At(float x, float? time = null) => new(new Vec3(x, 0, 0), Quat.Identity, 45f, time);
            var path = new CameraPath { Duration = 10f };
            path.Nodes.AddRange(new[] { At(0, 2f), At(5), At(9, 6f) });
            path.SetDuration(20f);
            check("a longer duration moves the pinned times with it, so each keeps its share, and leaves an unpinned node unpinned",
                path.Duration == 20f && path.Nodes[0].Time == 4f && path.Nodes[1].Time == null && path.Nodes[2].Time == 12f);
            path.SetDuration(500f);
            check("the duration stops at 310 s, and the times keep their shares of it", path.Duration == 310f && path.Nodes[0].Time == 62f && path.Nodes[2].Time == 186f);

            var even = new CameraPath { Duration = 10f };
            even.Nodes.AddRange(new[] { At(0), At(1), At(2) });
            int middle = even.Place(At(7), 3f, constantSpeed: false);
            check("a node placed at 3 s goes in after the node the camera reaches at 0 s and before the one at 5 s",
                middle == 1 && even.Nodes[1].Position.X == 7f && even.Nodes[1].Time == 3f && even.Duration == 10f);
            int late = even.Place(At(8), 12.5f, constantSpeed: false);
            check("a node placed past the end goes last and makes the path that long", late == 4 && even.Duration == 12.5f
                && even.Moments(false).Select(moment => MathF.Round(moment, 3)).SequenceEqual(new[] { 0f, 3f, 6.167f, 9.333f, 12.5f }));

            var library = new PathLibrary(new List<CameraPath> { path, new CameraPath { Name = "Waterfall dolly" } }, 0, 1, new PathOptions { Loop = true });
            string text = PathFile.Write(library);
            var read = PathFile.Read(text, out bool gaveIds);
            check("a saved library reads back with its times, and an unpinned node has no Time in the file",
                !gaveIds && read.Paths.Count == 2 && read.Paths[0].Nodes.Select(node => node.Time).SequenceEqual(new float?[] { 62f, null, 186f })
                && read.Paths[0].Duration == 310f && read.Paths[1].Name == "Waterfall dolly" && read.Active == 0 && read.Node == 1 && read.Options.Loop
                && text.Split("\"Time\"").Length == 3);
            const string old = """
                { "Paths": [ { "Duration": 12, "Nodes": [ { "Position": [1, 2, 3], "Rotation": [0, 0, 0, 1], "Fov": 50 } ] } ], "ActivePath": 0, "ActiveNode": 0 }
                """;
            var before = PathFile.Read(old, out bool given);
            check("a file from before nodes had times loads, its node unpinned and its path given an Id",
                given && before.Paths[0].Nodes.Single() is { Time: null, Fov: 50f } && before.Paths[0].Id.Length == 8 && before.Paths[0].Duration == 12f);
            check("a time past the path's end reads as its end, and a time that is not a number fails the read",
                PathFile.Read(old.Replace("\"Fov\": 50", "\"Fov\": 50, \"Time\": 40"), out _).Paths[0].Nodes[0].Time == 12f
                && Fails(() => PathFile.Read(old.Replace("\"Fov\": 50", "\"Fov\": 50, \"Time\": \"NaN\""), out _)));
        }
    }
}
