using CameraTools;

internal static class ReplayTests
{
    public static void Run(Action<string, bool> check)
    {
        // A replay's timeline, which character is on the field, and the Replays tab's words.
        {
            var timeline = new Timeline<string>();
            timeline.Add(1f, "a");
            timeline.Add(1.1f, "b");
            timeline.Add(2f, "c");
            check("a timeline finds the last sample at or before a time, and none before its first",
                timeline.IndexAt(0.5f) == -1 && timeline.IndexAt(1f) == 0 && timeline.IndexAt(1.05f) == 0 && timeline.IndexAt(1.5f) == 1 && timeline.IndexAt(9f) == 2);
            check("a sample blends toward the next one within a quarter second",
                timeline.Sample(1.05f, out var a, out var b, out float blend) && a == "a" && b == "b" && Math.Abs(blend - 0.5f) < 1e-4f);
            check("a sample holds across a longer gap, holds the first sample before it, and there is none on an empty timeline",
                timeline.Sample(1.5f, out a, out b, out blend) && a == "b" && b == "b" && blend == 0f
                && timeline.Sample(0.5f, out a, out b, out blend) && a == "a" && b == "a" && blend == 0f && !new Timeline<string>().Sample(1f, out _, out _, out _));

            var kaeya = (Name: "Kaeya", Poses: new Timeline<int>());
            var noel = (Name: "Noel", Poses: new Timeline<int>());
            foreach (float time in new[] { 0f, 0.5f, 1f, 4f })
                kaeya.Poses.Add(time, 0);
            foreach (float time in new[] { 1.2f, 2f, 3.9f })
                noel.Poses.Add(time, 0);
            check("a timeline's sample after and before a time, past one taken at that time, and none past its ends",
                timeline.After(1f) == 1.1f && timeline.After(1.05f) == 1.1f && timeline.After(2f) == null && timeline.Before(1.1f) == 1f
                && timeline.Before(1.05f) == 1f && timeline.Before(1f) == null && timeline.Before(9f) == 2f);
            string OnField(float time) => Timeline<int>.Latest(new[] { kaeya, noel }.Select(each => Tuple.Create(each.Name, each.Poses)), each => each.Item2, time)?.Item1;
            check("the character on the field is the one recorded most recently, through a hitch in its recording, and the first one before any pose",
                OnField(0.8f) == "Kaeya" && OnField(3.5f) == "Noel" && OnField(4.1f) == "Kaeya" && OnField(-0.1f) == "Kaeya");
            var party = new[] { kaeya.Poses, noel.Poses };
            check("a frame step goes to the next or last frame of any character, and stays at either end",
                EditTimeline.Step(party, 1f, 1) == 1.2f && EditTimeline.Step(party, 1.2f, -1) == 1f && EditTimeline.Step(party, 3.9f, 1) == 4f
                && EditTimeline.Step(party, 4f, 1) == 4f && EditTimeline.Step(party, 0f, -1) == 0f && EditTimeline.Step(Array.Empty<Timeline<int>>(), 2f, 1) == 2f);
            check("the party switches where another character becomes the one recorded last", EditTimeline.Switches(party).SequenceEqual(new[] { 1.2f, 4f }));
            check("before any pose, the first character is the one recorded first, whatever the order of the tracks",
                Timeline<int>.Latest(new[] { noel, kaeya }.Select(each => Tuple.Create(each.Name, each.Poses)), each => each.Item2, -1f)?.Item1 == "Kaeya"
                && Timeline<int>.Latest(Array.Empty<Tuple<string, Timeline<int>>>(), each => each.Item2, 1f) == null);
        }
        {
            var calls = new[]
            {
                CallTarget.Of(CallKind.Float, 0, 5, null), CallTarget.Of(CallKind.Float, 0, 5, null),
                CallTarget.Of(CallKind.KeywordOn, 0, 0, "_RIM"), CallTarget.Of(CallKind.KeywordOff, 0, 0, "_RIM"),
                CallTarget.Of(CallKind.Swap, 1, 0, null), CallTarget.Of(CallKind.KeywordOn, 1, 0, "_HIT"), CallTarget.Of(CallKind.Swap, 1, 0, null),
                CallTarget.Of(CallKind.Float, 1, 5, null), CallTarget.Of(CallKind.CustomFloat, 1, 5, null), CallTarget.Of(CallKind.Color, 0, 5, null),
                CallTarget.Of(CallKind.KeywordIdOn, 2, 7, null), CallTarget.Of(CallKind.KeywordIdOff, 2, 7, null),
            };
            string Live(int count, bool swaps) => string.Join(",", LookCalls.Live(count, index => calls[index], swaps));
            check("a seek repeats the last call on each target, none from before a slot's last swap, and a renderer's calls whatever its material slots do",
                Live(10, swaps: true) == "1,3,6,7,8,9" && Live(12, swaps: true) == "1,3,6,7,8,9,11");
            check("a character's swaps do not run, so they hide nothing, and a seek to an earlier call repeats only the calls up to it",
                Live(10, swaps: false) == "1,3,5,6,7,8,9" && Live(4, swaps: true) == "1,3" && Live(0, swaps: true) == "");
        }
        {
            var moments = new[] { 0.5f, 3f, 3.08f, 8f };
            check("the node at the playhead is the nearest within 0.1 s, and there is none further off",
                EditTimeline.NodeAt(moments, 3.05f) == 2 && EditTimeline.NodeAt(moments, 2.95f) == 1 && EditTimeline.NodeAt(moments, 3.2f) == -1);
            check("the next and previous nodes go past the one at the playhead, and there are none past the ends",
                EditTimeline.Neighbour(moments, 3.08f, 1) == 3 && EditTimeline.Neighbour(moments, 3.085f, 1) == 3 && EditTimeline.Neighbour(moments, 3f, -1) == 0
                && EditTimeline.Neighbour(moments, 8f, 1) == -1 && EditTimeline.Neighbour(moments, 0.5f, -1) == -1);
            check("holding a frame step scrubs at half speed, doubles every 0.75 s and stops at 16 times",
                EditTimeline.ScrubRate(0f) == 0.5f && EditTimeline.ScrubRate(0.75f) == 1f && EditTimeline.ScrubRate(3f) == 8f && EditTimeline.ScrubRate(10f) == 16f);
            check("the timeline's line names the replay, the playhead and the duration, and whether it plays",
                EditTimeline.Meta("Replay 1", 6.126f, 18.44f, false) == "Replay 1 · 6.13 / 18.4 s · paused" && EditTimeline.Meta("Replay 2", 0f, 5f, true) == "Replay 2 · 0.00 / 5.0 s · playing");
            check("the mode line names the path, its nodes and the camera, and a frozen world",
                EditTimeline.Mode("Path 1", 8, false, ReplayWorld.Running) == "Path 1 · 8 nodes · free camera"
                && EditTimeline.Mode("Waterfall dolly", 1, true, ReplayWorld.Frozen) == "Waterfall dolly · 1 node · looking through the path · world frozen");
        }
        check("a character's name is the end of its root's name", ReplayText.CharacterName("Avatar_Girl_Claymore_Noel(Clone)") == "Noel"
            && ReplayText.CharacterName("Avatar_Male_Sword_Kaeya") == "Kaeya" && ReplayText.CharacterName("Paimon") == "Paimon");
        check("a replay's line gives its length, its party and its enemies, leaving out what it has none of",
            ReplayText.Note(18.44f, new[] { "Kaeya", "Noel" }, 6) == "18.4 s · Kaeya, Noel · 6 enemies"
            && ReplayText.Note(2f, new[] { "Lisa" }, 1) == "2.0 s · Lisa · 1 enemy" && ReplayText.Note(2f, Array.Empty<string>(), 0) == "2.0 s");
        check("a new replay is numbered after the highest number, so a deleted one's number is not taken again while a later one is there",
            ReplayText.NextName(new[] { "Replay 1", "Replay 3" }) == "Replay 4" && ReplayText.NextName(Array.Empty<string>()) == "Replay 1");
        check("the recorded toast names the linked path", ReplayText.Recorded("Replay 3", 18.44f, "Waterfall dolly") == "Replay 3 recorded · 18.4 s · plays with Waterfall dolly"
            && ReplayText.Recorded("Replay 2", 5f, null) == "Replay 2 recorded · 5.0 s");
        check("a linked replay starts its offset into the path, holds its first frame before and its last frame after",
            ReplayText.LinkedTime(1f, 2f, 10f) == 0f && ReplayText.LinkedTime(5f, 2f, 10f) == 3f && ReplayText.LinkedTime(30f, 2f, 10f) == 10f);
    }
}
