#include "InputUtilsBindings.h"
#include "InputState.h"
#include "BindingContext.h"
#include <objects/CameraSelection.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/PlayerController.h>
#include <algorithm>
#include <memory>
#include <optional>
#include <string>

namespace {
  // The object a per-player read goes through: null for no manager, a bad uuid or no such object.
  std::shared_ptr<Object> objectOf(const char* uuid)
  {
    const auto objectManager = BindingContext::getObjectManager();
    if (!objectManager || !uuid)
    {
      return nullptr;
    }

    const auto parsed = uuids::uuid::from_string(std::string(uuid));
    return parsed ? objectManager->getObjectByUUID(*parsed) : nullptr;
  }

  // Resolve an object's player slot from its PlayerController. Returns nullopt when the object doesn't
  // exist or carries no PlayerController (so per-player input reads as "nothing pressed").
  std::optional<int32_t> playerSlotOf(const char* uuid)
  {
    const auto object = objectOf(uuid);
    if (!object)
    {
      return std::nullopt;
    }

    const auto playerController = object->getComponent<PlayerController>(ComponentType::playerController);
    if (!playerController)
    {
      return std::nullopt;
    }

    return playerController->getPlayerSlot();
  }
}

InputUtilsBindings InputUtilsBindingsProvider::getBindings()
{
  return InputUtilsBindings {
    .keyIsPressed = &bindKeyIsPressed,
    .windowIsFocused = &bindWindowIsFocused,
    .keyIsPressedForObject = &bindKeyIsPressedForObject,
    .windowIsFocusedForObject = &bindWindowIsFocusedForObject,
    .mousePositionForObject = &bindMousePositionForObject,
    .mouseDeltaForObject = &bindMouseDeltaForObject,
    .scrollForObject = &bindScrollForObject,
    .mouseButtonForObject = &bindMouseButtonForObject,
    .wasKeyPressedThisTickForObject = &bindWasKeyPressedThisTickForObject,
    .wasKeyReleasedThisTickForObject = &bindWasKeyReleasedThisTickForObject,
    .cursorRayForObject = &bindCursorRayForObject,
    .wasMouseButtonPressedThisTickForObject = &bindWasMouseButtonPressedThisTickForObject,
    .wasMouseButtonReleasedThisTickForObject = &bindWasMouseButtonReleasedThisTickForObject,
    .wasKeyPressedThisTick = &bindWasKeyPressedThisTick,
    .viewSizeForObject = &bindViewSizeForObject,
    .setCursorLockedForObject = &bindSetCursorLockedForObject,
    .isCursorLockedForObject = &bindIsCursorLockedForObject
  };
}

bool InputUtilsBindingsProvider::bindKeyIsPressed(const int key)
{
  // Player-agnostic: a key reads as pressed if any player presses it. Scripts that want a specific
  // player's input read through ScriptBase.input (the *ForObject path below).
  return InputState::isAnyKeyPressed(key);
}

bool InputUtilsBindingsProvider::bindWindowIsFocused()
{
  return InputState::isAnyFocused();
}

bool InputUtilsBindingsProvider::bindKeyIsPressedForObject(const char* uuid, const int key)
{
  const auto slot = playerSlotOf(uuid);
  return slot.has_value() && InputState::isKeyPressed(slot.value(), key);
}

bool InputUtilsBindingsProvider::bindWindowIsFocusedForObject(const char* uuid)
{
  const auto slot = playerSlotOf(uuid);
  return slot.has_value() && InputState::isFocused(slot.value());
}

void InputUtilsBindingsProvider::bindMousePositionForObject(const char* uuid, float* x, float* y)
{
  *x = 0.0f;
  *y = 0.0f;

  if (const auto slot = playerSlotOf(uuid))
  {
    InputState::getMousePosition(slot.value(), *x, *y);
  }
}

void InputUtilsBindingsProvider::bindMouseDeltaForObject(const char* uuid, float* x, float* y)
{
  *x = 0.0f;
  *y = 0.0f;

  if (const auto slot = playerSlotOf(uuid))
  {
    InputState::getMouseDelta(slot.value(), *x, *y);
  }
}

float InputUtilsBindingsProvider::bindScrollForObject(const char* uuid)
{
  const auto slot = playerSlotOf(uuid);
  return slot.has_value() ? InputState::getScroll(slot.value()) : 0.0f;
}

bool InputUtilsBindingsProvider::bindMouseButtonForObject(const char* uuid, const int button)
{
  const auto slot = playerSlotOf(uuid);
  return slot.has_value() && InputState::isMouseButtonPressed(slot.value(), button);
}

bool InputUtilsBindingsProvider::bindWasKeyPressedThisTickForObject(const char* uuid, const int key)
{
  const auto slot = playerSlotOf(uuid);
  return slot.has_value() && InputState::wasKeyPressedThisTick(slot.value(), key);
}

bool InputUtilsBindingsProvider::bindWasKeyReleasedThisTickForObject(const char* uuid, const int key)
{
  const auto slot = playerSlotOf(uuid);
  return slot.has_value() && InputState::wasKeyReleasedThisTick(slot.value(), key);
}

bool InputUtilsBindingsProvider::bindCursorRayForObject(const char* uuid, float* origin, float* direction)
{
  std::fill_n(origin, 3, 0.0f);
  std::fill_n(direction, 3, 0.0f);

  const auto slot = playerSlotOf(uuid);
  const auto objectManager = BindingContext::getObjectManager();
  if (!slot || !objectManager)
  {
    return false;
  }

  const auto view = InputState::getView(slot.value());
  const auto cameraId = view ? uuids::uuid::from_string(view->camera) : std::nullopt;
  if (!cameraId)
  {
    return false;
  }

  const auto cameraObject = objectManager->getObjectByUUID(cameraId.value());
  const auto cameraView = cameraObject ? cameraViewOf(*cameraObject) : std::nullopt;
  if (!cameraView)
  {
    return false;
  }

  const auto ray = cameraRayThrough(*cameraView, view->cursorX, view->cursorY, view->width, view->height);
  if (!ray)
  {
    return false;
  }

  origin[0] = ray->origin.x;
  origin[1] = ray->origin.y;
  origin[2] = ray->origin.z;
  direction[0] = ray->direction.x;
  direction[1] = ray->direction.y;
  direction[2] = ray->direction.z;

  return true;
}

bool InputUtilsBindingsProvider::bindWasMouseButtonPressedThisTickForObject(const char* uuid, const int button)
{
  const auto slot = playerSlotOf(uuid);
  return slot.has_value() && InputState::wasMouseButtonPressedThisTick(slot.value(), button);
}

bool InputUtilsBindingsProvider::bindWasMouseButtonReleasedThisTickForObject(const char* uuid, const int button)
{
  const auto slot = playerSlotOf(uuid);
  return slot.has_value() && InputState::wasMouseButtonReleasedThisTick(slot.value(), button);
}

bool InputUtilsBindingsProvider::bindWasKeyPressedThisTick(const int key)
{
  return InputState::wasAnyKeyPressedThisTick(key);
}

void InputUtilsBindingsProvider::bindViewSizeForObject(const char* uuid, float* width, float* height)
{
  *width = 0.0f;
  *height = 0.0f;

  const auto slot = playerSlotOf(uuid);
  const auto view = slot ? InputState::getView(slot.value()) : std::nullopt;
  if (view && view->width >= 1.0f && view->height >= 1.0f)
  {
    *width = view->width;
    *height = view->height;
  }
}

void InputUtilsBindingsProvider::bindSetCursorLockedForObject(const char* uuid, const bool locked)
{
  const auto object = objectOf(uuid);
  // Withdrawing needs no controller, or a wish would come back with one that is added again.
  if (object && (!locked || playerSlotOf(uuid)))
  {
    BindingContext::setCursorLockWanted(object->getUUID(), locked);
  }
}

bool InputUtilsBindingsProvider::bindIsCursorLockedForObject(const char* uuid)
{
  const auto object = objectOf(uuid);
  return object && BindingContext::isCursorLockWanted(object->getUUID());
}
