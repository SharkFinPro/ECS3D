using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using ScriptBridge;
using static ECS3DManagedTests.FakeNatives;

namespace ECS3DManagedTests;

internal static unsafe class FakeEnvironmentNatives
{
  // Every sky handed to setSky, oldest first.
  internal static readonly List<(string Uuid, SkySettings Sky)> SkiesSet = new();

  [UnmanagedCallersOnly]
  private static byte GetSky(IntPtr u, SkySettings* sky)
  {
    Rec("Environment.getSky", u);
    if (FlagFor("Environment.has", u) == 0)
    {
      return 0;
    }

    *sky = Get<SkySettings>("Environment.getSky");
    return 1;
  }

  [UnmanagedCallersOnly]
  private static void SetSky(IntPtr u, SkySettings* sky)
  {
    Rec("Environment.setSky", u);
    SkiesSet.Add((Marshal.PtrToStringUTF8(u) ?? "", *sky));
  }

  [UnmanagedCallersOnly]
  private static byte Has(IntPtr u)
  {
    Rec("Environment.has", u);
    return FlagFor("Environment.has", u);
  }

  // A native bool is a byte here, so the slots are retyped.
  internal static EnvironmentBindings Make() => new()
  {
    getSky = (delegate* unmanaged<IntPtr, SkySettings*, bool>)(void*)
      (delegate* unmanaged<IntPtr, SkySettings*, byte>)&GetSky,
    setSky = &SetSky,
    has = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&Has
  };
}
