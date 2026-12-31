using System;
using System.Numerics;
using System.Runtime.InteropServices;
using System.Text;
using ScriptBridge;
using static ECS3DManagedTests.FakeNatives;

namespace ECS3DManagedTests;

internal static unsafe class FakeWorldNatives
{
  [UnmanagedCallersOnly]
  private static IntPtr WorldFindObjectByName(IntPtr name)
  {
    Rec("World.findObjectByName", name);
    return GetFor<IntPtr>("World.findObjectByName", name);
  }

  [UnmanagedCallersOnly]
  private static IntPtr WorldGetObjectName(IntPtr u)
  {
    Rec("World.getObjectName", u);
    return Get<IntPtr>("World.getObjectName");
  }

  [UnmanagedCallersOnly]
  private static byte WorldObjectExists(IntPtr u)
  {
    Rec("World.objectExists", u);
    return FlagFor("World.objectExists", u);
  }

  [UnmanagedCallersOnly]
  private static IntPtr WorldGetAllObjectUuids()
  {
    Rec("World.getAllObjectUuids");
    return Get<IntPtr>("World.getAllObjectUuids");
  }

  [UnmanagedCallersOnly]
  private static IntPtr WorldSpawnObject(IntPtr name, float x, float y, float z)
  {
    Rec("World.spawnObject", name, x, y, z);
    return Get<IntPtr>("World.spawnObject");
  }

  [UnmanagedCallersOnly]
  private static void WorldDestroyObject(IntPtr u, byte keepChildren) =>
    Rec("World.destroyObject", u, keepChildren);

  // #lizard forgives
  [UnmanagedCallersOnly]
  [System.Diagnostics.CodeAnalysis.SuppressMessage("Major Code Smell", "S107",
    Justification = "Mirrors the native raycast signature.")]
  private static IntPtr WorldRaycast(float ox, float oy, float oz, float dx, float dy, float dz, float maxDistance,
                                     uint layerMask, IntPtr ignore, byte includeTriggers)
  {
    Rec("World.raycast", ox, oy, oz, dx, dy, dz, maxDistance, layerMask, ignore, includeTriggers);
    return Get<IntPtr>("World.raycast");
  }

  [UnmanagedCallersOnly]
  private static IntPtr WorldOverlapSphere(float x, float y, float z, float radius, uint layerMask, IntPtr ignore,
                                           byte includeTriggers)
  {
    Rec("World.overlapSphere", x, y, z, radius, layerMask, ignore, includeTriggers);
    return Get<IntPtr>("World.overlapSphere");
  }

  [UnmanagedCallersOnly]
  private static IntPtr WorldSpawnPrefab(IntPtr prefab, float x, float y, float z)
  {
    Rec("World.spawnPrefab", prefab, x, y, z);
    return Get<IntPtr>("World.spawnPrefab");
  }

  [UnmanagedCallersOnly]
  private static IntPtr WorldGetParent(IntPtr u)
  {
    Rec("World.getParent", u);
    return GetFor<IntPtr>("World.getParent", u);
  }

  [UnmanagedCallersOnly]
  private static IntPtr WorldGetChildren(IntPtr u)
  {
    Rec("World.getChildren", u);
    return GetFor<IntPtr>("World.getChildren", u);
  }

  [UnmanagedCallersOnly]
  private static IntPtr WorldFindChild(IntPtr u, IntPtr name)
  {
    Rec("World.findChild", u, name);
    return Get<IntPtr>("World.findChild");
  }

  [UnmanagedCallersOnly]
  private static byte WorldSetParent(IntPtr u, IntPtr parent, byte keepWorldTransform)
  {
    Rec("World.setParent", u, parent, keepWorldTransform);
    return FlagFor("World.setParent", u);
  }

  [UnmanagedCallersOnly]
  private static byte WorldLoadScene(IntPtr name, IntPtr carried)
  {
    Rec("World.loadScene", name, carried);
    return Flag("World.loadScene");
  }

  [UnmanagedCallersOnly]
  private static IntPtr WorldSpawnEffect(IntPtr effect, float x, float y, float z, float rx, float ry, float rz)
  {
    Rec("World.spawnEffect", effect, x, y, z, rx, ry, rz);
    return Get<IntPtr>("World.spawnEffect");
  }

  [UnmanagedCallersOnly]
  private static byte WorldPlaySound(IntPtr clip, float x, float y, float z, float volume, byte group)
  {
    Rec("World.playSound", clip, x, y, z, volume, group);
    return Flag("World.playSound");
  }

  [UnmanagedCallersOnly]
  private static byte WorldPlaySoundFor(int slot, IntPtr clip, float x, float y, float z, float volume, byte group)
  {
    Rec("World.playSoundFor", slot, clip, x, y, z, volume, group);
    return Flag("World.playSoundFor");
  }

  [UnmanagedCallersOnly]
  private static IntPtr WorldGetPlayerSlots()
  {
    Rec("World.getPlayerSlots");
    return Get<IntPtr>("World.getPlayerSlots");
  }

  [UnmanagedCallersOnly]
  private static byte WorldPlaySoundShaped(IntPtr clip, float x, float y, float z, float volume, byte group,
    SoundShape shape)
  {
    Rec("World.playSoundShaped", clip, x, y, z, volume, group, shape.minDistance, shape.maxDistance, shape.pitch);
    return Flag("World.playSoundShaped");
  }

  [UnmanagedCallersOnly]
  private static byte WorldPlaySoundShapedFor(int slot, IntPtr clip, float x, float y, float z, float volume,
    byte group, SoundShape shape)
  {
    Rec("World.playSoundShapedFor", slot, clip, x, y, z, volume, group, shape.minDistance, shape.maxDistance,
      shape.pitch);
    return Flag("World.playSoundShapedFor");
  }

  [UnmanagedCallersOnly]
  private static byte WorldPreloadSound(IntPtr clip)
  {
    Rec("World.preloadSound", clip);
    return Flag("World.preloadSound");
  }

  [UnmanagedCallersOnly]
  private static byte WorldSetObjectName(IntPtr u, IntPtr name)
  {
    Rec("World.setObjectName", u, name);
    return Flag("World.setObjectName");
  }

  // A canned hit of a raycastAll or shapeCast; overlapShape is answered with a string[] of uuids.
  internal sealed record Hit(string Uuid, float Distance, Vector3 Point, Vector3 Normal);

  private const int ResultCapacity = 64;

  // Reused by every call, so a wrapper that kept a pointer would read the next answer.
  private static readonly QueryRecord* Records =
    (QueryRecord*)Marshal.AllocHGlobal(ResultCapacity * sizeof(QueryRecord));

  private static readonly byte* Uuids = (byte*)Marshal.AllocHGlobal(ResultCapacity * QueryRecord.UuidLength);

  private static void RecQuery(string name, QueryRequest* q) =>
    Rec(name, q->shape, q->ignoreUuid, q->origin, q->direction, q->maxDistance, q->rotation, q->halfExtents, q->radius,
      q->height, q->layerMask, q->includeTriggers);

  private static void WriteUuid(byte* target, string uuid) =>
    Encoding.ASCII.GetBytes(uuid, new Span<byte>(target, QueryRecord.UuidLength));

  private static void WriteHit(QueryRecord* record, Hit hit)
  {
    record->distance = hit.Distance;
    record->point = hit.Point;
    record->normal = hit.Normal;
    WriteUuid(record->uuid, hit.Uuid);
  }

  [UnmanagedCallersOnly]
  private static int WorldRaycastAll(QueryRequest* request, QueryRecord** hits)
  {
    RecQuery("World.raycastAll", request);
    var canned = Get<Hit[]>("World.raycastAll") ?? Array.Empty<Hit>();
    for (var i = 0; i < canned.Length; i++)
    {
      WriteHit(Records + i, canned[i]);
    }

    *hits = Records;
    return canned.Length;
  }

  [UnmanagedCallersOnly]
  private static byte WorldShapeCast(QueryRequest* request, QueryRecord* hit)
  {
    RecQuery("World.shapeCast", request);
    var canned = Get<Hit>("World.shapeCast");
    if (canned == null)
    {
      return 0;
    }

    WriteHit(hit, canned);
    return 1;
  }

  [UnmanagedCallersOnly]
  private static int WorldOverlapShape(QueryRequest* request, byte** uuids)
  {
    RecQuery("World.overlapShape", request);
    var canned = Get<string[]>("World.overlapShape") ?? Array.Empty<string>();
    for (var i = 0; i < canned.Length; i++)
    {
      WriteUuid(Uuids + i * QueryRecord.UuidLength, canned[i]);
    }

    *uuids = Uuids;
    return canned.Length;
  }

  internal static WorldBindings Make() => new()
  {
    findObjectByName = &WorldFindObjectByName,
    getObjectName = &WorldGetObjectName,
    objectExists = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&WorldObjectExists,
    getAllObjectUuids = &WorldGetAllObjectUuids,
    spawnObject = &WorldSpawnObject,
    destroyObject =
      (delegate* unmanaged<IntPtr, bool, void>)(void*)(delegate* unmanaged<IntPtr, byte, void>)&WorldDestroyObject,
    raycast = (delegate* unmanaged<float, float, float, float, float, float, float, uint, IntPtr, bool, IntPtr>)
      (void*)(delegate* unmanaged<float, float, float, float, float, float, float, uint, IntPtr, byte, IntPtr>)
      &WorldRaycast,
    overlapSphere = (delegate* unmanaged<float, float, float, float, uint, IntPtr, bool, IntPtr>)
      (void*)(delegate* unmanaged<float, float, float, float, uint, IntPtr, byte, IntPtr>)&WorldOverlapSphere,
    spawnPrefab = &WorldSpawnPrefab,
    setObjectName = (delegate* unmanaged<IntPtr, IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, IntPtr, byte>)&WorldSetObjectName,
    spawnEffect = &WorldSpawnEffect,
    playSound = (delegate* unmanaged<IntPtr, float, float, float, float, byte, bool>)
      (void*)(delegate* unmanaged<IntPtr, float, float, float, float, byte, byte>)&WorldPlaySound,
    playSoundFor = (delegate* unmanaged<int, IntPtr, float, float, float, float, byte, bool>)
      (void*)(delegate* unmanaged<int, IntPtr, float, float, float, float, byte, byte>)&WorldPlaySoundFor,
    getPlayerSlots = &WorldGetPlayerSlots,
    playSoundShaped = (delegate* unmanaged<IntPtr, float, float, float, float, byte, SoundShape, bool>)
      (void*)(delegate* unmanaged<IntPtr, float, float, float, float, byte, SoundShape, byte>)&WorldPlaySoundShaped,
    playSoundShapedFor = (delegate* unmanaged<int, IntPtr, float, float, float, float, byte, SoundShape, bool>)
      (void*)(delegate* unmanaged<int, IntPtr, float, float, float, float, byte, SoundShape, byte>)
      &WorldPlaySoundShapedFor,
    preloadSound = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&WorldPreloadSound,
    getParent = &WorldGetParent,
    getChildren = &WorldGetChildren,
    findChild = &WorldFindChild,
    setParent = (delegate* unmanaged<IntPtr, IntPtr, bool, bool>)
      (void*)(delegate* unmanaged<IntPtr, IntPtr, byte, byte>)&WorldSetParent,
    loadScene = (delegate* unmanaged<IntPtr, IntPtr, bool>)
      (void*)(delegate* unmanaged<IntPtr, IntPtr, byte>)&WorldLoadScene,
    raycastAll = &WorldRaycastAll,
    shapeCast = (delegate* unmanaged<QueryRequest*, QueryRecord*, bool>)
      (void*)(delegate* unmanaged<QueryRequest*, QueryRecord*, byte>)&WorldShapeCast,
    overlapShape = &WorldOverlapShape
  };
}
