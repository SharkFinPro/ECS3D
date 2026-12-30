using System;
using System.Runtime.InteropServices;
using ScriptBridge;
using static ECS3DManagedTests.FakeNatives;

namespace ECS3DManagedTests;

internal static unsafe class FakeParticleEmitterNatives
{
  [UnmanagedCallersOnly]
  private static IntPtr EmitterGetEffectUuid(IntPtr u)
  {
    Rec("ParticleEmitter.getEffectUUID", u);
    return Get<IntPtr>("ParticleEmitter.getEffectUUID");
  }

  [UnmanagedCallersOnly]
  private static byte EmitterSetEffectUuid(IntPtr u, IntPtr asset)
  {
    Rec("ParticleEmitter.setEffectUUID", u, asset);
    return Flag("ParticleEmitter.setEffectUUID");
  }

  [UnmanagedCallersOnly]
  private static byte EmitterGetPlaying(IntPtr u)
  {
    Rec("ParticleEmitter.getPlaying", u);
    return Flag("ParticleEmitter.getPlaying");
  }

  [UnmanagedCallersOnly]
  private static void EmitterSetPlaying(IntPtr u, byte value) => Rec("ParticleEmitter.setPlaying", u, value);

  [UnmanagedCallersOnly]
  private static void EmitterRestart(IntPtr u) => Rec("ParticleEmitter.restart", u);

  [UnmanagedCallersOnly]
  private static uint EmitterGetRestartSequence(IntPtr u)
  {
    Rec("ParticleEmitter.getRestartSequence", u);
    return Get<uint>("ParticleEmitter.getRestartSequence");
  }

  [UnmanagedCallersOnly]
  private static float EmitterGetSpeed(IntPtr u)
  {
    Rec("ParticleEmitter.getSpeed", u);
    return Get<float>("ParticleEmitter.getSpeed");
  }

  [UnmanagedCallersOnly]
  private static void EmitterSetSpeed(IntPtr u, float value) => Rec("ParticleEmitter.setSpeed", u, value);

  [UnmanagedCallersOnly]
  private static byte EmitterGetPlayOnStart(IntPtr u)
  {
    Rec("ParticleEmitter.getPlayOnStart", u);
    return Flag("ParticleEmitter.getPlayOnStart");
  }

  [UnmanagedCallersOnly]
  private static void EmitterSetPlayOnStart(IntPtr u, byte value) => Rec("ParticleEmitter.setPlayOnStart", u, value);

  [UnmanagedCallersOnly]
  private static byte EmitterGetDestroyWhenFinished(IntPtr u)
  {
    Rec("ParticleEmitter.getDestroyWhenFinished", u);
    return Flag("ParticleEmitter.getDestroyWhenFinished");
  }

  [UnmanagedCallersOnly]
  private static void EmitterSetDestroyWhenFinished(IntPtr u, byte value) =>
    Rec("ParticleEmitter.setDestroyWhenFinished", u, value);

  [UnmanagedCallersOnly]
  private static byte EmitterHas(IntPtr u)
  {
    Rec("ParticleEmitter.has", u);
    return Flag("ParticleEmitter.has");
  }

  [UnmanagedCallersOnly]
  private static byte EmitterGetHiddenFromOwnCamera(IntPtr u)
  {
    Rec("ParticleEmitter.getHiddenFromOwnCamera", u);
    return Flag("ParticleEmitter.getHiddenFromOwnCamera");
  }

  [UnmanagedCallersOnly]
  private static void EmitterSetHiddenFromOwnCamera(IntPtr u, byte value) =>
    Rec("ParticleEmitter.setHiddenFromOwnCamera", u, value);

  [UnmanagedCallersOnly]
  private static ulong EmitterGetVisibleToPlayers(IntPtr u)
  {
    Rec("ParticleEmitter.getVisibleToPlayers", u);
    return Get<ulong>("ParticleEmitter.getVisibleToPlayers");
  }

  [UnmanagedCallersOnly]
  private static void EmitterSetVisibleToPlayers(IntPtr u, ulong value) =>
    Rec("ParticleEmitter.setVisibleToPlayers", u, value);

  internal static ParticleEmitterBindings Make() => new()
  {
    getEffectUUID = &EmitterGetEffectUuid,
    setEffectUUID = (delegate* unmanaged<IntPtr, IntPtr, bool>)(void*)
      (delegate* unmanaged<IntPtr, IntPtr, byte>)&EmitterSetEffectUuid,
    getPlaying = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&EmitterGetPlaying,
    setPlaying = (delegate* unmanaged<IntPtr, bool, void>)(void*)
      (delegate* unmanaged<IntPtr, byte, void>)&EmitterSetPlaying,
    restart = &EmitterRestart,
    getRestartSequence = &EmitterGetRestartSequence,
    getSpeed = &EmitterGetSpeed,
    setSpeed = &EmitterSetSpeed,
    getPlayOnStart =
      (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&EmitterGetPlayOnStart,
    setPlayOnStart = (delegate* unmanaged<IntPtr, bool, void>)(void*)
      (delegate* unmanaged<IntPtr, byte, void>)&EmitterSetPlayOnStart,
    getDestroyWhenFinished = (delegate* unmanaged<IntPtr, bool>)(void*)
      (delegate* unmanaged<IntPtr, byte>)&EmitterGetDestroyWhenFinished,
    setDestroyWhenFinished = (delegate* unmanaged<IntPtr, bool, void>)(void*)
      (delegate* unmanaged<IntPtr, byte, void>)&EmitterSetDestroyWhenFinished,
    has = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&EmitterHas,
    getHiddenFromOwnCamera = (delegate* unmanaged<IntPtr, bool>)(void*)
      (delegate* unmanaged<IntPtr, byte>)&EmitterGetHiddenFromOwnCamera,
    setHiddenFromOwnCamera = (delegate* unmanaged<IntPtr, bool, void>)(void*)
      (delegate* unmanaged<IntPtr, byte, void>)&EmitterSetHiddenFromOwnCamera,
    getVisibleToPlayers = &EmitterGetVisibleToPlayers,
    setVisibleToPlayers = &EmitterSetVisibleToPlayers
  };
}
