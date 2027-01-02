# Editor library

The root `AGENTS.md` summarizes this topic and links here. Read this file before changing the code it describes,
and update it in the same change when that behavior moves.

`ECS3DEditorLib` — ImGui editing UI: `ComponentEditor` (per-type handlers, sharing `AssetSlot` for asset
reference slots, which show `assetDisplay::name`, so a rename reads through, and only a record of the slot's own
type (`assetDragDrop::slotRecord`), else None), `ObjectGUIManager` (object tree - Delete and Ctrl+D act on the
whole current selection when it has 2+ objects, not just the row clicked: one atomic `batch` `sceneEdit`, one
undo/redo entry - see [replication.md](replication.md) and [undo-redo.md](undo-redo.md)), `InspectorPanel` (the
"Inspector" window — per-selection-kind dispatch) delegating the object kind to `ObjectInspector` (which, beside
the per-frame value send, coalesces a whole continuous edit - a slider drag mutates the component in place every
frame - into one before/after pair reported once no widget is active; it sends an object rename once, when the
Name field is left or the object stops being shown, never per keystroke - the headless `ObjectNameField.h`
decides when, and keeps the field in step with undo and outside renames; a multi-object selection
(`ObjectInspector::displayMulti`) shows the components shared across the selected objects - matched by
`componentFieldDelta::componentSignature`, a collider's subtype or a script's class name counting as part of the
"kind" - renders each shared component once against the first object, and copies to the other objects' own
components the top-level `serialize()` key(s) the user acted on, plus any that changed on the first object, via
`ComponentFieldDelta.h`'s field-delta helpers, while each object's other fields keep whatever values they already
had. A handler names each key it edits through `MixedFields::edited`, or `picked` for a value chosen from a list, a
slot or a slider, which may be the one the first object already holds (`MixedFieldNamingTest` checks the handler
sources). A script field is named `fields.<name>`. A value the component refuses, such as a zero hinge axis, is not
named.
`componentFieldDelta::MultiEditGesture` holds a multi-frame edit: each object builds on its current state, a named key
stays copied for the rest of the gesture (so dragging the first object back to where it began still applies it), and a
change no widget named, such as a far plane pushed by the near one, returns to each object's own start value when the
first object puts it back. Escape in a script string field (`ScriptFieldString.h`) reverts its key
(`MixedFields::reverted`, `MultiEditGesture::revert`): every object, the first included, gets its own value from the
start of the gesture. The disagreeing keys are
threaded into `ComponentEditor::GuiHandler` as a `MixedFields` set (empty
on the single-selection path) so each differing field's own widget shows a distinct mixed state - a dash -
instead of silently displaying the primary object's value, via ImGui's `ImGuiItemFlags_MixedValue` for the stock
Drag/Checkbox/ColorEdit3 widgets this wraps (a Script field's bool still resolves a mixed click to true itself,
since the flag only changes the rendering), and hand-drawn for `accentCheckbox`/`accentSlider`, which are not
built on a stock widget (`accentSlider` draws its value, or the mixed dash, in the primary text color in a
fixed-width column right of the track, laid out by the headless `AccentSliderLayout.h`, which puts the label
on its own line when the track would get too short); a residual "Mixed
values" line still names the few fields with no per-widget indicator (an asset reference slot, the collider mask popup, a non-numeric script field), and each object's edit still
goes out as its own message, and the finished gesture is recorded as one history entry for all changed objects, see
[undo-redo.md](undo-redo.md#grouped-entries); Add/Remove
Component and the name field are left out of this view for now, since wiring them up would mean deciding which
object they act on) and the asset kind to `AssetInspector` (per-`AssetType` views — read-only detail plus a
display-name rename field and a delete button with a
reference-count warning for the flat file assets (it counts objects whose components or script fields mention the
uuid, in scenes and prefab bodies, plus scene scripts); the
**Prefab body is editable** — deserialized into a detached `TransientObject` and edited by a reused
`ObjectInspector`, see [prefabs.md](prefabs.md)), `EditorSelection` (shared kind-tagged selection slot holding
an ordered set of uuids rather than a single one, `Selection.h` - the back of the list is the primary, what the
Inspector/gizmo show; in the tree, a plain click replaces it, Ctrl-click toggles membership, and Shift-click
selects the contiguous range between an anchor uuid and the clicked row in the tree's current on-screen order,
which `ObjectGUIManager` tracks itself each frame since collapsed nodes and the sort mode both affect what "on
screen order" means; Ctrl+A in the focused panel selects the whole scene depth-first in the current sort mode, or
only the matches while searching, and the header shows the selected count unless the panel is too narrow to fit it
beside the label; Ctrl+A is panel-local, not a `KeybindTable` action. The header's search field filters the tree
by name (headless `ObjectTreeSearch.h`, rebuilt each frame): it shows every match and its ancestors, the latter
dimmed unless they match too, keeps its own open state so the user's survives it, and drops the between-rows drop
zones, whose indices count hidden siblings. A row's Cut, Copy, Duplicate and Delete leave out selected
objects the search hides (the keybinds and the Edit menu take the whole selection), and creating or pasting an
object clears the search.
`revealObject`, which a viewport pick and a newly placed terrain call, opens the object's ancestors and scrolls its
row into view on the next frame the window submits its items, clearing a search that hides it. Emptying the search
field calls it for the selected object once the field is no longer active, unless a click in the panel ended the
edit. The range, row-action targets, depth-first order, count label and sort rules live in the headless
`ObjectTreeOrder.h`; the viewport has its own rule, described under Viewport gizmos below. While the scene is
editable, a plain press on a row keeps the selection, and selects that row alone
only on a release without a drag, so a row can be dragged onto a field of the selected object. Dragging a row of a
multi-object selection moves the whole selection. An object whose ancestor also
moves stays inside it, and the rest keep their scene order. A drop onto a row or the empty area puts them last
under that parent, in order, including the ones already there; a single object already there is left alone. A
drop between rows puts them together at the insertion line. A target inside any moved object's subtree is
refused. A drop between rows, or of several objects, sends `reorderObject` ops, which record positions for undo,
as one `batch`, or a plain op when one is enough. A single object dropped onto a row or the empty area sends
`reparentObject`, whose undo does not restore its sibling position. A drop that would not change the tree sends
nothing. The rules live in the headless `ObjectTreeMove.h`), `SettingsPanel` (the "Settings" window — a
section nav beside the selected section's content, opening centered at a font-relative default size on first use
(a saved panel layout wins; `SettingsPanelLayout.h` holds that math) with the Keybinds columns sized from
their content, reading and writing `ECS3DSettings` directly since
preferences are local, not replicated; Appearance edits the `EditorTheme.h` palette tokens live; Viewport drags
the free-fly camera speed (`EditorCameraSettings`, applied to `vke::Camera::setSpeed` immediately), sets the
free-fly view distance (also `EditorCameraSettings`, read by `EditorApp` every frame) and drags the
viewport gizmo's Snap toggle + translate/rotate/scale step sizes (`EditorGizmoSettings`); the terrain brush
preferences (`EditorTerrainSettings`, no panel yet) are described in
[terrain.md](terrain.md#terrain-mode-and-the-brush); Display opens with a Graphics quality block
(`SettingsPanelGraphics.cpp`: `graphicsQualitySettings` and `renderQualitySettings`, one choice for the editor and the
client). Its first control is the preset, worked out from the values with `presetOf` each frame, so it reads Custom as
soon as one value differs; choosing one writes every covered value. Its Reset writes High. Its Models and textures part
(level of detail, its allowed error and finest model level, the largest texture, compression) is passed to the renderer
by the panel, calling only the setters whose value changed; compression is fixed at renderer creation and its checkbox
is disabled where the device cannot compress. The rest `EditorApp::applyGraphicsQuality` applies every frame to the
renderer, the views and `RenderSystem`, again only what changed; a dragged render percentage moves in steps of 5,
since each new size builds the views' images again. The Particle Preview keeps full particle amount and no distance
limit, and draws no directional shadows. Then come vsync and the
frame rate limit (`editor.display.vsync`/`editor.display.maxFps`, applied at renderer creation and live through
`RenderingManager`; the numeric field commits on deactivation only, and `FramePacingNotes.h` decides the
explanatory notes; its Reset to defaults covers frame pacing only), then the interpolation delay
(`editor.network.interpolationDelayMs`, read by `EditorApp` every frame), then a Rendering block with the Rendering type choice (`editor.display.renderingType`, `RenderingSettings`, deferred
by default, ray tracing offered only where supported; `EditorApp` passes it to the engine at creation and applies the
shading and the ray tracing switch every frame, so the panel only writes the preference);
A Post processing block follows (`PostProcessingSettings`); the panel only writes the preferences, and `EditorApp`
applies them to the Scene View and the Particle Preview every frame.
Sound holds the five volume sliders and their reset ([audio.md](audio.md#volumes)).
Scripts holds the "Debug scripts" checkbox (`editor.scripts.debug`, `EditorScriptSettings`, default off) and names
the mode of this session's server, which the preference only changes at the next editor start; Keybinds lists every
`EditorAction`, its current chord, and Rebind/Unbind/Reset controls, driving `KeybindDispatcher`'s capture mode
and showing a conflict modal - naming the holding action, no reassign option - when a rebind targets an
already-held chord; `KeybindRebindFlow::reconcileCapture` keeps the flow and the dispatcher's capture in
agreement, and both sides are reconciled before each frame ends (`KeybindCaptureFrame.h`; `abandonKeyCapture()` covers
a hidden GUI), so Cancel, Unbind, Reset, Reset all, closing the window, switching sections or Escape end both),
`KeybindDispatcher` (the one `vke::KeyCallbackEvent` listener that resolves a press against a `KeybindTable` and
calls the registered handler, suppressed while ImGui wants the keyboard; also drives the
Settings panel's rebind capture; actions registered with `KeyHold::repeatWhileHeld` (undo, redo and duplicate,
chosen by `defaultKeyHold`) fire again while their chord stays held, after `keyHoldInitialDelay` and then every
`keyHoldRepeatInterval`, driven by the
headless `KeyHoldRepeat.h` and polled by `KeybindDispatcher::update()` once per frame; a handler with nothing
left to do calls `stopRepeat()`), `SceneScriptsPanel` (the "Scene Scripts" window: add, remove, reorder and edit
the current scene's scripts, docked on the Inspector's side; its pure decisions are the headless
`SceneScriptsPanelLogic.h`, and the field widgets are `ScriptEditor.h`'s `drawScriptFieldWidgets`, shared with
the object Script handler), `ConsolePanel` (the "Console" window — reads the editor's `RingBufferSink` through a
`LogFilter`. The top line holds a Filters button, the search field and, when they fit, Copy, Clear and Auto-scroll;
`ConsolePanelLayout.h` decides. Below it are the level toggles with per-level counts and the category toggles, which
the Filters button hides. Copy (the filtered rows through
`formatEntry` to the clipboard), Clear (remembers a sequence number rather than mutating the shared sink; the
rows and per-level counts come from the headless `ConsoleView.h`), and Auto-scroll; entries the connected server
forwards land in this same sink, message-prefixed `"[server] "`, so
they show and filter alongside the editor's own — see [logging.md](logging.md)), `ProfilerPanel` (the "Profiler"
window, closed by default, F3 or Window, then Profiler: the editor's frame lane as stacked bars from `ECS3DRender`'s
`ProfilerCharts`, a legend, and a per-scope breakdown. Pause copies the lane's history, clicking a bar selects that
frame and pauses in the same frame, and closing the panel resumes and drops the copy. The window, scale and hidden
groups persist in
`editor.profiler.window`, `editor.profiler.scale` and `editor.profiler.hiddenGroups`; the choices, their validation
and the pause/selection rules are the headless `ProfilerPanelState.h`. Below the editor lane sits the server's tick
lane (own legend, own `editor.profiler.serverHiddenGroups`, a 20 ms budget line) and a collapsing Network section
(the server's and the editor's own traffic, in bytes and messages per second).
`EditorApp` (`EditorAppProfiler.cpp`) subscribes the connection to the server's statistics only while the panel is
open or the corner readout is on (`profilerPanelState::wantsServerStats`) and fills a `ServerLaneInput`
(`ProfilerServerLane.h`, plain data, so the library needs no `ECS3DNet`) from
`net::RemoteStats` each frame; the panel reads it through `setServerLane`. Pause freezes both lanes, each bar click
selects in its own lane, and the Breakdown table shows the lane clicked last. Under it, the "GPU passes" and
"Frame CPU stages" sections show VulkanEngine's own timings from the app's `RendererTimings`, frozen while paused
([profiling.md](profiling.md#renderer-timings)). The stats readout,
`editor.viewport.statsReadout` (off by default;
a checkbox in Settings > Viewport and "Corner readout" in the panel header), is drawn by
`EditorApp::drawStatsReadout` in the scene overlay callback onto the scene view's draw list, so it survives F10
hiding the GUI; its three lines are the headless `ProfilerReadout.h`). "Save capture..." writes the shown window
through `ProfilerCapture.h` (see [profiling.md](profiling.md)) and the panel then shows the path with an "Open folder"
button (`OpenFolder.h`, which launches the platform file browser without a shell), `AssetBrowserPanel` (its type
filter is a union of toggled chips, with an "All" chip to clear: `AssetFilter.h`), `AssetDisplay` (shared asset
label/name/icon/color rules, header-only), `PlayControls.h` (the headless play/pause/stop enable rules for the
Scene Status toolbar's icon buttons, which stay drawn and gray out when unavailable), `SceneStatusLayout.h`
(the toolbar wraps its control groups onto more rows when the panel is too narrow and raises the docked panel's
height floor to fit; the Player combo sits in a "..." popup and the readout drops the scene name before the
toolbar wraps), `SaveUI`
(file I/O on the project folder layout, `<folder>/project.ecs3d` beside `assets/` and `scripts/`: Save As picks
a folder, creates the subfolders, copies the previous folder's `assets/` and `scripts/` when the folder differs,
and moves the editor's project root there; every save first runs the app's `ContentWriter` on the target folder,
which writes the terrain files (`TerrainSaving.h`, see [project-layout.md](project-layout.md)) and fails the save
when it returns false, refusing a folder that already holds another project; Open takes a
`.ecs3d` or legacy `.json` file, and `requestLoad` a dropped project or folder, through `locateProject`; a legacy `.json` is saved in
place until Save As; a template (see Build System's project root) is titled "Untitled (from" plus its name in
the window title and its Save acts as Save As into a free or empty folder, prefilled under `Documents/ECS3D
Projects`, refusing the template's own folder or one inside it (`ProjectOrigin.h`); the Assets panel's import
and new-script actions ask `SaveUI::blockAssetWrites` first (New Terrain does too), which also refuses a project
with no folder; a model import is checked by the headless `ModelImportCheck.h` (magic bytes, JSON `asset`
member, NUL bytes) before `AssetImport.h` copies it (see [project-layout.md](project-layout.md)), and
`AssetCreateFlow` holds the Replace / Keep both question for the create popup; dropped files arrive during event
polling, so `SaveUI` only queues them (not inside a file dialog) and `FileDropDialog` hands them to `DropFlow` in
the GUI pass, which sorts them by type (`DroppedFiles.h`), opens a lone project or lists models, textures and sounds for
one import, sharing `ImportBatch.h` with the menu, and refuses a drop while any modal is open; every load and a root
change reach `GpuAssetCache::setProjectRoot` through a callback; also owns the unsaved-changes gate - the save-point
comparison and the perform/ignore/prompt decision are the headless `UnsavedChanges.h` (see
[undo-redo.md](undo-redo.md)): New/Open/a dropped file/closing the window all route through a guard that
prompts Save/Don't Save/Cancel when the project differs from the last save/load - closing is guarded through a
`vke::CloseRequestEvent` listener, which the title bar's close button and the system's close requests both
reach, and which vetoes with `cancelClose()` before returning; a confirmed close uses `close()`, which does not
ask again, and editor code that closes the window calls `requestClose()`. A close that needs the prompt
restores a minimized window. While a file dialog or a discard is on the stack (`DiscardActivity`), close and drop
requests start nothing. The prompt opens over any popup, so a modal that asks to open every frame uses
`ModalPopups.h`, which makes it wait its turn and ignores a held or carried-over Enter; each successful open and save
is added to the shared recent-projects list through `RecentProjectRecording.h`, except an untitled template, which
waits for its first save to a folder; `forgetSaveTarget` drops the save file and folder when `ProjectLoadTracker.h` sees
another editor's load), `GuiComponents` (whose numeric widgets refuse a non-finite ctrl-click entry, restoring
the previous value and logging a warning, since a non-finite float serializes as json null), `Gizmo` (the
headless translate/rotate/scale manipulator core - hit-testing and drag math over world-space line/triangle
primitives it hands back for a backend to draw; pure glm, no ImGui/Vulkan, so it is part of
`ECS3DEditorCore`), `GizmoRenderer` (the backend-neutral drawing interface `Gizmo.h`'s output is drawn through) /
`ImGuiGizmoRenderer` (its only implementation today, drawing into the scene overlay's `ImDrawList`),
`ViewportGizmo` (owns the `gizmo::State` and renderer for the current selection, reachable from `EditorApp`'s
scene overlay callback - see [viewport-gizmos.md](viewport-gizmos.md)). The convex mesh collider handler (in
`ColliderEditor`) takes a source model through the shared `AssetSlot`. Picking one, or pressing Rebuild hull,
rebuilds the hull in the editor from the first mesh of the model in `GpuAssetCache`. The point-to-hull step is
the headless `ConvexHullRebuild`. A failure, or a rebuild that changes nothing, logs at most a warning and
reports no edit. Edits are whole-component, so every convex collider edit carries its whole hull, up to about 9
kilobytes. In a multi-object selection the hull keys `vertices`, `indices` and `sourceModel` travel together
(`componentFieldDelta::withLinkedKeys`), a failing per-object apply is rolled back and skipped with one warning
per gesture, and Rebuild hull is disabled while those keys differ. A model drop on such a selection still sends
the edit, which names `sourceModel` and so carries the whole hull even when the primary already has it.

The static mesh collider works the same way over its `mesh`, through `StaticMeshRebuild`, and shows why a source
model gives no mesh (not loaded, over `maxTriangleMeshVertices` or `maxTriangleMeshTriangles`, counted after
`weldModelShape` has made one vertex of each position the model repeats). Add Component reads
the object's model there and then, so the `addComponent` edit carries the mesh as `data` and is one undo step. A
mesh can be megabytes of text, so the Inspector never serializes it per frame: it takes a `ComponentSnapshot`, which
holds the shared mesh and serializes the text only for a finished or multi-object edit. Every edit of the component
sends the whole mesh, so a gesture on a collider with a mesh is sent once, when it ends (`isSentOnce`), not every
frame. Until then only this view has it: `hasUnsentEdit` keeps the drift check from undoing it, and the project
counts as changed. A scene control commits it first (`requestSceneControl`), so the server gets the edit before the
control. What is sent is what the history records, over any change that arrived meanwhile. A component that a
snapshot replaces, or that is removed, mid-gesture takes the change with it, and a warning is logged. Depends on
`ECS3DData` + `ECS3DRender` + `ECS3DSettings` + `nfd`.

The particle design that spans the editor, the renderer and the server is in [particles.md](particles.md).
A particle effect asset is created from the Assets panel's "New Particle Effect" item (`AssetCreateFlow`, a name in the
scene/prefab/effect name space, a body of one default layer from `assetNaming::defaultParticleEffectBody`) and edited by
`ParticleEffectInspector`, which only draws the layer list and the selected layer's sections. `ParticleEffectEdits.h`
holds the decisions and mirrors the prefab body's coalescing: every edit previews at once (a local registry update, so
the viewport follows a drag, with no send and no history), and once no widget is active, or the selection changes, one
commit records a single history entry (the body when the change began as the before) and sends the addAsset. An edit
that ends where it began commits nothing, and the echo of the commit does not rebuild the working copy, while a
different body (an undo) does. The over-life size and speed curves and the color gradient are drawn by
`ParticleCurveEditor` and `ParticleGradientEditor` over the headless `ParticleCurveEdit.h`, whose evaluation matches
the shader (flat outside the keys, the later of equal-time keys wins) and whose `addKeyAt` places a key on the curve
so its shape is unchanged. A double-click adds a key, a drag moves it and a right-click removes it; each canvas is one
held ImGui item, so a drag is one coalesced edit.

The viewport's "Preview effects" preference (`editorViewportSettings::readPreviewEffects`, default on, in Settings >
Viewport and the scene toolbar's "..." popup) lets looping effects play while the scene is stopped; the playback rules
are in `ParticlePlayback.h`. While the primary selection is a particle emitter, `EditorAppParticlePreview.cpp` draws a
box at the scene view's bottom-left with Pause/Play, Restart, a Speed slider and an elapsed-time and alive-count
readout. The box is hidden while a scene camera is the view and when the scene rect cannot hold it.
`ParticlePreviewControls.h` holds that state, which resets when the selection or the scene status changes and is never
sent to the server. Each frame its override rides `ParticleFrameContext::preview` into the bridge, which hands it only
to `previewTarget` (the primary selection); the target counts as selected even with the Inspector's Highlight off. The
readout comes from `RenderSystem::particlePreviewStatus`.

`ScenePreviewControl.h` holds the editor's one scene script preview (see
[replication.md](replication.md#scene-script-previews)): off by default, session only, never saved or undone. It returns
the request to send and what to do with the overlay, and `EditorAppScenePreview.cpp` does both. A `shown` answer for
the active scene and class replaces `ScenePreviewOverlay` in `RenderSystem`; `failed` keeps the preview on with nothing
overlaid. It turns off on `ended`, when the scene is not stopped or changes, when the class leaves it or loses its
preview, when the connection is lost or read-only, and on a reconnect or project load. The Scripts panel draws the
toggle and Time slider, and the Scene View draws a box with a Stop button (`ScenePreviewBoxLayout.h`), so it can be
stopped with the panel closed.

The Particle Preview panel (Window menu, closed by default, not persisted) shows the selected particle effect asset, or
the effect of the selected object's emitter, on its own. While it is open `EditorApp::syncParticlePreviewView` keeps a
`PreviewView` open in its own window; closing the panel destroys the view. `drawParticlePreviewPanel` runs each frame,
with or without a scene, posing the view from its `OrbitCamera` (left drag orbits, the wheel zooms) and calling
`RenderSystem::drawIsolatedParticleEffect`, which plays one `ParticleBridge` instance at the origin under
`isolatedParticlePlaybackFrame`: it looks like a selected emitter in the stopped editor whatever the scene is doing, so
looping effects loop and one-shots replay. The panel has its own `ParticlePreviewControls` and status
(`isolatedParticleStatus`). The view renders every frame.

A selected model is drawn live in the Inspector by `ModelPreview`, a second `PreviewView`. Its presentation is
`ViewPresentation::application`, so `AssetInspector` places the image with `View::drawImage` like any item: dragging it
orbits, the wheel zooms (and does not scroll the Inspector), double-click reframes. The view is made the first time it
is drawn and destroyed once no model is selected. The model is drawn at the origin, scaled to one size
(`ModelFraming.h`), in the built-in white texture. The view renders on request: `PreviewRenderGate` asks for a few frames
after a change (model, reload, camera, size, lighting detail, ray tracing, level of detail) and while the mesh is still
changing its levels, and none while idle; the renderer itself renders a view whose size or sample count changed. The model
and its light are submitted every frame the image is placed, so a frame the renderer adds is complete.

A selected animation clip uses the same view. `ModelPreview::show` then takes a `ClipPreview` and draws the model's
rig (`GpuAssetCache::createPreviewRig`), posed through its own `RigPlayback` with a stopped `AnimationFrame`, on the
model `animationAssetDetails::previewModel` picks. `AnimationAssetInspector` keeps the time in a `ClipPreviewClock`,
which only tells time, so previewing makes no edit; a paused preview requests no frames. A clip selected again starts
paused at 0 with loop on (`SelectedClipClock`), while hiding the Inspector keeps the time. Where the rig or the view
cannot be made, a line replaces the controls, and no view stays open. Skeletons and clips are otherwise read-only there
apart from the name, and both can be deleted there.

A preview shows one thing alone, through view masks. `EditorApp::syncPreviewViews` passes every live preview's mask to
`RenderSystem::setSceneViewMask`, which every scene submission and scene light takes (with no preview the mask stays
all views, so hidden objects shadow as before). The views draw no grid. The model has its own directional light
(`ModelPreview::submitLight`, beside the camera, casting no shadows) that lights its view alone; particles are unlit, so
the Particle Preview has none.

The Hinge Joint section (`components/HingeJointEditor.cpp`) edits `connectedObject` through a combo whose entries the
headless `ObjectChoices.h` builds only while the combo is open: "(World)" (the nil uuid) first, then every object
but the selected ones in the tree's authored order, each labeled by its ancestor path ("Frame / Hinge"), with a short
uuid suffix when two object labels still match. The closed combo resolves the current target directly: a uuid that
names no object reads "(missing)" and is kept until another entry is picked, and the joint's own uuid reads "(self)".
Picking the primary's own target while the selection disagrees sets it on the others. `MixedFields` carries the
selected uuids for that exclusion. Anchor and Axis use
`xyzGuiBoxed`, so a non-finite entry is refused; the component normalizes the axis and ignores a zero one. The Add
Component menu (`AddComponentOffer.h`) offers Hinge Joint under the same rule as Rigid Body: not on a terrain.

A script field marked `[ObjectReference]` (`components/ScriptEditor.cpp`, for object and scene scripts) draws the
same combo from `ObjectChoices.h`, with "(None)" first and no object left out. It also takes a row dragged from the
Objects panel, which must be an object of the script's own tree (a prefab's, in the prefab editor); with a
multi-selection the dragged row is the one set. Right-click > Clear empties it.

A `list` or `struct` script field draws as a tree node whose elements and members use the same widgets as plain
fields, each given the description and value it draws. A list's Up, Down, Remove and Add buttons are applied after
its elements are drawn (`components/ScriptFieldList.h`). Add copies the last element, and writes what Reset would for
each number that is not finite. Each change edits the whole field, so it is one undo entry.
One that differs across a multi-selection shows "(multiple values)" and is not editable. A number that is not
finite shows as text with a Reset button ([scripting.md](scripting.md)).

The Particle Emitter section (`components/ParticleEmitterEditor.cpp`) has an Effect asset slot (drop a particle effect; a
Clear button resets it to none), Play On Start, Speed and Destroy When Finished. Playing is shown read-only: it is live
runtime state whose authored value must follow Play On Start (an edit while stopped would make the object start paused,
contrary to the file), and serialize-based undo records and multi-select deltas do not see it.

The Animator section (`components/AnimatorEditor.cpp`) edits the authored fields only: a Clip asset slot with a
Choose... list and Clear, Play On Start, Loop and Speed. The section assigns a clip only if it is of the
skeleton of the edited model, which the headless `AnimatorClipChoices.h` works out: for a multi-selection, every
selected object with an Animator needs a model with that same skeleton. Otherwise a warning says why, Choose... is
disabled and the slot refuses a drop (`AssetSlotStyle::accepts`), while Clear still works.

Below the fields are Play/Pause, Stop and a time slider that preview the clip on the object in the stopped viewport
(`components/AnimatorPreviewControls.cpp`). They are only a view, so they make no edit and work on a read-only server.
The headless `AnimatorPreview.h` holds the state: it follows the primary selected object, shows nothing before Play or a
scrub, and ends when that selection changes, its clip can no longer be shown, the scene leaves stopped or a project
loads. `EditorAppAnimatorPreview.cpp` updates it each frame and hands `RenderSystem::setAnimationPreview` what it shows,
which only that object's rig is posed with.

The Audio Source section (`components/AudioSourceEditor.cpp`) has a Clip asset slot (drop a sound; Clear resets it to
none), a Group combo, Play On Start, a read-only Playing box as on the emitter, Loop, Volume, Pitch, Spatial, and Min
and Max Distance while spatial (or while a multi-selection disagrees about it). Distances are world units, like the
Transform, and a tooltip says how many make a meter. `AudioSourceEdits.h` holds the decisions: a widget that leaves the
primary as it was is no edit unless the selection disagrees about that field, and Max Distance is not set below the
min. A mixed Group previews as a dash. Setting the min never copies a `maxDistance` that only reads as that min
(`componentFieldDelta::propagatedKeys`); each other object keeps its own max, which reads as the min while the new min
passes it. The Audio Listener section
(`components/AudioListenerEditor.cpp`) has Active and a one-line hint. Playback is in [audio.md](audio.md).

The Terrain component section draws a read-only Chunks and Surface readout, a Sculpt checkbox (terrain mode) and a
Materials block, and the Assets panel's Create items include "New Terrain". The create flow, terrain mode, the brush
session and the palette inspector are in [terrain.md](terrain.md#editor), and the viewport side of terrain mode is in
[viewport-gizmos.md](viewport-gizmos.md).

The panel layout (window placement, detached panels and the dock tree) is a user preference, not project data.
`EditorApp` runs ImGui without an ini file and keeps the ini text in `ECS3DSettings` under `editor.layout.imgui`
(`EditorLayoutSettings`). It restores the text in the style-setup hook, before the first frame, and saves it when
ImGui sets `WantSaveIniSettings` and again on shutdown. When the saved text holds a dock tree
(`editorLayoutSettings::hasDockLayout`), `updateDockSpace` skips the default dock percents and locations and applies
the per-panel minimum sizes and the resize fit; with no saved layout the defaults apply as on a first run.
`saveLayout` never replaces a stored dock tree with text that has none (`shouldReplaceLayout`). A panel missing from a
restored layout, such as one added in a later build, opens floating rather than in its default dock; the per-panel
minimum sizes still apply.

The stored layout carries a version (`editor.layout.version`, `editorLayoutSettings::currentLayoutVersion`). A layout
saved by another version, or with none, is not restored, so the current defaults apply as on a first run, and the
next save replaces it. Bump the version whenever the default layout geometry changes, or users keep the old
proportions.

ImGui keeps a docked side node at its absolute `SizeRef` when the window shrinks and gives the central node what is
left, so a narrow window squeezed the scene view. `EditorApp::fitDockToViewport` (the headless `DockLayoutFit.h`)
remembers the fraction of the dock space each side node takes and, when the dock space size changes, writes `SizeRef`
from those fractions again, shrunk together on an axis so the central node keeps at least 40%. A side node is a
visible child whose sibling holds the central node; a closed panel passes the walk on to the visible child and keeps
its remembered share while its node exists, and the Scene Status node is left out because `displaySceneStatus` sizes
it to its content, but only as a leaf of its own in a vertical stack (tabbed with other panels or docked in a side
column it is an ordinary node); when its row count drops, the node follows the floor down only if it still sits at the
previous floor, and never during a drag. The fractions are the memory, so shrinking and growing back restores the
layout, and a hand-resized layout keeps its own proportions. They are remembered from the rebuilt default tree (the
engine rebuilds it with the same node ids, so three settle frames re-read it) and from a restored one. A drag in the
dockspace updates only the nodes that moved more than a pixel since it began, so a click on a tab or splitter changes
nothing, and a docking change adopts only new nodes. A zero-size (minimized) frame changes nothing. The side and
bottom panel floors are re-applied whenever the viewport size or content scale changes, at most 16% (width) and 17%
(height) of the window, so two side floors leave the central node at least 68% of the width; where a floor is larger than
the fit, the floor wins. The change takes effect one frame after the resize.

The default layout is sized by the headless `DefaultDockLayout.h`. Objects take 175 and Inspector 222 unscaled pixels,
times the content scale, and together at most 31% of the width. The bottom dock takes 220 unscaled pixels and at most
18% of the height. The panel floors (the same constants the app applies) are 175 (Objects), 285 (Inspector, Scene
Scripts) and 150 (Assets) unscaled pixels, capped at 16% of the width for side panels and 17% of the height for bottom
panels. At 1600x900 and scale 1.25 the scene view keeps about 69% of the width and 67% of the height (title bar included),
which `DefaultDockLayoutTest` holds to at least 67% for every common window size and scale at 1280x720 unscaled or
larger. Smaller windows give up space gracefully: the scene view keeps at least 60% of the width, and 60% of the height
in a roomy window (at least 50% under 700 unscaled pixels tall, 45% under 400) with the Scene Status toolbar on one row.
A toolbar that wraps onto more rows takes more. The Objects panel is narrow by design (its Add and Delete buttons show only on a selected, hovered or keyboard-focused row), so a long object name ends in an
ellipsis and shows in full as a tooltip on hover; that trade keeps the scene view at its share.

The scene view and the Scene Status toolbar are single windows, so `EditorApp::hideDockTabBars` gives their dock nodes
`ImGuiDockNodeFlags_HiddenTabBar` once per node id and dock generation (`TabBarHideGate`; the generation advances on every settle frame, so a node the engine rebuilds is hidden again, while one the user restored stays), and the Inspector's node loses its close button so
its two tabs fit, and the Scene Scripts window is named `Scripts###Scene Scripts` (`sceneScriptsWindowName`) so its tab
reads "Scripts" while the id stays stable; the corner triangle still drags the window out and brings the tab bar back.
The toolbar's height floor therefore has no title bar in it. The engine begins the scene view window inside `render()`
with the global style, so `EditorApp` zeroes `WindowPadding` for that call only and the scene image fills its dock node.

`DockLayoutState` holds the remembered proportions and decides each frame what to write back. A layout still at its
defaults follows a new window size, or a new content scale at the same size, to the default pixel sizes, including a
resize during the settle frames. Only the end of a drag that moved or added a node ends that, so the engine's own
startup rebuilds never do. After that, the remembered fractions are rescaled as described above, and a content scale
change at the same window size leaves them alone: they are fractions of the window.

## Component copy and paste

A right click on a component's header, scripts included, opens Copy Component and Paste Values. `ObjectInspector` finds
the click from where the handler started drawing, so no handler takes part, and a type that draws nothing has no menu.
Copy is also offered read-only; Paste Values is not. In a multi-selection Copy takes the first object's component.

The system clipboard is the only carrier, so a paste works across scenes and between two editors. The headless
`ClipboardText.h` wraps the content as `{"ecs3d": "<kind>", "version": 1, "content": ...}` and refuses other text,
kinds, newer versions, anything over 32 MiB and anything nested deeper than a tree at `maxObjectDepth` needs, without
logging the text. `ComponentClipboard.h` holds the paste rules: the target must have the source's `type`, `subType` and
`className`; only keys both have are taken; script fields are matched by name and keep the target's value when the
declared type differs or the value does not fit it; a null part of one is never copied, as in a multi-selection; a
number that does not fit any other value refuses the paste (`visibleToPlayers` takes any 64-bit mask, other unsigned settings 32 bits);
`restartSequence` is left alone, since changing it restarts playback; and a joint is never connected to its own object.
A paste reports through the same committed-edit callbacks as a widget gesture, so it is one undo step however many
objects it changes. A component that refuses the values is restored.

`ObjectClipboard.h` (also headless) does the same for whole objects. Each entry holds a top-most object's
`serialize()`, its parent's uuid and its world placement, which is left out when it is not finite. A paste refuses
the whole text unless every tree has the expected shape and loads into a scratch `ObjectManager` within
`maxObjectDepth`, and the finished edit is within `maxCreatedObjectBytes`. A copy is refused unless its text passes
a paste at the scene root, and the reason is logged. Under the recorded parent the local transform is kept,
elsewhere the world placement. Every object takes a new uuid, and each string in the pasted components and scripts
that names a copied object's uuid follows it; other references are kept. The result is one `restoreObject`, or a
batch of them, and a cut is `removeSubtree`, so each is one undo step ([undo-redo.md](undo-redo.md)). Copy and Cut
do nothing without an object selection, a read-only view only copies, and a cut removes nothing unless the clipboard
reads back the copied text.

## Ragdoll editing

A ragdoll ([animation.md](animation.md#ragdolls)) is made and opened from its skeleton's tile menu: "Create ragdoll"
adds the starter as one addAsset and undo step, and "Edit ragdoll" selects it. The Asset Inspector
(`RagdollInspector`) only draws; `RagdollEdits.h` clamps each edit into what `ragdollProblem` accepts and commits like
a physics material, through the same `onUpdateAssetBody`. Rotations show as degrees, which `RagdollRotationField`
keeps while the rotation is unchanged. Nothing draws the bodies in the viewport.

## Asset names

A physics material asset is created from "New Physics Material" and edited in the Asset Inspector: friction and
bounciness, held by `PhysicsMaterialEdits.h` until no widget is active, then sent as one addAsset and one undo step.
Unlike a particle effect there is no preview, since only the server reads the values. Collider sections and terrain
palette entries assign one through `drawPhysicsMaterialSlot` (`components/AssetSlot.h`). The delete confirmation
counts objects that name the material, a terrain's palette included.

The Asset Inspector's Name field sends one rename, when editing ends: Enter, Tab, a click away, another selection,
or the asset view no longer being drawn. So a typed name is one undo step and one message. Escape restores the old
name and sends nothing. An emptied name clears the override, so the file-based name shows again.

File assets, prefabs, particle effects and physics materials share `ObjectNameField.h` with the object Name field,
drawn through
`NameInput.h`. The editor applies an asset rename before the callback returns, so the field releases its held text
at once, and a rename that did not apply shows the real name. A rename for a deleted asset is not sent. The rename
is queued and sent after the record is drawn. A scene name has its own field, with the decisions in `AssetNaming.h`.

## Title bar

The window uses the renderer's custom decoration (`vke::WindowDecoration::custom`), and the editor draws the bar in
`EditorAppTitleBar.cpp`: the mark and the "ECS3D Editor" brand, the menus, the untitled-project label
(`SaveUI::documentTitle()`), the read-only badge and the window buttons. The window buttons are drawn from the
engine's hover and press state (`Window::getTitleBarControlState`); the engine handles their clicks. Every frame the
editor reports the bar's layout through `Window::setTitleBarLayout`: the whole bar is the caption, and the menus are an
interactive rectangle so a click on them reaches ImGui instead of moving the window.

The menus (File, Edit, Assets, Window) are ghost buttons in the same family as the window buttons: 28 unscaled pixels
tall with a 6 pixel radius, 10 pixels of padding each side of the label, 2 pixels apart, set off from the brand by a
1 pixel divider. A label is `theme::t2` at rest and `theme::t1` on a `theme::hover` fill when hovered or open. They are
not ImGui menu-bar items: each is an invisible button plus a popup that opens under the button's left edge, and the
popup bodies are the item-only `displayFileMenuItems`, `displayEditMenuItems`, `displayWindowMenuItems` and
`AssetBrowserPanel::displayMenuItems`. Menus work like a classic menu bar: with none open, hovering a button only highlights it and a
press opens its dropdown (on press, not release); with one open, hovering another button switches to it. Only one
dropdown is open at a time, and it stays open when the pointer leaves: ImGui closes it on a click outside, on choosing
an item, or on Escape, and a click on the open menu's own button closes it too (ImGui closes the popup at the end of the
press frame, and the click is also handled directly if it reaches the button). It then stays closed until the pointer
leaves that button. Hover is read with `AllowWhenBlockedByPopup`, because a focused popup hides other windows from the
default hover and would stop one menu switching to another; a modal and an active drag still block it. `TitleMenuState`
makes the decision and `m_titleMenuOpenLastFrame` tells it what was open. The read-only badge is a status
chip (`theme::scriptAmber` text on a translucent fill).

- On macOS the window system's traffic lights stay, so the bar draws no buttons and starts its brand after them.
- Where the custom decoration is unavailable (Wayland) the window system's bar stays, and this bar is drawn without
  window buttons as a toolbar. No layout is reported.
- The bar is drawn before the GUI toggle's early return, so it stays when the toggle hides the panels. The editable
  state that the panels and the bar read is propagated above that return too. While the GUI is hidden the bar draws
  without the menus (brand, status chip and window buttons only), since Assets and Window act through panels that are
  not drawn then; any open menu is closed and the interactive rectangle is empty.
- While a menu is open the whole bar is reported as interactive, so a click on the empty bar reaches ImGui and only
  dismisses the menu instead of starting a window move; the window buttons and resize edges stay native.
- An open menu also closes when the window system handles something ImGui never sees: the window moved or resized, a
  window button was pressed, or the window lost focus (`shouldDismissTitleMenu`).
- The read-only chip is drawn only when it fits to the right of the menus.
- The mark is `assets/editor/editor-mark.png` beside the executable; a missing file only drops the mark.
- The geometry (sizes, the button boxes, the untitled label's position) is the headless `EditorTitleBarLayout.h`,
  held by `EditorTitleBarLayoutTest.cpp`. Values are the launcher's bar scaled by the content scale.

## Connection state

`EditorConnectionState.h` names why the editor cannot edit, apart from the `m_serverEditable` gate: `connected`,
`readOnlyServer` (the server's `editStatus` said it is not in edit mode), `connectionLost`, `editTokenRejected` and
`notConnected` (there is no connection yet: connecting is in progress, was canceled or failed; `EditorApp` also
clears `m_serverEditable`, and shows a failure's reason in a modal, see [apps.md](apps.md)).
It also holds the menu-bar badge, the Objects panel notice (`ObjectGUIManager::setReadOnlyNotice`) and the log line
for each state. `EditorConnectionTracker` is the state machine `EditorApp` drives from its network loop.

A refused handshake is reported by the connect itself (see [transport.md](transport.md#handshake)):
a wrong token is `editTokenRejected` and any other final refusal is `notConnected`, both logged with the reason.
An accepted editor's join is answered with an edit status and then a snapshot, and a loss before any server
message, on a server the editor did not spawn (`--host`), is also taken as `editTokenRejected`, which the wording
hedges. A server the editor spawned gives `connectionLost` there, as does any drop after the first message.
A socket over a connection cap is answered with the reason. One closed unanswered, because too many refusals were
already being answered, counts as a failed connect and is retried.

On a loss the loop applies the messages still queued before it classifies, so a server that answered and then died
reads as lost. After a loss the tracker ignores a later `editStatus`, and the editor stays read-only.

## Asset thumbnails

The Assets panel's tiles and the asset slots (component slots, the particle effect's and terrain material's texture
slots and swatches) never load a full-size texture or a model's GPU buffers. `TextureThumbnails` (`ECS3DRender`)
makes a thumbnail of a texture or model of at most 128x128 off the UI thread, packs it into a 1024x1024 atlas page,
and only pages become textures, at most one loaded per frame. They draw the type icon (a terrain swatch its color)
until the picture's page is loaded. A thumbnail keeps the texture's aspect; the square terrain swatch stretches it.

A model's picture is drawn in software (`ModelThumbnail.h`): the mesh alone, gray on a transparent background,
from the front right and above, or from the front left where that would see a flat mesh nearly edge on. The
editor's decoder (`AssetThumbnailDecoder.h` over the headless `ThumbnailDecoder.h`) reads glb, gltf, obj and fbx
files with the engine's `vke::importModel`. These keep the icon: a .glb or .gltf over 64 MiB, counting the files it
names (a missing one counts nothing), one naming a file outside its own folder, an .obj or .fbx over 32 MiB (the
file alone), and a mesh that overdraws the picture about a thousand times over. Closing the editor waits for the
imports running. Only the main file's bytes make the cache key, so changing just a .gltf's .bin keeps the old
picture.

There is one instance. `EditorThumbnails` hands it to the editor's `GpuAssetCache` (the client sets none) and
`EditorApp::updateGui` begins its frame before any panel draws and ends it after all have, whichever panels are
open, since ending drops queued work for pictures not asked for in that frame. The Assets panel asks only for
tiles on screen: its grid draws only the rows in the window's clip rectangle (`AssetGridRows.h`), and the tile a drag
began on, which keeps its drag preview when scrolled away.

Paths resolve as `GpuAssetCache` resolves them. A change of project root or an asset reset (which follows an
import with Replace) starts over, and a removed asset gives up its cell. A cell is shown only from a page written
after its thumbnail was placed, so a reused cell never shows the previous asset. A page that fails to load has
its thumbnails placed again, up to three times in a row.

The renderer can swap a texture's image between frames, when mip levels come or go, and the id ImGui draws it by
changes with it. So `PageLoader::drawnId` is asked in every frame and no id is kept. Pages are pinned, since their
files are gone once loaded and a level taken away could not be read again.

Thumbnails are cached in `<user data>/cache/thumbnails`. Page files go in a folder per run under its
`sessions/`, removed when the editor closes; folders a crashed run left are removed at a later start once a day
old. If that folder cannot be used, tiles keep their icons and one warning is logged.

The Inspector's texture preview is the one full-size picture. A texture the scene has loaded is drawn from
`GpuAssetCache::findLoadedTexture`, which never loads and takes no ownership. Otherwise the headless
`TexturePreview` (`ECS3DRender`) shows the thumbnail, then loads a copy of its own once the selection has rested
for 0.2 s. It releases the copy through the engine's deferred release when another asset or an object is
selected, the selection clears, the Inspector is hidden, the asset is removed or given another file, the project
root changes, an asset reset applies, the scene loads the texture, or the editor closes. A copy that fails to
load leaves the thumbnail and is not retried until one of those.

## Rig import

`AssetBrowserPanel::publishImport` hands a `.glb` or `.gltf` to `RigImportFlow.h`, which reads it on a worker
(`RigReading.h`). `EditorApp` polls the panel every frame, also with the GUI hidden, and `EditorApp::onAssetOps` sends
and records each plan as one undo step. The tile menu items "Import as rig" and "Import clips..." use the same flow,
and `SkeletonShareDialog` shows its question about sharing a skeleton. What the flow decides is in
[animation.md](animation.md#importing-a-model).

## Mesh check

`AssetBrowserPanel::publishImport`, which the Assets menu and dropped files share, reads each imported model with
the renderer's `vke::importModel` (`ModelMeshWarnings.h`) and runs the headless `MeshCheck.h` on it. A problem
becomes a warning in Project Errors and the Console; the import goes ahead. The check runs at import only.
Files over 32 MiB and meshes over 200,000 triangles are not checked.

Vertices are welded by position (1e-5 of the mesh's size) and collapsed triangles skipped. Triangles joined by
an edge of two triangles form a part, so a fin or a touching solid is judged alone. The loader merges a file's
meshes, so warnings name the file, not a mesh. Per part:

- An edge whose two triangles run the same way is a reversed face.
- The open edges are traced into loops, ignoring loops that enclose no area (T-junctions). A loop whose vector
  area is over 0.36 of the part's area makes it a sheet, dome or heightfield, which is not reported.
  Otherwise it has holes when the squared loop lengths add up to less than 12 times the part's area. A rolled
  or tightly folded sheet is at least 12.6 (4 pi), so it stays clean.
- A tube open at both ends is not reported: two loops, one at least half as wide as the tube and the other at
  least a tenth.
- Known limits. Not reported: a large face missing from a thin slab (it looks like a tray), or a side missing
  from a beam longer than about 7 to 1. Reported although intended: a cup or bowl deeper than about its radius,
  a strongly bent tube and one tapered nearly to a point.
- A closed part with negative volume is inside out, unless it lies within an outward part's bounds (a cavity,
  tried against the 1024 largest). A two-sided sheet has no volume.

## Project Errors

The Project Errors panel (`EditorApp::displayMessageLog`) lists two things through the headless `ProjectErrorList.h`:
the models and textures that failed to load, derived each frame from `GpuAssetCache::failedAssets()`, then messages:
the stopped scripts (`ScriptFaultView.h`, from the server's `scriptFaults`) and the logged ones in `m_errorMessages`.
Clear dismisses the logged messages only. A failing asset stays listed until its record is removed or the project is
reopened, which retries the file, and a stopped script until the server drops it. The Inspector and the Scene
Scripts panel also draw an error line on the stopped script, for the first `replication::maxScriptFaults` the server
lists. A thumbnail that cannot be made is not
listed: its tile keeps the icon. "No problems detected" shows only when both
lists are empty.
