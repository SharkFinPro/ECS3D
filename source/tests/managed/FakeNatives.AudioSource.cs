using System;
using System.Runtime.InteropServices;
using ScriptBridge;
using static ECS3DManagedTests.FakeNatives;

namespace ECS3DManagedTests;

internal static unsafe class FakeAudioSourceNatives
{
  private static byte Read(string name, IntPtr u)
  {
    Rec(name, u);
    return Flag(name);
  }

  private static float Number(string name, IntPtr u)
  {
    Rec(name, u);
    return Get<float>(name);
  }

  [UnmanagedCallersOnly]
  private static IntPtr GetClipUuid(IntPtr u)
  {
    Rec("AudioSource.getClipUUID", u);
    return Get<IntPtr>("AudioSource.getClipUUID");
  }

  [UnmanagedCallersOnly]
  private static byte SetClipUuid(IntPtr u, IntPtr asset)
  {
    Rec("AudioSource.setClipUUID", u, asset);
    return Flag("AudioSource.setClipUUID");
  }

  [UnmanagedCallersOnly]
  private static byte GetGroup(IntPtr u)
  {
    Rec("AudioSource.getGroup", u);
    return Get<byte>("AudioSource.getGroup");
  }

  [UnmanagedCallersOnly]
  private static void SetGroup(IntPtr u, byte value) => Rec("AudioSource.setGroup", u, value);

  [UnmanagedCallersOnly]
  private static byte GetLoop(IntPtr u) => Read("AudioSource.getLoop", u);

  [UnmanagedCallersOnly]
  private static void SetLoop(IntPtr u, byte value) => Rec("AudioSource.setLoop", u, value);

  [UnmanagedCallersOnly]
  private static float GetVolume(IntPtr u) => Number("AudioSource.getVolume", u);

  [UnmanagedCallersOnly]
  private static void SetVolume(IntPtr u, float value) => Rec("AudioSource.setVolume", u, value);

  [UnmanagedCallersOnly]
  private static float GetPitch(IntPtr u) => Number("AudioSource.getPitch", u);

  [UnmanagedCallersOnly]
  private static void SetPitch(IntPtr u, float value) => Rec("AudioSource.setPitch", u, value);

  [UnmanagedCallersOnly]
  private static byte GetSpatial(IntPtr u) => Read("AudioSource.getSpatial", u);

  [UnmanagedCallersOnly]
  private static void SetSpatial(IntPtr u, byte value) => Rec("AudioSource.setSpatial", u, value);

  [UnmanagedCallersOnly]
  private static float GetMinDistance(IntPtr u) => Number("AudioSource.getMinDistance", u);

  [UnmanagedCallersOnly]
  private static void SetMinDistance(IntPtr u, float value) => Rec("AudioSource.setMinDistance", u, value);

  [UnmanagedCallersOnly]
  private static float GetMaxDistance(IntPtr u) => Number("AudioSource.getMaxDistance", u);

  [UnmanagedCallersOnly]
  private static void SetMaxDistance(IntPtr u, float value) => Rec("AudioSource.setMaxDistance", u, value);

  [UnmanagedCallersOnly]
  private static byte GetPlayOnStart(IntPtr u) => Read("AudioSource.getPlayOnStart", u);

  [UnmanagedCallersOnly]
  private static void SetPlayOnStart(IntPtr u, byte value) => Rec("AudioSource.setPlayOnStart", u, value);

  [UnmanagedCallersOnly]
  private static byte GetPlaying(IntPtr u) => Read("AudioSource.getPlaying", u);

  [UnmanagedCallersOnly]
  private static void SetPlaying(IntPtr u, byte value) => Rec("AudioSource.setPlaying", u, value);

  [UnmanagedCallersOnly]
  private static void Restart(IntPtr u) => Rec("AudioSource.restart", u);

  [UnmanagedCallersOnly]
  private static uint GetRestartSequence(IntPtr u)
  {
    Rec("AudioSource.getRestartSequence", u);
    return Get<uint>("AudioSource.getRestartSequence");
  }

  [UnmanagedCallersOnly]
  private static byte Has(IntPtr u) => Read("AudioSource.has", u);

  // A native bool is a byte here, so those slots are retyped.
  private static delegate* unmanaged<IntPtr, bool> Getter(delegate* unmanaged<IntPtr, byte> fake) =>
    (delegate* unmanaged<IntPtr, bool>)(void*)fake;

  private static delegate* unmanaged<IntPtr, bool, void> Setter(delegate* unmanaged<IntPtr, byte, void> fake) =>
    (delegate* unmanaged<IntPtr, bool, void>)(void*)fake;

  internal static AudioSourceBindings Make() => new()
  {
    getClipUUID = &GetClipUuid,
    setClipUUID = (delegate* unmanaged<IntPtr, IntPtr, bool>)(void*)
      (delegate* unmanaged<IntPtr, IntPtr, byte>)&SetClipUuid,
    getGroup = &GetGroup,
    setGroup = &SetGroup,
    getLoop = Getter(&GetLoop),
    setLoop = Setter(&SetLoop),
    getVolume = &GetVolume,
    setVolume = &SetVolume,
    getPitch = &GetPitch,
    setPitch = &SetPitch,
    getSpatial = Getter(&GetSpatial),
    setSpatial = Setter(&SetSpatial),
    getMinDistance = &GetMinDistance,
    setMinDistance = &SetMinDistance,
    getMaxDistance = &GetMaxDistance,
    setMaxDistance = &SetMaxDistance,
    getPlayOnStart = Getter(&GetPlayOnStart),
    setPlayOnStart = Setter(&SetPlayOnStart),
    getPlaying = Getter(&GetPlaying),
    setPlaying = Setter(&SetPlaying),
    restart = &Restart,
    getRestartSequence = &GetRestartSequence,
    has = Getter(&Has)
  };
}
