#ifndef INPUTUTILSBINDINGS_H
#define INPUTUTILSBINDINGS_H

// Mirrors the C# InputUtilsBindings struct layout (ScriptBridge/components/InputUtils.cs). The managed
// InputUtils calls these function pointers; they read the networked InputState instead of a local GLFW
// window, since the server is headless.
//
// keyIsPressed/windowIsFocused are the player-agnostic aggregate (any player). The *ForObject variants
// are per-player: given an object uuid they resolve its PlayerController.playerSlot and read that
// player's slot, so a script reads only its own player's input (ScriptBase.input). New fields go at the
// END to keep the layout matched with the C# mirror.
struct InputUtilsBindings
{
  bool(*keyIsPressed)(int key);
  bool(*windowIsFocused)();
  bool(*keyIsPressedForObject)(const char* uuid, int key);
  bool(*windowIsFocusedForObject)(const char* uuid);
  // Per-player mouse (resolved via PlayerController.playerSlot). Position is absolute; delta/scroll are
  // this tick's accumulated motion; button is the GLFW index (0/1/2).
  void(*mousePositionForObject)(const char* uuid, float* x, float* y);
  void(*mouseDeltaForObject)(const char* uuid, float* x, float* y);
  float(*scrollForObject)(const char* uuid);
  bool(*mouseButtonForObject)(const char* uuid, int button);
  // Per-player key presses and releases pending for this tick (see InputState::commitInputEdges).
  bool(*wasKeyPressedThisTickForObject)(const char* uuid, int key);
  bool(*wasKeyReleasedThisTickForObject)(const char* uuid, int key);
  // The world-space ray under the player's cursor, from the camera object their client reported. Writes
  // origin and a unit direction as three floats each; false (outputs zeroed) when there is nothing to
  // point with: no slot, no view yet, no scene camera, or a cursor outside the view.
  bool(*cursorRayForObject)(const char* uuid, float* origin, float* direction);
  // Per-player mouse button presses and releases for this tick, as for keys.
  bool(*wasMouseButtonPressedThisTickForObject)(const char* uuid, int button);
  bool(*wasMouseButtonReleasedThisTickForObject)(const char* uuid, int button);
  // Player-agnostic: any player pressed the key this tick.
  bool(*wasKeyPressedThisTick)(int key);
  // The size of the player's scene view in pixels; zero without a slot or a usable view.
  void(*viewSizeForObject)(const char* uuid, float* width, float* height);
  // Asks the player's view to lock the cursor, or withdraws that wish. The wish is the object's own, and the getter
  // reads it.
  void(*setCursorLockedForObject)(const char* uuid, bool locked);
  bool(*isCursorLockedForObject)(const char* uuid);
};

class InputUtilsBindingsProvider {
public:
  [[nodiscard]] static InputUtilsBindings getBindings();

private:
  static bool bindKeyIsPressed(int key);

  static bool bindWindowIsFocused();

  static bool bindKeyIsPressedForObject(const char* uuid, int key);

  static bool bindWindowIsFocusedForObject(const char* uuid);

  static void bindMousePositionForObject(const char* uuid, float* x, float* y);

  static void bindMouseDeltaForObject(const char* uuid, float* x, float* y);

  static float bindScrollForObject(const char* uuid);

  static bool bindMouseButtonForObject(const char* uuid, int button);

  static bool bindWasKeyPressedThisTickForObject(const char* uuid, int key);

  static bool bindWasKeyReleasedThisTickForObject(const char* uuid, int key);

  static bool bindCursorRayForObject(const char* uuid, float* origin, float* direction);

  static bool bindWasMouseButtonPressedThisTickForObject(const char* uuid, int button);

  static bool bindWasMouseButtonReleasedThisTickForObject(const char* uuid, int button);

  static bool bindWasKeyPressedThisTick(int key);

  static void bindViewSizeForObject(const char* uuid, float* width, float* height);

  static void bindSetCursorLockedForObject(const char* uuid, bool locked);

  static bool bindIsCursorLockedForObject(const char* uuid);
};



#endif //INPUTUTILSBINDINGS_H
