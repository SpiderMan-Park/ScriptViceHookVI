namespace Sample;

// Edit this file and rebuild. Keep tick work short and synchronous.
internal sealed class Script
{
    private ulong calls;

    public string? OnTick(ulong tick, uint build)
    {
        ++calls;
        if (calls == 1 || calls % 600 == 0)
            return $"C# tick {tick} | build {build} | calls {calls}";
        return null;
    }
}
