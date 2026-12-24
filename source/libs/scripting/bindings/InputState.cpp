#include "InputState.h"
#include <Replication.h>

std::unordered_map<int32_t, InputState::SlotInput> InputState::s_slots;

void InputState::countEdge(Edges& edges, const bool down)
{
  auto& count = down ? edges.presses : edges.releases;
  if (count < maxPendingEdges)
  {
    ++count;
  }
}

void InputState::applyKey(SlotInput& slot, const int key, const bool down)
{
  const bool tracked = slot.keyEdges.size() < maxPendingKeys || slot.keyEdges.contains(key);
  if (down && !tracked)
  {
    // Left unheld, so a later message can still press it. A release always goes through.
    return;
  }

  const bool changed = down ? slot.heldKeys.insert(key).second : slot.heldKeys.erase(key) > 0;
  if (changed && tracked)
  {
    countEdge(slot.keyEdges[key], down);
  }
}

void InputState::applyButtons(SlotInput& slot, const uint8_t buttons)
{
  for (int button = 0; button < mouseButtonCount; ++button)
  {
    const bool down = (buttons & (1u << button)) != 0u;
    if (down != ((slot.buttons & (1u << button)) != 0u))
    {
      countEdge(slot.buttonEdges[button], down);
    }
  }

  slot.buttons = buttons;
}

void InputState::setKeysPressed(const int32_t playerSlot, const std::vector<int>& keys,
                                const std::vector<KeyEvent>& keyEvents)
{
  auto& slot = s_slots[playerSlot];
  for (const auto& [key, down] : keyEvents)
  {
    applyKey(slot, key, down);
  }

  const std::unordered_set<int> wanted(keys.begin(), keys.end());
  std::vector<int> stale;
  for (const int key : slot.heldKeys)
  {
    if (!wanted.contains(key))
    {
      stale.push_back(key);
    }
  }

  for (const int key : stale)
  {
    applyKey(slot, key, false);
  }

  for (const int key : keys)
  {
    applyKey(slot, key, true);
  }
}

void InputState::setFocused(const int32_t playerSlot, const bool focused)
{
  auto& slot = s_slots[playerSlot];
  slot.focused = focused;

  if (!focused)
  {
    setKeysPressed(playerSlot, {});
    applyButtons(slot, 0);
  }
}

void InputState::applyMessage(const int32_t playerSlot, const replication::InputStatePayload& message)
{
  setFocused(playerSlot, message.focused);

  if (message.focused)
  {
    setKeysPressed(playerSlot, message.keysPressed, message.keyEvents);
  }

  if (message.hasMouse)
  {
    const uint8_t buttons = message.focused ? message.buttons : 0;
    setMouse(playerSlot, message.mouseX, message.mouseY, message.mouseDeltaX, message.mouseDeltaY, message.scrollY,
             buttons);
  }
}

void InputState::setMouse(const int32_t playerSlot, const float x, const float y, const float deltaX,
                          const float deltaY, const float scrollY, const uint8_t buttons)
{
  auto& slot = s_slots[playerSlot];
  slot.mouseX = x;
  slot.mouseY = y;
  applyButtons(slot, buttons);

  // Accumulate motion between ticks so several sub-frame moves add up instead of overwriting each other.
  slot.mouseDeltaX += deltaX;
  slot.mouseDeltaY += deltaY;
  slot.scrollY += scrollY;
}

void InputState::setView(const int32_t playerSlot, const View& view)
{
  s_slots[playerSlot].view = view;
}

void InputState::clearMouseDeltas()
{
  for (auto& [slot, input] : s_slots)
  {
    input.mouseDeltaX = 0.0f;
    input.mouseDeltaY = 0.0f;
    input.scrollY = 0.0f;
  }
}

void InputState::commitInputEdges()
{
  const auto consume = [](Edges& edges) {
    if (edges.presses > 0)
    {
      --edges.presses;
    }

    if (edges.releases > 0)
    {
      --edges.releases;
    }
  };

  for (auto& [slot, input] : s_slots)
  {
    for (auto& [key, edges] : input.keyEdges)
    {
      consume(edges);
    }

    std::erase_if(input.keyEdges, [](const auto& entry) {
      return entry.second.presses == 0 && entry.second.releases == 0;
    });

    for (auto& edges : input.buttonEdges)
    {
      consume(edges);
    }
  }
}

void InputState::discardInputEdges()
{
  for (auto& [slot, input] : s_slots)
  {
    input.keyEdges.clear();
    input.buttonEdges = {};
  }
}

void InputState::removeSlot(const int32_t playerSlot)
{
  s_slots.erase(playerSlot);
}

const InputState::SlotInput* InputState::findSlot(const int32_t playerSlot)
{
  const auto it = s_slots.find(playerSlot);
  return it != s_slots.end() ? &it->second : nullptr;
}

bool InputState::isKeyPressed(const int32_t playerSlot, const int key)
{
  const auto slot = findSlot(playerSlot);
  return slot && slot->heldKeys.contains(key);
}

bool InputState::wasKeyPressedThisTick(const int32_t playerSlot, const int key)
{
  const auto slot = findSlot(playerSlot);
  if (!slot)
  {
    return false;
  }

  const auto it = slot->keyEdges.find(key);
  return it != slot->keyEdges.end() && it->second.presses > 0;
}

bool InputState::wasKeyReleasedThisTick(const int32_t playerSlot, const int key)
{
  const auto slot = findSlot(playerSlot);
  if (!slot)
  {
    return false;
  }

  const auto it = slot->keyEdges.find(key);
  return it != slot->keyEdges.end() && it->second.releases > 0;
}

bool InputState::isFocused(const int32_t playerSlot)
{
  const auto it = s_slots.find(playerSlot);
  return it != s_slots.end() && it->second.focused;
}

void InputState::getMousePosition(const int32_t playerSlot, float& x, float& y)
{
  const auto it = s_slots.find(playerSlot);
  x = it != s_slots.end() ? it->second.mouseX : 0.0f;
  y = it != s_slots.end() ? it->second.mouseY : 0.0f;
}

void InputState::getMouseDelta(const int32_t playerSlot, float& deltaX, float& deltaY)
{
  const auto it = s_slots.find(playerSlot);
  deltaX = it != s_slots.end() ? it->second.mouseDeltaX : 0.0f;
  deltaY = it != s_slots.end() ? it->second.mouseDeltaY : 0.0f;
}

float InputState::getScroll(const int32_t playerSlot)
{
  const auto it = s_slots.find(playerSlot);
  return it != s_slots.end() ? it->second.scrollY : 0.0f;
}

bool InputState::isMouseButtonPressed(const int32_t playerSlot, const int button)
{
  if (button < 0 || button >= mouseButtonCount)
  {
    return false;
  }

  const auto it = s_slots.find(playerSlot);
  return it != s_slots.end() && (it->second.buttons & (1u << button)) != 0u;
}

bool InputState::wasMouseButtonPressedThisTick(const int32_t playerSlot, const int button)
{
  const auto slot = findSlot(playerSlot);
  return button >= 0 && button < mouseButtonCount && slot && slot->buttonEdges[button].presses > 0;
}

bool InputState::wasMouseButtonReleasedThisTick(const int32_t playerSlot, const int button)
{
  const auto slot = findSlot(playerSlot);
  return button >= 0 && button < mouseButtonCount && slot && slot->buttonEdges[button].releases > 0;
}

std::optional<InputState::View> InputState::getView(const int32_t playerSlot)
{
  const auto it = s_slots.find(playerSlot);
  return it != s_slots.end() ? it->second.view : std::nullopt;
}

bool InputState::isAnyKeyPressed(const int key)
{
  for (const auto& [slot, input] : s_slots)
  {
    if (input.heldKeys.contains(key))
    {
      return true;
    }
  }

  return false;
}

bool InputState::wasAnyKeyPressedThisTick(const int key)
{
  for (const auto& [slot, input] : s_slots)
  {
    if (wasKeyPressedThisTick(slot, key))
    {
      return true;
    }
  }

  return false;
}

bool InputState::isAnyFocused()
{
  for (const auto& [slot, input] : s_slots)
  {
    if (input.focused)
    {
      return true;
    }
  }

  return false;
}
