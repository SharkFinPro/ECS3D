#ifndef TRANSFORMBINDINGS_H
#define TRANSFORMBINDINGS_H

#include <glm/vec3.hpp>
#include <cstdint>

// Mirrors the managed TransformAccess.
enum class TransformAccess : uint8_t {
  stale = 0,   // the handle resolves to nothing; acquire a new one
  missing = 1, // the object has no Transform
  done = 2
};

// Calls take a handle from acquireHandle (see ObjectHandles). Getters leave the output alone unless done.
// New fields go at the END to keep the layout matched with the C# TransformBindings struct.
struct TransformBindings
{
  TransformAccess(*getPosition)(uint64_t handle, glm::vec3* out);
  TransformAccess(*getScale)(uint64_t handle, glm::vec3* out);
  TransformAccess(*getRotation)(uint64_t handle, glm::vec3* out);
  TransformAccess(*setScale)(uint64_t handle, float x, float y, float z);
  TransformAccess(*setRotation)(uint64_t handle, float x, float y, float z);
  TransformAccess(*move)(uint64_t handle, float x, float y, float z);
  TransformAccess(*start)(uint64_t handle);
  TransformAccess(*stop)(uint64_t handle);
  bool(*has)(const char* uuid);
  // getPosition/getScale/getRotation are parent-combined (world); these read this object's own local
  // values, matching Transform::getLocalPosition/getLocalScale/getLocalRotation.
  TransformAccess(*getLocalPosition)(uint64_t handle, glm::vec3* out);
  TransformAccess(*getLocalScale)(uint64_t handle, glm::vec3* out);
  TransformAccess(*getLocalRotation)(uint64_t handle, glm::vec3* out);
  // Overwrites the local position outright (setScale/setRotation's sibling); move() is additive.
  TransformAccess(*setPosition)(uint64_t handle, float x, float y, float z);
  // World orientation as a unit quaternion, written as x, y, z, w.
  TransformAccess(*getOrientation)(uint64_t handle, float* xyzw);
  uint64_t(*acquireHandle)(const char* uuid);
  // getPosition/setPosition over count handles. A stale one is set to 0 for the caller to retry; its read is
  // zero. Both return how many reached a Transform.
  int32_t(*getPositions)(uint64_t* handles, int32_t count, glm::vec3* out);
  int32_t(*setPositions)(uint64_t* handles, int32_t count, const glm::vec3* positions);
  // The counterparts of setPosition, setRotation, setScale and setPositions, which all set local values.
  TransformAccess(*setWorldPosition)(uint64_t handle, float x, float y, float z);
  TransformAccess(*setWorldRotation)(uint64_t handle, float x, float y, float z);
  TransformAccess(*setWorldScale)(uint64_t handle, float x, float y, float z);
  // Applied in order, so a parent listed before its child is in place when the child is converted.
  int32_t(*setWorldPositions)(uint64_t* handles, int32_t count, const glm::vec3* positions);
};

class TransformBindingsProvider {
public:
  [[nodiscard]] static TransformBindings getBindings();

private:
  static TransformAccess bindGetPosition(uint64_t handle, glm::vec3* out);
  static TransformAccess bindGetScale(uint64_t handle, glm::vec3* out);
  static TransformAccess bindGetRotation(uint64_t handle, glm::vec3* out);

  static TransformAccess bindSetScale(uint64_t handle, float x, float y, float z);
  static TransformAccess bindSetRotation(uint64_t handle, float x, float y, float z);

  static TransformAccess bindMove(uint64_t handle, float x, float y, float z);

  static TransformAccess bindStart(uint64_t handle);
  static TransformAccess bindStop(uint64_t handle);

  // Whether the object identified by uuid currently has a Transform (backs World.tryGetTransform).
  static bool bindHas(const char* uuid);

  static TransformAccess bindGetLocalPosition(uint64_t handle, glm::vec3* out);
  static TransformAccess bindGetLocalScale(uint64_t handle, glm::vec3* out);
  static TransformAccess bindGetLocalRotation(uint64_t handle, glm::vec3* out);

  static TransformAccess bindSetPosition(uint64_t handle, float x, float y, float z);

  static TransformAccess bindGetOrientation(uint64_t handle, float* xyzw);

  static uint64_t bindAcquireHandle(const char* uuid);

  static int32_t bindGetPositions(uint64_t* handles, int32_t count, glm::vec3* out);
  static int32_t bindSetPositions(uint64_t* handles, int32_t count, const glm::vec3* positions);

  static TransformAccess bindSetWorldPosition(uint64_t handle, float x, float y, float z);
  static TransformAccess bindSetWorldRotation(uint64_t handle, float x, float y, float z);
  static TransformAccess bindSetWorldScale(uint64_t handle, float x, float y, float z);
  static int32_t bindSetWorldPositions(uint64_t* handles, int32_t count, const glm::vec3* positions);
};



#endif //TRANSFORMBINDINGS_H
