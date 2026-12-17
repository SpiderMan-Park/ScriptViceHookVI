using System;
using System.Runtime.InteropServices;
using System.Text;

namespace Sample;

public static class Entry
{
    private static Script? script;

    // Called serially by the ASI. The destination is valid only during this call.
    [UnmanagedCallersOnly]
    public static unsafe int Dispatch(int kind, ulong tick, uint build, byte* destination, int capacity)
    {
        try
        {
            switch (kind)
            {
                case 0 when script is null:
                    script = new Script();
                    return 0;
                case 1 when script is not null:
                    string? message = script.OnTick(tick, build);
                    if (string.IsNullOrEmpty(message)) return 0;
                    if (destination == null || capacity <= 0 || message.Contains('\0')) return -1;
                    return Encoding.UTF8.GetBytes(message.AsSpan(), new Span<byte>(destination, capacity));
                case 2:
                    script = null;
                    return 0;
                default:
                    return -1;
            }
        }
        catch (Exception)
        {
            // No managed exception may propagate across an unmanaged entry point.
            return -1;
        }
    }
}
