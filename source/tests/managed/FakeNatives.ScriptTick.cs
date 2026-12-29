using System.Collections.Concurrent;
using System.Runtime.InteropServices;
using ScriptBridge;

namespace ECS3DManagedTests;

// Keeps the last needs reported for each handle. Concurrent, since a test outside the serial collection can
// create a script while these are installed.
internal static unsafe class FakeScriptTickNatives
{
  internal static readonly ConcurrentDictionary<int, TickNeeds> Needs = new();

  [UnmanagedCallersOnly]
  private static void SetTickNeeds(int handle, int needs) => Needs[handle] = (TickNeeds)needs;

  internal static ScriptTickBindings Make() => new() { setTickNeeds = &SetTickNeeds };
}
