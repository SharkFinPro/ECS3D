using System;
using System.Collections.Generic;
using System.Numerics;
using System.Runtime.InteropServices;
using ScriptBridge;

namespace ECS3DManagedTests;

// Parented objects, opted into with UseParents: transforms compose with their parents' as the engine's do, and
// the stored positions, rotations and scales are the local ones.
internal sealed unsafe partial class WorldModel
{
  private readonly Dictionary<string, string> _parents = new();
  private readonly Dictionary<string, Vector3> _rotations = new();
  private readonly Dictionary<string, Vector3> _scales = new();
  private readonly HashSet<string> _bodies = new();
  private readonly HashSet<string> _bare = new();

  internal string RaycastAnswer = "";

  internal void UseParents()
  {
    NativeBindings.World.getParent = &GetParent;
    NativeBindings.Transform.getPosition = &GetWorldPosition;
    NativeBindings.Transform.getRotation = &GetWorldRotation;
    NativeBindings.Transform.getScale = &GetWorldScale;
    NativeBindings.Transform.getLocalPosition = &GetPosition;
    NativeBindings.Transform.getLocalRotation = &GetLocalRotation;
    NativeBindings.Transform.setRotation = &SetRotation;
    NativeBindings.Transform.setWorldPosition = &SetPositionInWorld;
    NativeBindings.Transform.setWorldRotation = &SetRotationInWorld;
    NativeBindings.Transform.has = (delegate* unmanaged<IntPtr, bool>)(void*)
      (delegate* unmanaged<IntPtr, byte>)&HasTransform;
    NativeBindings.RigidBody.has = (delegate* unmanaged<IntPtr, bool>)(void*)
      (delegate* unmanaged<IntPtr, byte>)&HasInheritedBody;
    NativeBindings.ComponentOps.hasComponent = (delegate* unmanaged<IntPtr, IntPtr, bool>)(void*)
      (delegate* unmanaged<IntPtr, IntPtr, byte>)&HasOwnComponent;
  }

  internal void GiveBody(string uuid) => _bodies.Add(uuid);

  internal void RemoveTransform(string uuid) => _bare.Add(uuid);

  internal void Attach(string child, string parent) => _parents[child] = parent;

  internal void Turn(string uuid, Vector3 degrees) => _rotations[uuid] = degrees;

  internal void Resize(string uuid, Vector3 scale) => _scales[uuid] = scale;

  internal Vector3 RotationOf(string uuid) => _rotations.GetValueOrDefault(uuid);

  // A transform composes only with its immediate parent's, so a parent without one leaves the local values.
  private bool TryGetFrame(string uuid, out string parent) =>
    _parents.TryGetValue(uuid, out parent!) && !_bare.Contains(parent);

  internal Vector3 WorldPositionOf(string uuid)
  {
    var local = _positions[uuid];
    if (!TryGetFrame(uuid, out var parent))
    {
      return local;
    }

    return WorldPositionOf(parent) + Vector3.Transform(WorldScaleOf(parent) * local, OrientationOf(parent));
  }

  internal Quaternion OrientationOf(string uuid)
  {
    var local = StarterUtils.eulerToQuaternion(RotationOf(uuid));
    return TryGetFrame(uuid, out var parent) ? OrientationOf(parent) * local : local;
  }

  private Vector3 WorldScaleOf(string uuid)
  {
    var local = _scales.TryGetValue(uuid, out var scale) ? scale : Vector3.One;
    return TryGetFrame(uuid, out var parent) ? WorldScaleOf(parent) * local : local;
  }

  [UnmanagedCallersOnly]
  private static byte HasTransform(IntPtr uuid)
  {
    var id = Read(uuid);
    return s_current!._names.ContainsKey(id) && !s_current._bare.Contains(id) ? (byte)1 : (byte)0;
  }

  // As the engine's lookup does, a RigidBody is found on the object or any ancestor.
  [UnmanagedCallersOnly]
  private static byte HasInheritedBody(IntPtr uuid)
  {
    var id = Read(uuid);
    while (!s_current!._bodies.Contains(id))
    {
      if (!s_current._parents.TryGetValue(id, out id!))
      {
        return 0;
      }
    }

    return 1;
  }

  [UnmanagedCallersOnly]
  private static byte HasOwnComponent(IntPtr uuid, IntPtr type) =>
    Read(type) == "RigidBody" && s_current!._bodies.Contains(Read(uuid)) ? (byte)1 : (byte)0;

  [UnmanagedCallersOnly]
  private static IntPtr GetParent(IntPtr uuid) =>
    s_current!.Text(s_current._parents.GetValueOrDefault(Read(uuid), ""));

  [UnmanagedCallersOnly]
  private static TransformAccess GetWorldPosition(ulong handle, Vector3* value)
  {
    *value = s_current!.WorldPositionOf(FakeHandles.Uuid(handle));
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static TransformAccess GetWorldRotation(ulong handle, Vector3* value)
  {
    var id = FakeHandles.Uuid(handle);
    *value = s_current!.TryGetFrame(id, out _)
      ? StarterUtils.quaternionToEuler(s_current.OrientationOf(id))
      : s_current.RotationOf(id);
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static TransformAccess GetWorldScale(ulong handle, Vector3* value)
  {
    *value = s_current!.WorldScaleOf(FakeHandles.Uuid(handle));
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static TransformAccess GetLocalRotation(ulong handle, Vector3* value)
  {
    *value = s_current!.RotationOf(FakeHandles.Uuid(handle));
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static TransformAccess SetRotation(ulong handle, float x, float y, float z)
  {
    s_current!._rotations[FakeHandles.Uuid(handle)] = new Vector3(x, y, z);
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static TransformAccess SetPositionInWorld(ulong handle, float x, float y, float z)
  {
    var model = s_current!;
    var to = new Vector3(x, y, z);
    if (model.TryGetFrame(FakeHandles.Uuid(handle), out var parent))
    {
      var inverse = Quaternion.Inverse(model.OrientationOf(parent));
      to = Vector3.Transform(to - model.WorldPositionOf(parent), inverse) / model.WorldScaleOf(parent);
    }

    RecordMove(handle, to);
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static TransformAccess SetRotationInWorld(ulong handle, float x, float y, float z)
  {
    var model = s_current!;
    var id = FakeHandles.Uuid(handle);
    var to = new Vector3(x, y, z);
    if (model.TryGetFrame(id, out var parent))
    {
      var inverse = Quaternion.Inverse(model.OrientationOf(parent));
      to = StarterUtils.quaternionToEuler(inverse * StarterUtils.eulerToQuaternion(to));
    }

    model._rotations[id] = to;
    return TransformAccess.Done;
  }
}
