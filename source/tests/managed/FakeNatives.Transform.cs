using System;
using System.Collections.Generic;
using System.Numerics;
using System.Runtime.InteropServices;
using ScriptBridge;
using static ECS3DManagedTests.FakeNatives;

namespace ECS3DManagedTests;

// Handles for the fake Transform tables: one per uuid, so a fake can name the object a call reached.
internal static class FakeHandles
{
  private static readonly List<string> Uuids = new();

  internal static string Uuid(ulong handle) => handle == 0 ? "null" : Uuids[(int)handle - 1];

  [UnmanagedCallersOnly]
  internal static ulong Acquire(IntPtr uuid)
  {
    var text = Marshal.PtrToStringUTF8(uuid) ?? "";
    lock (Uuids)
    {
      if (!Uuids.Contains(text))
      {
        Uuids.Add(text);
      }

      return (ulong)Uuids.IndexOf(text) + 1;
    }
  }
}

internal static unsafe class FakeTransformNatives
{
  private static TransformAccess Read(string name, ulong handle, Vector3* value)
  {
    Rec(name, FakeHandles.Uuid(handle));
    *value = Get<Vector3>(name);
    return TransformAccess.Done;
  }

  private static TransformAccess Write(string name, ulong handle, float x, float y, float z)
  {
    Rec(name, FakeHandles.Uuid(handle), x, y, z);
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static TransformAccess TransformGetPosition(ulong handle, Vector3* value)
  {
    var uuid = FakeHandles.Uuid(handle);
    Rec("Transform.getPosition", uuid);
    *value = GetFor<Vector3>("Transform.getPosition", uuid);
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static TransformAccess TransformGetScale(ulong handle, Vector3* value) =>
    Read("Transform.getScale", handle, value);

  [UnmanagedCallersOnly]
  private static TransformAccess TransformGetRotation(ulong handle, Vector3* value) =>
    Read("Transform.getRotation", handle, value);

  [UnmanagedCallersOnly]
  private static TransformAccess TransformGetLocalPosition(ulong handle, Vector3* value) =>
    Read("Transform.getLocalPosition", handle, value);

  [UnmanagedCallersOnly]
  private static TransformAccess TransformGetLocalScale(ulong handle, Vector3* value) =>
    Read("Transform.getLocalScale", handle, value);

  [UnmanagedCallersOnly]
  private static TransformAccess TransformGetLocalRotation(ulong handle, Vector3* value) =>
    Read("Transform.getLocalRotation", handle, value);

  [UnmanagedCallersOnly]
  private static TransformAccess TransformSetScale(ulong handle, float x, float y, float z) =>
    Write("Transform.setScale", handle, x, y, z);

  [UnmanagedCallersOnly]
  private static TransformAccess TransformSetRotation(ulong handle, float x, float y, float z) =>
    Write("Transform.setRotation", handle, x, y, z);

  [UnmanagedCallersOnly]
  private static TransformAccess TransformMove(ulong handle, float x, float y, float z) =>
    Write("Transform.move", handle, x, y, z);

  [UnmanagedCallersOnly]
  private static TransformAccess TransformSetPosition(ulong handle, float x, float y, float z) =>
    Write("Transform.setPosition", handle, x, y, z);

  [UnmanagedCallersOnly]
  private static TransformAccess TransformSetWorldPosition(ulong handle, float x, float y, float z) =>
    Write("Transform.setWorldPosition", handle, x, y, z);

  [UnmanagedCallersOnly]
  private static TransformAccess TransformSetWorldRotation(ulong handle, float x, float y, float z) =>
    Write("Transform.setWorldRotation", handle, x, y, z);

  [UnmanagedCallersOnly]
  private static TransformAccess TransformSetWorldScale(ulong handle, float x, float y, float z) =>
    Write("Transform.setWorldScale", handle, x, y, z);

  [UnmanagedCallersOnly]
  private static TransformAccess TransformStart(ulong handle)
  {
    Rec("Transform.start", FakeHandles.Uuid(handle));
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static TransformAccess TransformStop(ulong handle)
  {
    Rec("Transform.stop", FakeHandles.Uuid(handle));
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static byte TransformHas(IntPtr u)
  {
    Rec("Transform.has", u);
    return Flag("Transform.has");
  }

  // Writes nothing unless a test set an answer, as the native side does for a missing Transform.
  [UnmanagedCallersOnly]
  private static TransformAccess TransformGetOrientation(ulong handle, Quaternion* value)
  {
    Rec("Transform.getOrientation", FakeHandles.Uuid(handle));
    if (Get<object>("Transform.getOrientation") is not Quaternion orientation)
    {
      return TransformAccess.Missing;
    }

    *value = orientation;
    return TransformAccess.Done;
  }

  internal static TransformBindings Make() => new()
  {
    getPosition = &TransformGetPosition,
    getScale = &TransformGetScale,
    getRotation = &TransformGetRotation,
    setScale = &TransformSetScale,
    setRotation = &TransformSetRotation,
    move = &TransformMove,
    start = &TransformStart,
    stop = &TransformStop,
    has = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&TransformHas,
    getLocalPosition = &TransformGetLocalPosition,
    getLocalScale = &TransformGetLocalScale,
    getLocalRotation = &TransformGetLocalRotation,
    setPosition = &TransformSetPosition,
    getOrientation = &TransformGetOrientation,
    acquireHandle = &FakeHandles.Acquire,
    setWorldPosition = &TransformSetWorldPosition,
    setWorldRotation = &TransformSetWorldRotation,
    setWorldScale = &TransformSetWorldScale
  };
}
