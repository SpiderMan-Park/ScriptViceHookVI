using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;

namespace Sample;

public enum Pool : uint { Ped, Vehicle, Object }

public interface ITickScript
{
    string? OnTick(Tick tick);
}

internal sealed class Slot(ITickScript script, string name)
{
    internal ITickScript? Script = script;
    internal readonly string Name = name;
    internal ulong Due = 1;
    internal bool Notified;
}

// A ref struct cannot be captured, boxed or retained on a script object.
public readonly unsafe ref struct Tick
{
    public ulong Number { get; }
    public uint Build { get; }
    private readonly Slot slot;
    private readonly Frame* frame;

    internal Tick(ulong number, uint build, Slot slot, Frame* frame)
    {
        Number = number;
        Build = build;
        this.slot = slot;
        this.frame = frame;
    }

    public int? Count(Pool pool)
    {
        if (frame == null || (uint)pool > (uint)Pool.Object) return null;
        int result = frame->Count((uint)pool);
        return result >= 0 ? result : null;
    }

    public bool TryNotify(string message, int milliseconds = 2000)
    {
        if (frame == null || slot.Notified || milliseconds < 1 || milliseconds > 10000)
            return false;
        slot.Notified = frame->Send(message, milliseconds);
        return slot.Notified;
    }

    public void AfterTicks(int delay)
    {
        if (delay < 1 || delay > 36000) throw new ArgumentOutOfRangeException(nameof(delay));
        slot.Due = Number + (ulong)delay;
    }
}

[StructLayout(LayoutKind.Sequential)]
internal unsafe struct Frame
{
    internal uint Size, Version;
    internal delegate* unmanaged<uint, int> Count;
    internal delegate* unmanaged<byte*, int, int, int> Notify;
    internal delegate* unmanaged<byte*, int, int> Log;
    internal delegate* unmanaged<int> Blocked;

    private static readonly UTF8Encoding Utf8 = new(false, true);

    internal bool Send(string text, int duration = 0)
    {
        int capacity = duration == 0 ? 1024 : 256;
        if (string.IsNullOrEmpty(text) || text.Length > capacity || text.Contains('\0')) return false;
        byte* buffer = stackalloc byte[capacity];
        int written;
        try
        {
            if (Utf8.GetByteCount(text) > capacity) return false;
            written = Utf8.GetBytes(text.AsSpan(), new Span<byte>(buffer, capacity));
        }
        catch (EncoderFallbackException) { return false; }
        return (duration == 0 ? Log(buffer, written) : Notify(buffer, written, duration)) == 1;
    }
}

public static unsafe class Entry
{
    // Keep the original Script.cs source contract intact.
    private sealed class Legacy : ITickScript
    {
        private readonly Script script = new();
        public string? OnTick(Tick tick) => script.OnTick(tick.Number, tick.Build);
    }

    private static List<Slot>? slots;

    private static void Report(Frame* frame, string name, string phase, Exception ex)
    {
        if (!frame->Send($"CSharpBridge [{name}] {phase} failed ({ex.GetType().Name})"))
            frame->Send("CSharpBridge: script failed");
    }

    private static void Disable(Slot slot, Frame* frame)
    {
        var current = slot.Script;
        slot.Script = null;
        if (current is IDisposable disposable)
        {
            try { disposable.Dispose(); }
            catch (Exception ex) { Report(frame, slot.Name, "dispose", ex); }
        }
    }

    private static int Start(Frame* frame)
    {
        var extras = typeof(Entry).Assembly.GetTypes()
            .Where(t => t != typeof(Legacy) && t.IsClass && !t.IsAbstract &&
                        !t.ContainsGenericParameters && typeof(ITickScript).IsAssignableFrom(t))
            .OrderBy(t => t.FullName, StringComparer.Ordinal).ToArray();
        if (extras.Length >= 16)
        {
            frame->Send("CSharpBridge: more than 16 scripts, refusing an ambiguous subset");
            return -1;
        }
        var loaded = new List<Slot>(extras.Length + 1);
        foreach (var type in extras.Prepend(typeof(Legacy)))
        {
            string name = type == typeof(Legacy) ? "Script" : type.Name;
            try
            {
                var script = (ITickScript)Activator.CreateInstance(type, nonPublic: true)!;
                loaded.Add(new Slot(script, name));
            }
            catch (Exception ex) { Report(frame, name, "start", ex); }
        }
        if (loaded.Count == 0) return -1;
        slots = loaded;
        return 0;
    }

    [UnmanagedCallersOnly]
    public static int DispatchV2(int kind, ulong number, uint build, void* pointer)
    {
        try
        {
            var frame = (Frame*)pointer;
            if (frame == null || frame->Size != sizeof(Frame) || frame->Version != 2 ||
                frame->Count == null || frame->Notify == null || frame->Log == null ||
                frame->Blocked == null) return -1;
            if (kind == 0 && slots == null) return Start(frame);
            if (slots == null) return -1;
            if (kind == 2)
            {
                for (int i = slots.Count - 1; i >= 0; i--) Disable(slots[i], frame);
                slots = null;
                return 0;
            }
            if (kind != 1) return -1;
            foreach (var slot in slots)
            {
                if (slot.Script == null || slot.Due > number) continue;
                if (frame->Blocked() != 0) break;
                slot.Notified = false;
                try
                {
                    string? text = slot.Script.OnTick(new Tick(number, build, slot, frame));
                    if (!string.IsNullOrEmpty(text) && !frame->Send(text))
                        throw new ArgumentException("Invalid log text");
                }
                catch (Exception ex)
                {
                    Report(frame, slot.Name, "tick", ex);
                    Disable(slot, frame);
                }
            }
            return 0;
        }
        catch (Exception)
        {
            // No managed exception may cross the native boundary.
            return -1;
        }
    }
}
