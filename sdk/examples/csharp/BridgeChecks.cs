// Only compiled in the separate offline test assembly.
using System;

namespace Sample;

internal sealed class BrokenStart : ITickScript
{
    public BrokenStart() => throw new InvalidOperationException();
    public string OnTick(Tick tick) => "unexpected";
}

internal sealed class BrokenTick : ITickScript, IDisposable
{
    public string OnTick(Tick tick) => throw new InvalidOperationException();
    public void Dispose() => throw new InvalidOperationException();
}

internal sealed class BadMessage : ITickScript
{
    public string OnTick(Tick tick) => new string('a', 1025);
}

internal sealed class BadDelay : ITickScript
{
    public string? OnTick(Tick tick)
    {
        tick.AfterTicks(0);
        return null;
    }
}

internal sealed class Observer : ITickScript
{
    public string OnTick(Tick tick)
    {
        var count = tick.Count(Pool.Vehicle);
        return $"Observer {tick.Number} {count ?? -1}";
    }
}

internal sealed class Pulse : ITickScript
{
    public string OnTick(Tick tick)
    {
        int? count = tick.Count(Pool.Vehicle);
        if (tick.Count(Pool.Object) != null ||
            tick.Count(Pool.Ped) != (count == null ? (int?)null : 0) ||
            tick.Build != 1794606036 ||
            tick.TryNotify("bad\0text") || tick.TryNotify("\ud800") ||
            tick.TryNotify("bad duration", 0) || tick.TryNotify(new string('a', 257)) ||
            tick.TryNotify("Pulse", 1250) != count.HasValue || tick.TryNotify("repeat"))
            throw new InvalidOperationException();
        tick.AfterTicks(3);
        return $"Pulse {tick.Number} {count ?? -1}";
    }
}
