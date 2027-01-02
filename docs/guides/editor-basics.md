# Editor Basics

This guide covers the ECS3D editor: where things are, how to build a scene, and how to try it out. It
assumes the editor is built and running. The editor starts its own edit server, so every change you make is
a command sent to that server, which owns the scene.

If the title bar shows a "READ-ONLY (server not in edit mode)" badge, you are attached to a server that does
not allow edits, and the editing controls are disabled. A "Not connected to a server" badge means the editor
found no server to connect to; the panels stay read-only.

## The Objects panel

The "Objects" panel is the hierarchy: every object in the current scene, as a tree.

- Create a root object with the New Object button at the top.
- A row shows a plus button (add a child) and a minus button (delete the object) while it is selected or under the
  mouse, so names get the full width of a narrow panel the rest of the time.
- The search box at the top filters the tree by name, ignoring case. Matches show with their parents expanded;
  a parent that does not match is dimmed. Clearing the box puts the tree back as you left it, and once you leave
  the box the selected object's row is expanded into view. Creating an object clears the search.
- While a search is active, a row's Cut, Copy, Duplicate and Delete skip selected objects the search hides. The
  keys and the Edit menu still act on everything selected.
- Selecting an object by clicking it in the viewport expands its parents and scrolls to its row. If a search is
  hiding it, the search is cleared.
- Right-click a row for Add Child, Cut, Copy, Paste, Paste as Child, Duplicate, Save as Prefab and Delete. A
  read-only view offers Copy alone.
- Ctrl+C copies the selected objects with everything inside them, Ctrl+X cuts them, and Ctrl+V pastes them beside
  the selected object, or at the root when no object is selected. The Edit menu has the same three. They go through
  the system clipboard, so they work across scenes and between two open editors. References between the copied
  objects, such as a joint or a script field holding an object id, point at the new copies. A paste under another
  parent stays in the same place in the world. Each cut and each paste is one undo step. Text that is not copied
  objects pastes nothing, and objects that could not be pasted back are not copied or cut. The Console says why.
- Drag a row onto another row to make it a child of that row. Drop it on empty space to move it to the root.
  The thin drop zones between rows place it at that position among its siblings.
- Dragging one of several selected rows moves all of them, as a single undoable step. They keep the order they
  have in the scene and arrive together. A selected object inside another selected object moves along inside it.
- The Sort control switches between Authored Order and Alphabetical. This only changes how the tree is
  shown.
- A plain click selects one object. Ctrl+click adds or removes one object from the selection. Shift+click
  selects every row between the last clicked row and this one, as the tree is currently displayed.
- With two or more objects selected, Delete and Ctrl+D act on all of them as a single undoable step.
- Ctrl+A, while the Objects panel is the focused window, selects every object in the scene. During a search it
  selects only the matches.
- The panel header shows how many objects are selected, beside the total object count.

Renaming is done in the Inspector (below), not in the tree. Moving an object under a parent keeps it in the
same place in the world.

## The Inspector

The "Inspector" shows the selected object: a Name field, its components, and its scripts.

- Edit a component by changing its widgets. Dragging a slider is one undo step, not one per frame.
  With several objects selected, one change to all of them is also one undo step.
- Rename an object in the Name field. The rename applies when you press Enter or click away, as one undo step,
  and selecting another object first applies a name you were still typing.
- Add Component lists Rigid Body, Hinge Joint, Model Renderer, Animator, Light Renderer,
  Environment, Post Processing, Particle Emitter, Audio Source, Audio Listener, Box Collider, Sphere Collider, Capsule Collider, Cylinder Collider, Convex Mesh Collider, Static Mesh
  Collider, Player Controller, Camera and Constant Motion. A type the object already has is hidden.
  An object has at most one collider, so once it has one, the other collider kinds are hidden too.
  A Static Mesh Collider takes the triangles of the object's model, for scenery that never moves; its Source Model
  slot and Rebuild mesh button change them, and it is outlined while its object is highlighted.
  A terrain or static mesh takes neither a Rigid Body nor a Hinge Joint. A Hinge Joint's Connected field picks another object
  (or World) to hinge to, by name with its parent path. It shows (missing) if no object has the saved id and
  (self) if the id is the joint's own object. With several objects selected, the list leaves out all of them.
  Tick Limits to keep the hinge between a Lower and an Upper Limit, in degrees from the pose it first runs in.
  Every object has a Transform, which cannot be added or removed.
- An Audio Source takes a sound from the Assets panel into its Clip slot and sets its Group, Play On Start, Loop,
  Volume, Pitch and Spatial. A spatial source also has Min and Max Distance, in world units like the Transform
  (5 per meter). An Audio Listener marks where the scene is heard from. Sounds play while the scene runs.
- Scripts are not in that list. Drag a script asset from the Assets panel onto the Inspector's Scripts
  area. See [Your first script](your-first-script.md).
- Right-click a component's or script's header for Copy Component and Paste Values. Paste Values gives the copied
  values to the same kind of component on the selected object, or on every selected object, as one undo step. The
  copy goes through the system clipboard, so it also works in another scene or another open editor.
- With several objects selected, the Inspector shows the components they share. Editing a field changes
  only that field on every selected object. A field whose values differ shows a mixed state (a dash).
  Add Component and the Name field are not available in that view.

## The viewport

The scene window is the viewport. By default it looks through the Editor Camera, a free-fly camera.

- Hold the right mouse button over the viewport and move the mouse to look around. The W, A, S and D keys
  move the camera.
- Camera speed is a slider in Settings, under Viewport (range 0.1 to 20, default 1).
- View Distance, in the same place, sets how far the Editor Camera draws in world units (range 100 to 100000,
  default 1000). A scene camera uses its own Far Plane.
- Ctrl+click an object to select it, or Ctrl+click empty space to clear the selection. Ctrl+Shift+click
  toggles the object in or out of the current selection. A plain click only focuses the viewport or grabs a
  gizmo handle.
- An Environment sets the scene's sky: its colors overhead, at the horizon and below, a sun or moon disc, and stars. A Disc Radius or Star Brightness of 0 turns that part off. Only the first Environment in the scene is used, and it lights nothing, so set the lights to match. Put it on the sun of a scene with the DayNightCycle starter and the sky follows the time of day. It also sets the fog: a Fog Density above 0 (typically 0.0005 to 0.02) shows Fog Color, Fog Height Falloff, Fog Base Height, Sun Scatter, Fog Distance and Fog Sky Light. The scene's lights and their shadows and the sky's colors light the fog, so it darkens and tints with them. It draws in every rendering type, and Fog Distance, in world units, is also cut at the camera's far plane. A density of 0 is off and costs nothing.
- Post Processing sets the tone mapping, exposure (manual or automatic, with its EV) and bloom of a scene, over each
  player's own settings. Without Volume it applies everywhere. With Volume it applies inside a box of Volume Size,
  centered on the object, turned with it and scaled by it, and fades out over Blend Distance, in world units, outside
  the box. Where several apply, a higher Priority goes over a lower one, and equal ones follow
  the order of the Objects panel. The camera that draws the view decides: the player's in the client, the Scene View's in the editor.
  Changes show as you make them. Anti-aliasing stays each player's own. Scripts can change these settings while the
  scene plays, and stopping discards what they changed.
- A Light Renderer's Type is Point, Spot or Directional. A directional light is a sun: it shines along its Direction from everywhere, so its position does not matter. Point and spot lights have a Range, and a ranged one needs a far higher Diffuse than a directional light (see [Light brightness](#light-brightness)). Only a directional light has a Shadow Distance. Every light has Cast Shadows and Shadow Softness, which widens the soft edge of its shadows (0 is a hard edge). Softness does not change ray traced shadows.
- A Model Renderer's Two Sided draws both faces of its triangles, for single sheets such as leaves or flags. With ray
  tracing, a two-sided model lets light through unbent and ignores its Index of refraction. Texture
  Offset and Texture Scale move and repeat the texture and specular map over the model. Scroll Speed moves them in
  repeats per second along X and Y, for water or a conveyor belt; a positive speed moves the image toward the
  texture's lower coordinates. The scroll also runs while the scene is stopped. Each view scrolls by itself, so two
  players need not see the same phase. Scripts reach all four through `World.tryGetModelRenderer`
  (`setTwoSided`, `setTextureOffset`, `setTextureScale`, `setTextureScrollSpeed` and the matching getters).
- A Model Renderer's Alpha Cutoff cuts out the parts of its texture whose alpha is below the value, from 0 to 1,
  for leaves, fences or decals in a PNG with transparency. 0, the default, is off. It is all or nothing, with no
  partial transparency, and shadows, picking, outlines and ray tracing follow the cut. A sheet usually also needs
  Two Sided. Scripts use `setAlphaCutoff` and `getAlphaCutoff`.
- A Model Renderer has Reflectivity, Refractivity (0 to 1; above 0 the model is glass) and Index of refraction
  (1 to 3; 1 does not bend light, glass is about 1.5). Refraction shows only with the Ray tracing rendering type. Glass needs a closed
  mesh: a single-sided sheet has no exit surface.
- Lights show a small icon at their position while the scene is stopped. Ctrl+click it to select the light.
- Selecting a Particle Emitter shows Pause/Play, Restart, a Speed slider and the elapsed time and alive count at the
  bottom-left of the viewport. They preview only in this editor and are never sent to the server or saved.
- Window, then Particle Preview opens a panel that shows the selected particle effect asset (or the selected emitter's
  effect) by itself. Drag with the left mouse button to orbit and scroll to zoom; the panel has its own Pause/Play,
  Restart and Speed controls.
- A scene script that has a preview, such as DayNightCycle, shows a Preview box in the Scripts panel (Window, then
  Scene Scripts) while the scene is stopped. Ticking it shows in the viewport what the script would set up, and the
  Time slider picks the moment, from 0 to 1. Changes to the script's fields show as you make them. The viewport says
  what is previewing and has a Stop button. A preview is only drawn: it is not saved, has no undo step and ends when
  you press Play, switch scenes or open a project. It moves only what it changed, so children of a moved object stay
  where they are, as do collider outlines, the transform gizmo and the view through a scene camera. The Inspector
  keeps showing the scene's own values.

### Hiding drawings from players

Model Renderer and Particle Emitter have two settings that decide which players' views draw them:

- **Hidden From Own Camera** leaves the object out of a view that looks through its owner's camera. The owner of
  an object or a camera is the player of the nearest Player Controller on it or above it in the tree. Use it on a
  first-person body. A view through a camera no player owns, such as a death camera, shows the body, as does the
  free camera. A hidden model still casts its shadow, and others see it as usual. With ray tracing it is also
  missing from its owner's reflections.
- **Visible To Players** chooses the player slots that see it, everyone by default. Untick boxes, or use No One.
  A player who does not see a model gets no shadow of it either. Slots 64 and up, and a client with no slot, see
  it only when every box is ticked.

The editor's scene view always shows everything. Check the result in a client.

These settings hide **drawing only**. Every client still receives the object, its position and its components,
so do not rely on them to keep a secret from a modified client. Lights, sounds and colliders are not affected.

Scripts use `setHiddenFromOwnCamera`, `setVisibleToPlayers`, `showOnlyTo(slot)` and `showToAll()`, and the matching
getters, on `ModelRenderer` and `ParticleEmitter`. `showOnlyTo` returns false for a slot outside 0 to 63.

A slot passes to the next player who joins. If a script used `showOnlyTo`, reset it, for example with
`showToAll()`, when that player leaves.

### The transform gizmo

The selected object shows a gizmo for moving, rotating or scaling it.

- Switch modes with the Move, Rotate and Scale buttons in the Scene Status panel, or with the keys 1, 2
  and 3 (the default keybinds, listed under Settings below).
- The Local checkbox in Scene Status (on by default) picks the object's own axes instead of world axes. It is
  disabled in Scale mode, which always uses the object's own axes.
- Snapping is set in Settings, under Viewport: a Snap checkbox (off by default) and step sizes for
  translate (0.5), rotate (15 degrees) and scale (0.1).
- Dragging a handle sends updates while you drag, so other connected views see it move. Releasing the
  handle records one undo step.
- The gizmo is hidden, and takes no clicks, while the View is set to a scene camera instead of the Editor
  Camera. Its mode and option controls stay usable for when you switch back.

### Terrain mode

Select one object that has a Terrain component and check Sculpt in its Terrain section (or press T) to shape the
terrain with a brush. Ctrl+click picking and the transform gizmo are off while it is on. See
[Terrain](terrain.md) for the tools, materials and limits.

## Light brightness

The strength a light gives a surface facing it head-on is Diffuse times a falloff. A white light at strength 1
shows the surface's own color at full brightness, and with the default post processing anything higher starts to
clip bright surfaces. Lighting is computed in linear space, so strength is not brightness as seen: 0.5 looks about
three quarters as bright as 1, and 0.05 about a quarter. A surface at an angle gets less. Light color, other
lights, and Ambient and Specular (both added on top) count too.

- A directional light has no falloff: strength equals Diffuse everywhere, so values around 1 work.
- A point light's falloff is `(1 - (d/R)^4)^2 / (d^2 + 1)`, where `d` is the distance to the light and `R` is
  the Range. In words, it is divided by the distance squared plus one, then faded smoothly to nothing at the Range.
- A spot light has the same falloff inside its cone and only its Ambient outside it. Cone Angle is in degrees,
  from Direction to the edge of the cone.

`d` and `R` are in world units, 5 per meter, so 1 meter from a light the falloff is already down to about 1/26.
That is why a Diffuse that suits a sun is all but invisible on a point light: with a Range of 30, 0.8
at 2 meters gives 0.008.

Starting values, computed from the formula:

| Light | Surface distance | Range | Diffuse | Strength there |
|-------|------------------|-------|---------|----------------|
| Desk lamp | 0.5 m (2.5 units) | 15 | 6 | 0.83 |
| Torch on a wall | 1 m (5 units) | 30 | 25 | 0.96 |
| Room lamp | 2 m (10 units) | 30 | 60 | 0.58 |
| Street lamp | 3 m (15 units) | 40 | 100 | 0.43 |

For another distance, pick Diffuse as the strength you want divided by the falloff. Specular at about half of
Diffuse is a reasonable start. The Inspector's Diffuse and Specular sliders go to 150 on a point or spot light
with a Range and to 4 otherwise. The Ambient slider goes to 1 and is logarithmic, since small values show a lot.

Range is where the light ends: at that distance and beyond it adds nothing, Ambient included. It is not a
brightness control. Raising it widens the lit area but barely changes the light close by, because the fade
keeps 99% at a quarter of the Range, 88% at half, 47% at three quarters and 12% at nine tenths. A Range of 0
removes both the cutoff and the distance falloff, so surfaces get the full Diffuse however far away they are.

## Scene Status

The "Scene Status" panel along the top holds the play controls and some view choices. On a narrow window the
controls wrap onto more rows and the panel grows to fit. The panel has no tab bar, and neither does the scene
view; the small triangle in a panel's top-left corner brings the tab bar back and drags the panel out.

- The play, pause and stop icon buttons. Play also resumes a paused scene. Buttons that do not apply are
  grayed out.
- A readout of the scene name and its state: Stopped, Running or Paused. When the row is short of room the
  name is left out; hover the state to see it. The View combo is as wide as its longest fixed entry.
- The View combo chooses what the viewport looks through: Editor Camera, or any object in the scene that has
  a Camera component. A player's camera is labeled with its Player Controller slot. If the chosen object goes
  away, the view falls back to the Editor Camera.
- The Player combo, inside the ... menu at the end of the controls, chooses which player slot receives your
  keyboard and mouse input while you play. Picking another slot also points the View at that player's camera, if it
  has one.

A scene always starts Stopped after it is loaded. Scripts and physics run only while it is Running.

**Stop discards every runtime change.** Objects spawned by scripts, objects destroyed, and any edit you made
while playing are thrown away, and the scene returns to what you authored before pressing Play. If a script
[changed scenes](scene-scripts-and-events.md#changing-scenes) during play, Stop returns to the scene you pressed Play
in, and the undo history is cleared.

## Undo and redo

Ctrl+Z undoes and Ctrl+Shift+Z redoes. Holding the keys repeats the step. The Edit menu has the same two
items and names the action they would take, for example "Undo Rename Cube". Undo sends a normal edit to the
server, so every connected view stays in sync. If something else changed the target in the meantime, the
undo is refused and the log names the object that conflicted.

History is cleared when you open or create a project, switch scenes, or reconnect. Pressing Play starts a
separate history for the play session, and Stop returns you to your authored history.

## The Assets panel

The "Assets" panel shows models, textures, sounds, scripts, prefabs, scenes, physics materials, skeletons,
animation clips, ragdolls and blend spaces. It has a search box, a sort combo and type filter chips. A texture's tile
shows the image and a model's
shows its shape; a .glb or .gltf model over 64 MiB
(counting the files it names) or an .obj or .fbx model over 32 MiB keeps the model icon.

- The plus button, the right-click menu on empty space, and the Assets menu in the title bar create assets: New Scene,
  New Prefab, New Particle Effect, New Physics Material, New Script and New Terrain. The Assets menu also has Import
  Model, Import Texture and Import Audio (`.wav`, `.flac` or `.mp3`), which open a file dialog. A sound that an object's Audio Source component names plays
  while the scene runs. Import Audio refuses any other file. Import Model refuses a file whose contents plainly do
  not match its extension (for example a text file named `.glb`), with the reason in the dialog and a warning in the Console; a model that
  passes this check but still fails to parse is logged by name when the renderer first loads it. New Terrain is
  covered in [Terrain](terrain.md).
- Importing a `.glb` or `.gltf` with animations or a skin also adds its skeleton and animation clips, and one undo
  removes them all. The model appears once the file has been read. Importing it again updates them. Give the
  object an Animator with a clip to play it while the scene runs.
- An Animator takes a clip into its Clip slot, dropped from the Assets panel or picked with Choose..., and sets Play On
  Start, Loop and Speed (a negative speed plays backward). The section takes only clips of the object's model's
  skeleton. With several objects selected, their models must share that skeleton.
- While the scene is stopped, Play, Stop and Preview Time under those fields show the clip on the object in the
  viewport (with several selected, on the last one picked). It is only a preview: nothing is saved or undone, and it
  ends when you select something else or start the scene.
- If its bones match a skeleton the project already has, the editor asks whether to share it. Models that share a
  skeleton share its clips. Importing such a model again adds only the clips the skeleton lacks; it changes and
  removes none.
- Right-click a `.glb` or `.gltf` model without a skeleton and choose Import as rig to give it one, even if the file
  has no animations. Right-click a skeleton and choose Import clips... to add the clips of another file to it; the
  file must only move bones the skeleton has.
- An imported model is checked for holes and inside-out faces. A problem appears in Project Errors and the
  Console, for example "3 open edges: some faces may be missing". The model is still imported; fix it in your
  modeling tool and import it again with Replace. Planes, curtains, leaf cards, domes, terrain sheets and open
  tubes are not reported. A deep cup or a strongly bent tube may be, and a large face missing from a thin slab
  or a very long beam is not. Very large models (over 32 MiB or 200,000 triangles) are not checked.
- Imports and new scripts go into the project's folder. A new or template project has none yet, so Save As opens
  first; repeat the action once the project is saved.
- Importing a `.gltf`, `.glb` or `.obj` also brings the files it names (buffers, textures, `.mtl` libraries), in a
  folder named after the model. Keep them next to the model as it expects. The import is refused, and the dialog
  says why, if a file is missing or is named by an absolute path or one outside the model's folder.
- If the name is already used in the project, choose Replace, Keep both or Cancel. Replace keeps the asset and
  everything that uses it, but the old file cannot be brought back with undo. Replace is not offered when the model's folder
  holds another asset or a file the import would not write, for example after the model's files were renamed.
- Double-click a scene to make it the active scene. You can also drag a scene onto the viewport.
- Drag a model or texture onto a matching slot in the Inspector. Drag a prefab onto the Objects panel to
  instantiate it, or onto an object row to instantiate it as a child.
- Selecting an asset shows it in the Inspector. Models, textures, sounds, scripts and prefabs can be renamed
  there, which changes only the display name. The rename applies when you press Enter or click away, as one undo
  step, and Escape cancels it. A scene can be renamed too, which changes the scene's real name;
  a name another asset already uses is refused. Prefab contents are editable in place.
- The Inspector's Delete Asset button removes an asset after a confirmation. For a scene it also deletes the
  scene's objects and scene scripts; Edit > Undo restores the whole scene. You can't delete the active scene
  or a project's only scene, and scenes can only be deleted while the scene is stopped.
- Deleting a model also deletes its skeleton, animation clips, ragdoll and blend spaces, unless another model uses
  that skeleton. Deleting a skeleton deletes its clips, ragdoll and blend spaces. The confirmation says so, and one
  Edit > Undo restores them all.
- A selected model is shown live in the Inspector, on its own and without its textures. Drag with the left mouse
  button to orbit, scroll to zoom and double-click to reset the view.
- A selected skeleton shows its bone tree. A selected animation clip shows its length, sample rate and how many bones it
  has keys for, and plays on its model in the Inspector, with Play, Loop and a time slider, without changing anything in
  the project. Hovering either tile shows its size.
- An object whose model or texture is missing, for example after its asset was deleted, draws as a magenta and black
  checker. Undoing the delete or picking another asset brings the real one back.

## Ragdolls

A ragdoll describes which bones of a character become bodies, their shapes and masses, and the joints between them.
Nothing simulates one yet, and the viewport does not draw it.

- Right-click a skeleton in the Assets panel and choose Create ragdoll. It starts with a guess made from the bones.
  A skeleton has one ragdoll, so later the same menu says Edit ragdoll and selects it.
- In the Inspector, click a bone in the list to change its shape, mass and joint. A body with no body above it is
  free and has no joint settings. Joint limits are in degrees from the skeleton's rest pose, and a shape's rotation is
  relative to its bone.
- Add bone gives another bone a body, Remove deletes the selected one (the last one stays), and Reset to starter
  replaces every body with the guess. Each change is one Edit > Undo step.
- A body on a bone the skeleton no longer has is ignored and shown with a warning.

## Physics materials

A physics material is an asset holding friction (0 to 1000) and bounciness (0 to 1), so many surfaces can share one
setting. Create one with New Physics Material, select it and set its values in the Inspector.

- Drag it onto the Material slot of a collider. It then replaces that collider's Bounciness and its Rigid Body's
  friction. Clear removes it. After the material asset is deleted, the slot says it is missing and the collider's own
  values apply again.
- Drag it onto the Material slot of a terrain's paint material (see [Terrain](terrain.md)) to give that ground its
  own friction and bounciness.
- Changing the asset changes every surface that uses it, while the scene runs too.
- A script can read and assign a collider's material with `getMaterialUUID` and `setMaterial`, and take one as a
  `string` field marked `[PhysicsMaterialReference]`.

## The Console panel

Open it from Window, then Console. It shows the editor's log and the server's log in one list. Lines from
the server are prefixed with "[server] ". You can:

- toggle each level (trace, debug, info, warn, error, each with a count) and each category;
- search the text, with the Filters button next to the search box hiding or showing those toggles;
- Copy the filtered lines to the clipboard, Clear the list, and turn Auto-scroll on or off; these sit on the
  search line when the panel is wide enough.

Output from a script's `Log.info` and similar calls appears here under the script category. Compile errors
in your scripts appear here too.

## Settings

Open Window, then Settings. It has six sections.

- Appearance: the editor's colors.
- Viewport: camera speed, View Distance, Show Grid, the Stats readout (frame, server tick and network figures in
  the viewport corner), Preview effects (looping particle effects play while the scene is stopped) and the gizmo
  snap options. The grid shows only through the Editor Camera.
- Display: Graphics quality, then frame pacing and the rest. Graphics quality trades looks for speed and memory
  without changing the scene, for the editor as you change it and for the client from its next start. Preset sets all
  of it at once: Minimal turns shadows, fog, bloom, particles, specular highlights and temporal anti-aliasing off;
  Low and Medium cap them; High, the default, caps nothing. Once any value differs from a preset's, it reads Custom.
  Below it are the render resolution (a percentage of the window or a target height), MSAA and whether temporal
  anti-aliasing is allowed, shadows, specular highlights, fog, whether bloom is allowed, and particles. With the ray
  tracing rendering type, map size, cascades, shadow distance, filter samples, shadowed lights and small-object shadows
  do not change ray traced shadows (only the fog's); Cast by does. Then Models and
  textures: Level of detail draws distant models with fewer triangles (Allowed error says how far off they may look,
  from 0.5 to 8 pixels; Model detail caps how fine models are, though those of about 2000 triangles or fewer stay
  whole), Largest texture limits texture size, and Compress textures saves memory with a slight tint in places, from
  the next start of either app. Reset graphics quality restores High. A preset does not change anything below this
  block.

  Vertical sync and a frame rate limit (10 to 1000 fps, or Unlimited frame rate). Type a limit and press
  Enter or click away to apply it. The section shows the present mode in use; if the display cannot turn vsync off,
  it says so. Motion has the Interpolation delay: how far behind the server moving objects are drawn (0 to 250 ms,
  default 60; 0 shows updates as they arrive). Below that, Rendering has a Rendering type: Deferred (the default, which stays fast with many
  lights), Forward, or Ray tracing where the device can. It is a local setting the editor remembers. Post processing has temporal
  anti-aliasing (with the share of each new frame; less is smoother but trails more), the tone mapping operator,
  exposure in EV (manual, or added to the automatic one) and bloom (intensity and threshold). It applies to the Scene
  View and the Particle Preview; a scene's Post Processing components go over it in the Scene View. By default
  anti-aliasing is on and everything else is off or neutral, and Reset post processing restores that.
  Selection outlines, the brush ring and light icons are drawn before these effects, so exposure, tone mapping and
  bloom change their brightness too.
- Sound: Master, Music, Effects, Ambience and Voice volume sliders (0 to 1, full by default), heard as you drag. A sound
  plays at the master volume times its group's. Reset sound puts all five back to full. The client keeps its own
  volumes.
- Keybinds: every action with its current key, plus Rebind, Unbind and Reset buttons, and Reset all to
  defaults. Rebinding to a key another action already uses is refused and names that action.
- Scripts: Debug scripts compiles your scripts without optimization, for stepping through them in a debugger. It
  applies from the next time the editor starts, and the section shows the mode of the current session.

Settings belong to you and your machine. They are not saved in the project.

The default keybinds are:

| Action | Default |
|--------|---------|
| Toggle GUI | F10 |
| Save Project | Ctrl+S |
| Save Project As | Ctrl+Shift+S |
| Undo | Ctrl+Z |
| Redo | Ctrl+Shift+Z |
| Delete Selection | Delete |
| Duplicate Selection | Ctrl+D |
| Cut Selection | Ctrl+X |
| Copy Selection | Ctrl+C |
| Paste | Ctrl+V |
| Focus Selection | F |
| Gizmo: Translate | 1 |
| Gizmo: Rotate | 2 |
| Gizmo: Scale | 3 |
| Toggle Profiler | F3 |
| Terrain: Toggle Mode | T |
| Terrain: Add | Alt+1 |
| Terrain: Subtract | Alt+2 |
| Terrain: Smooth | Alt+3 |
| Terrain: Flatten | Alt+4 |
| Terrain: Paint | Alt+5 |
| Terrain: Grow Brush | PageUp |
| Terrain: Shrink Brush | PageDown |

Holding Ctrl+Z, Ctrl+Shift+Z or Ctrl+D repeats the action; holding Ctrl+D adds a copy on each repeat, and each
copy is its own undo step. Ctrl+A in the Objects panel is local to that panel and is not a rebindable action.
Focus Selection can be bound, but it has no behavior yet. Keybinds are ignored while a
text field wants keyboard input. While you play, the key of a Ctrl, Alt or Super keybind goes to the editor
only. A keybind without them, such as 1 or T, reaches the game as well, and so does Ctrl+A in the Objects panel.

## Saving and opening

- File, then Save (Ctrl+S) writes the project to disk. Save As... (Ctrl+Shift+S) picks a new location.
- File, then New and File, then Open replace the whole project. Dropping a project file or project folder on the
  window, on its own, opens it too.
- Drop models (`.glb`, `.gltf`, `.obj`, `.fbx`), textures (`.png`, `.jpg`, `.jpeg`, `.tga`, `.bmp`) and sounds
  (`.wav`, `.flac`, `.mp3`) on the window to import them together. `.ogg` is not supported. A dialog lists what will be imported and what will not, with the reason, and
  asks once about names already used. Files a dropped model brings along can be dropped with it. A project with
  no folder opens Save As first; drop the files again afterwards. Each imported asset is one undo step.
- If you have unsaved edits, New, Open and closing the window ask whether to Save, Don't Save or Cancel.

### Checking a hand-written project

```
ECS3DServer --check-project <project folder or project.ecs3d>
```

This prints one line for each problem, with its path in the JSON, for example
`assets.scenes[0].objects[3].components[1].radiuss: unknown key (did you mean 'radius'?)`. It starts no
server, opens no port and compiles no script.

| Exit code | Meaning |
|-----------|---------|
| 0 | No problems. `warning:` lines may still be printed, such as for a reference to nothing. |
| 1 | At least one problem. |
| 2 | The file could not be read or is not JSON. |

The check does not know the script classes, so a misspelled `className` or script field name passes. It does
not look for the model, texture or sound files on disk either.
