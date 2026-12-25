using System;
using System.Runtime.InteropServices;
using ScriptBridge;
using static ECS3DManagedTests.FakeNatives;

namespace ECS3DManagedTests;

internal static unsafe class FakeAudioListenerNatives
{
  [UnmanagedCallersOnly]
  private static byte GetActive(IntPtr u)
  {
    Rec("AudioListener.getActive", u);
    return Flag("AudioListener.getActive");
  }

  [UnmanagedCallersOnly]
  private static void SetActive(IntPtr u, byte value) => Rec("AudioListener.setActive", u, value);

  [UnmanagedCallersOnly]
  private static byte Has(IntPtr u)
  {
    Rec("AudioListener.has", u);
    return Flag("AudioListener.has");
  }

  // A native bool is a byte here, so the slots are retyped.
  internal static AudioListenerBindings Make() => new()
  {
    getActive = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&GetActive,
    setActive = (delegate* unmanaged<IntPtr, bool, void>)(void*)(delegate* unmanaged<IntPtr, byte, void>)&SetActive,
    has = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&Has
  };
}
