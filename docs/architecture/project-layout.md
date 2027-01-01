# Runtime directory and project layout

The root `AGENTS.md` summarizes this topic and links here. Read this file before changing the code it describes,
and update it in the same change when that behavior moves.

Asset paths (`assets/models/...`), managed assembly
paths (`net/Transport/...`, `scripts/...`), and `nethost.dll` are all resolved relative to it. The
server's `defaultAssets/` are copied into `bin/assets/` at configure time. A model, texture or sound path in a
project resolves against the project root first (`resolveAssetPath`), then against the executable's
directory, so built-in assets need no copy; a relative path that climbs out with `..` is refused, and so is an `addAsset` carrying an absolute or climbing path
(`isProjectRelativeAssetPath`), so no client is handed a path outside the project. The
project root is a client-side notion: each app takes it from its own `--project` (a project folder or its
`project.ecs3d`; a legacy `.json` file has none), and `GpuAssetCache` applies it. A remote editor or
client started without the folder has no root and falls back to the built-in assets. The editor's Save,
Open and asset import use that layout. Open and Save As update the root. A new root, or a reopened project,
schedules a reset of the loaded models, textures and render objects. `RenderSystem::variableUpdate` applies it
before the frame's submissions by handing each to the engine's deferred release, which destroys it only after
the last frame that could use it has finished. A new script goes to `<root>/scripts`. A project with no file
(the built-in default) or whose folder holds a `template.json` is a template (`ProjectOrigin.h`'s
`isTemplateProject`). The editor opens one as "Untitled (from" plus the template's name, and its first Save
acts as Save As into a new folder. Until then, and in any project with no folder (New, or a legacy `.json`),
an import or a new script (`assetWritesBlocked`) logs why, starts Save As and writes nothing, so neither the
template nor the editor's own folder is written into. The spawned server gets the
project by the `loadProject` blob, followed by the project root so it compiles that project's scripts
([scripting.md](scripting.md)).
Dialog and drop paths arrive as 8-bit Unicode text (`pathFromUtf8`), and logs use `pathToUtf8`. On Windows the
executables run with a UTF-8 code page ([build.md](build.md)), so a `--project` argument in any script survives argv.
A project file carries `formatVersion` (`projectFormatVersion`). A file without it stored collider offsets along
the world axes, so `ProjectSerializer` converts them as it loads, in scenes and prefab bodies
(`ColliderOffsetMigration`), and every collider keeps its authored world center, except along an axis with zero scale.
A file below version 2 holds light values for display-space lighting, and the renderer lights in linear space, so
`LightingMigration` rewrites light strengths, fog density, exposure and the bloom threshold the same way, to values
fitted so a scene looks as it did. A prefab's ranged lights take the largest sun ambient of any scene. Negative or
non-finite values are kept, except a negative exposure, which converts. The file changes on the next save. Values a
project's own scripts set are not converted, nor are a user's own exposure and bloom preferences.
A newer version is not refused. The wire snapshot and undo data are never converted.

`ECS3DServer --check-project` (`ProjectChecker` in `ECS3DData`, `ProjectCheckCommand` in the server) reports
what a load would ignore or refuse. The expected keys and types are what each serializer writes for a default
instance (`ProjectSchema.h`), and a key is required when its loader throws without it. A new serialized field
needs no checker change. A key a loader reads and no serializer writes goes in `legacyKeys`, and a new uuid
reference field in `assetReferences` (`ProjectReferenceChecker.cpp`).

## Importing models, textures and sounds

`AssetImport.h` copies a picked file into `<root>/assets/models`, `assets/textures` or `assets/audio` and returns the
relative path the record stores. The sound formats are `audioImportExtensions` (`.wav`, `.flac`, `.mp3`, any case);
`.ogg` is not accepted. A sound, like a texture, is a single file. `ModelFileReferences.h` finds what a model names: the buffer and image uris of a
`.gltf` or `.glb` (`data:` uris aside), and an `.obj`'s `mtllib` files with their texture maps. A `.fbx` brings
only itself.

- A model that names no file is `assets/models/<name><ext>`. One that does gets
  `assets/models/<name>/<name><ext>`, with each file at its relative path inside that folder.
- A reference that is absolute, has a drive or uri scheme, or leaves the model's folder refuses the import. So
  does a missing file.
- The copy is staged under `<root>/assets` and renamed into place, so a failure leaves the project as it was.
- A name is taken by a file or folder in the project, or by a record naming that path or one inside it in any case,
  with or without a file there, and is asked about: Replace writes it, Keep both adds `-1`, `-2`. Replace takes the
  record's spelling, so that record keeps its uuid and the editor reloads its assets instead of adding one. A model's
  folder is replaced only when the import writes every file in it and no record of another asset lies in it, so a
  model whose file names changed cannot replace its old import. A folder where a single file would go is refused.
- Dropped files are imported as one batch (`ImportBatch.h`): every file is planned first, the taken names are
  asked about once, and a failure does not stop the others. Two files taking one name keep both. A file a
  dropped model already brings along is not imported again, and is reported if that model fails. Confirming asks
  again about a taken name the dialog did not show. Each asset is its own undo step.

A terrain's files live in `<root>/terrain/<uuid>/`. A `--project` server reads them after the project loads, and the
editor's Save writes them before the project file. The format, the crash-safe save order and the load and save rules
are in [terrain.md](terrain.md#data-model-and-files).
The project file itself is never written in place. `replaceFile` (`FileReplacement.h`, also used for terrain files)
writes `<file>.tmp` beside it, checks the flush and close, then renames it onto the project file. A failed save
keeps the previous project and reports the failure. A read-only file is not replaced, and the new file keeps the
old one's permissions. A symbolic link stays, and its target is replaced. Files are not synced to disk, so a power
loss can still lose the latest save.
The server compiles `<root>/scripts/**/*.cs` together with the built-in scripts (see [scripting.md](scripting.md)).

Each component's fields, units and defaults are listed in
[the project file reference](../guides/project-file-reference.md). `ProjectFieldReferenceTest` keeps its field
names in step with the serializers.
