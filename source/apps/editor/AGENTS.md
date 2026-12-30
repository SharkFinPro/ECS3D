# AGENTS.md - ECS3DEditor

Agents load this file when they read a file in `source/apps/editor/`. It holds what a change here must keep. The
full notes are in [docs/architecture/apps.md](../../../docs/architecture/apps.md),
[docs/architecture/undo-redo.md](../../../docs/architecture/undo-redo.md),
[docs/architecture/camera-and-input.md](../../../docs/architecture/camera-and-input.md) and
[docs/architecture/viewport-gizmos.md](../../../docs/architecture/viewport-gizmos.md).

- `EditorApp` is a client: the authoritative scene lives on its `--edit` server, so each mutation callback sends a
  command and waits for the rebroadcast.
- Each mutation callback asks `RecordEdits.h` for its undo command before it sends, while the replicated view still
  holds the before state. Undo and redo requests are paced by `UndoRequestGate.h` until the server's rebroadcast
  lands.
- The replicated transforms are drawn in the past (`TransformInterpolator`). Code that reads one to make an edit
  runs between `settle()` and `update()`, or calls `settle()` first.
- A local write to a replicated `Transform` calls the interpolator's `settle()` first and sends the whole
  component, because a delta does not repeat the parts that did not change.
- Do not gate forwarded mouse input on `io.WantCaptureMouse`. The 3D viewport is itself an ImGui window, so that flag
  is set whenever the cursor is over the scene. `captureGatedInput` forwards the mouse only while the viewport looks
  through a scene camera and the scene is focused.
- Picking runs from `run()` after `sendInput()`, not from the scene overlay, and asks the renderer for a pick only
  on a Ctrl+click (`PickClick.h`); the result arrives in a callback during a later `render()`.
  `ViewportGizmo::capturesMouseAt` answers whether a click lands on a gizmo handle.
- The title bar is window chrome: `displayTitleBar()` runs before the GUI toggle's early return and reports its layout
  to the window every frame. The window buttons are drawn from the engine's state, not as ImGui buttons.
- `setupImGuiStyle` sets `ConfigWindowsMoveFromTitleBarOnly`, so a drag inside a detached scene window drives the
  gizmo instead of moving the window.
