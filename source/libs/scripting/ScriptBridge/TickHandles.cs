using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;

namespace ScriptBridge;

// Mirrors TickNeed in ScriptRuntime.h.
[Flags]
internal enum TickNeeds
{
    None = 0,
    FixedUpdate = 1,
    VariableUpdate = 2,
    EnterContact = 4,
    StayContact = 8
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct ScriptTickBindings
{
    public delegate* unmanaged<int, int, void> setTickNeeds;
}

// The integer names the native side ticks instances by, and what it is told each one needs. A handle is never
// reused, so one kept past its instance names nothing.
internal static unsafe class TickHandles
{
    internal sealed record Entry(string Uuid, string ClassName, string Key, ScriptInstance Instance);

    private static readonly Dictionary<int, Entry> _byHandle = new();
    private static readonly Dictionary<string, int> _byKey = new();
    private static int _lastHandle;

    internal static void Add(string uuid, string className, string key, ScriptInstance instance)
    {
        Remove(key);

        var handle = ++_lastHandle;
        _byHandle[handle] = new Entry(uuid, className, key, instance);
        _byKey[key] = handle;
        instance.TickNeedsChanged = () => Report(handle, instance.tickNeeds);
        Report(handle, instance.tickNeeds);
    }

    // 0, the handle of nothing, when no instance is registered under the key.
    internal static int Of(string key) => _byKey.GetValueOrDefault(key);

    internal static bool TryGet(int handle, out Entry entry) => _byHandle.TryGetValue(handle, out entry!);

    // A faulted instance is never ticked again, whatever timers it goes on to schedule.
    internal static void Silence(string key)
    {
        if (_byKey.TryGetValue(key, out var handle))
        {
            _byHandle[handle].Instance.TickNeedsChanged = null;
            Report(handle, TickNeeds.None);
        }
    }

    internal static void Remove(string key)
    {
        Silence(key);
        if (_byKey.Remove(key, out var handle))
        {
            _byHandle.Remove(handle);
        }
    }

    internal static void Clear()
    {
        foreach (var key in new List<string>(_byKey.Keys))
        {
            Remove(key);
        }
    }

    // Null outside the engine, where there is no native side to tell.
    private static void Report(int handle, TickNeeds needs)
    {
        if (NativeBindings.ScriptTick.setTickNeeds != null)
        {
            NativeBindings.ScriptTick.setTickNeeds(handle, (int)needs);
        }
    }
}
