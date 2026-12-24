#ifndef INPUTSTATE_H
#define INPUTSTATE_H

#include <KeyEvent.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace replication {
  struct InputStatePayload;
}

// The networked input the headless server feeds to the scripts. A client/editor (which owns the GLFW
// window) captures the pressed keys each frame and sends them as an inputState message; ServerApp
// writes them here, and the InputUtils bindings read them.
//
// State is kept per player slot: the server binds each connection to a player slot and drops that
// connection's input into its slot, so two players don't clobber one shared key set. Besides keys and
// the mouse, a slot keeps the latest view (scene camera uuid plus cursor and view size) a cursor ray needs. A script
// reads its own player's input by resolving its object's PlayerController.playerSlot to a slot here
// (ScriptBase.input); the player-agnostic global InputUtils reads the aggregate across all slots.
//
// Presses and releases are counted as they arrive, not found by comparing two ticks, so a tap between ticks is
// seen. Each tick reports at most one press and one release per key or button; the rest wait for later ticks.
//
// Set + read happen on the server's main loop thread (the inputState message is drained and the scripts
// run on the same thread), so no locking is needed.
class InputState {
public:
  // Where a player's cursor points: the scene camera object they look through (a uuid string, empty for
  // none) and the cursor in pixels from the top-left of the scene view of the given size.
  struct View {
    std::string camera;
    float cursorX = 0.0f;
    float cursorY = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
  };

  static constexpr uint8_t maxPendingEdges = 8;

  // Keys with a pending press or release per slot. Far more than a keyboard has, so only made-up codes reach it.
  static constexpr std::size_t maxPendingKeys = 256;

  // Per-slot writes: the server drops each player's inputState into its own slot.
  // Applies the events in order, then makes the held keys match `keys`, so a missed event still ends right.
  static void setKeysPressed(int32_t playerSlot, const std::vector<int>& keys,
                             const std::vector<KeyEvent>& keyEvents = {});

  // Losing focus releases every held key and button.
  static void setFocused(int32_t playerSlot, bool focused);

  // Everything in one message but the view, which the server validates first. An unfocused one presses nothing.
  static void applyMessage(int32_t playerSlot, const replication::InputStatePayload& message);

  // Per-slot mouse write for one inputState message. Position and buttons are the latest values; delta
  // and scroll are per-frame amounts that ACCUMULATE across the messages received between ticks (so no
  // movement is lost when the client sends faster than the tick rate) and are zeroed by clearMouseDeltas.
  static void setMouse(int32_t playerSlot, float x, float y, float deltaX, float deltaY,
                       float scrollY, uint8_t buttons);

  // Per-slot view write. Latest value, not accumulated.
  static void setView(int32_t playerSlot, const View& view);

  // Reset every slot's accumulated mouse delta + scroll to zero. Called once per fixed tick after the
  // scripts consume them, so a still mouse reads zero delta rather than a stale value.
  static void clearMouseDeltas();

  // Consume one pending press and release of every key and button. Called once per fixed tick after the
  // scripts have read them.
  static void commitInputEdges();

  // Drop every pending press and release, for a tick no script ran in.
  static void discardInputEdges();

  // Drop a slot's state when its player disconnects, so a departed player's last keys don't linger.
  static void removeSlot(int32_t playerSlot);

  // Per-slot queries (used once a script knows which player it belongs to, via PlayerController).
  [[nodiscard]] static bool isKeyPressed(int32_t playerSlot, int key);

  // True while a press or release is pending for this tick (see commitInputEdges).
  [[nodiscard]] static bool wasKeyPressedThisTick(int32_t playerSlot, int key);

  [[nodiscard]] static bool wasKeyReleasedThisTick(int32_t playerSlot, int key);

  [[nodiscard]] static bool isFocused(int32_t playerSlot);

  static void getMousePosition(int32_t playerSlot, float& x, float& y);

  static void getMouseDelta(int32_t playerSlot, float& deltaX, float& deltaY);

  [[nodiscard]] static float getScroll(int32_t playerSlot);

  // button is the GLFW mouse-button index (0 = left, 1 = right, 2 = middle).
  [[nodiscard]] static bool isMouseButtonPressed(int32_t playerSlot, int button);

  [[nodiscard]] static bool wasMouseButtonPressedThisTick(int32_t playerSlot, int button);

  [[nodiscard]] static bool wasMouseButtonReleasedThisTick(int32_t playerSlot, int button);

  // The slot's latest view; empty until the player has sent one.
  [[nodiscard]] static std::optional<View> getView(int32_t playerSlot);

  // Aggregate across every slot - what the player-agnostic global InputUtils reads. A key is "pressed"
  // if any player presses it; "focused" if any player is focused. In the singleplayer case (one slot)
  // the aggregate is just that one player's input.
  [[nodiscard]] static bool isAnyKeyPressed(int key);

  [[nodiscard]] static bool wasAnyKeyPressedThisTick(int key);

  [[nodiscard]] static bool isAnyFocused();

private:
  static constexpr int mouseButtonCount = 8;

  struct Edges {
    uint8_t presses = 0;
    uint8_t releases = 0;
  };

  struct SlotInput {
    std::unordered_set<int> heldKeys;
    std::unordered_map<int, Edges> keyEdges;
    std::array<Edges, mouseButtonCount> buttonEdges{};
    bool focused = false;

    float mouseX = 0.0f;
    float mouseY = 0.0f;
    float mouseDeltaX = 0.0f;  // accumulated since the last clearMouseDeltas
    float mouseDeltaY = 0.0f;
    float scrollY = 0.0f;      // accumulated since the last clearMouseDeltas
    uint8_t buttons = 0;

    std::optional<View> view;
  };

  static std::unordered_map<int32_t, SlotInput> s_slots;

  static void countEdge(Edges& edges, bool down);

  // Counts an edge only when the held state changes, so a held key is not pressed again.
  static void applyKey(SlotInput& slot, int key, bool down);

  static void applyButtons(SlotInput& slot, uint8_t buttons);

  // nullptr for an unknown slot.
  [[nodiscard]] static const SlotInput* findSlot(int32_t playerSlot);
};



#endif //INPUTSTATE_H
