#ifndef RIGIDBODYBINDINGS_H
#define RIGIDBODYBINDINGS_H

struct RigidBodyBindings
{
  void(*applyForce)(const char* uuid, float x, float y, float z, float px, float py, float pz, int mode);
  void(*setVelocity)(const char* uuid, float x, float y, float z);
  bool(*isFalling)(const char* uuid);
  bool(*has)(const char* uuid);
  // New fields go at the END to keep the layout matched with the C# RigidBodyBindings struct.
  void(*setAngularVelocity)(const char* uuid, float x, float y, float z);
  void(*getVelocity)(const char* uuid, float* x, float* y, float* z);
  void(*getAngularVelocity)(const char* uuid, float* x, float* y, float* z);
  float(*getMass)(const char* uuid);
  void(*setMass)(const char* uuid, float mass);
  float(*getFriction)(const char* uuid);
  void(*setFriction)(const char* uuid, float friction);
  float(*getGravity)(const char* uuid);
  void(*setGravity)(const char* uuid, float gravity);
  bool(*getDoGravity)(const char* uuid);
  void(*setDoGravity)(const char* uuid, bool doGravity);
  float(*getLinearDamping)(const char* uuid);
  void(*setLinearDamping)(const char* uuid, float damping);
  float(*getAngularDamping)(const char* uuid);
  void(*setAngularDamping)(const char* uuid, float damping);
  int(*getLockedMovement)(const char* uuid);
  void(*setLockedMovement)(const char* uuid, int axes);
  int(*getLockedRotation)(const char* uuid);
  void(*setLockedRotation)(const char* uuid, int axes);
  void(*getCenterOfMass)(const char* uuid, float* x, float* y, float* z);
  void(*setCenterOfMass)(const char* uuid, float x, float y, float z);
  void(*getWorldCenterOfMass)(const char* uuid, float* x, float* y, float* z);
  bool(*getKinematic)(const char* uuid);
  void(*setKinematic)(const char* uuid, bool kinematic);
};

class RigidBodyBindingsProvider {
public:
  [[nodiscard]] static RigidBodyBindings getBindings();

private:
  // find() resolves uuid -> RigidBody via BindingContext. applyForce queues a force on the RigidBody
  // data (PhysicsSystem drains it each tick) so scripting stays independent of ECS3DSim. mode is a ForceMode,
  // which says what units the force is in; one out of range queues nothing.
  static void bindApplyForce(const char* uuid, float x, float y, float z, float px, float py, float pz, int mode);
  static void bindSetVelocity(const char* uuid, float x, float y, float z);

  // Overwrite the angular velocity (degrees per second). A player script zeroes it to keep mouse-look authoritative
  // (physics integrates rotation from angular velocity, which a collision-induced spin would otherwise fight).
  static void bindSetAngularVelocity(const char* uuid, float x, float y, float z);

  static bool bindIsFalling(const char* uuid);

  // Whether the object identified by uuid currently has a RigidBody (backs World.tryGetRigidBody).
  static bool bindHas(const char* uuid);

  static void bindGetVelocity(const char* uuid, float* x, float* y, float* z);
  static void bindGetAngularVelocity(const char* uuid, float* x, float* y, float* z);

  static float bindGetMass(const char* uuid);
  // Not covered by the per-tick state delta (Transform only), so mutating setters record a component
  // edit for BindingContext/ServerApp to replicate, the same as ModelRendererBindings.
  static void bindSetMass(const char* uuid, float mass);

  static float bindGetFriction(const char* uuid);
  static void bindSetFriction(const char* uuid, float friction);

  static float bindGetGravity(const char* uuid);
  static void bindSetGravity(const char* uuid, float gravity);

  static bool bindGetDoGravity(const char* uuid);
  static void bindSetDoGravity(const char* uuid, bool doGravity);

  static float bindGetLinearDamping(const char* uuid);
  static void bindSetLinearDamping(const char* uuid, float damping);

  static float bindGetAngularDamping(const char* uuid);
  static void bindSetAngularDamping(const char* uuid, float damping);

  // axisLock bits; bits outside x, y and z are dropped.
  static int bindGetLockedMovement(const char* uuid);
  static void bindSetLockedMovement(const char* uuid, int axes);

  static int bindGetLockedRotation(const char* uuid);
  static void bindSetLockedRotation(const char* uuid, int axes);

  // Local to the object.
  static void bindGetCenterOfMass(const char* uuid, float* x, float* y, float* z);
  static void bindSetCenterOfMass(const char* uuid, float x, float y, float z);

  // In world space, placed by the transform of the object that holds the body.
  static void bindGetWorldCenterOfMass(const char* uuid, float* x, float* y, float* z);

  static bool bindGetKinematic(const char* uuid);
  static void bindSetKinematic(const char* uuid, bool kinematic);
};



#endif //RIGIDBODYBINDINGS_H
