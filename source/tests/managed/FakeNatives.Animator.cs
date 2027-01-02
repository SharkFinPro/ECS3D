using System;
using System.Runtime.InteropServices;
using ScriptBridge;
using static ECS3DManagedTests.FakeNatives;

namespace ECS3DManagedTests;

internal static unsafe class FakeAnimatorNatives
{
  [UnmanagedCallersOnly]
  private static byte Play(IntPtr u, IntPtr clip, float blend, float phase)
  {
    Rec("Animator.play", u, clip, blend, phase);
    return Flag("Animator.play");
  }

  [UnmanagedCallersOnly]
  private static byte PlayClip(IntPtr u, IntPtr clip, float blend, float phase)
  {
    Rec("Animator.playClip", u, clip, blend, phase);
    return Flag("Animator.playClip");
  }

  [UnmanagedCallersOnly]
  private static void Stop(IntPtr u, float blend) => Rec("Animator.stop", u, blend);

  [UnmanagedCallersOnly]
  private static void SetSpeed(IntPtr u, float speed) => Rec("Animator.setSpeed", u, speed);

  [UnmanagedCallersOnly]
  private static float GetSpeed(IntPtr u)
  {
    Rec("Animator.getSpeed", u);
    return Get<float>("Animator.getSpeed");
  }

  [UnmanagedCallersOnly]
  private static void SetPhase(IntPtr u, float phase, float seconds) => Rec("Animator.setPhase", u, phase, seconds);

  [UnmanagedCallersOnly]
  private static float GetPhase(IntPtr u)
  {
    Rec("Animator.getPhase", u);
    return Get<float>("Animator.getPhase");
  }

  [UnmanagedCallersOnly]
  private static void SetLoop(IntPtr u, byte loop) => Rec("Animator.setLoop", u, loop);

  [UnmanagedCallersOnly]
  private static byte GetLoop(IntPtr u)
  {
    Rec("Animator.getLoop", u);
    return Flag("Animator.getLoop");
  }

  [UnmanagedCallersOnly]
  private static IntPtr GetClipName(IntPtr u)
  {
    Rec("Animator.getClipName", u);
    return Get<IntPtr>("Animator.getClipName");
  }

  [UnmanagedCallersOnly]
  private static byte IsFinished(IntPtr u)
  {
    Rec("Animator.isFinished", u);
    return Flag("Animator.isFinished");
  }

  [UnmanagedCallersOnly]
  private static byte Has(IntPtr u)
  {
    Rec("Animator.has", u);
    return Flag("Animator.has");
  }

  // A native bool is a byte here, so those slots are retyped.
  internal static AnimatorBindings Make() => new()
  {
    play = (delegate* unmanaged<IntPtr, IntPtr, float, float, bool>)(void*)
      (delegate* unmanaged<IntPtr, IntPtr, float, float, byte>)&Play,
    playClip = (delegate* unmanaged<IntPtr, IntPtr, float, float, bool>)(void*)
      (delegate* unmanaged<IntPtr, IntPtr, float, float, byte>)&PlayClip,
    stop = &Stop,
    setSpeed = &SetSpeed,
    getSpeed = &GetSpeed,
    setPhase = &SetPhase,
    getPhase = &GetPhase,
    setLoop = (delegate* unmanaged<IntPtr, bool, void>)(void*)(delegate* unmanaged<IntPtr, byte, void>)&SetLoop,
    getLoop = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&GetLoop,
    getClipName = &GetClipName,
    isFinished = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&IsFinished,
    has = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&Has
  };
}
