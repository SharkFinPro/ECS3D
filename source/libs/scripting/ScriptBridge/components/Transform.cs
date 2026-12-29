using System;
using System.Buffers;
using System.Numerics;
using System.Runtime.InteropServices;

namespace ScriptBridge;

// Mirrors the native TransformAccess.
public enum TransformAccess : byte
{
    Stale = 0,
    Missing = 1,
    Done = 2
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct TransformBindings
{
    public delegate* unmanaged<ulong, Vector3*, TransformAccess> getPosition;
    public delegate* unmanaged<ulong, Vector3*, TransformAccess> getScale;
    public delegate* unmanaged<ulong, Vector3*, TransformAccess> getRotation;
    public delegate* unmanaged<ulong, float, float, float, TransformAccess> setScale;
    public delegate* unmanaged<ulong, float, float, float, TransformAccess> setRotation;
    public delegate* unmanaged<ulong, float, float, float, TransformAccess> move;
    public delegate* unmanaged<ulong, TransformAccess> start;
    public delegate* unmanaged<ulong, TransformAccess> stop;
    public delegate* unmanaged<IntPtr, bool> has;
    // New fields go at the END to keep the layout matched with the native TransformBindings struct.
    public delegate* unmanaged<ulong, Vector3*, TransformAccess> getLocalPosition;
    public delegate* unmanaged<ulong, Vector3*, TransformAccess> getLocalScale;
    public delegate* unmanaged<ulong, Vector3*, TransformAccess> getLocalRotation;
    public delegate* unmanaged<ulong, float, float, float, TransformAccess> setPosition;
    public delegate* unmanaged<ulong, Quaternion*, TransformAccess> getOrientation;
    public delegate* unmanaged<IntPtr, ulong> acquireHandle;
    public delegate* unmanaged<ulong*, int, Vector3*, int> getPositions;
    public delegate* unmanaged<ulong*, int, Vector3*, int> setPositions;
}

// One warning a window for all wrappers: a stop() reading many destroyed objects would otherwise log each one.
internal static class LostTransformWarning
{
    private const long WindowMilliseconds = 5000;

    private static long? s_lastLogged;
    private static int s_skipped;

    internal static Func<long> Clock { get; set; } = () => Environment.TickCount64;

    internal static void report(string uuid)
    {
        var now = Clock();
        if (s_lastLogged is { } last && now - last < WindowMilliseconds)
        {
            s_skipped++;
            return;
        }

        var others = s_skipped > 0 ? $" {s_skipped} more were lost since the last such warning." : "";
        s_lastLogged = now;
        s_skipped = 0;
        Log.warn($"Transform of object '{uuid}' is gone; calls on it do nothing until it is back.{others}");
    }

    internal static void reset()
    {
        s_lastLogged = null;
        s_skipped = 0;
    }
}

// Calls reach the object through a native handle, acquired on first use and again whenever it goes stale. While
// there is no object under the uuid, each call looks again and otherwise does nothing.
public unsafe class Transform
{
    // Larger batches rent their handle array instead of taking it from the stack.
    private const int StackHandles = 256;

    private readonly string _uuid;
    private ulong _handle;
    private bool _warned;

    internal Transform(string uuid)
    {
        _uuid = uuid;
    }

    public Vector3 getPosition() => read(NativeBindings.Transform.getPosition);

    public Vector3 getScale() => read(NativeBindings.Transform.getScale);

    public Vector3 getRotation() => read(NativeBindings.Transform.getRotation);

    // World orientation, identity when the object has no Transform. Scale is not part of it, so a mirrored
    // object or parent changes how the object looks and not which way it faces.
    public Quaternion getOrientation()
    {
        var orientation = Quaternion.Identity;
        if (retry(NativeBindings.Transform.getOrientation(handle(), &orientation)))
        {
            NativeBindings.Transform.getOrientation(_handle, &orientation);
        }

        return orientation;
    }

    // Unit world-space axes of the object. Forward is -Z, the way cameras and audio listeners face.
    public Vector3 getForward() => Vector3.Transform(-Vector3.UnitZ, getOrientation());

    public Vector3 getRight() => Vector3.Transform(Vector3.UnitX, getOrientation());

    public Vector3 getUp() => Vector3.Transform(Vector3.UnitY, getOrientation());

    public void setScale(float x, float y, float z) => write(NativeBindings.Transform.setScale, x, y, z);

    public void setRotation(float x, float y, float z) => write(NativeBindings.Transform.setRotation, x, y, z);

    public void move(float x, float y, float z) => write(NativeBindings.Transform.move, x, y, z);

    public void start() => run(NativeBindings.Transform.start);

    public void stop() => run(NativeBindings.Transform.stop);

    // getPosition/getScale/getRotation are parent-combined (world); these read this object's own local
    // values.
    public Vector3 getLocalPosition() => read(NativeBindings.Transform.getLocalPosition);

    public Vector3 getLocalScale() => read(NativeBindings.Transform.getLocalScale);

    public Vector3 getLocalRotation() => read(NativeBindings.Transform.getLocalRotation);

    // Overwrites the local position outright (setScale/setRotation's sibling); move() is additive.
    public void setPosition(float x, float y, float z) => write(NativeBindings.Transform.setPosition, x, y, z);

    public void setPosition(Vector3 position) => setPosition(position.X, position.Y, position.Z);

    internal static int getPositions(ReadOnlySpan<Transform> transforms, Span<Vector3> positions)
    {
        requireLength(positions.Length, transforms.Length, nameof(positions));

        ulong[]? rented = null;
        Span<ulong> handles = transforms.Length <= StackHandles
            ? stackalloc ulong[StackHandles]
            : (rented = ArrayPool<ulong>.Shared.Rent(transforms.Length));
        handles = handles[..transforms.Length];
        gather(transforms, handles);

        int reached;
        fixed (ulong* handlePtr = handles)
        fixed (Vector3* positionPtr = positions)
        {
            reached = NativeBindings.Transform.getPositions(handlePtr, handles.Length, positionPtr);
        }

        // The native side zeroes the handles it found stale.
        for (var i = 0; i < handles.Length; i++)
        {
            if (handles[i] != 0 || transforms[i] is not { _handle: not 0 } transform || !transform.acquire())
            {
                continue;
            }

            var position = Vector3.Zero;
            if (NativeBindings.Transform.getPosition(transform._handle, &position) == TransformAccess.Done)
            {
                positions[i] = position;
                reached++;
            }
        }

        if (rented != null)
        {
            ArrayPool<ulong>.Shared.Return(rented);
        }

        return reached;
    }

    internal static int setPositions(ReadOnlySpan<Transform> transforms, ReadOnlySpan<Vector3> positions)
    {
        requireLength(positions.Length, transforms.Length, nameof(positions));

        ulong[]? rented = null;
        Span<ulong> handles = transforms.Length <= StackHandles
            ? stackalloc ulong[StackHandles]
            : (rented = ArrayPool<ulong>.Shared.Rent(transforms.Length));
        handles = handles[..transforms.Length];
        gather(transforms, handles);

        int reached;
        fixed (ulong* handlePtr = handles)
        fixed (Vector3* positionPtr = positions)
        {
            reached = NativeBindings.Transform.setPositions(handlePtr, handles.Length, positionPtr);
        }

        for (var i = 0; i < handles.Length; i++)
        {
            if (handles[i] != 0 || transforms[i] is not { _handle: not 0 } transform || !transform.acquire())
            {
                continue;
            }

            var position = positions[i];
            if (NativeBindings.Transform.setPosition(transform._handle, position.X, position.Y, position.Z)
                == TransformAccess.Done)
            {
                reached++;
            }
        }

        if (rented != null)
        {
            ArrayPool<ulong>.Shared.Return(rented);
        }

        return reached;
    }

    private static void requireLength(int length, int needed, string name)
    {
        if (length < needed)
        {
            throw new ArgumentException($"Holds {length} elements for {needed} transforms.", name);
        }
    }

    // A null entry gets 0, which the native side treats as stale.
    private static void gather(ReadOnlySpan<Transform> transforms, Span<ulong> handles)
    {
        for (var i = 0; i < handles.Length; i++)
        {
            handles[i] = transforms[i]?.handle() ?? 0;
        }
    }

    private Vector3 read(delegate* unmanaged<ulong, Vector3*, TransformAccess> getter)
    {
        var value = Vector3.Zero;
        if (retry(getter(handle(), &value)))
        {
            getter(_handle, &value);
        }

        return value;
    }

    private void write(delegate* unmanaged<ulong, float, float, float, TransformAccess> setter,
                       float x, float y, float z)
    {
        if (retry(setter(handle(), x, y, z)))
        {
            setter(_handle, x, y, z);
        }
    }

    private void run(delegate* unmanaged<ulong, TransformAccess> call)
    {
        if (retry(call(handle())))
        {
            call(_handle);
        }
    }

    private ulong handle()
    {
        if (_handle == 0)
        {
            acquire();
        }

        return _handle;
    }

    // A handle of 0 was looked up for this very call, so only a held one is worth a second look.
    private bool retry(TransformAccess access) => access == TransformAccess.Stale && _handle != 0 && acquire();

    private bool acquire()
    {
        var uuidPtr = Marshal.StringToCoTaskMemUTF8(_uuid);
        try
        {
            _handle = NativeBindings.Transform.acquireHandle(uuidPtr);
        }
        finally
        {
            Marshal.FreeCoTaskMem(uuidPtr);
        }

        if (_handle != 0)
        {
            _warned = false;
            return true;
        }

        // Once per loss, not once per call.
        if (!_warned)
        {
            _warned = true;
            LostTransformWarning.report(_uuid);
        }

        return false;
    }
}
