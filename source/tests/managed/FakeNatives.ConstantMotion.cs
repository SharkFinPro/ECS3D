using System;
using System.Runtime.InteropServices;
using ScriptBridge;
using static ECS3DManagedTests.FakeNatives;

namespace ECS3DManagedTests;

internal static unsafe class FakeConstantMotionNatives
{
  [UnmanagedCallersOnly]
  private static void GetSpin(IntPtr u, float* x, float* y, float* z)
  {
    Rec("ConstantMotion.getSpin", u);
    OutVec3("ConstantMotion.getSpin", x, y, z);
  }

  [UnmanagedCallersOnly]
  private static void SetSpin(IntPtr u, float x, float y, float z) => Rec("ConstantMotion.setSpin", u, x, y, z);

  [UnmanagedCallersOnly]
  private static void GetVelocity(IntPtr u, float* x, float* y, float* z)
  {
    Rec("ConstantMotion.getVelocity", u);
    OutVec3("ConstantMotion.getVelocity", x, y, z);
  }

  [UnmanagedCallersOnly]
  private static void SetVelocity(IntPtr u, float x, float y, float z) =>
    Rec("ConstantMotion.setVelocity", u, x, y, z);

  [UnmanagedCallersOnly]
  private static float GetPeriod(IntPtr u)
  {
    Rec("ConstantMotion.getPeriod", u);
    return Get<float>("ConstantMotion.getPeriod");
  }

  [UnmanagedCallersOnly]
  private static void SetPeriod(IntPtr u, float value) => Rec("ConstantMotion.setPeriod", u, value);

  [UnmanagedCallersOnly]
  private static int GetRepeat(IntPtr u)
  {
    Rec("ConstantMotion.getRepeat", u);
    return Get<int>("ConstantMotion.getRepeat");
  }

  [UnmanagedCallersOnly]
  private static void SetRepeat(IntPtr u, int value) => Rec("ConstantMotion.setRepeat", u, value);

  [UnmanagedCallersOnly]
  private static byte IsMoving(IntPtr u)
  {
    Rec("ConstantMotion.isMoving", u);
    return Flag("ConstantMotion.isMoving");
  }

  [UnmanagedCallersOnly]
  private static byte Has(IntPtr u)
  {
    Rec("ConstantMotion.has", u);
    return Flag("ConstantMotion.has");
  }

  // A native bool is a byte here, so those slots are retyped.
  internal static ConstantMotionBindings Make() => new()
  {
    getSpin = &GetSpin,
    setSpin = &SetSpin,
    getVelocity = &GetVelocity,
    setVelocity = &SetVelocity,
    getPeriod = &GetPeriod,
    setPeriod = &SetPeriod,
    getRepeat = &GetRepeat,
    setRepeat = &SetRepeat,
    isMoving = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&IsMoving,
    has = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&Has
  };
}
