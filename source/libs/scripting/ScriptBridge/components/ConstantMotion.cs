using System;
using System.Numerics;
using System.Runtime.InteropServices;

namespace ScriptBridge;

[StructLayout(LayoutKind.Sequential)]
public unsafe struct ConstantMotionBindings
{
    public delegate* unmanaged<IntPtr, float*, float*, float*, void> getSpin;
    public delegate* unmanaged<IntPtr, float, float, float, void> setSpin;
    public delegate* unmanaged<IntPtr, float*, float*, float*, void> getVelocity;
    public delegate* unmanaged<IntPtr, float, float, float, void> setVelocity;
    public delegate* unmanaged<IntPtr, float> getPeriod;
    public delegate* unmanaged<IntPtr, float, void> setPeriod;
    public delegate* unmanaged<IntPtr, int> getRepeat;
    public delegate* unmanaged<IntPtr, int, void> setRepeat;
    public delegate* unmanaged<IntPtr, bool> isMoving;
    public delegate* unmanaged<IntPtr, bool> has;
}

// Values match the native MotionRepeat enum.
public enum MotionRepeat
{
    Restart = 0,
    BackAndForth = 1
}

// The spin and velocity that move an object by time alone. Reached via World.tryGetConstantMotion like the other
// components. A change replicates to clients, and the motion carries on from the object's current pose: its
// travel starts again from there. A non-finite number is ignored, and so is an unknown repeat. An object with a
// RigidBody is not moved.
public unsafe class ConstantMotion
{
    private readonly IntPtr _uuid;

    internal ConstantMotion(string uuid)
    {
        _uuid = Marshal.StringToCoTaskMemUTF8(uuid);
    }

    ~ConstantMotion()
    {
        Marshal.FreeCoTaskMem(_uuid);
    }

    // Degrees per second about the owner's own axes: the direction is the spin axis and the length the speed.
    public Vector3 getSpin()
    {
        float x = 0, y = 0, z = 0;
        NativeBindings.ConstantMotion.getSpin(_uuid, &x, &y, &z);

        return new Vector3(x, y, z);
    }

    public void setSpin(float x, float y, float z) => NativeBindings.ConstantMotion.setSpin(_uuid, x, y, z);

    public void setSpin(Vector3 spin) => setSpin(spin.X, spin.Y, spin.Z);

    // Units per second in the parent's space.
    public Vector3 getVelocity()
    {
        float x = 0, y = 0, z = 0;
        NativeBindings.ConstantMotion.getVelocity(_uuid, &x, &y, &z);

        return new Vector3(x, y, z);
    }

    public void setVelocity(float x, float y, float z) =>
        NativeBindings.ConstantMotion.setVelocity(_uuid, x, y, z);

    public void setVelocity(Vector3 velocity) => setVelocity(velocity.X, velocity.Y, velocity.Z);

    // Seconds after which the velocity's travel repeats; 0 never does. A negative value becomes 0.
    public float getPeriod() => NativeBindings.ConstantMotion.getPeriod(_uuid);

    public void setPeriod(float period) => NativeBindings.ConstantMotion.setPeriod(_uuid, period);

    public MotionRepeat getRepeat() => (MotionRepeat)NativeBindings.ConstantMotion.getRepeat(_uuid);

    public void setRepeat(MotionRepeat repeat) => NativeBindings.ConstantMotion.setRepeat(_uuid, (int)repeat);

    // False when both the spin and the velocity are zero.
    public bool isMoving() => NativeBindings.ConstantMotion.isMoving(_uuid);
}
