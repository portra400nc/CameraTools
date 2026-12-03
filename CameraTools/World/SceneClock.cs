using System.Runtime.InteropServices;
using MelonLoader;
using MelonLoader.NativeUtils;
using UnityEngine;

namespace CameraTools
{
    // Machinery in newer regions, such as Nod-Krai's and Snezhnaya's gears and wheels, turns on MonoLiteMachineGearAnim,
    // which samples a curve at a wall clock (the server's, the scene's or the local time) so every player sees the same
    // angle. Time.timeScale never reaches that clock, so a paused game kept them turning. The hook on the sampler
    // (EHFMMPFPBOK.DHDFMAGKMOA, which inlines the clock read) holds those clocks back by the time the game speed took
    // away, so they follow the game's own time. At game speed 1 with no capture running, nothing is added to the lag.
    internal static class SceneClock
    {
        private const int SampleRva = 0xBC523D0, ClockRva = 0xBC522B0;
        private const string SampleBytes = "5657534883ec500f297c24400f297424", ClockBytes = "4883ec2889ca803dc2c4bff9000f85b5";
        // EHFMMPFPBOK.GEGHDDNCOHM: Server 0, Local 1, Scene 2, Self 3. Self is the component's own stamp, which the
        // sampler reads as given.
        private const int Self = 3;

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate float SampleCall(int source, uint cycleMs, uint cycles, IntPtr curve, ulong stamp, IntPtr method);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate ulong ClockCall(int source, IntPtr method);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
        private static extern IntPtr GetModuleHandleW(string name);

        private static bool tried;
        private static NativeHook<SampleCall> sample;
        private static ClockCall clock;
        private static SampleCall detour;
        // Per clock (Server, Local, Scene): its reading at the last frame, how far the game's time is behind it in
        // milliseconds, and the stamp the sampler gets this frame. Each lag grows by the clock's own step less the
        // game's, so a paused game holds the stamp exactly.
        private static readonly ulong[] last = new ulong[Self];
        private static readonly double[] lag = new double[Self];
        private static readonly long[] stamps = new long[Self];

        public static void Update()
        {
            if (!tried && ReplayHooks.Attached)
                Attach();
            if (sample == null)
                return;
            bool held = Time.timeScale != 1f || Time.captureFramerate != 0;
            for (int source = 0; source < Self; source++)
            {
                ulong now = clock(source, IntPtr.Zero);
                if (held && last[source] != 0 && now != 0)
                    lag[source] += (long)(now - last[source]) - Time.deltaTime * 1000.0;
                last[source] = now;
                stamps[source] = (long)now - (long)Math.Round(lag[source]);
            }
        }

        private static float Sample(int source, uint cycleMs, uint cycles, IntPtr curve, ulong stamp, IntPtr method)
        {
            if (source < 0 || source >= Self || lag[source] == 0 || stamps[source] <= 0)
                return sample.Trampoline(source, cycleMs, cycles, curve, stamp, method);
            return sample.Trampoline(Self, cycleMs, cycles, curve, (ulong)stamps[source], method);
        }

        private static void Attach()
        {
            tried = true;
            IntPtr module = GetModuleHandleW("GenshinImpact.exe");
            string sampleFound = Read(module + SampleRva, SampleBytes.Length / 2), clockFound = Read(module + ClockRva, ClockBytes.Length / 2);
            if (sampleFound != SampleBytes || clockFound != ClockBytes)
            {
                Melon<CameraTools>.Logger.Warning($"Scene clock: not hooked, the game's code differs (sampler {sampleFound}, clock {clockFound}). Machinery keeps turning while paused.");
                return;
            }
            try
            {
                clock = Marshal.GetDelegateForFunctionPointer<ClockCall>(module + ClockRva);
                detour = Sample;
                sample = new NativeHook<SampleCall>(module + SampleRva, Marshal.GetFunctionPointerForDelegate(detour));
                sample.Attach();
                Melon<CameraTools>.Logger.Msg("Scene clock: hooked, machinery follows the game speed.");
            }
            catch (Exception e)
            {
                Melon<CameraTools>.Logger.Warning($"Scene clock: hook failed ({e.Message}).");
            }
        }

        private static string Read(IntPtr at, int count)
        {
            var bytes = new byte[count];
            Marshal.Copy(at, bytes, 0, count);
            return Convert.ToHexString(bytes).ToLowerInvariant();
        }
    }
}
