using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO.MemoryMappedFiles;
using System.Runtime.InteropServices;
using System.Threading;

// One bounded leg, on the harness-owned foreground Starfield window only.
public sealed class MarathonInput
{
    [StructLayout(LayoutKind.Explicit, Size = 40)]
    struct Input {
        [FieldOffset(0)] public uint type;
        [FieldOffset(10)] public ushort scan;
        [FieldOffset(12)] public uint flags;
    }
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr hwnd, out int pid);
    [DllImport("user32.dll")] static extern bool IsIconic(IntPtr hwnd);
    [DllImport("user32.dll")] static extern short GetAsyncKeyState(int vk);
    [DllImport("user32.dll")] static extern uint SendInput(uint n, ref Input key, int size);

    readonly Process game;
    readonly IntPtr window;
    readonly Stack<ushort> held = new Stack<ushort>();

    public MarathonInput(int pid, long created, long hwnd) {
        game = Process.GetProcessById(pid);
        window = new IntPtr(hwnd);
        if (IntPtr.Size != 8 || game.StartTime.ToFileTimeUtc() != created ||
            !String.Equals(game.ProcessName, "Starfield", StringComparison.OrdinalIgnoreCase))
            throw new InvalidOperationException("Wrong game identity");
        CheckWindow();
        foreach (int vk in new[] { 0x10, 0x57, 0x41, 0x53, 0x44, 0x45 })
            if (Down(vk)) throw new InvalidOperationException("Movement or action key already held");
    }

    static bool Down(int vk) => (GetAsyncKeyState(vk) & 0x8000) != 0;
    void CheckWindow() {
        if (game.HasExited || window == IntPtr.Zero || GetForegroundWindow() != window || IsIconic(window) ||
            GetWindowThreadProcessId(window, out int pid) == 0 || pid != game.Id ||
            Down(0x11) || Down(0x12) || Down(0x5B) || Down(0x5C))
            throw new InvalidOperationException("Lost exclusive foreground gameplay");
    }
    static bool Send(ushort scan, bool up) {
        var input = new Input { type=1, scan=scan, flags=up ? 10u : 8u };
        return SendInput(1, ref input, Marshal.SizeOf<Input>()) == 1;
    }
    long Press(ushort scan, int vk) {
        CheckWindow();
        if (Down(vk) || !Send(scan, false)) throw new InvalidOperationException("Key busy or rejected");
        held.Push(scan);
        return Stopwatch.GetTimestamp();
    }
    void Release() {
        if (!Send(held.Peek(), true)) throw new InvalidOperationException("Key release failed");
        held.Pop();
    }

    public long[] Run(MemoryMappedViewAccessor view, string leg, bool lateral, double target, int sign) {
        bool sprint = leg == "board" || leg == "recovery" || leg == "ramp";
        long start, shift = 0, use = 0;
        try {
            start = Press(0x11, 'W');
            var clock = Stopwatch.StartNew();
            int previous = view.ReadInt32(0);
            long progress = 0;
            while (clock.ElapsedMilliseconds < (sprint ? 7000 : 15000)) {
                CheckWindow();
                var now = clock.ElapsedMilliseconds;
                int count = view.ReadInt32(0);
                if (count != previous) { previous = count; progress = now; }
                if (now - progress > 500) throw new InvalidOperationException("Stale observer");
                uint sample = view.ReadUInt32(48);
                if (sample == 0) throw new InvalidOperationException("Lost bay");
                if ((sample & 15) == 7) break;
                var distance = (int)((sample >> (lateral ? 4 : 18)) & 16383) - 8192;
                if (!sprint && (target - distance/100.0) * sign < 0.35) break;
                if (leg == "ramp" && distance/100.0 <= target) break;
                if (sprint && shift == 0 && now >= 180) shift = Press(0x2A, 0x10);
                if (leg == "board" && use == 0 && distance <= 220 && view.ReadUInt32(52) == 1) {
                    use = Press(0x12, 'E');
                    Thread.Sleep(160);
                    Release();
                }
                Thread.Sleep(4);
            }
        } finally {
            bool failed = false;
            while (held.Count > 0) if (!Send(held.Pop(), true)) failed = true;
            if (failed) throw new InvalidOperationException("Could not release course controls");
        }
        CheckWindow();
        if (Down('W') || Down(0x10) || Down('E')) throw new InvalidOperationException("Key still held");
        return new[] { start, shift, use, Stopwatch.GetTimestamp() };
    }
}
