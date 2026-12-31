using System;
using System.Numerics;
using System.Runtime.InteropServices;
using ScriptBridge;
using static ECS3DManagedTests.FakeNatives;

namespace ECS3DManagedTests;

internal static unsafe class FakeRigidBodyNatives
{
  [UnmanagedCallersOnly]
  private static void RigidBodyApplyForce(IntPtr u, float x, float y, float z, float px, float py, float pz,
                                          int mode) =>
    Rec("RigidBody.applyForce", u, x, y, z, px, py, pz, mode);

  [UnmanagedCallersOnly]
  private static void RigidBodySetVelocity(IntPtr u, float x, float y, float z) =>
    Rec("RigidBody.setVelocity", u, x, y, z);

  [UnmanagedCallersOnly]
  private static byte RigidBodyIsFalling(IntPtr u)
  {
    Rec("RigidBody.isFalling", u);
    return Flag("RigidBody.isFalling");
  }

  [UnmanagedCallersOnly]
  private static byte RigidBodyHas(IntPtr u)
  {
    Rec("RigidBody.has", u);
    return FlagFor("RigidBody.has", u);
  }

  [UnmanagedCallersOnly]
  private static void RigidBodySetAngularVelocity(IntPtr u, float x, float y, float z) =>
    Rec("RigidBody.setAngularVelocity", u, x, y, z);

  [UnmanagedCallersOnly]
  private static void RigidBodyGetVelocity(IntPtr u, float* x, float* y, float* z)
  {
    Rec("RigidBody.getVelocity", u);
    OutVec3("RigidBody.getVelocity", x, y, z);
  }

  [UnmanagedCallersOnly]
  private static void RigidBodyGetAngularVelocity(IntPtr u, float* x, float* y, float* z)
  {
    Rec("RigidBody.getAngularVelocity", u);
    OutVec3("RigidBody.getAngularVelocity", x, y, z);
  }

  [UnmanagedCallersOnly]
  private static float RigidBodyGetMass(IntPtr u)
  {
    Rec("RigidBody.getMass", u);
    return Get<float>("RigidBody.getMass");
  }

  [UnmanagedCallersOnly]
  private static void RigidBodySetMass(IntPtr u, float value) => Rec("RigidBody.setMass", u, value);

  [UnmanagedCallersOnly]
  private static float RigidBodyGetFriction(IntPtr u)
  {
    Rec("RigidBody.getFriction", u);
    return Get<float>("RigidBody.getFriction");
  }

  [UnmanagedCallersOnly]
  private static void RigidBodySetFriction(IntPtr u, float value) => Rec("RigidBody.setFriction", u, value);

  [UnmanagedCallersOnly]
  private static float RigidBodyGetGravity(IntPtr u)
  {
    Rec("RigidBody.getGravity", u);
    return Get<float>("RigidBody.getGravity");
  }

  [UnmanagedCallersOnly]
  private static void RigidBodySetGravity(IntPtr u, float value) => Rec("RigidBody.setGravity", u, value);

  [UnmanagedCallersOnly]
  private static byte RigidBodyGetDoGravity(IntPtr u)
  {
    Rec("RigidBody.getDoGravity", u);
    return Flag("RigidBody.getDoGravity");
  }

  [UnmanagedCallersOnly]
  private static void RigidBodySetDoGravity(IntPtr u, byte value) => Rec("RigidBody.setDoGravity", u, value);

  [UnmanagedCallersOnly]
  private static float RigidBodyGetLinearDamping(IntPtr u)
  {
    Rec("RigidBody.getLinearDamping", u);
    return Get<float>("RigidBody.getLinearDamping");
  }

  [UnmanagedCallersOnly]
  private static void RigidBodySetLinearDamping(IntPtr u, float value) => Rec("RigidBody.setLinearDamping", u, value);

  [UnmanagedCallersOnly]
  private static float RigidBodyGetAngularDamping(IntPtr u)
  {
    Rec("RigidBody.getAngularDamping", u);
    return Get<float>("RigidBody.getAngularDamping");
  }

  [UnmanagedCallersOnly]
  private static void RigidBodySetAngularDamping(IntPtr u, float value) =>
    Rec("RigidBody.setAngularDamping", u, value);

  [UnmanagedCallersOnly]
  private static int RigidBodyGetLockedMovement(IntPtr u)
  {
    Rec("RigidBody.getLockedMovement", u);
    return Get<int>("RigidBody.getLockedMovement");
  }

  [UnmanagedCallersOnly]
  private static void RigidBodySetLockedMovement(IntPtr u, int axes) => Rec("RigidBody.setLockedMovement", u, axes);

  [UnmanagedCallersOnly]
  private static int RigidBodyGetLockedRotation(IntPtr u)
  {
    Rec("RigidBody.getLockedRotation", u);
    return Get<int>("RigidBody.getLockedRotation");
  }

  [UnmanagedCallersOnly]
  private static void RigidBodySetLockedRotation(IntPtr u, int axes) => Rec("RigidBody.setLockedRotation", u, axes);

  [UnmanagedCallersOnly]
  private static void RigidBodyGetCenterOfMass(IntPtr u, float* x, float* y, float* z)
  {
    Rec("RigidBody.getCenterOfMass", u);
    OutVec3("RigidBody.getCenterOfMass", x, y, z);
  }

  [UnmanagedCallersOnly]
  private static void RigidBodyGetWorldCenterOfMass(IntPtr u, float* x, float* y, float* z)
  {
    Rec("RigidBody.getWorldCenterOfMass", u);
    OutVec3("RigidBody.getWorldCenterOfMass", x, y, z);
  }

  [UnmanagedCallersOnly]
  private static byte RigidBodyGetKinematic(IntPtr u)
  {
    Rec("RigidBody.getKinematic", u);
    return Get<bool>("RigidBody.getKinematic") ? (byte)1 : (byte)0;
  }

  [UnmanagedCallersOnly]
  private static void RigidBodySetKinematic(IntPtr u, byte kinematic) =>
    Rec("RigidBody.setKinematic", u, kinematic);

  [UnmanagedCallersOnly]
  private static void RigidBodySetCenterOfMass(IntPtr u, float x, float y, float z) =>
    Rec("RigidBody.setCenterOfMass", u, x, y, z);

  internal static RigidBodyBindings Make() => new()
  {
    applyForce = &RigidBodyApplyForce,
    setVelocity = &RigidBodySetVelocity,
    isFalling = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&RigidBodyIsFalling,
    has = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&RigidBodyHas,
    setAngularVelocity = &RigidBodySetAngularVelocity,
    getVelocity = &RigidBodyGetVelocity,
    getAngularVelocity = &RigidBodyGetAngularVelocity,
    getMass = &RigidBodyGetMass,
    setMass = &RigidBodySetMass,
    getFriction = &RigidBodyGetFriction,
    setFriction = &RigidBodySetFriction,
    getGravity = &RigidBodyGetGravity,
    setGravity = &RigidBodySetGravity,
    getDoGravity =
      (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&RigidBodyGetDoGravity,
    setDoGravity =
      (delegate* unmanaged<IntPtr, bool, void>)(void*)(delegate* unmanaged<IntPtr, byte, void>)&RigidBodySetDoGravity,
    getLinearDamping = &RigidBodyGetLinearDamping,
    setLinearDamping = &RigidBodySetLinearDamping,
    getAngularDamping = &RigidBodyGetAngularDamping,
    setAngularDamping = &RigidBodySetAngularDamping,
    getLockedMovement = &RigidBodyGetLockedMovement,
    setLockedMovement = &RigidBodySetLockedMovement,
    getLockedRotation = &RigidBodyGetLockedRotation,
    setLockedRotation = &RigidBodySetLockedRotation,
    getCenterOfMass = &RigidBodyGetCenterOfMass,
    setCenterOfMass = &RigidBodySetCenterOfMass,
    getWorldCenterOfMass = &RigidBodyGetWorldCenterOfMass,
    getKinematic =
      (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&RigidBodyGetKinematic,
    setKinematic =
      (delegate* unmanaged<IntPtr, bool, void>)(void*)(delegate* unmanaged<IntPtr, byte, void>)&RigidBodySetKinematic
  };
}
