using System;
using System.Numerics;
using System.Runtime.InteropServices;
using System.Text;

namespace ScriptBridge;

// Mirrors the native ScriptQuery.
[StructLayout(LayoutKind.Sequential)]
public struct QueryRequest
{
    public IntPtr ignoreUuid;
    public Vector3 origin;
    public Vector3 direction;
    public float maxDistance;
    public Vector3 rotation;
    public Vector3 halfExtents;
    public float radius;
    public float height;
    public uint layerMask;
    public int shape;
    public int includeTriggers;
}

// Mirrors the native ScriptQueryHit.
[StructLayout(LayoutKind.Sequential)]
public unsafe struct QueryRecord
{
    public const int UuidLength = 36;

    public float distance;
    public Vector3 point;
    public Vector3 normal;
    public fixed byte uuid[UuidLength];
}

// Ray and shape queries with the layer, ignore and trigger options raycast has. Each answers nothing for a
// non-finite input, a zero direction, a negative distance or a shape with no size; maxDistance may be infinite.
// Rotations are Euler degrees, as Transform's are.
//
// A cast carries the shape along direction and reports the first collider it meets. A shape that starts overlapping
// one hits at distance 0, with the normal against the direction and the point at the shape's center.
//
// A capsule with a radius above about four voxels notices terrain only once its center line is within about four
// voxels of it, so it can reach into the ground before a cast or overlap reports it.
public static unsafe partial class World
{
    // The values of the native QueryShape::Kind.
    private const int SphereShape = 0;
    private const int BoxShape = 1;
    private const int CapsuleShape = 2;

    // Every collider along the ray, nearest first, each object once. Where two are met at the same distance (the ray
    // starting inside both, or faces in one plane), the first here need not be the one raycast reports.
    public static RaycastHit[] raycastAll(Vector3 origin, Vector3 direction, float maxDistance,
                                          uint layerMask = 0xFFFFFFFFu, string ignoreUuid = "",
                                          bool includeTriggers = false)
    {
        var request = filtered(layerMask, includeTriggers);
        request.origin = origin;
        request.direction = direction;
        request.maxDistance = maxDistance;

        request.ignoreUuid = Marshal.StringToCoTaskMemUTF8(ignoreUuid);
        try
        {
            QueryRecord* records;
            var count = NativeBindings.World.raycastAll(&request, &records);
            var hits = count == 0 ? Array.Empty<RaycastHit>() : new RaycastHit[count];
            for (var i = 0; i < hits.Length; i++)
            {
                hits[i] = toHit(records + i);
            }

            return hits;
        }
        finally
        {
            Marshal.FreeCoTaskMem(request.ignoreUuid);
        }
    }

    public static bool sphereCast(Vector3 center, float radius, Vector3 direction, float maxDistance,
                                  out RaycastHit hit, uint layerMask = 0xFFFFFFFFu, string ignoreUuid = "",
                                  bool includeTriggers = false)
    {
        var request = filtered(layerMask, includeTriggers);
        request.shape = SphereShape;
        request.origin = center;
        request.radius = radius;
        request.direction = direction;
        request.maxDistance = maxDistance;

        return cast(request, ignoreUuid, out hit);
    }

    // halfExtents are along the box's own axes, before rotation.
    // #lizard forgives
    [System.Diagnostics.CodeAnalysis.SuppressMessage("Major Code Smell", "S107",
        Justification = "A query takes its shape, its sweep and raycast's options.")]
    public static bool boxCast(Vector3 center, Vector3 halfExtents, Vector3 rotation, Vector3 direction,
                               float maxDistance, out RaycastHit hit, uint layerMask = 0xFFFFFFFFu,
                               string ignoreUuid = "", bool includeTriggers = false)
    {
        var request = box(center, halfExtents, rotation, layerMask, includeTriggers);
        request.direction = direction;
        request.maxDistance = maxDistance;

        return cast(request, ignoreUuid, out hit);
    }

    // height is the full height from cap to cap along the capsule's local y, as on a capsule collider.
    // #lizard forgives
    [System.Diagnostics.CodeAnalysis.SuppressMessage("Major Code Smell", "S107",
        Justification = "A query takes its shape, its sweep and raycast's options.")]
    public static bool capsuleCast(Vector3 center, float radius, float height, Vector3 rotation, Vector3 direction,
                                   float maxDistance, out RaycastHit hit, uint layerMask = 0xFFFFFFFFu,
                                   string ignoreUuid = "", bool includeTriggers = false)
    {
        var request = capsule(center, radius, height, rotation, layerMask, includeTriggers);
        request.direction = direction;
        request.maxDistance = maxDistance;

        return cast(request, ignoreUuid, out hit);
    }

    // Like overlapSphere, for a box.
    public static string[] overlapBox(Vector3 center, Vector3 halfExtents, Vector3 rotation,
                                      uint layerMask = 0xFFFFFFFFu, string ignoreUuid = "",
                                      bool includeTriggers = false)
        => overlap(box(center, halfExtents, rotation, layerMask, includeTriggers), ignoreUuid);

    public static string[] overlapCapsule(Vector3 center, float radius, float height, Vector3 rotation,
                                          uint layerMask = 0xFFFFFFFFu, string ignoreUuid = "",
                                          bool includeTriggers = false)
        => overlap(capsule(center, radius, height, rotation, layerMask, includeTriggers), ignoreUuid);

    private static QueryRequest filtered(uint layerMask, bool includeTriggers)
        => new() { layerMask = layerMask, includeTriggers = includeTriggers ? 1 : 0 };

    private static QueryRequest box(Vector3 center, Vector3 halfExtents, Vector3 rotation, uint layerMask,
                                    bool includeTriggers)
    {
        var request = filtered(layerMask, includeTriggers);
        request.shape = BoxShape;
        request.origin = center;
        request.halfExtents = halfExtents;
        request.rotation = rotation;
        return request;
    }

    private static QueryRequest capsule(Vector3 center, float radius, float height, Vector3 rotation, uint layerMask,
                                        bool includeTriggers)
    {
        var request = filtered(layerMask, includeTriggers);
        request.shape = CapsuleShape;
        request.origin = center;
        request.radius = radius;
        request.height = height;
        request.rotation = rotation;
        return request;
    }

    private static bool cast(QueryRequest request, string ignoreUuid, out RaycastHit hit)
    {
        request.ignoreUuid = Marshal.StringToCoTaskMemUTF8(ignoreUuid);
        try
        {
            QueryRecord record;
            var found = NativeBindings.World.shapeCast(&request, &record);
            hit = found ? toHit(&record) : default;
            return found;
        }
        finally
        {
            Marshal.FreeCoTaskMem(request.ignoreUuid);
        }
    }

    private static string[] overlap(QueryRequest request, string ignoreUuid)
    {
        request.ignoreUuid = Marshal.StringToCoTaskMemUTF8(ignoreUuid);
        try
        {
            byte* uuids;
            var count = NativeBindings.World.overlapShape(&request, &uuids);
            var results = count == 0 ? Array.Empty<string>() : new string[count];
            for (var i = 0; i < results.Length; i++)
            {
                results[i] = Encoding.ASCII.GetString(uuids + i * QueryRecord.UuidLength, QueryRecord.UuidLength);
            }

            return results;
        }
        finally
        {
            Marshal.FreeCoTaskMem(request.ignoreUuid);
        }
    }

    private static RaycastHit toHit(QueryRecord* record) => new()
    {
        objectUuid = Encoding.ASCII.GetString(record->uuid, QueryRecord.UuidLength),
        distance = record->distance,
        point = record->point,
        normal = record->normal
    };
}
