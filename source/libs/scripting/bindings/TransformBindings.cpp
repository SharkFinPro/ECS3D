#include "TransformBindings.h"
#include "BindingContext.h"
#include "ObjectHandles.h"
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/Transform.h>
#include <string_view>

static_assert(sizeof(glm::vec3) == 3 * sizeof(float), "the managed side passes a Vector3");

namespace {
  // Not getComponent, whose copy and cast cost more than the rest of a call.
  Transform* transformOf(const Object& object)
  {
    const auto& components = object.getComponents();
    const auto transform = components.find(ComponentType::transform);

    return transform == components.end() ? nullptr : static_cast<Transform*>(transform->second.get());
  }

  template<typename Use>
  TransformAccess withTransform(const uint64_t handle, const Use& use)
  {
    const auto object = ObjectHandles::resolve(handle);
    if (!object)
    {
      return TransformAccess::stale;
    }

    const auto transform = transformOf(*object);
    if (!transform)
    {
      return TransformAccess::missing;
    }

    use(*transform);
    return TransformAccess::done;
  }

  template<typename Set>
  int32_t setEach(uint64_t* handles, const int32_t count, const glm::vec3* positions, const Set& set)
  {
    int32_t reached = 0;
    for (int32_t i = 0; i < count; ++i)
    {
      const auto access = set(handles[i], positions[i].x, positions[i].y, positions[i].z);
      if (access == TransformAccess::stale)
      {
        handles[i] = 0;
      }

      reached += access == TransformAccess::done ? 1 : 0;
    }

    return reached;
  }
}

TransformBindings TransformBindingsProvider::getBindings()
{
  return TransformBindings {
    .getPosition = &bindGetPosition,
    .getScale = &bindGetScale,
    .getRotation = &bindGetRotation,
    .setScale = &bindSetScale,
    .setRotation = &bindSetRotation,
    .move = &bindMove,
    .start = &bindStart,
    .stop = &bindStop,
    .has = &bindHas,
    .getLocalPosition = &bindGetLocalPosition,
    .getLocalScale = &bindGetLocalScale,
    .getLocalRotation = &bindGetLocalRotation,
    .setPosition = &bindSetPosition,
    .getOrientation = &bindGetOrientation,
    .acquireHandle = &bindAcquireHandle,
    .getPositions = &bindGetPositions,
    .setPositions = &bindSetPositions,
    .setWorldPosition = &bindSetWorldPosition,
    .setWorldRotation = &bindSetWorldRotation,
    .setWorldScale = &bindSetWorldScale,
    .setWorldPositions = &bindSetWorldPositions
  };
}

TransformAccess TransformBindingsProvider::bindGetPosition(const uint64_t handle, glm::vec3* out)
{
  return withTransform(handle, [out](const Transform& transform) { *out = transform.getPosition(); });
}

TransformAccess TransformBindingsProvider::bindGetScale(const uint64_t handle, glm::vec3* out)
{
  return withTransform(handle, [out](const Transform& transform) { *out = transform.getScale(); });
}

TransformAccess TransformBindingsProvider::bindGetRotation(const uint64_t handle, glm::vec3* out)
{
  return withTransform(handle, [out](const Transform& transform) { *out = transform.getRotation(); });
}

TransformAccess TransformBindingsProvider::bindSetScale(const uint64_t handle, const float x, const float y,
                                                        const float z)
{
  return withTransform(handle, [&](Transform& transform) { transform.setScale({ x, y, z }); });
}

TransformAccess TransformBindingsProvider::bindSetRotation(const uint64_t handle, const float x, const float y,
                                                           const float z)
{
  return withTransform(handle, [&](Transform& transform) { transform.setRotation({ x, y, z }); });
}

TransformAccess TransformBindingsProvider::bindMove(const uint64_t handle, const float x, const float y,
                                                    const float z)
{
  return withTransform(handle, [&](Transform& transform) { transform.move({ x, y, z }); });
}

TransformAccess TransformBindingsProvider::bindStart(const uint64_t handle)
{
  return withTransform(handle, [](Transform& transform) { transform.start(); });
}

TransformAccess TransformBindingsProvider::bindStop(const uint64_t handle)
{
  return withTransform(handle, [](Transform& transform) { transform.stop(); });
}

bool TransformBindingsProvider::bindHas(const char* uuid)
{
  const auto objectManager = BindingContext::getObjectManager();
  if (!objectManager || !uuid)
  {
    return false;
  }

  const auto parsed = uuids::uuid::from_string(std::string_view(uuid));
  if (!parsed.has_value())
  {
    return false;
  }

  const auto object = objectManager->getObjectByUUID(parsed.value());

  return object && transformOf(*object);
}

TransformAccess TransformBindingsProvider::bindGetLocalPosition(const uint64_t handle, glm::vec3* out)
{
  return withTransform(handle, [out](const Transform& transform) { *out = transform.getLocalPosition(); });
}

TransformAccess TransformBindingsProvider::bindGetLocalScale(const uint64_t handle, glm::vec3* out)
{
  return withTransform(handle, [out](const Transform& transform) { *out = transform.getLocalScale(); });
}

TransformAccess TransformBindingsProvider::bindGetLocalRotation(const uint64_t handle, glm::vec3* out)
{
  return withTransform(handle, [out](const Transform& transform) { *out = transform.getLocalRotation(); });
}

TransformAccess TransformBindingsProvider::bindSetPosition(const uint64_t handle, const float x, const float y,
                                                           const float z)
{
  // Not recorded on BindingContext: Transform rides the per-tick state delta (position/rotation/scale),
  // unlike RigidBody/Camera.
  return withTransform(handle, [&](Transform& transform) { transform.setPosition({ x, y, z }); });
}

TransformAccess TransformBindingsProvider::bindGetOrientation(const uint64_t handle, float* xyzw)
{
  return withTransform(handle, [xyzw](const Transform& transform)
  {
    const auto orientation = transform.getOrientation();
    xyzw[0] = orientation.x;
    xyzw[1] = orientation.y;
    xyzw[2] = orientation.z;
    xyzw[3] = orientation.w;
  });
}

uint64_t TransformBindingsProvider::bindAcquireHandle(const char* uuid)
{
  return ObjectHandles::acquire(uuid);
}

int32_t TransformBindingsProvider::bindGetPositions(uint64_t* handles, const int32_t count, glm::vec3* out)
{
  int32_t reached = 0;
  for (int32_t i = 0; i < count; ++i)
  {
    out[i] = {};
    const auto access = bindGetPosition(handles[i], &out[i]);
    if (access == TransformAccess::stale)
    {
      handles[i] = 0;
    }

    reached += access == TransformAccess::done ? 1 : 0;
  }

  return reached;
}

int32_t TransformBindingsProvider::bindSetPositions(uint64_t* handles, const int32_t count,
                                                    const glm::vec3* positions)
{
  return setEach(handles, count, positions, &bindSetPosition);
}

TransformAccess TransformBindingsProvider::bindSetWorldPosition(const uint64_t handle, const float x, const float y,
                                                                const float z)
{
  return withTransform(handle, [&](Transform& transform) { transform.setWorldPosition({ x, y, z }); });
}

TransformAccess TransformBindingsProvider::bindSetWorldRotation(const uint64_t handle, const float x, const float y,
                                                                const float z)
{
  return withTransform(handle, [&](Transform& transform) { transform.setWorldRotation({ x, y, z }); });
}

TransformAccess TransformBindingsProvider::bindSetWorldScale(const uint64_t handle, const float x, const float y,
                                                             const float z)
{
  return withTransform(handle, [&](Transform& transform) { transform.setWorldScale({ x, y, z }); });
}

int32_t TransformBindingsProvider::bindSetWorldPositions(uint64_t* handles, const int32_t count,
                                                         const glm::vec3* positions)
{
  return setEach(handles, count, positions, &bindSetWorldPosition);
}
