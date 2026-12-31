using System;
using System.Numerics;
using System.Runtime.InteropServices;

namespace ScriptBridge;

[StructLayout(LayoutKind.Sequential)]
public unsafe struct ColliderBindings
{
    public delegate* unmanaged<IntPtr, int> getShape;

    public delegate* unmanaged<IntPtr, bool> getIsTrigger;
    public delegate* unmanaged<IntPtr, bool, bool> setIsTrigger;

    public delegate* unmanaged<IntPtr, uint> getLayer;
    public delegate* unmanaged<IntPtr, uint, bool> setLayer;

    public delegate* unmanaged<IntPtr, uint> getMask;
    public delegate* unmanaged<IntPtr, uint, bool> setMask;

    public delegate* unmanaged<IntPtr, float> getBounciness;
    public delegate* unmanaged<IntPtr, float, bool> setBounciness;

    public delegate* unmanaged<IntPtr, float*, float*, float*, bool> getBoxOffset;
    public delegate* unmanaged<IntPtr, float, float, float, bool> setBoxOffset;
    public delegate* unmanaged<IntPtr, float*, float*, float*, bool> getBoxSize;
    public delegate* unmanaged<IntPtr, float, float, float, bool> setBoxSize;

    public delegate* unmanaged<IntPtr, float*, float*, float*, bool> getSphereOffset;
    public delegate* unmanaged<IntPtr, float, float, float, bool> setSphereOffset;
    public delegate* unmanaged<IntPtr, float*, bool> getSphereRadius;
    public delegate* unmanaged<IntPtr, float, bool> setSphereRadius;

    public delegate* unmanaged<IntPtr, bool> has;

    public delegate* unmanaged<IntPtr, float*, float*, float*, bool> getCapsuleOffset;
    public delegate* unmanaged<IntPtr, float, float, float, bool> setCapsuleOffset;
    public delegate* unmanaged<IntPtr, float*, bool> getCapsuleRadius;
    public delegate* unmanaged<IntPtr, float, bool> setCapsuleRadius;
    public delegate* unmanaged<IntPtr, float*, bool> getCapsuleHeight;
    public delegate* unmanaged<IntPtr, float, bool> setCapsuleHeight;

    public delegate* unmanaged<IntPtr, float*, float*, float*, bool> getConvexMeshOffset;
    public delegate* unmanaged<IntPtr, float, float, float, bool> setConvexMeshOffset;
    public delegate* unmanaged<IntPtr, uint*, bool> getConvexMeshVertexCount;

    public delegate* unmanaged<IntPtr, float*, float*, float*, bool> getCylinderOffset;
    public delegate* unmanaged<IntPtr, float, float, float, bool> setCylinderOffset;
    public delegate* unmanaged<IntPtr, float*, bool> getCylinderRadius;
    public delegate* unmanaged<IntPtr, float, bool> setCylinderRadius;
    public delegate* unmanaged<IntPtr, float*, bool> getCylinderHeight;
    public delegate* unmanaged<IntPtr, float, bool> setCylinderHeight;

    public delegate* unmanaged<IntPtr, IntPtr> getMaterial;
    public delegate* unmanaged<IntPtr, IntPtr, bool> setMaterial;
    public delegate* unmanaged<IntPtr, float*, float*, float*, bool> getStaticMeshOffset;
    public delegate* unmanaged<IntPtr, float, float, float, bool> setStaticMeshOffset;
    public delegate* unmanaged<IntPtr, uint*, bool> getStaticMeshVertexCount;
}

// A collider's shape (backed by ColliderBindings.getShape) so a script can branch without knowing the
// concrete type up front, plus the shape-shared trigger/layer/mask/bounciness fields and per-shape shape/offset
// accessors. An offset is local to the object: it turns and scales with it. New shapes add their own group of
// accessors the same way, without touching ColliderShape or the common members here.
//
// Values must be kept in step with the native switch in ColliderBindingsProvider::bindGetShape
// (source/libs/scripting/bindings/ColliderBindings.cpp), which is the only thing that assigns them.
public enum ColliderShape
{
    None = 0,
    Box = 1,
    Sphere = 2,
    Capsule = 3,
    ConvexMesh = 4,
    Terrain = 5,
    Cylinder = 6,
    StaticMesh = 7
}

// Reached via World.tryGetCollider like Transform/RigidBody. getShape() names the concrete shape; the
// box-only, sphere-only, capsule-only, cylinder-only, convex-mesh-only and static-mesh-only accessors below fail safely (false / neutral default, nothing changed) when
// called on the wrong shape - check getShape() first, or just take the false and move on.
public unsafe class Collider
{
    private readonly IntPtr _uuid;

    internal Collider(string uuid)
    {
        _uuid = Marshal.StringToCoTaskMemUTF8(uuid);
    }

    ~Collider()
    {
        Marshal.FreeCoTaskMem(_uuid);
    }

    public ColliderShape getShape() => (ColliderShape)NativeBindings.Collider.getShape(_uuid);

    public bool getIsTrigger() => NativeBindings.Collider.getIsTrigger(_uuid);

    public bool setIsTrigger(bool isTrigger) => NativeBindings.Collider.setIsTrigger(_uuid, isTrigger);

    public uint getLayer() => NativeBindings.Collider.getLayer(_uuid);

    public bool setLayer(uint layer) => NativeBindings.Collider.setLayer(_uuid, layer);

    public uint getMask() => NativeBindings.Collider.getMask(_uuid);

    public bool setMask(uint mask) => NativeBindings.Collider.setMask(_uuid, mask);

    // How much of its approach speed a contact keeps, 0 to 1. A terrain has none, so setting it there returns false.
    public float getBounciness() => NativeBindings.Collider.getBounciness(_uuid);

    public bool setBounciness(float bounciness) => NativeBindings.Collider.setBounciness(_uuid, bounciness);

    // The physics material asset's uuid, or an empty string for none. A material replaces the collider's
    // bounciness and its body's friction.
    public string getMaterialUUID() =>
        Marshal.PtrToStringUTF8(NativeBindings.Collider.getMaterial(_uuid)) ?? "";

    // Takes a physics material's asset uuid, or an empty string to clear it. False, changing nothing, for anything
    // else and on a terrain, whose materials come from its palette.
    public bool setMaterial(string materialUUID)
    {
        var assetPtr = Marshal.StringToCoTaskMemUTF8(materialUUID);
        try
        {
            return NativeBindings.Collider.setMaterial(_uuid, assetPtr);
        }
        finally
        {
            Marshal.FreeCoTaskMem(assetPtr);
        }
    }

    public bool tryGetBoxOffset(out Vector3 offset)
    {
        float x = 0, y = 0, z = 0;
        var ok = NativeBindings.Collider.getBoxOffset(_uuid, &x, &y, &z);
        offset = ok ? new Vector3(x, y, z) : Vector3.Zero;
        return ok;
    }

    public bool setBoxOffset(float x, float y, float z) => NativeBindings.Collider.setBoxOffset(_uuid, x, y, z);

    public bool setBoxOffset(Vector3 offset) => setBoxOffset(offset.X, offset.Y, offset.Z);

    public bool tryGetBoxSize(out Vector3 size)
    {
        float x = 0, y = 0, z = 0;
        var ok = NativeBindings.Collider.getBoxSize(_uuid, &x, &y, &z);
        size = ok ? new Vector3(x, y, z) : Vector3.Zero;
        return ok;
    }

    public bool setBoxSize(float x, float y, float z) => NativeBindings.Collider.setBoxSize(_uuid, x, y, z);

    public bool setBoxSize(Vector3 size) => setBoxSize(size.X, size.Y, size.Z);

    public bool tryGetSphereOffset(out Vector3 offset)
    {
        float x = 0, y = 0, z = 0;
        var ok = NativeBindings.Collider.getSphereOffset(_uuid, &x, &y, &z);
        offset = ok ? new Vector3(x, y, z) : Vector3.Zero;
        return ok;
    }

    public bool setSphereOffset(float x, float y, float z) => NativeBindings.Collider.setSphereOffset(_uuid, x, y, z);

    public bool setSphereOffset(Vector3 offset) => setSphereOffset(offset.X, offset.Y, offset.Z);

    public bool tryGetSphereRadius(out float radius)
    {
        float r = 0;
        var ok = NativeBindings.Collider.getSphereRadius(_uuid, &r);
        radius = ok ? r : 0f;
        return ok;
    }

    public bool setSphereRadius(float radius) => NativeBindings.Collider.setSphereRadius(_uuid, radius);

    public bool tryGetCapsuleOffset(out Vector3 offset)
    {
        float x = 0, y = 0, z = 0;
        var ok = NativeBindings.Collider.getCapsuleOffset(_uuid, &x, &y, &z);
        offset = ok ? new Vector3(x, y, z) : Vector3.Zero;
        return ok;
    }

    public bool setCapsuleOffset(float x, float y, float z) => NativeBindings.Collider.setCapsuleOffset(_uuid, x, y, z);

    public bool setCapsuleOffset(Vector3 offset) => setCapsuleOffset(offset.X, offset.Y, offset.Z);

    public bool tryGetCapsuleRadius(out float radius)
    {
        float r = 0;
        var ok = NativeBindings.Collider.getCapsuleRadius(_uuid, &r);
        radius = ok ? r : 0f;
        return ok;
    }

    public bool setCapsuleRadius(float radius) => NativeBindings.Collider.setCapsuleRadius(_uuid, radius);

    public bool tryGetCapsuleHeight(out float height)
    {
        float h = 0;
        var ok = NativeBindings.Collider.getCapsuleHeight(_uuid, &h);
        height = ok ? h : 0f;
        return ok;
    }

    public bool setCapsuleHeight(float height) => NativeBindings.Collider.setCapsuleHeight(_uuid, height);

    public bool tryGetCylinderOffset(out Vector3 offset)
    {
        float x = 0, y = 0, z = 0;
        var ok = NativeBindings.Collider.getCylinderOffset(_uuid, &x, &y, &z);
        offset = ok ? new Vector3(x, y, z) : Vector3.Zero;
        return ok;
    }

    public bool setCylinderOffset(float x, float y, float z) => NativeBindings.Collider.setCylinderOffset(_uuid, x, y, z);

    public bool setCylinderOffset(Vector3 offset) => setCylinderOffset(offset.X, offset.Y, offset.Z);

    public bool tryGetCylinderRadius(out float radius)
    {
        float r = 0;
        var ok = NativeBindings.Collider.getCylinderRadius(_uuid, &r);
        radius = ok ? r : 0f;
        return ok;
    }

    public bool setCylinderRadius(float radius) => NativeBindings.Collider.setCylinderRadius(_uuid, radius);

    // The full height from cap to cap.
    public bool tryGetCylinderHeight(out float height)
    {
        float h = 0;
        var ok = NativeBindings.Collider.getCylinderHeight(_uuid, &h);
        height = ok ? h : 0f;
        return ok;
    }

    public bool setCylinderHeight(float height) => NativeBindings.Collider.setCylinderHeight(_uuid, height);

    public bool tryGetConvexMeshOffset(out Vector3 offset)
    {
        float x = 0, y = 0, z = 0;
        var ok = NativeBindings.Collider.getConvexMeshOffset(_uuid, &x, &y, &z);
        offset = ok ? new Vector3(x, y, z) : Vector3.Zero;
        return ok;
    }

    public bool setConvexMeshOffset(float x, float y, float z) => NativeBindings.Collider.setConvexMeshOffset(_uuid, x, y, z);

    public bool setConvexMeshOffset(Vector3 offset) => setConvexMeshOffset(offset.X, offset.Y, offset.Z);

    // The hull is built from a model in the editor, so scripts can read how many vertices it has but not change it.
    public bool tryGetConvexMeshVertexCount(out uint count)
    {
        uint n = 0;
        var ok = NativeBindings.Collider.getConvexMeshVertexCount(_uuid, &n);
        count = ok ? n : 0u;
        return ok;
    }

    public bool tryGetStaticMeshOffset(out Vector3 offset)
    {
        float x = 0, y = 0, z = 0;
        var ok = NativeBindings.Collider.getStaticMeshOffset(_uuid, &x, &y, &z);
        offset = ok ? new Vector3(x, y, z) : Vector3.Zero;
        return ok;
    }

    // Replicates the whole collider, mesh included, so set it seldom rather than every tick.
    public bool setStaticMeshOffset(float x, float y, float z) => NativeBindings.Collider.setStaticMeshOffset(_uuid, x, y, z);

    public bool setStaticMeshOffset(Vector3 offset) => setStaticMeshOffset(offset.X, offset.Y, offset.Z);

    // Scripts have no way to change the mesh, so its vertex count is read-only.
    public bool tryGetStaticMeshVertexCount(out uint count)
    {
        uint n = 0;
        var ok = NativeBindings.Collider.getStaticMeshVertexCount(_uuid, &n);
        count = ok ? n : 0u;
        return ok;
    }
}
