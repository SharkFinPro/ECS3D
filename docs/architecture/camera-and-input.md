# Camera and player input

The root `AGENTS.md` summarizes this topic and links here. Read this file before changing the code it describes,
and update it in the same change when that behavior moves.

`Camera` is a plain-field data component (`direction`, `fov`, `nearPlane`, `farPlane`,
`active`) — position comes from the object's `Transform`, so only the *look* needs its own field.
`RenderSystem::updateCamera` finds the active `Camera` (optionally restricted to one object; that rule, the view
math and the View combo's labels live in the headless `data/objects/CameraSelection`), builds
`lookAt(pos, pos + q·direction, worldUp)` — `q` is the object's orientation, so the camera turns as the
object turns, but `worldUp` (not an orientation-derived up) keeps the horizon level — then disables
`vke::Camera`'s free-fly and calls `View::setCameraParameters` on the app's scene view (`RenderSystem::setView`); no
active camera re-enables free-fly (`RenderSystem::useFreeFlyCamera`; the engine copies an enabled camera's pose into
the view each frame, so enabling it is enough). Each app creates one view from `RenderingManager::createView` with
the free-fly camera attached: `ClientApp` a `mainWindow` view, the editor a "Scene View" `imGuiWindow` view.
The editor's **View** combo (Scene Status) picks what its viewport looks through: its own free-fly camera
(the default) or any object in the scene carrying a `Camera`, which is how you see a client's view — a
player camera is labelled with its `PlayerController` slot. A stale choice (object gone, `Camera` removed)
falls back to free-fly. **Field of view (FOV) and near/far drive the actual projection**:
`RenderSystem::updateCamera` also pushes the active `Camera`'s fov/near/far into `View::setProjectionParameters`
(only when they differ from what was last applied), and the free-fly fallback
(`RenderSystem::enableFreeFlyCamera`) resets it to 45/0.1/1000 (`vke`'s own defaults) unless already applied.
The editor replaces that far plane with its view distance preference through `setFreeFlyFarPlane`.
When the driving camera changes (free-fly or another
object's), or the shown scene or project load does, `RenderSystem` calls `View::resetMotionHistory` so temporal
anti-aliasing does not smear across the cut (`render/CameraCut.h`).
`View::setProjectionParameters` throws for a degenerate triple; `RenderSystem` catches that and logs once, though
the `Camera` setters already clamp to a valid range so it should not fire in practice.
One upstream caveat carries through: raster geometry is clipped at roughly twice the near plane,
since the projection maps depth to -1..1 while Vulkan clips at 0. A client picks its
*own* camera via the player↔object association (`PlayerController.playerSlot` + a `Camera` on the same
object) using a **nonce** handshake: the client tags its `join` with a random nonce, the server answers
`(nonce, slot)` to that connection alone (`NetServer::sendTo`), and the client keeps the answer whose nonce
matches its own. The handshake's build and parse live in
`data/Replication.{h,cpp}` (see [replication.md](replication.md)). `PlayerScript` mouse-look rotates the
object's `Transform` from `input.mouseDelta()` while right-click is held (matching the free-fly camera's own
gesture), or at all times with **Lock Cursor** on, and zeroes `RigidBody` angular velocity each tick so a collision-induced spin can't fight the look. It also
writes its look angles back to the `Transform` whenever a collision tilted it or stored an alternate Euler triple, and
steers by its own look yaw rather than one read from the `Transform`;
movement is relative to the `Camera.direction` (via `CameraBindings`, see [scripting.md](scripting.md)) rotated by that yaw, not a hardcoded
forward axis. **The editor must not gate forwarded mouse input on `io.WantCaptureMouse`** (unless its viewport stops being an ImGui window): its 3D viewport
*is* an ImGui window under the dockspace, so that flag is set whenever the cursor is over the scene, and
gating on it silently swallows the right-drag mouse-look. `EditorApp::captureGatedInput` (called from `sendInput`) instead forwards the mouse
only while the viewport looks through a scene camera (in free-fly the right-drag belongs to the editor's own
camera, so forwarding it too would turn the player at the same time) **and** `View::isFocused()`
is true — the same signal `vke` gates its free-fly camera on. Keys reach the game from either view unless the
editor's UI owns the keyboard (`input::uiOwnsKeyboard`): a text field wants input, or `io.WantCaptureKeyboard` is
set while the scene view is neither focused nor hovered. `WantCaptureKeyboard` alone is not enough, since ImGui
sets it while any item is active, including a mouse button held on the scene view (a click or a gizmo drag).
Withheld keys leave the held list empty, so the server releases them. The editor's keybinds gate separately
(`KeybindDispatcher`, on `WantCaptureKeyboard`).
`input::capture` reports the snapshot as focused when the main window or any detached ImGui panel window (a
multi-viewport platform window) has focus; an unfocused snapshot carries no keys, mouse motion, scroll or buttons
(`InputFocus.h`), and the server releases everything the slot held.

**Cursor lock.** A script asks for its player's cursor with `input.setCursorLocked` (`PlayerScript` does so while its
**Lock Cursor** field is on). The wish belongs to the asking object and lives in `BindingContext` by uuid, so a preview
cannot reach it. A slot is locked while some existing object that holds it through its `PlayerController` wishes so,
which carries a wish over a player leaving and rejoining. Removing only the script that asked leaves the wish until
the object or the scene goes. Stopping, switching or loading a scene drops every wish, except those of objects a
script [carries into the next scene](scripting.md#changing-scenes). After each server loop
iteration `CursorLockRoster` sends a `cursorLock` message to each joined connection whose state changed, which covers
a script changing it and a connection taking the slot.

The view decides whether to hold the cursor (`render/CursorLock.h`, headless). All of these must hold: the server
wishes it, the main window is focused, no menu, popup or text field is open (the client's sound window and
connection notices count), the scene is running, and the view looks through this player's own camera. In the editor
the scene view must also be focused, so a scene view detached into its own window never locks, and the free-fly
camera's right-drag is unaffected. Escape and lost focus release the cursor until a left click in the scene view
(not Ctrl+click in the editor, which picks); returning to the window alone does not take it. `CursorGrab` latches
a lost focus or a minimize as it happens, because the engine waits for events inside `render()` while minimized. The
left button of the click that takes the cursor is held back from the game until it is released. The other
conditions release it only while they hold.

`render/CursorGrab` applies the decision: `GLFW_CURSOR_DISABLED` plus raw mouse motion where supported, restored on
release and on destruction. ImGui's GLFW backend keeps following the virtual cursor of a disabled window, so the
grab also sets `ImGuiConfigFlags_NoMouse`, which ends hovering but still tracks buttons. The editor keeps the scene
view focused while locked, since a click on nothing would unfocus it. While locked, the mouse position and cursor
ray sent are the center of the view, and mouse movement alone sends an `inputState`. The two captures around a lock
change carry no movement, as the reported position jumps there, and neither does any capture while a wish is
released, so a freed cursor does not turn the camera.

**Presses between frames.** Each app owns an `input::KeyEventRecorder`, which collects the window's key presses and
releases so a tap inside one frame is sent, and takes them on every capture, sent or not. `inputState` carries them
with the held key list; `InputState` applies the events and then matches the list, so a lost event still ends right.
Mouse buttons come from ImGui's `MouseDown`, which spreads a click from one poll over two frames.

**Keys a script can read.** `input::exposedKeys` (`render/KeyEventLog.h`) and the C# `Key` enum list the same
keys, which `ScriptKeyEnumTest` checks. F2, F3, F10 and F11 are left out because the apps bind them.

**Editor commands.** When `KeybindDispatcher` acts on a chord with Ctrl, Alt or Super, `ChordKeyFilter` takes
that key out of the editor's capture until it goes up, so Ctrl+S does not also walk the player backwards. The
modifiers are held before the chord is known and still reach the game. Bare and Shift chords (1, 2, 3, T) reach
both, so a game that uses those keys can be played in the editor.

Connections are bound to slots by `PlayerSlotTable` (`data/PlayerSlots`).
A join beyond the 256 slots (0..255) is left unbound: it still receives the snapshot and can watch, but gets no
`playerSlot` and its input is dropped until a slot frees, when its next input binds it and it is told its slot.
The editor joins with a nonce too, so it learns its slot the same way a client does.
Its Scene Status "Player" combo, inside the toolbar's "..." popup (`EditorApp::displayPlayerSelector`), sends `possessSlot` to move its input to another slot.
That is not a mutation message, but the server honors it only on an edit-mode server, from the authorized editor connection.
The server refuses a slot another live connection holds.
`ServerApp::handlePossessSlot` answers every request, granted or refused, with a `playerSlot` for that connection's nonce.
The editor follows only that answer.
On a confirmed switch it resends its input for the new slot and points its View at that player's `Camera`.
`findPlayerCamera` finds that camera and is shared with `ClientApp`; a player with no `Camera` leaves the view alone.
The join reply just records the slot, and an unanswered request times out so the combo is not stuck disabled.

**Per-player drawing.** `ModelRenderer` and `ParticleEmitter` each hold a `PlayerVisibility`
(`hiddenFromOwnCamera` and a 64-bit `visibleToPlayers` mask). The client gives `RenderSystem::setViewer` its slot
and view bit each frame; the editor gives none, so its views draw everything. `drawnViews`
(`render/PlayerViews.h`, headless) decides per object:

- A viewer the mask leaves out gets no model submission, so no shadow or reflection either.
- Hidden from own camera, a model is submitted with the scene mask `without` the client's view. The renderer casts
  its shadow into every view whatever the mask. "Own" follows the camera in use (`cameraPlayerOf`, the same
  resolution `updateCamera` makes): the nearest `PlayerController` at or above the object and the one at or above
  the camera hold the same slot. Free-fly and an unowned scene camera therefore show the body.
- An emitter the viewer does not see is still submitted, in no view, so its effect keeps time.

Slots run to `maxPlayerSlot` (255), past the mask. A slot of 64 or more, like a client with no slot, sees only
what has every bit set. Replication is unfiltered: this hides drawing, not data.

**Cursor rays.** Each `inputState` may end with a view block so a script can tell what the player clicked: the uuid
of the scene camera object the sender renders through (empty when there is none), the cursor relative to the top
left of the scene view, and that view's size, all in pixels. The size is sent with or without a camera, and
scripts read it as `PlayerInput.viewSize()` (zero before the first view). The camera travels as a uuid rather than a pose so
the server builds the ray from its own current copy of the camera: it stays right while the camera moves under a
still cursor, and no extra input is sent for it. `ClientApp` sends `findActiveCamera` on its player camera; the
editor sends `m_viewCameraObject` only while `mouseDrivesGame` holds, the same gate that zeroes its buttons, so
free-fly or an unfocused scene yields no ray. Both pair `ImGui::GetIO().MousePos` with
`View::getRect()` through `input::setView`. `InputState` keeps the latest view per slot,
`cameraRayThrough` (`data/objects/CameraSelection`) turns it into a ray with the gizmo's projection math, and
`PlayerInput.tryGetCursorRay` hands that ray to a script, which picks with `World.raycast` (through trigger
colliders by default). `ServerApp` stores the camera only if it is the slot's own player camera
(`findPlayerCamera`), except from an authorized editor connection, which may name any scene camera
(`permittedViewCamera`). The ray is absent
without a view, a usable scene camera or a cursor inside the view.

The server does not trust the floats in `inputState`: `replication::parseInputState` reads a non-finite mouse value
as 0, clamps the rest (`maxMousePosition`, `maxMouseDelta`, `maxMouseScroll`) and drops a view block holding a
non-finite float, so no script sees one.
