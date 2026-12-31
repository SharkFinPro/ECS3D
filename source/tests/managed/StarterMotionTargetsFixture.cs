using System;
using System.Collections.Generic;
using System.Linq;
using System.Numerics;
using System.Reflection;
using System.Runtime.InteropServices;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// Shared FakeNatives setup for the motion-target starter tests. Transforms and rigid bodies are stateful here
// (positions persist between ticks and per uuid), so movement can be followed over several ticks. Warnings come
// through a recording Log binding.
public abstract unsafe class StarterMotionTargetsFixture : IDisposable
{
  private readonly IDisposable _natives = FakeNatives.Install();
  private readonly LogBindings _originalLog = NativeBindings.Log;

  protected static readonly List<(int Level, string Message)> LogCalls = new();
  protected static readonly Dictionary<string, Vector3> Positions = new();
  protected static readonly Dictionary<string, Vector3> Scales = new();
  protected static readonly Dictionary<string, Vector3> Rotations = new();
  protected static readonly Dictionary<string, Vector3> Velocities = new();
  private static readonly HashSet<string> Bodies = new();
  // Objects with no body of their own that a lookup finds an ancestor's for.
  protected static readonly HashSet<string> UnderABody = new();
  protected static readonly List<(string Uuid, Vector3 Delta)> Moves = new();
  protected static readonly List<(string Uuid, Vector3 Force, int Mode)> Forces = new();
  protected static readonly List<Vector3> ForcePoints = new();
  protected static readonly HashSet<string> Kinematic = new();
  protected static readonly Dictionary<string, Vector3> CenterOffsets = new();

  protected StarterMotionTargetsFixture()
  {
    LogCalls.Clear();
    Positions.Clear();
    Scales.Clear();
    Rotations.Clear();
    Velocities.Clear();
    Bodies.Clear();
    Moves.Clear();
    Forces.Clear();
    ForcePoints.Clear();
    Kinematic.Clear();
    UnderABody.Clear();
    CenterOffsets.Clear();

    NativeBindings.Log = new LogBindings { write = &RecordLog };
    NativeBindings.Transform = new TransformBindings
    {
      getPosition = &TransformGetPosition,
      getScale = &TransformGetScale,
      getRotation = &TransformGetRotation,
      getLocalPosition = &TransformGetPosition,
      getLocalRotation = &TransformGetRotation,
      setRotation = &TransformSetRotation,
      move = &TransformMove,
      setPosition = &TransformSetPosition,
      setWorldPosition = &TransformSetPosition,
      acquireHandle = &FakeHandles.Acquire,
      has = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&TransformHas
    };
    NativeBindings.ComponentOps.hasComponent = (delegate* unmanaged<IntPtr, IntPtr, bool>)(void*)
      (delegate* unmanaged<IntPtr, IntPtr, byte>)&HasComponent;
    NativeBindings.RigidBody = new RigidBodyBindings
    {
      applyForce = &RigidBodyApplyForce,
      getVelocity = &RigidBodyGetVelocity,
      getWorldCenterOfMass = &RigidBodyGetWorldCenterOfMass,
      getKinematic =
        (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&RigidBodyGetKinematic,
      has = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&RigidBodyHas
    };
  }

  public void Dispose()
  {
    NativeBindings.Log = _originalLog;
    LogCalls.Clear();
    var error = FakeNatives.LastError;
    _natives.Dispose();
    Assert.Null(error);
  }

  [UnmanagedCallersOnly]
  private static void RecordLog(int level, IntPtr message)
    => LogCalls.Add((level, Marshal.PtrToStringUTF8(message) ?? ""));

  private static string Id(IntPtr uuid) => Marshal.PtrToStringUTF8(uuid) ?? "";

  private static void Out(Dictionary<string, Vector3> values, IntPtr uuid, float* x, float* y, float* z)
  {
    values.TryGetValue(Id(uuid), out var v);
    *x = v.X;
    *y = v.Y;
    *z = v.Z;
  }

  private static TransformAccess Out(Dictionary<string, Vector3> values, ulong handle, Vector3* value)
  {
    values.TryGetValue(FakeHandles.Uuid(handle), out var v);
    *value = v;
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static TransformAccess TransformGetPosition(ulong handle, Vector3* value) =>
    Out(Positions, handle, value);

  [UnmanagedCallersOnly]
  private static TransformAccess TransformGetScale(ulong handle, Vector3* value) => Out(Scales, handle, value);

  [UnmanagedCallersOnly]
  private static TransformAccess TransformGetRotation(ulong handle, Vector3* value) =>
    Out(Rotations, handle, value);

  [UnmanagedCallersOnly]
  private static TransformAccess TransformSetRotation(ulong handle, float x, float y, float z)
  {
    Rotations[FakeHandles.Uuid(handle)] = new Vector3(x, y, z);
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static TransformAccess TransformMove(ulong handle, float x, float y, float z)
  {
    var id = FakeHandles.Uuid(handle);
    var delta = new Vector3(x, y, z);
    Positions[id] = Positions.GetValueOrDefault(id) + delta;
    Moves.Add((id, delta));
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static TransformAccess TransformSetPosition(ulong handle, float x, float y, float z)
  {
    Positions[FakeHandles.Uuid(handle)] = new Vector3(x, y, z);
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static byte TransformHas(IntPtr u) => Positions.ContainsKey(Id(u)) ? (byte)1 : (byte)0;

  [UnmanagedCallersOnly]
  private static byte HasComponent(IntPtr u, IntPtr type) =>
    Id(type) == "RigidBody" && Bodies.Contains(Id(u)) ? (byte)1 : (byte)0;

  [UnmanagedCallersOnly]
  private static void RigidBodyApplyForce(IntPtr u, float x, float y, float z, float px, float py, float pz,
                                          int mode)
  {
    Forces.Add((Id(u), new Vector3(x, y, z), mode));
    ForcePoints.Add(new Vector3(px, py, pz));
  }

  [UnmanagedCallersOnly]
  private static byte RigidBodyGetKinematic(IntPtr u) => Kinematic.Contains(Id(u)) ? (byte)1 : (byte)0;

  [UnmanagedCallersOnly]
  private static void RigidBodyGetWorldCenterOfMass(IntPtr u, float* x, float* y, float* z)
  {
    var uuid = Id(u);
    var center = Positions.GetValueOrDefault(uuid) + CenterOffsets.GetValueOrDefault(uuid);
    *x = center.X;
    *y = center.Y;
    *z = center.Z;
  }

  [UnmanagedCallersOnly]
  private static void RigidBodyGetVelocity(IntPtr u, float* x, float* y, float* z) => Out(Velocities, u, x, y, z);

  [UnmanagedCallersOnly]
  private static byte RigidBodyHas(IntPtr u) =>
    Bodies.Contains(Id(u)) || UnderABody.Contains(Id(u)) ? (byte)1 : (byte)0;

  protected static string[] Warnings() =>
    LogCalls.Where(c => c.Level == 3).Select(c => c.Message).ToArray();

  protected static void AssertVec(Vector3 expected, Vector3 actual) => AssertVec(expected, actual, 1e-3f);

  protected static void AssertVec(Vector3 expected, Vector3 actual, float tolerance)
  {
    Assert.True(Vector3.Distance(expected, actual) <= tolerance, $"expected {expected} but got {actual}");
  }

  protected static void AddObject(string uuid, Vector3 position) => AddObject(uuid, position, Vector3.One);

  protected static void AddObject(string uuid, Vector3 position, Vector3 scale)
  {
    Positions[uuid] = position;
    Scales[uuid] = scale;
    Rotations[uuid] = Vector3.Zero;
  }

  protected static void AddBody(string uuid) => AddBody(uuid, Vector3.Zero);

  protected static void AddBody(string uuid, Vector3 velocity)
  {
    Bodies.Add(uuid);
    Velocities[uuid] = velocity;
  }

  protected static void AddNamed(string name, string uuid, Vector3 position)
  {
    AddObject(uuid, position);
    FakeNatives.SetString($"World.findObjectByName:{name}", uuid);
    FakeNatives.Set($"World.objectExists:{uuid}", true);
  }

  protected static void AddPlayers(params (string Uuid, int Slot, Vector3 Position)[] players)
  {
    FakeNatives.SetString("World.getAllObjectUuids", string.Join(",", players.Select(p => p.Uuid)));
    foreach (var (uuid, slot, position) in players)
    {
      AddObject(uuid, position);
      FakeNatives.Set($"PlayerController.has:{uuid}", true);
      FakeNatives.Set($"PlayerController.getPlayerSlot:{uuid}", slot);
    }
  }

  protected static T Make<T>(params (string Field, object Value)[] fields) where T : ScriptBase, new()
  {
    var script = new T { EntityId = "me" };
    script.initComponents();
    foreach (var (field, value) in fields)
    {
      typeof(T).GetField(field, BindingFlags.Instance | BindingFlags.NonPublic)!.SetValue(script, value);
    }

    return script;
  }

  protected static void Tick(ScriptBase script, float dt)
  {
    script.tickTimers(dt);
    script.fixedUpdate(dt);
  }

  protected static void Ticks(ScriptBase script, int count, float dt)
  {
    for (var tick = 0; tick < count; tick++)
    {
      Tick(script, dt);
    }
  }

  protected static Vector3 Facing(string uuid) => StarterUtils.rotate(Rotations[uuid], new Vector3(0f, 0f, -1f));

  protected static int PlayerScans() => FakeNatives.Calls.Count(c => c == "World.getAllObjectUuids()");
}
