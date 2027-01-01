using System;
using System.Numerics;
using System.Runtime.InteropServices;

namespace ScriptBridge;

[StructLayout(LayoutKind.Sequential)]
public unsafe struct RigidBodyBindings
{
    public delegate* unmanaged<IntPtr, float, float, float, float, float, float, int, void> applyForce;
    public delegate* unmanaged<IntPtr, float, float, float, void> setVelocity;
    public delegate* unmanaged<IntPtr, bool> isFalling;
    public delegate* unmanaged<IntPtr, bool> has;
    // New fields go at the END to keep the layout matched with the native RigidBodyBindings struct.
    public delegate* unmanaged<IntPtr, float, float, float, void> setAngularVelocity;
    public delegate* unmanaged<IntPtr, float*, float*, float*, void> getVelocity;
    public delegate* unmanaged<IntPtr, float*, float*, float*, void> getAngularVelocity;
    public delegate* unmanaged<IntPtr, float> getMass;
    public delegate* unmanaged<IntPtr, float, void> setMass;
    public delegate* unmanaged<IntPtr, float> getFriction;
    public delegate* unmanaged<IntPtr, float, void> setFriction;
    public delegate* unmanaged<IntPtr, float> getGravity;
    public delegate* unmanaged<IntPtr, float, void> setGravity;
    public delegate* unmanaged<IntPtr, bool> getDoGravity;
    public delegate* unmanaged<IntPtr, bool, void> setDoGravity;
    public delegate* unmanaged<IntPtr, float> getLinearDamping;
    public delegate* unmanaged<IntPtr, float, void> setLinearDamping;
    public delegate* unmanaged<IntPtr, float> getAngularDamping;
    public delegate* unmanaged<IntPtr, float, void> setAngularDamping;
    public delegate* unmanaged<IntPtr, int> getLockedMovement;
    public delegate* unmanaged<IntPtr, int, void> setLockedMovement;
    public delegate* unmanaged<IntPtr, int> getLockedRotation;
    public delegate* unmanaged<IntPtr, int, void> setLockedRotation;
    public delegate* unmanaged<IntPtr, float*, float*, float*, void> getCenterOfMass;
    public delegate* unmanaged<IntPtr, float, float, float, void> setCenterOfMass;
    public delegate* unmanaged<IntPtr, float*, float*, float*, void> getWorldCenterOfMass;
    public delegate* unmanaged<IntPtr, bool> getKinematic;
    public delegate* unmanaged<IntPtr, bool, void> setKinematic;
}

// How RigidBody.applyForce turns a force into a change of velocity. Velocity is in meters per second, as getVelocity
// and setVelocity read and write it. The engine scales every mode to world units for the tick's dt seconds, the way
// a body's gravity is, so an acceleration of minus the gravity holds a body up and a velocity change moves a body
// the same distance at any tick length. The values must match the native ForceMode in RigidBody.h.
public enum ForceMode
{
    // Mass times meters per second squared: the acceleration is force / mass.
    Force = 0,
    // Meters per second squared, whatever the mass.
    Acceleration = 1,
    // Newton-seconds: the velocity changes by impulse / mass meters per second.
    Impulse = 2,
    // Meters per second, added to the velocity whatever the mass.
    VelocityChange = 3
}

// The world axes a body can be locked along and about. The values must match axisLock in RigidBody.h.
[Flags]
public enum Axes : byte
{
    None = 0,
    X = 1,
    Y = 2,
    Z = 4,
    All = X | Y | Z
}

public unsafe class RigidBody
{
    private readonly IntPtr _uuid;

    internal RigidBody(string uuid)
    {
        _uuid = Marshal.StringToCoTaskMemUTF8(uuid);
    }

    ~RigidBody()
    {
        Marshal.FreeCoTaskMem(_uuid);
    }

    // Applied when physics next runs, this tick, at position in world space; off the center of mass it turns the
    // body too.
    public void applyForce(float x, float y, float z, float px, float py, float pz, ForceMode mode = ForceMode.Force) =>
        NativeBindings.RigidBody.applyForce(_uuid, x, y, z, px, py, pz, (int)mode);

    public void applyForce(Vector3 force, Vector3 position, ForceMode mode = ForceMode.Force)
        => applyForce(force.X, force.Y, force.Z, position.X, position.Y, position.Z, mode);

    // The velocity of the center of mass, in meters per second.
    public void setVelocity(float x, float y, float z) =>
        NativeBindings.RigidBody.setVelocity(_uuid, x, y, z);

    public void setVelocity(Vector3 velocity) => setVelocity(velocity.X, velocity.Y, velocity.Z);

    public void setAngularVelocity(float x, float y, float z) =>
        NativeBindings.RigidBody.setAngularVelocity(_uuid, x, y, z);

    public void setAngularVelocity(Vector3 angularVelocity) =>
        setAngularVelocity(angularVelocity.X, angularVelocity.Y, angularVelocity.Z);

    public bool isFalling() => NativeBindings.RigidBody.isFalling(_uuid);

    // The velocity of the center of mass, in meters per second.
    public Vector3 getVelocity()
    {
        float x = 0, y = 0, z = 0;
        NativeBindings.RigidBody.getVelocity(_uuid, &x, &y, &z);
        return new Vector3(x, y, z);
    }

    public Vector3 getAngularVelocity()
    {
        float x = 0, y = 0, z = 0;
        NativeBindings.RigidBody.getAngularVelocity(_uuid, &x, &y, &z);
        return new Vector3(x, y, z);
    }

    // A kinematic body moves by its velocities, or as a script writes its transform, and pushes what it meets as if
    // infinitely heavy. A velocity set this tick moves it from the next one.
    public bool getKinematic() => NativeBindings.RigidBody.getKinematic(_uuid);

    public void setKinematic(bool kinematic) => NativeBindings.RigidBody.setKinematic(_uuid, kinematic);

    public float getMass() => NativeBindings.RigidBody.getMass(_uuid);

    public void setMass(float mass) => NativeBindings.RigidBody.setMass(_uuid, mass);

    public float getFriction() => NativeBindings.RigidBody.getFriction(_uuid);

    public void setFriction(float friction) => NativeBindings.RigidBody.setFriction(_uuid, friction);

    public float getGravity() => NativeBindings.RigidBody.getGravity(_uuid);

    public void setGravity(float gravity) => NativeBindings.RigidBody.setGravity(_uuid, gravity);

    public bool getDoGravity() => NativeBindings.RigidBody.getDoGravity(_uuid);

    public void setDoGravity(bool doGravity) => NativeBindings.RigidBody.setDoGravity(_uuid, doGravity);

    // Damping is a share per second: the velocity or spin is scaled by exp(-damping * dt) each tick.
    public float getLinearDamping() => NativeBindings.RigidBody.getLinearDamping(_uuid);

    public void setLinearDamping(float damping) => NativeBindings.RigidBody.setLinearDamping(_uuid, damping);

    public float getAngularDamping() => NativeBindings.RigidBody.getAngularDamping(_uuid);

    public void setAngularDamping(float damping) => NativeBindings.RigidBody.setAngularDamping(_uuid, damping);

    // Physics does not move the body along a locked world axis or turn it about one, and its velocities have no part
    // there. A transform a script writes is not restricted.
    public Axes getLockedMovement() => (Axes)NativeBindings.RigidBody.getLockedMovement(_uuid);

    public void setLockedMovement(Axes axes) => NativeBindings.RigidBody.setLockedMovement(_uuid, (int)axes);

    public Axes getLockedRotation() => (Axes)NativeBindings.RigidBody.getLockedRotation(_uuid);

    public void setLockedRotation(Axes axes) => NativeBindings.RigidBody.setLockedRotation(_uuid, (int)axes);

    // Where the body's weight acts and what it turns about, as an offset in the object's local space: it turns and
    // scales with the object. Zero is the transform's position.
    public Vector3 getCenterOfMass()
    {
        float x = 0, y = 0, z = 0;
        NativeBindings.RigidBody.getCenterOfMass(_uuid, &x, &y, &z);
        return new Vector3(x, y, z);
    }

    // The same point in world space, on the object that holds the body. A force applied there does not turn it.
    public Vector3 getWorldCenterOfMass()
    {
        float x = 0, y = 0, z = 0;
        NativeBindings.RigidBody.getWorldCenterOfMass(_uuid, &x, &y, &z);
        return new Vector3(x, y, z);
    }

    public void setCenterOfMass(float x, float y, float z) =>
        NativeBindings.RigidBody.setCenterOfMass(_uuid, x, y, z);

    public void setCenterOfMass(Vector3 centerOfMass) =>
        setCenterOfMass(centerOfMass.X, centerOfMass.Y, centerOfMass.Z);
}