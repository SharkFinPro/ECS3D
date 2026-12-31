# Terrain

This guide covers terrain: solid ground you create and then dig, build up, smooth, level and paint in the
editor. It assumes the editor is running (see [Editor basics](editor-basics.md)).

To try it before making your own, start the editor with the built-in project: choose Explore the engine in the
launcher, or run `ECS3DEditor` with no `--project`. In the Assets panel, double-click the Terrain Showcase scene
(a landscape with a tunnel, an arch, an overhanging cliff and a floating island) or the Terrain Basin scene
(nine joined tiles with caves and a rock arch). Select a terrain object, then follow "Shape it" below. Those
terrains exist only in memory until you use Save As, which writes them into your project.

## What terrain is

A terrain is solid ground stored as a field of distances, not as a height grid. That is why you can dig tunnels,
leave overhangs and float an island. A terrain lives in an asset of its own, and an object with a Terrain
component shows and collides with it.

- The terrain is cut into voxels, the smallest detail it can hold. You pick the voxel size when you create it
  (0.5 m by default). Features thinner than about two voxels may not keep their shape, in the picture or in
  collision. Choose a smaller voxel for fine work and a larger one for a big, rough landscape.
- Moving or rotating the object moves and rotates the terrain. Scaling it does nothing, because terrain is
  measured in real meters.
- The editor's Create form uses meters. The engine itself works in world units, 5 per meter, and the brush Radius
  field and the object's Transform use world units.

## Create a terrain

Open the Assets panel and choose New Terrain (the plus button, the right-click menu or the Assets menu). In a
template project, or one that has no folder yet, this first opens Save As, so there is a folder to save into.
The Create Terrain window has these fields:

- Name: a free name with no path characters. A name another terrain uses is refused.
- Shape: Flat or Heightmap.
- Voxel size (m): the detail size, default 0.5. It must be between 0.0002 and 200 meters.
- Footprint (m), for Flat: the side of the square, default 128. It must be at least one voxel.
- Image, for Heightmap: Choose... picks a PNG, JPG, TGA or BMP file. A grayscale PNG is the safe choice.
- Height scale (m), for Heightmap: the height of a white pixel, default 32.

A heightmap's footprint is not typed. It is the image size in pixels times the voxel size, so a 1024 x 1024 image
at 0.5 m is 512 m on a side. Black pixels are the lowest ground and white pixels are Height scale high. Both 8-bit
and 16-bit images work; 16-bit gives smoother slopes. A color image is converted to gray. A heightmap terrain
always has solid ground a few voxels below its lowest pixel.

Under the fields the form shows how many chunks the terrain needs. A chunk is a block of 32 voxels per side, and a
terrain made in this form is limited to 4096 chunks (about 384 MB at most). Over that, Create names the problem
and suggests a larger voxel size or a smaller footprint. A heightmap image is refused if it is not a supported
image, is damaged, or has too many pixels for one terrain (about four million). Create works on the frame you
press it, so a big terrain pauses the editor for a moment.

Create adds the terrain asset and a root object with the same name and a Terrain component to the active scene.
Ctrl+Z removes the object first and the terrain asset second. The Create window only works while the editor can
edit the server.

## The Terrain component

Select the object and look at its Terrain section in the Inspector:

- Chunks counts the chunks the editor holds. While a terrain is still arriving from the server it reads
  "held / total". Surface says how much of the picture is ready, such as "ready" or "40% pending".
- Sculpt turns on the brush (below). Materials lists the paint materials (below).
- Collision turns physics off for the terrain when unchecked. Cast Shadows, and the Layer and Mask fields, work as
  on other colliders.
- Open Sides leaves the picture open on the sides you check (-X, +X, -Z, +Z). It is for tiles that share edge
  columns with a neighbor, as the Terrain Basin tiles do, and most terrains leave it alone.

A terrain takes no Rigid Body and no Hinge Joint. It is always static. Add Component does not offer Terrain, so if
you remove the component, make the terrain again with New Terrain.

## Shape it

Select exactly one object that has a Terrain component, then check Sculpt in its Terrain section or press T. Press
T again, or uncheck Sculpt, to leave. Sculpt turns itself off when you change the selection, press Play, lose the
server connection, or the server is read-only. While it is on, Ctrl+click picking and the transform gizmo do not
work, and looking through a scene camera hides the brush ring and blocks sculpting. You can sculpt only while the
scene is stopped.

While Sculpt is on, the Terrain section shows the brush controls, with one radio button per tool:

| Tool | Key | What it does |
|------|-----|--------------|
| Add | Alt+1 | Raises ground, using the selected material |
| Subtract | Alt+2 | Digs ground away |
| Smooth | Alt+3 | Evens out bumps and dents |
| Flatten | Alt+4 | Levels ground to the height where you pressed, using the selected material |
| Paint | Alt+5 | Recolors existing ground without changing its shape |

The tool keys only pick the tool. T enters and leaves the mode. PageUp makes the brush radius 25 percent bigger and
PageDown makes it 20 percent smaller. All of these are in Settings, then Keybinds, as the Terrain actions, where
you can rebind them. Keys are ignored while a text field is active.

Each tool remembers its own settings between sessions:

- Radius is the brush size in world units, default 10 (2 m). It ranges from 0.1 to 1000 but is also limited to 64
  voxels, and the Terrain section says so when the limit applies. Changing it applies from the next stroke.
- Strength, 0 to 1, is how much each pass changes the ground. It defaults to 0.5, and to 0.1 for Subtract.
- Falloff, 0 to 1, is how softly the brush fades toward its edge. It defaults to 0.5.
- Paint uses the whole radius at full weight, so it has no Strength or Falloff.

A ring follows the cursor over the terrain, in a color for each tool. Left-drag to sculpt. Right-drag flies the
camera as usual. During a stroke the brush follows the ground as it was when you pressed, so a drag draws along
the surface. Drag up past the horizon to raise a column. Holding still keeps building with Add and digging with
Subtract. Subtract always works on what is there now and finds ground anywhere under its ring.

## Paint and materials

The Materials header in the Terrain section lists the terrain's palette. A new terrain has one gray material
named Ground. Click a line to select it. The selected material is the one Add, Flatten and Paint use, and the
swatches under the tool buttons pick it too. Smooth and Subtract do not use it.

- Each material is a Color or a Texture. For Color, click the swatch to pick a color. For Texture, drag a texture
  from the Assets panel onto the Albedo slot. Either kind has a Specular slot that takes a specular map.
- Drag a physics material onto the Material slot to give that ground its own friction and bounciness. Without one, the
  ground has no friction of its own, so the other side's applies. Terrain has no bounciness setting either, so only the
  other side bounces. See [Editor Basics](editor-basics.md#physics-materials).
- Add material appends one (named "Material N") and selects it. A terrain holds at most 16 materials. Type in the
  name field to rename the selected one.
- Move up and Move down reorder the selected material. Painted ground keeps its look when the order changes.
- Remove deletes the selected material. If any ground is painted with it, a window asks what that ground becomes,
  and offers the previous material first. Remove there repaints and deletes it, and Cancel keeps it. The last
  material cannot be removed.

You can edit materials only while the scene is stopped and the editor can edit the server. Removing or moving a
material waits until the whole terrain has arrived and no stroke is still finishing, and the section says why when
it is disabled.

## Undo and redo

A stroke, from press to release, is one undo step. Adding, removing, moving and changing materials, and creating a
terrain, are undoable too. Ctrl+Z and Ctrl+Shift+Z work as everywhere else in the editor. If another editor changed
the same ground in the meantime, the undo is refused and the log says so. Very large steps use memory, so the
oldest steps are dropped first when the history grows large.

## Play on terrain

Press Play and the terrain is solid ground for physics. Spheres, capsules, boxes, convex mesh colliders and cylinders
collide with it. Keep a sphere or capsule radius under about three voxels, because a bigger one can lose
contact with the ground.

Scripts can read terrain but not change it. The raycasts, shape casts and overlaps on `World` hit a terrain that has
Collision checked, and the hit names the terrain's object. A capsule with a radius above about four voxels is the
exception: it notices the ground only once its center line is within about four voxels of it, so it can reach into
the terrain before a cast or overlap reports it. See [Your first script](your-first-script.md).

Editing is closed during play, and Stop returns the terrain to what it was when you pressed Play. Play waits while a
terrain is still arriving from the server, and the Console says how many chunks have come.

## Multiplayer

The server owns the terrain. Only the connection the server authorized as the editor can sculpt, change materials
or create a terrain. A client sees each stroke within a fraction of a second, and cannot edit. A client that joins
later receives every terrain from the server, starting near its player, so it needs no terrain files of its own.
See [Multiplayer](multiplayer.md) for hosting.

## Saving

File, then Save writes each terrain into your project folder, under `terrain/<id>/`, and then the project file.
A template cannot be written, so use Save As first. Save is refused while a terrain is still arriving, and the
Console names it. A terrain you created but did not save is lost when you close the editor without saving, like any
other unsaved change.

## Limits

- A flat terrain made in the editor can be up to 2048 x 2048 columns, which is 1024 m at the default voxel size.
  The 4096-chunk limit also bounds a heightmap, so a tall one needs a larger voxel size or a smaller image.
- A brush radius is at most 64 voxels.
- The voxel size is fixed when you create the terrain, so choose it before you sculpt.
- Terrain also appears in the ray traced view when the rendering type in Settings is Ray tracing.
- A terrain streams to a joining client at up to about 12 MB per second, so a very large terrain takes a while to
  arrive.
