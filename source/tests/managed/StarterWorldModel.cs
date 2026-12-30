using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Numerics;
using System.Reflection;
using System.Runtime.InteropServices;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// A small stand-in scene for the world-level starters: named objects with positions, prefab spawns that mint
// uuids ("spawned-1", ...), and destroys. It replaces FakeNatives' World and Transform tables, which answer
// every uuid alike, and restores them on dispose. Log writes are captured, level 3 being a warning.
internal sealed unsafe class WorldModel : IDisposable
{
  private static WorldModel? s_current;

  private readonly List<string> _order = new();
  private readonly Dictionary<string, string> _names = new();
  private readonly Dictionary<string, Vector3> _positions = new();
  private readonly List<IntPtr> _strings = new();
  private readonly WorldBindings _world = NativeBindings.World;
  private readonly TransformBindings _transform = NativeBindings.Transform;
  private readonly LogBindings _log = NativeBindings.Log;
  private int _spawnCount;

  internal readonly List<(string Prefab, Vector3 At)> Spawns = new();
  internal readonly List<string> Destroyed = new();
  internal readonly List<(string Uuid, string Name)> Renames = new();
  internal readonly List<(string Uuid, Vector3 To)> Moves = new();
  internal int WorldMoveCount { get; private set; }
  internal readonly List<(int Level, string Message)> LogCalls = new();

  internal readonly List<string> Failures = new();

  internal bool FailSpawns;

  internal readonly List<int> HeldSlots = new();

  private static void Activate(WorldModel? model) => s_current = model;

  internal WorldModel()
  {
    Activate(this);
    NativeBindings.World = new WorldBindings
    {
      findObjectByName = &FindObjectByName,
      getObjectName = &GetObjectName,
      objectExists = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&ObjectExists,
      getAllObjectUuids = &GetAllObjectUuids,
      spawnObject = &SpawnObject,
      destroyObject =
        (delegate* unmanaged<IntPtr, bool, void>)(void*)(delegate* unmanaged<IntPtr, byte, void>)&DestroyObject,
      raycast = (delegate* unmanaged<float, float, float, float, float, float, float, uint, IntPtr, bool, IntPtr>)
        (void*)(delegate* unmanaged<float, float, float, float, float, float, float, uint, IntPtr, byte, IntPtr>)
        &Raycast,
      overlapSphere = (delegate* unmanaged<float, float, float, float, uint, IntPtr, bool, IntPtr>)
        (void*)(delegate* unmanaged<float, float, float, float, uint, IntPtr, byte, IntPtr>)&OverlapSphere,
      spawnPrefab = &SpawnPrefab,
      setObjectName = (delegate* unmanaged<IntPtr, IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, IntPtr, byte>)&SetObjectName,
      getPlayerSlots = &GetPlayerSlots
    };
    NativeBindings.Transform = new TransformBindings
    {
      getPosition = &GetPosition,
      setPosition = &SetPosition,
      setWorldPosition = &SetWorldPosition,
      setWorldRotation = &FailSetter,
      setWorldScale = &FailSetter,
      getScale = &FailGetter,
      getRotation = &FailGetter,
      getLocalPosition = &FailGetter,
      getLocalScale = &FailGetter,
      getLocalRotation = &FailGetter,
      setScale = &FailSetter,
      setRotation = &FailSetter,
      move = &FailSetter,
      start = &FailLifecycle,
      stop = &FailLifecycle,
      acquireHandle = &FakeHandles.Acquire,
      has = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&TransformHas
    };
    NativeBindings.Log = new LogBindings { write = &WriteLog };
  }

  internal string[] Warnings => LogCalls.Where(c => c.Level == 3).Select(c => c.Message).ToArray();

  internal void Add(string uuid, string name, Vector3 position)
  {
    _order.Add(uuid);
    _names[uuid] = name;
    _positions[uuid] = position;
  }

  internal void Remove(string uuid)
  {
    _order.Remove(uuid);
    _names.Remove(uuid);
  }

  internal Vector3 PositionOf(string uuid) => _positions[uuid];

  internal void Place(string uuid, Vector3 position) => _positions[uuid] = position;

  public void Dispose()
  {
    NativeBindings.World = _world;
    NativeBindings.Transform = _transform;
    NativeBindings.Log = _log;
    Activate(null);
    foreach (var ptr in _strings)
    {
      Marshal.FreeCoTaskMem(ptr);
    }
  }

  private IntPtr Text(string value)
  {
    var ptr = Marshal.StringToCoTaskMemUTF8(value);
    _strings.Add(ptr);
    return ptr;
  }

  private static string Read(IntPtr ptr) => Marshal.PtrToStringUTF8(ptr) ?? "";

  [UnmanagedCallersOnly]
  private static IntPtr FindObjectByName(IntPtr name)
  {
    var model = s_current!;
    var wanted = Read(name);
    var found = model._order.FirstOrDefault(u => model._names[u] == wanted) ?? "";
    return model.Text(found);
  }

  [UnmanagedCallersOnly]
  private static IntPtr GetObjectName(IntPtr uuid)
  {
    var model = s_current!;
    return model.Text(model._names.TryGetValue(Read(uuid), out var name) ? name : "");
  }

  [UnmanagedCallersOnly]
  private static byte ObjectExists(IntPtr uuid) => s_current!._names.ContainsKey(Read(uuid)) ? (byte)1 : (byte)0;

  [UnmanagedCallersOnly]
  private static IntPtr GetAllObjectUuids() => s_current!.Text(string.Join(",", s_current._order));

  [UnmanagedCallersOnly]
  private static IntPtr GetPlayerSlots() => s_current!.Text(string.Join(",", s_current.HeldSlots));

  [UnmanagedCallersOnly]
  private static IntPtr SpawnObject(IntPtr name, float x, float y, float z) => IntPtr.Zero;

  [UnmanagedCallersOnly]
  private static void DestroyObject(IntPtr uuid, byte keepChildren)
  {
    var model = s_current!;
    var id = Read(uuid);
    model.Destroyed.Add(id);
    model.Remove(id);
  }

  // #lizard forgives
  [UnmanagedCallersOnly]
  private static IntPtr Raycast(float ox, float oy, float oz, float dx, float dy, float dz, float max, uint mask,
                                IntPtr ignore, byte includeTriggers) => s_current!.Text(s_current.RaycastAnswer);

  [UnmanagedCallersOnly]
  private static IntPtr OverlapSphere(float x, float y, float z, float radius, uint mask, IntPtr ignore,
                                      byte includeTriggers) => IntPtr.Zero;

  [UnmanagedCallersOnly]
  private static IntPtr SpawnPrefab(IntPtr prefab, float x, float y, float z)
  {
    var model = s_current!;
    model.Spawns.Add((Read(prefab), new Vector3(x, y, z)));
    if (model.FailSpawns)
    {
      return model.Text("");
    }

    var uuid = $"spawned-{++model._spawnCount}";
    model.Add(uuid, "Player", new Vector3(x, y, z));
    FakeNatives.Set($"PlayerController.has:{uuid}", true);
    FakeNatives.Set($"PlayerController.getPlayerSlot:{uuid}", -1);
    return model.Text(uuid);
  }

  [UnmanagedCallersOnly]
  private static byte SetObjectName(IntPtr uuid, IntPtr name)
  {
    var model = s_current!;
    var id = Read(uuid);
    if (!model._names.ContainsKey(id))
    {
      return 0;
    }

    model._names[id] = Read(name);
    model.Renames.Add((id, Read(name)));
    return 1;
  }

  [UnmanagedCallersOnly]
  private static TransformAccess GetPosition(ulong handle, Vector3* value)
  {
    *value = s_current!._positions.TryGetValue(FakeHandles.Uuid(handle), out var p) ? p : Vector3.Zero;
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static TransformAccess SetPosition(ulong handle, float x, float y, float z)
  {
    RecordMove(handle, new Vector3(x, y, z));
    return TransformAccess.Done;
  }

  // Without UseParents nothing has a parent, so a world position lands where a local one does.
  [UnmanagedCallersOnly]
  private static TransformAccess SetWorldPosition(ulong handle, float x, float y, float z)
  {
    RecordMove(handle, new Vector3(x, y, z));
    s_current!.WorldMoveCount++;
    return TransformAccess.Done;
  }

  private static void RecordMove(ulong handle, Vector3 to)
  {
    var model = s_current!;
    var id = FakeHandles.Uuid(handle);
    model._positions[id] = to;
    model.Moves.Add((id, to));
  }

  [UnmanagedCallersOnly]
  private static TransformAccess FailGetter(ulong handle, Vector3* value)
  {
    s_current!.Failures.Add($"an unexpected Transform getter was called for '{FakeHandles.Uuid(handle)}'");
    *value = Vector3.Zero;
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static TransformAccess FailSetter(ulong handle, float x, float y, float z)
  {
    s_current!.Failures.Add($"an unexpected Transform setter was called for '{FakeHandles.Uuid(handle)}'");
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static TransformAccess FailLifecycle(ulong handle)
  {
    s_current!.Failures.Add($"an unexpected Transform start/stop was called for '{FakeHandles.Uuid(handle)}'");
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static byte TransformHas(IntPtr uuid) => s_current!._names.ContainsKey(Read(uuid)) ? (byte)1 : (byte)0;

  [UnmanagedCallersOnly]
  private static void WriteLog(int level, IntPtr message) => s_current!.LogCalls.Add((level, Read(message)));

  // Parented objects, opted into with UseParents: transforms compose with their parents' as the engine's do, and
  // the stored positions, rotations and scales are the local ones.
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

public class StarterWorldListener : SceneScript
{
  public List<PlayerSpawnedEvent> Spawned { get; } = new();

  public void Listen() => subscribe<PlayerSpawnedEvent>(StarterEvents.PlayerSpawned, e => Spawned.Add(e));
}

// Shared setup for the world-level starter suites: FakeNatives, a WorldModel, and the common helpers.
public abstract class StarterWorldFixture : IDisposable
{
  protected const string PlayerPrefabUuid = "9c7f0e83-4d16-4b52-a09e-27f5b3d81c6a";
  protected const string PaletteRed = "7c8c01db-771f-4048-94c2-004b8d19e7aa";
  protected const string PaletteBlue = "66a8a6fc-d151-4567-9ce5-2e17cc675fe0";
  protected const string PaletteGreen = "c5eee5e6-9bd0-4f9b-977f-b9220a21a630";
  protected const string PaletteOrange = "ea184ad8-ca64-48cd-b69e-92bcb4649158";

  protected readonly IDisposable _natives = FakeNatives.Install();
  private protected readonly WorldModel _world = new();

  protected StarterWorldFixture()
  {
    Bridge.Events.clear();
  }

  public void Dispose()
  {
    Bridge.RemoveInstance("listener-scene", nameof(StarterWorldListener));
    Bridge.Events.clear();
    var failures = _world.Failures.ToArray();
    _world.Dispose();
    var error = FakeNatives.LastError;
    _natives.Dispose();
    Assert.Null(error);
    Assert.Empty(failures);
  }

  protected static void SetField(object script, string name, object value) =>
    script.GetType().GetField(name, BindingFlags.Instance | BindingFlags.NonPublic)!.SetValue(script, value);

  protected static void AssertVec(Vector3 expected, Vector3 actual) => AssertVec(expected, actual, 1e-3f);

  protected static void AssertVec(Vector3 expected, Vector3 actual, float tolerance) =>
    Assert.True(Vector3.Distance(expected, actual) <= tolerance, $"expected {expected} but got {actual}");

  protected static float[] ArgsOf(string callPrefix)
  {
    var call = FakeNatives.Calls.Last(c => c.StartsWith(callPrefix + "(", StringComparison.Ordinal));
    var args = call.Substring(call.IndexOf('(') + 1).TrimEnd(')').Split(',');
    return args.Skip(1).Select(a => float.Parse(a, CultureInfo.InvariantCulture)).ToArray();
  }

  protected static bool Called(string call) => FakeNatives.Calls.Contains(call);
}
