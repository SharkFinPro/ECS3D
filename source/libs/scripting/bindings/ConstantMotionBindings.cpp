#include "ConstantMotionBindings.h"
#include "BindingContext.h"
#include <objects/ConstantMotionPose.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/ConstantMotion.h>
#include <glm/vec3.hpp>
#include <memory>
#include <string>
#include <uuid.h>

namespace {
  std::shared_ptr<ConstantMotion> componentOf(const char* uuid, uuids::uuid* outObjectUUID = nullptr)
  {
    const auto objectManager = BindingContext::getObjectManager();
    if (!objectManager || !uuid)
    {
      return nullptr;
    }

    const auto parsed = uuids::uuid::from_string(std::string(uuid));
    if (!parsed.has_value())
    {
      return nullptr;
    }

    const auto object = objectManager->getObjectByUUID(parsed.value());
    if (!object)
    {
      return nullptr;
    }

    const auto component = object->getComponent<ConstantMotion>(ComponentType::constantMotion);
    if (component && outObjectUUID)
    {
      *outObjectUUID = parsed.value();
    }

    return component;
  }

  // Records an edit only when the component ends up holding something else: a refused or unchanged value does not.
  template <typename Change>
  void changeMotion(const char* uuid, const Change& change)
  {
    uuids::uuid objectUUID;
    const auto component = componentOf(uuid, &objectUUID);
    if (!component)
    {
      return;
    }

    const MotionSpec before = component->getMotion();
    change(*component);

    if (component->getMotion() != before)
    {
      BindingContext::recordComponentEdit(objectUUID, component);
    }
  }

  template <glm::vec3 (ConstantMotion::*Getter)() const>
  void vectorOf(const char* uuid, float* x, float* y, float* z)
  {
    const auto component = componentOf(uuid);
    if (!component)
    {
      return;
    }

    const glm::vec3 value = (component.get()->*Getter)();
    *x = value.x;
    *y = value.y;
    *z = value.z;
  }

  template <void (ConstantMotion::*Setter)(const glm::vec3&)>
  void setVectorOf(const char* uuid, const float x, const float y, const float z)
  {
    changeMotion(uuid, [x, y, z](ConstantMotion& motion) { (motion.*Setter)({ x, y, z }); });
  }

  float getPeriod(const char* uuid)
  {
    const auto component = componentOf(uuid);
    return component ? component->getPeriod() : 0.0f;
  }

  void setPeriod(const char* uuid, const float period)
  {
    changeMotion(uuid, [period](ConstantMotion& motion) { motion.setPeriod(period); });
  }

  int getRepeat(const char* uuid)
  {
    const auto component = componentOf(uuid);
    return component ? static_cast<int>(component->getRepeat()) : 0;
  }

  void setRepeat(const char* uuid, const int repeat)
  {
    // Checked before the cast, which would wrap a large number onto a real value.
    if (repeat < 0 || repeat > static_cast<int>(MotionRepeat::backAndForth))
    {
      return;
    }

    changeMotion(uuid, [repeat](ConstantMotion& motion) { motion.setRepeat(static_cast<MotionRepeat>(repeat)); });
  }

  bool isMoving(const char* uuid)
  {
    const auto component = componentOf(uuid);
    return component && component->isMoving();
  }

  bool has(const char* uuid)
  {
    return componentOf(uuid) != nullptr;
  }
}

ConstantMotionBindings ConstantMotionBindingsProvider::getBindings()
{
  return ConstantMotionBindings {
    .getSpin = &vectorOf<&ConstantMotion::getSpin>,
    .setSpin = &setVectorOf<&ConstantMotion::setSpin>,
    .getVelocity = &vectorOf<&ConstantMotion::getVelocity>,
    .setVelocity = &setVectorOf<&ConstantMotion::setVelocity>,
    .getPeriod = &getPeriod,
    .setPeriod = &setPeriod,
    .getRepeat = &getRepeat,
    .setRepeat = &setRepeat,
    .isMoving = &isMoving,
    .has = &has
  };
}
