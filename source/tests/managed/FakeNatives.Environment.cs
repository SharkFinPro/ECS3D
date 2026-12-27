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

  // Every fog handed to setFog, oldest first.
  internal static readonly List<(string Uuid, FogSettings Fog)> FogsSet = new();

  // When set, setFog stores what this returns as the object's fog, as the engine's clamping setter does.
  internal static Func<FogSettings, FogSettings>? StoreFog { get; set; }

  [UnmanagedCallersOnly]
  private static byte GetFog(IntPtr u, FogSettings* fog)
  {
    Rec("Environment.getFog", u);
    if (FlagFor("Environment.has", u) == 0)
    {
      return 0;
    }

    *fog = GetFor<FogSettings>("Environment.getFog", u);
    return 1;
  }

  [UnmanagedCallersOnly]
  private static void SetFog(IntPtr u, FogSettings* fog)
  {
    Rec("Environment.setFog", u);
    var uuid = Marshal.PtrToStringUTF8(u) ?? "";
    FogsSet.Add((uuid, *fog));
    if (StoreFog != null)
    {
      FakeNatives.Set($"Environment.getFog:{uuid}", StoreFog(*fog));
    }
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
    has = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&Has,
    getFog = (delegate* unmanaged<IntPtr, FogSettings*, bool>)(void*)
      (delegate* unmanaged<IntPtr, FogSettings*, byte>)&GetFog,
    setFog = &SetFog
  };
}
