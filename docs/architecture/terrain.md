# Terrain

The root `AGENTS.md` links here. Read this note before changing terrain data, its files, its messages, terrain
collision, the rendering bridge or the editing mode, and update it in the same change when that behavior moves.
Other notes link into it instead of restating terrain design.

## Overview

A terrain is a **sparse, chunked signed distance field (SDF)** sampled on a regular lattice. Each sample holds a
signed distance to the surface and a material index. Negative is inside the ground, positive is air. The surface is
the zero crossing, so a terrain can hold overhangs, caves and tunnels that a heightmap cannot.

| Fact | Value (constant in `data/terrain/`) |
|------|-------------------------------------|
| Chunk | 32 x 32 x 32 samples (`chunkSize`, `samplesPerChunk` = 32768) |
| Distance | `int16`, voxels times `distanceScale` (8191), clamped to +-`bandVoxels` (4) |
| Air sample | `airDistance` = 4 x 8191 = 32764 |
| Material | `uint8` palette index; `reservedMaterial` (255) is never stored |
| Voxel size | per terrain, default 2.5 world units, valid `minVoxelSize` 0.001 to `maxVoxelSize` 1000 |
| Chunk coordinate | `int32`, at most `maxChunkCoord` (2^24) in magnitude on each axis |

World units are 5 per meter (`worldUnitsPerMeter`), so the default voxel is half a meter. **Terrain space is
metric:** a terrain object's position and rotation place it, and its scale is ignored by collision, rendering,
raycasts and stream focus alike.

Distances saturate at the band, so the field beyond four voxels from the surface carries no gradient. Everything that
reads the field (collision, brushes, redistance) is written around that limit.

A chunk is one of three kinds ([TerrainChunk.h](../../source/libs/data/terrain/TerrainChunk.h)):

- **Air:** every sample is `airDistance`. A volume never stores one. Setting a null or air chunk erases the entry, so
  an absent coordinate reads as air.
- **Uniform:** one distance and one material for all samples, held as a single value (solid rock below the surface is
  uniform).
- **Dense:** the full distance and material arrays (96 KiB).

Chunks are **immutable and shared** (`std::shared_ptr<const TerrainChunk>`). An edit builds replacement chunks and
swaps pointers into the volume (copy on write). That gives cheap undo (a stroke keeps the before and after pointers),
cheap play snapshots (a map of pointers) and lock-free reads for worker threads. Each chunk lazily caches its 64-bit
`hash()` (never 0, the identity replication compares) and a bitmask of its bricks (8 x 8 x 8 samples each) that
hold anything but air, which `TerrainVolume::isAirWithin` answers from without reading samples.

[TerrainVolume](../../source/libs/data/terrain/TerrainVolume.h) maps `ChunkCoord` to chunk and is not thread safe.
Its `revision()` changes with every edit and is unique across all volumes, so a reader holding a revision knows its
snapshot is stale even after the volume object is replaced.

## Data model and files

**Where things live.** `ECS3DData` holds the data (`data/terrain/`, no Vulkan, no ImGui), `ECS3DSim` the contact
generator and scene queries, `ECS3DRender` the bridge to the engine's volume surface, and `ECS3DEditorLib` plus
`ECS3DEditor` the editing mode. The server owns the authoritative volumes. A client or editor holds a replicated
view in its own store.

**The asset.** A terrain is an `AssetType::Terrain` record whose path is always `terrainAssetPath(uuid)`
(`terrain/<uuid>`). `registerAsset` refuses any other path, since the path names a folder under the project root.
The record never carries data.

**[TerrainStore](../../source/libs/data/terrain/TerrainStore.h)** holds each terrain's volume and
`TerrainDescription`: voxel size, material palette (`TerrainMaterial`: name, albedo texture uuid, specular texture
uuid, a linear RGB `color` drawn when the albedo is nil and a physics material uuid,
[physics.md](physics.md#physics-materials)) and the `chunkCount` a snapshot announced. The palette
holds at most `maxPaletteSize` (16, the renderer's limit) entries, names at most `maxMaterialNameLength` (256) bytes.

- `reconcile(registry)` drops terrains whose record is gone and creates an empty default terrain for each new record.
  A terrain that stays keeps its volume (the same pointer).
- `applyDescription` keeps the volume while the voxel size is unchanged. A new voxel size means different data, so the
  volume is replaced by an empty one.
- The store also owns the per-chunk **revisions** and the server's revision counter (see Replication), the
  upload expectations, and `holdsWholeTerrain`, which latches once the current volume has held the description's
  `chunkCount` chunks. A sculpt that erases chunks afterward does not reopen it. A replaced volume does.

**The component.** `Terrain` (`data/objects/components/collisions/`) is a `Collider` that names a terrain by uuid. It
serializes the uuid, `collisionEnabled`, `castShadows`, `openSides` (a render-only mask of `TerrainSide` bits, see
Rendering) and the shared collider settings. It never serializes or packs the volume: each app keeps a
`TerrainBinder` that points every scene's Terrain components at their store volumes once per tick. The binder caches
the components it found and rescans only when the scene set or `ObjectManager::structureRevision` changes. Any new
path that changes an object list or a collider slot must go through `ObjectManager` or
`Object::add/removeComponent`, or the binder keeps a stale cache. An edit to a volume calls `invalidateBounds`,
because the occupied bounds move without a transform changing. The collider's support is the box around the occupied
chunks. A terrain is never a trigger, adds nothing to a body's inertia, and `getShape` reports it as shape 5 with no
accessors in the script bindings.

**Files.** A terrain is saved under `<root>/terrain/<uuid>/`
([TerrainFiles.h](../../source/libs/data/terrain/TerrainFiles.h),
[TerrainFormat.h](../../source/libs/data/terrain/TerrainFormat.h)):

- `terrain.json`, the index: format version (`terrainFormatVersion` 1), voxel size, the palette and, per region, a
  tag,
  the file's byte size, a hash of its bytes and the hash of every chunk. The index is at most `maxIndexBytes` (8 MiB)
  and names at most `maxRegions` (65536) regions. The description's `chunkCount` is not stored.
- One `r.<x>.<y>.<z>.<tag>.bin` per region, a block of `regionSize`^3 (8^3) chunks. The tag hashes the region's chunk
  set and the codec version (`codecVersion` 1), so a file name always names its exact content.
- Chunks use `encodeChunk` (uniform or dense with literal and repeat runs of at most `maxLiteralRunSamples` = 128).
  The decoder accepts any valid stream, so a chunk's identity is `hash()`, not its bytes.

**Crash-safe save order** (`saveTerrain`): delete leftover temporary files, write each missing region file (or one
whose size or byte hash disagrees with the index) to `<name>.tmp` then rename it, write `terrain.json` the same way
(the only rename over an existing file), and only then delete region files the new index does not reference. A crash
or failed write at any step leaves the old index with every file it names. That holds for one writer per terrain
folder. Files are not flushed, so a power loss can still lose the latest save. Load follows the index and checks each
region file's hash and every decoded chunk's hash.

**Who saves and loads.** A `--project` server reads each terrain's files after the project loads
(`loadProjectTerrains`). A missing folder is an unsaved terrain and stays empty, and an unreadable one is logged and
also stays empty. The editor's Save and Save As write every terrain it holds (`saveProjectTerrains`, from
`TerrainSaving.h`) before the project file:

- A failed terrain write leaves the project file as it was and the save unmarked.
- A volume holding no chunks is never saved over files that hold some, so Save cannot delete saved data.
- Save is refused while a terrain holds fewer chunks than its snapshot named, and until the server has answered the
  editor's own project load.
- A terrain write can succeed and the project-file write then fail, which leaves the rewritten terrain files in place.
- A legacy `.json` project saves without terrain and logs a warning. A template saves only through Save As.

The server's built-in default project generates its terrains in memory and never writes them (see
[apps.md](apps.md)).

## Operations

All operations are pure functions from a volume to `ChunkEdits` (replacement chunks, null for air). `commit` applies
them. The server and an editor's local prediction run the same code, so their results match.

- **Sample editing** ([TerrainOps.h](../../source/libs/data/terrain/TerrainOps.h)): `editSamples` and `editRows`
  rebuild
  the chunks a box touches and return only chunks whose content changed. They refuse a box over `maxEditChunks`
  (16384). Optional hints skip untouched chunks or write a whole uniform chunk without visiting samples. With
  `parallel` set, chunks are edited on `terrain::parallelFor`'s worker pool and the result is identical.
- **Generators** (`TerrainGenerators.h`): `fillFlat` and `fillFromHeightmap` write sample columns from the chunk
  boundary below the surface up past the band, so chunks below the surface collapse to uniform solid. A heightmap
  pixel `(u, v)` sits at column `x = u`, `z = v`; its height is `pixel / 65535 * heightScale` and the distance is the
  first-order estimate `(y - h) / sqrt(1 + |grad h|^2)`.
- **Brushes** (`BrushOp`: add, subtract, smooth, flatten, paint): a center, radius and falloff in terrain-local
  units, a
  strength in [0, 1] and a material. Flatten also carries a plane. `dirtyBox` names every sample `applyBrush` can
  change, including a border of `brushBorderVoxels` (2), because a trilinear cell reaches up to sqrt(3) voxels from
  the
  surface. A radius over `maxBrushRadiusVoxels` (64) voxels is invalid. `writesMaterial` is true for add, flatten and
  paint. Subtract and smooth ignore the material.
- **Redistance** (`redistance`): restores a distance-like slope in a box while holding every sample next to the
  surface
  fixed, so the zero crossing never moves. It runs Jacobi passes (each sample from the previous pass only) until
  nothing changes, so the result does not depend on thread count. A box whose grid with a one-sample margin exceeds
  `maxRedistanceSamples` (160^3) is refused, so callers split large regions. A brush edits the field and a stroke ends
  with a redistance over the pieces it touched.
- **Sampling** (`Sampler`): trilinear distance and analytic gradient (voxels per local unit). It keeps the last chunks
  and cells, so the distance and gradient at one position cost one fetch. `metricDistance` is distance over gradient
  length, floored (`minGradientLength` 0.05) and clamped to the band. A `Sampler` is a stack local: build a new one
  after an edit.
- **Raycast** (`terrain::raycast`): sphere-traces in terrain-local space with absent chunks skipped. A ray starting
  inside ground hits at distance 0, and a non-finite input or zero direction finds nothing.
- **Palette** (`TerrainPalette.h`, `TerrainMaterialRemap.h`): pure palette edits and `materialsInUse` (every index a
  solid sample carries). Removing a material is refused while it or any later one is painted, since later entries
  shift
  down. A `MaterialRemap` is a 256-byte table giving each old index its new one. It never moves the reserved index or
  maps anything onto it. `remapForRemoval` and `remapForMove` build the tables that keep painted ground looking the
  same, `invertRemap` builds the undo, and `remapMaterials` remaps every sample of every held chunk (air included,
  distances untouched). A `MaterialRestore` lists runs of samples to set back to a `restored` index after the table
  applies, only where they still carry `from`. `paletteHash` is a 64-bit Fowler-Noll-Vo 1a (FNV-1a) hash over every
  field of every entry.

## Replication

Terrain structure and chunk data travel apart. Descriptions ride the project snapshot. Chunks never do.
[replication.md](replication.md) holds the shared snapshot, delta and command rules.

### Snapshot and chunk messages

A snapshot ends with the description (uuid, voxel size, chunk count, palette) of every terrain in the sender's store.
The server reconciles its store with its asset registry before every snapshot it sends. Unpacking reconciles the
view's store and applies each description in place, so a terrain keeps its volume unless its voxel size changed. A
description naming a uuid with no Terrain record is ignored.

Chunk data travels in `terrainChunks` ([TerrainReplication.h](../../source/libs/data/terrain/TerrainReplication.h)):
the terrain uuid, then per chunk its coordinate, a revision, `hash()` and the `encodeChunk` bytes.

- An entry with no bytes is **hash-only**: it asserts the receiver already holds that chunk.
- `unpackTerrainChunks` refuses a payload that is truncated, repeats a coordinate, carries revision 0, carries a hash
  differing from the decoded chunk's, or has trailing bytes. A message holds at most `maxTerrainChunksEntries` (1024)
  entries.
- The **server owns the revision counter** (`TerrainStore::nextRevision`, `stampAllChunks`). A view records the number
  it is sent (`TerrainStore::setChunk`). `applyTerrainChunks` applies an entry only when its revision is higher than
  the held one, so late or duplicate copies are stale. A hash-only entry applies only when the held chunk (the air
  chunk for an absent coordinate) has that hash, and is otherwise reported missing.
- Revisions describe the volume, so replacing the volume clears them while the counter keeps rising.
- **Every server-side change to a volume goes through `TerrainStore::setChunk`** (or is followed by `stampAllChunks`),
  so revisions describe it.

A client or editor passes each message to `TerrainViewSync::apply`. A malformed one is refused with a warning and
leaves the store untouched. An applied one invalidates the bounds of the Terrain components bound to that terrain.
The view logs `Terrain <uuid> complete: N chunk(s)` when it holds the snapshot's chunk count. After each snapshot
unpack, `observeSnapshot` resets every volume when the project load id differs from the previous snapshot's.

### Join streaming

The server streams every terrain to each joining connection after its join snapshot (`TerrainStreamer`, one
`TerrainStreamPlan` per connection and terrain). The plan queues every chunk nearest a focus first (squared distance
from the chunk center, ties by coordinate). The focus is the joiner's player position (its `PlayerController` slot),
brought into the terrain owner's local frame by `streamFocus`, or the world origin without a player.

- `ServerApp` pumps at most once per fixed step of wall time (`PhysicsSystem::referenceStep`, 20 ms), even while the
  scene is stopped or paused. Each pump sends at most `defaultStreamBudgetBytes` (256 KiB) per connection, about
  12.5 MiB/s. The first chunk always goes, so a stream cannot stall.
- A connection's terrains are served a batch at a time, always from the one whose next chunk is nearest its focus
  in world units (ties by uuid), so they fill outward together.
- A peer that reads slower eventually reaches the transport's 64 MiB send-queue cap and is dropped.
- `requeue` sends a coordinate again after an edit. A chunk is read from the live volume when its batch is taken.
- The server stamps every loaded chunk with a revision after loading files. A project load empties the volumes and
  restarts every stream. A snapshot that reconciles a terrain in, out or to a replaced volume restarts its streams
  from
  the terrain's origin (`captureVolumes`, `replacedVolumes`).
- The server logs `Streamed N terrain chunk(s) to connection C` when a stream runs out.

### Loading a view

The client covers the scene with a loading screen from its join, from each new project load id, and from a snapshot
whose current scene differs from the one it held, until the ground around its camera shows
([SceneLoading.h](../../source/libs/render/SceneLoading.h)). Other snapshots do not cover it. The scene is
still submitted underneath, or nothing would build, though only every 8th frame while model reads are pending
([library-reference.md](library-reference.md)). Covering sends one unfocused, empty
`inputState`, so the server holds no key or button for the view, and no more input until the screen lifts. A view
is ready when the snapshot is applied and, for each terrain an object draws:

- **The near chunks have arrived.** A near chunk is one within `loadingRadius` of the camera. The terrain holds its
  description's chunk count, or a chunk has arrived whose center is farther from the stream's focus than any near
  chunk's can be. The stream sends a terrain's chunks nearest first, so the near ones came before it. The focus is
  the player's position at the join snapshot, taken into each terrain's frame once, and the terrain's origin after a
  project load. A scene change leaves the streams, and so the focus, as they were. The server restarts the stream of a
  volume an editor replaced after the join from the terrain's origin, which the view does not follow, so that screen
  may lift early. A description with chunks and none received is never ready.
- **The surface shows them.** The drawn surface's bounds hold the near chunks, and `pendingFraction(point, radius)`
  there is 0. A terrain with no chunk near the camera waits for no surface.

While the scene runs, a view with a player slot but no player camera also stays covered for
`playerCameraGraceSeconds` after the snapshot, so a script can spawn the player.

Models and textures load over several frames
([library-reference.md](library-reference.md#ecs3drender)), so a view is also not ready while the last frame left one
out, the bar follows the smaller of the terrain's share and the models', and the screen counts the models.

The answer has to hold on two frames in a row. The screen lifts anyway, with a warning, `loadingTimeLimitSeconds`
after covering without a snapshot, or that long after applying it or after the last asset load finished.

The order proof can be wrong, which shows the view early: an edit of a far chunk is echoed ahead of the stream,
and a client that joins while an editor still uploads the project receives chunks in the upload's order. Chunks a
script digs away or changes during the stream can also end the wait early, or hold it to the limit. A far terrain
holds the screen until the stream reaches its distance, since a description carries no bounds.

### Editor upload

An editor's File > Open (not `--project`, whose server reads the files itself) carries terrain by upload.
`EditorApp::onLoadProject` loads the terrain files into its own store, packs `loadProject` with their real chunk
counts, then sends the chunks as `terrainChunks` messages (`TerrainUpload`, paced like a stream, a mutation message
only the authorized editor may send).

- The server's `handleLoadProject` resets its volumes and records each description's chunk count as an expectation
  (`TerrainStore::expectChunks`). The snapshot packs the expected count for a terrain awaiting upload.
- `applyTerrainUpload` sets each chunk with the server's own revision (the entry's is ignored), requeues it on every
  stream including the uploader's, and clears the expectation when the terrain holds the expected count.
- **Play is refused** while any expectation is pending (`pendingUploadReason`). The editor also refuses Play while a
  terrain has not held its description's chunk count (`incompleteTerrainReason`) or while its own load's snapshot has
  not come back (`ProjectLoadTracker::awaitingOwnLoad`). A load the server refuses never returns that snapshot.
- Each pending terrain has one owning connection (`TerrainUploadOwners`). The owner's disconnect drops the
  expectations
  of its own terrains only. Those terrains stay incomplete until a project is opened again.
- The editor pumps the upload at most once per 20 ms. A dropped connection stops it.

A terrain created while a project is open is an `addAsset` with `assetType` `"terrain"`, the canonical path and a
`body` holding the description as JSON (`addTerrainAssetJson`,
[TerrainAddition.h](../../source/libs/data/terrain/TerrainAddition.h)):
`voxelSize`, `chunkCount` and a `palette` of `name`, `albedoTexture`, `specularTexture`, `color` and, only when set,
`physicsMaterial` (`terrain.json` writes it the same way, so a file without it loads). The wire has no
terrain field, so the existing `body` string carries it, and the registry record never holds a body.

- `applyAddAssetWithTerrain` (shared by the server and the creating editor) parses the body once and refuses, changing
  neither registry nor store, when it is unusable (voxel size outside the valid range, an invalid description, more
  than `maxAddedTerrainChunks` = 2^20 chunks), when the store already holds the uuid, or when the registry holds the
  uuid as another asset type.
- Otherwise it registers the record and creates the empty volume. Only the server sets the upload expectation. The
  editor's own Play gate waits for the fill.
- `ServerApp::onTerrainCreated` restarts the terrain's join streams. The creator owns the upload only when the
  description's `chunkCount` is above 0.
- A terrain `addAsset` with no body only registers the record, and reconcile gives it a default empty terrain.

### Palette edits

A palette edit is the same `addAsset` over a uuid the registry holds as a Terrain record and the store holds. It
replaces only the palette and keeps the record, voxel size, chunk count and volume. The body names `fromPaletteHash`,
the hash of the palette the edit started from. The server refuses a replacement whose hash is missing or differs from
the held palette (creating needs none). It sets no expectation, and it re-snapshots after every addAsset, accepted or
not, so a refused sender receives the server's palette.

For every palette edit the server decides (a replacement, or a `remapMaterials` edit) it sends the sender alone a
`terrainPaletteAnswer` (terrain, from hash, result hash, accepted) after the snapshot the edit caused. The transport
keeps one send queue per connection, so the sender has applied that snapshot when the answer arrives.

Because the editor applies a palette change locally before sending it, a snapshot already in flight can carry the
old palette. `TerrainPalettePending` (`libs/editor`) keeps a queue of unanswered edits per terrain. While a current
edit is queued, `EditorApp::handleSnapshot` puts the local palette back after the unpack. An answer is matched to the
oldest entry by its from and result hashes. An accepted answer pops it. A refused one makes the latest snapshot's
palette the local one, drops the edits queued behind it and raises a note beside the material list. An entry
unanswered after `maxSnapshotsUnanswered` (64) snapshots is dropped with a log line. A project load or reconnect
forgets the queues.

### Edit commands and echo

Edits flow to the server as `terrainEdit` messages that only a connection authorized as `Role::editor` may send
([TerrainEdit.h](../../source/libs/data/terrain/TerrainEdit.h)). Each carries the terrain uuid, a stroke id and one
operation:

| Kind | Carries | Notes |
|------|---------|-------|
| `brush` | a `BrushOp` and the `paletteHash` it was made from | a stale hash refuses add, flatten and paint |
| `redistance` | a sample box | the editor sends one per stroke piece |
| `setChunks` | whole chunks (null is air) | undo and redo payloads, split at 1024 entries or 32 MiB |
| `remapMaterials` | table, from-palette hash, new palette, optional restore | one atomic message, restore bounded |

`unpackTerrainEdit` bounds only what the wire can say (valid brush, non-empty box, distinct valid coordinates whose
chunks decode to the stated hash, a valid remap, bounded restore). Limits that depend on the volume belong to
`applyTerrainEdit` ([TerrainEditApply.h](../../source/libs/data/terrain/TerrainEditApply.h)). It applies through
`TerrainStore::setChunk` with one fresh revision per changed chunk, consumes no revision for an edit that changes
nothing, and changes nothing when it refuses (unknown terrain, invalid operation, too large, revisions exhausted,
`paletteChanged`). `unpackTerrainEdit` refuses the identity remap with no restore, since it can change nothing. A
palette-replacing `addAsset` is accepted only from an editor connection. A remap replaces the palette in the same
step it remaps the chunks, so two editors racing on one
palette cannot both apply. The editor predicts a remap with `edits::predictTerrainRemap` and holds nothing back from
the echo: the echo
carries the same result, so its hash-only entries confirm the prediction.

`ServerApp::handleTerrainEdit` runs between ticks, as the message arrives. A malformed edit is reported as `Refused a malformed
terrain edit (N bytes).` and a refused one with its reason, both through the limited log of
[bad client messages](apps.md#bad-client-messages); a good one logs nothing since a stroke sends many. Refusals repair the sender's prediction:

- **A brush refused for a stale palette hash** gives every chunk inside its dirty box one fresh revision
  (`restampRefusedBrush`) and sends nothing. A refusal consumes no revision, so the answer to the stroke's release
  request would otherwise carry the revision the sender already holds and be dropped as stale. The server reports this
  refusal once per stroke (`m_lastPaletteRefusalStroke`). Every other refusal is reported each time and restamps
  nothing; how much reaches the log is in [apps.md](apps.md#bad-client-messages).
- **A refused remap** (`terrainEditRefusalNeedsResync`) restamps the chunks it would have changed
  (`restampRefusedRemap`), sends those in full to the sender and re-snapshots (`resyncTerrainView`), subject to the
  refused-edit limit in [apps.md](apps.md#bad-client-messages).
- An accepted remap flushes the echo at once and re-snapshots, so the chunks reach a view just before the palette.
  `handleAddAsset` also flushes first.

**Echo.** `TerrainEditEcho` records the chunks each edit changed with the sender's connection id. The run loop flushes
once `terrainEchoInterval` (50 ms) has passed and something is recorded (`terrainEchoDue`), to joined connections in
id order. Each chunk is sent once with its latest state: hash-only to a connection that was the only sender of it
since
the last flush (its prediction already holds the content), full to every other connection. An edit sends no snapshot
and requeues nothing on the streams. A view whose hash-only entry mismatches what it holds answers with a request
(`makeChunkRequest`, all entries hash-only, `isChunkRequest`), which the server answers in full to the requester only
(`requestFull`). A disconnect forgets the connection (`forget`), a project load clears everything (`clear`), and a
terrain the reconcile adds, drops or replaces drops its own records (`forgetTerrain`).

**Prediction and hold.** An editor predicts every edit locally. The server echoes while the view is ahead of it, so a
view that is predicting a stroke passes the stroke's touched chunks as a hold to `TerrainViewSync::apply`: held
entries, full or hash-only, are skipped and counted, and nothing is requested for them.
`TerrainBrushSession` ends a stroke by sending the redistance, then one request for every touched chunk and every
chunk
its local redistance changed. The hold covers those chunks until a full entry for each arrives (`confirmChunks`),
since
a hash-only echo flushed before the redistance would otherwise read as a mismatch. A wait also ends on a lost
connection, a new project load, a volume that is no longer the one the stroke finished on (`dropAwaitingIfReplaced`),
or `awaitTimeout` (5 s, `expireAwaiting` each frame). Any full entry ends the wait for its chunk, so another editor's
echo can end it early. That is transient, since the view then applies what the server sent.

```mermaid
sequenceDiagram
  participant E as Editor
  participant S as Server
  participant V as Other views
  E->>E: predict brush on own store
  E->>S: terrainEdit brush
  S->>S: applyTerrainEdit, fresh revisions
  S-->>E: echo (hash-only, confirms prediction)
  S-->>V: echo (full chunks)
  E->>S: terrainEdit redistance, then chunk request
  S-->>E: final chunks in full
```

### Play and stop

On Start of a stopped scene the server captures each terrain's chunk map (`TerrainPlaySnapshot`, chunk pointers only,
no chunk data is copied). Stop restores it, and so does a scene switch away from a running or paused scene. Each
coordinate whose chunk pointer differs (changed, added or erased) is set back through `TerrainStore::setChunk` with a
fresh revision and requeued on every connection's stream. The server logs `Restored N terrain chunk(s) after Stop`. A
coordinate the exhausted revision counter refuses is logged as not restored. A terrain created since Start is left
alone, as is one whose voxel size changed. A project load drops the snapshot. Terrain edits made while playing are
runtime changes like any other and are discarded by Stop.

## Physics

The Terrain collider is a **static** broad-phase edge (see [physics.md](physics.md) for the engine around it). Only
dynamic bodies meet it. With collision disabled or no bound volume it stays out of every pair and event. Collision
ignores a `RigidBody` on a terrain object. `PhysicsSystem` gives it no gravity or motion and drops any force queued
on it, and `simulatedBodyOf` resolves to no body for
a terrain's own collider or any collider whose body sits on a terrain object. The inspector does not offer Rigid Body
or Hinge Joint on a terrain object, but a scene that already has one still loads.

**Pipeline.** Only the dynamic side of a pair asks. The sweep calls `probeTerrain`, which answers `intersectsTerrain`
(sets that side's `lowerSees` or `higherSees` flag, no witness; events name the terrain object's uuid) and
`findTerrainContacts` (whose contacts are kept on the `SweepHit` for the solve). A trigger pair asks only
`intersectsTerrain`. A terrain never reaches `intersects`, `approaches` or `findContact`. `solveIsland` pushes one
`ContactPair` per contact (the body against the terrain, no other body) with `manifold` the contact's index. The
solver caches impulses under `PairKey` with that index as `subIndex`, so each wall of a gully keeps its own warm
start.
Contacts measured in one place are ordered by depth, and those a fast body adds from further along follow them, so
a wall's ordinal can change between ticks. The lookup then takes the best facing sub-index. `liftOutOfStatic`
re-measures with `findTerrainContacts` and keeps the contact whose normal is closest to the pair's own, dropping the
pair when none is within 15 degrees.

**Threads.** Chunks are immutable and the `Sampler` is a stack local, so the narrow phase and the island solve read
safely. The generator reads collider and transform caches that rebuild lazily, so the serial broad-phase
`getBoundingBox()` warms them first, and while a terrain is among the edges the same loop calls
`collisions::warmContactCaches` on each body whose bounds overlap a terrain's. Terrain pairs run in their own
parallel loop. There is no
profile scope for terrain, since its work runs inside the narrow-phase and island regions where scopes are not
allowed.

**Contact generator** ([TerrainContact.h](../../source/libs/sim/collisions/TerrainContact.h)). `findTerrainContacts`
samples in terrain-local space with one `Sampler` per call and returns early when every chunk the shape's swept
bounds touch is absent or air.

- **Sphere and capsule** are queried at the center or core points at most a voxel apart. Each surface estimate comes
  from distance and gradient, refined once at the estimate. The shape's distance from the ground is the larger of the
  tangent-plane distance (exact on a concave wall) and the field distance minus the radius (exact on a ridge or dome).
  A sphere also probes from beside its center, because one sample blends the two walls of a gully into one normal. A
  probe on the same wall (within 15 degrees) as one already kept is dropped. When the center's gradient is shorter
  than
  `reliableGradientLength` (0.9 per voxel) and the probes found two facing walls, the blended center candidate is
  dropped in favor of those walls. A sphere reports its deepest point and a capsule up to two spread apart.
  Candidates within `contactMargin` (0.1),
  widened by the part of the sweep that closes on the ground, are clustered by normal (15 degrees, at most
  `maxTerrainManifolds` = 4), deepest first. Each cluster becomes one contact with points on the surface.
- **Box and convex hull** take the polytope path (`TerrainPolytopeContact.cpp`). Query points have radius zero: every
  vertex, then points along each edge and over each face no more than a voxel apart. They are built per call, not
  cached on the collider, since a lazy cache would be written by several threads. The total is capped at
  `maxTerrainQueryPoints` (512) with vertices always kept, and edges and faces nearest the ground take the finest
  spacing. A point whose raw distance is beyond the margin and the sweep (`furthestReach`) is skipped. A cluster is
  reduced to at most four points, so a box lying flat reports its bottom corners as one contact.
- **Cylinder** (`TerrainCylinderContact.cpp`) uses points on its true surface so one lying on its side rolls without
  bumping from facet to facet: the lowest line along the side (at most 128 points, ending on both rims), the flush
  cap's center and rings when the cap is within `contactMargin` and tilted under 30 degrees, and at least seven more
  side lines (up to 64 lines in total) that see a wall, ledge or valley beside it. Spacing is coarsened to stay within
  the 512-point cap, never by dropping lines.

Depths and `advance` follow `findRoundApproach`: `overlap()` is the deepest point's depth, negative while apart, and
`depth()` is never zero.

**Fast bodies.** Beyond the band the field is flat, so a body whose sweep is longer than a voxel could start in
saturated air and end inside the ground with no contact. `reachAlongSweep` sphere-traces first (a sphere or capsule
traces each core point, a box, hull or cylinder its bounding sphere). Each step is the clearance less half the contact
margin, at least a tenth of a voxel, capped at 256 steps. The trace stops within the margin of ground the sweep runs
into (at more than about six degrees, `grazingSine`). Other ground it passes, such as the floor a body rests on, and
from there each step is at least half a voxel, since the clearance to that ground says nothing about a wall ahead.
Where the sphere sinks a margin deeper than it started into such ground, as into a rising floor, the trace goes on
and takes that place only if it meets no facing ground further along. Where ground such a shape touches and runs
along holds it up, `levelFootOfWall` turns level the normals that face the sweep and lean back past 45 degrees,
which are that blur, stretching a gap still open to the new direction. They then act on the shape's center, so they
do not tip it.

A shape wider than the gap to the floor cannot tell a wall from that floor until it nears the wall, and in the cells
at the foot of the wall the two blur into one tilted normal. So a shape that passed ground, or stopped where it
stands, is traced a second way: a sphere or capsule's core points as points, carried until the core reaches the
ground, and a box, hull or cylinder's vertices. `firstMet` takes that second answer, unless the first stopped well
before it. The contacts where the body stands are then kept for what it rests on, and `addContactsAhead` adds those
found further along, which replace any at the start that face the sweep.

The contacts are made as if the collider stood at that fraction of the sweep, and `shiftTracedContact` re-expresses
them where it really is: `depth()` is unchanged, `advance` grows, and the points move back by the distance travelled,
so the solver lets the body travel exactly to the surface. A cluster is trimmed to members within half a voxel of its
nearest. A box or hull whose bounding sphere is wider than half the band traces only its vertices. A cylinder's
vertices are eight samples round each rim, so it can stop slightly late. A sweep of a voxel or less is not traced,
and a trace that reaches nothing leaves the query as it was.

**Deep penetration.** A query point whose raw distance is at or below -3.9 voxels (`deepVoxels`) reads saturated
inside the ground with no gradient. `findDeepSurface` steps it back a voxel at a time (at most 64) against the
sweep, or
up in terrain space when there is none, until the field leaves saturation. A step that jumps from saturated inside
to a
reading at or above zero (an absent chunk reads +4) bisects between the two for the zero crossing, so where steps land
on the lattice does not change the answer. The contact is measured from the original point, so a deep point in a
column reaching the volume's edge takes the edge as the way out. `liftOutOfStatic` then lifts the body and its
re-measure finds the contact again. Sphere, capsule, box and hull points all take the deep step and
`intersectsTerrain` sees it. The normal is the field gradient at the crossing, or the step direction when the gradient
is unusable.

**Scene queries** (`SceneQueries`, [physics.md](physics.md)). While collision is enabled, `raycast` casts in the
terrain's local space with `terrain::raycast`, and `overlapSphere` reads `Sampler::metricDistance` at the center.
For a
sphere whose radius exceeds 0.75 of the band and whose center reads the band, six axis rays as long as the radius also
count as an overlap. That fallback is axis-only and can miss ground off those axes. Shape casts
([physics.md](physics.md)) do not hit terrain yet. Layer masks and `ignoreObject`
apply as for any collider.

**Known limits.**

- A shape's radius must stay below the band (about 3.5 voxels). A larger sphere or capsule reads a saturated center
  with no gradient and loses its contact. A box or hull whose bounding sphere exceeds the band is treated as touching
  from the start by the sweep trace.
- Where a floor meets a wall, the cell at its foot reads one tilted normal, and a fast body stopped there can be
  lifted up the wall: a box, hull or cylinder even when traced, a ball narrower than a voxel when its sweep is too
  short to be.
- A fast body can still pass through a wall behind a floor that rises or bumps, or lying at an angle, above all a wall
  one voxel thick, and one stopped behind a rising floor can be thrown upward.
- A ball touching a side wall while it slides into an end wall at a shallow angle can pass through the end wall.
- A fast body running along a floor into a slope steeper than 45 degrees can lose nearly all its speed there, or stop
  dead, where a slower one is carried up it.
- At a crest on a lattice cell corner the sampled surface is a tent about 0.66 degrees off flat at voxel 2.5, so a
  stack
  on a lattice-aligned dome crest creeps. The same stack at a mid-cell crest holds.
- Awake five-box stacks off the lattice and on flanks creep a few hundredths of a unit over 60 s. They rest once they
  sleep.
- The sampled surface cuts a chord about 0.2 units below the analytic apex of a ridge that falls between samples.

**Quality gate.** `TerrainRestingTest.cpp` and `TerrainGateTest.cpp` (integration tests) run scenes at the server tick on a 2.5-unit voxel
(boxes, hulls, capsules and spheres on a 20 degree slope, stacks and wide boxes on rolling terrain, ridges and
gullies on and off the lattice, a brush dig and a brush fill under a resting box, a hull in a dimple, and the
collision cost of 200
resting boxes against a box floor, which runs only in Release). `TerrainContactTest.cpp` covers contact shapes.
The one `DISABLED_` scene is the lattice-aligned dome crest stack.

## Rendering

ECS3D hands the engine (VulkanRenderer's volume surface) **voxel distances and material indices** and a **palette**.
Meshing, shading, shadows and the pick pass are the engine's. `ECS3DRender` owns only the bridge.

- `GpuAssetCache::getTerrainSurface` keeps one `vke::VolumeSurface` per terrain uuid. The surface reads a
  `TerrainSurfaceFeed` (headless), the chunk snapshot a `TerrainVolumeSource` answers fills from on the engine's
  worker threads. A fill gives distances as floats in voxels and material bytes for a region and level of detail, and
  air for anything the snapshot lacks. The feed swaps the snapshot and reports changed chunks under one exclusive
  lock, so no fill sees an edit before its `invalidate`. No worker holds the volume itself. Changed chunks are
  reported once per frame per terrain.
- **Bounds** are the occupied chunks plus an air sample, rounded to `surfaceBoundsStep` (64 samples). A terrain that
  outgrows them gets a larger surface built behind the drawn one, promoted as soon as its pending fraction is no
  higher
  than the drawn surface's (`TerrainSurfacePlan.h`). A terrain past `maxSurfaceChunks` (32768) is logged once and not
  drawn or grown. Surfaces are released through the engine's deferred release on a new voxel size, a project reset or
  when no object draws the terrain. The model matrix carries no scale.
- **Materials** (`TerrainPaletteBinding.h`): the first `maxTerrainPaletteMaterials` (16) palette entries become
  `vke::VolumeMaterial`s. An entry with no albedo texture draws its flat `color` (part of the palette comparison). A
  nil specular is white, and a texture that does not resolve draws `missing_texture.png`, logged once per asset. An
  empty palette draws the engine's default flat colors (`vke::s_defaultVolumeColors`). The palette goes to
  `VolumeSurface::setPalette` on the drawn and the growing surface only when it differs from what that surface was
  last given. A palette that used a placeholder is resolved again, so a texture that arrives later re-applies.
  Textures
  repeat `terrainTextureRepeatsPerUnit` (0.1) times per world unit.
- **Picking and shadows.** A terrain is pickable (`RenderSystem::requestPick` answers with its object uuid) and
  outlined when selected. Several objects can draw one surface, so they vote and the submission waits for all votes:
  the
  surface casts shadows when any voter has `castShadows` on (`TerrainShadowVotes.h`).
- **Open sides.** `openSides` leaves the surface open on the chosen sides of the occupied box (`TerrainSide`:
  -X, +X, -Z, +Z). It meshes the box inset by one sample on each open side (`openSurfaceBounds`), and the outermost
  column is an apron read only for the normals just inside it (`VolumeSource::sampleBounds`), so tiles overlapping by
  that column shade their seams alike. Sides are voted before any surface is fetched and each holds only when every
  object drawing the terrain asks for it (`TerrainSideVotes.h`). A change starts the surface over. The built-in
  Terrain Basin tiles open only the sides facing a neighbor.
- **Readout.** The inspector shows a read-only `Chunks` row (chunks held against the count the snapshot announced)
  and a
  `Surface` row (none, ready, percent pending, growing, too large) comes from
  `GpuAssetCache::terrainSurfaceStatus`, formatted by `TerrainReadout.h`.

## Editor

The editor never mutates its authoritative terrain locally. Edits are commands to the `--edit` server, predicted on
the editor's own store (see Replication). The headless decisions live in `libs/editor`, the ImGui and frame wiring in
`apps/editor` (`EditorAppTerrain.cpp`, `EditorAppTerrainPalette.cpp`, `EditorAppTerrainMaterialRemove.cpp`).

### Creating a terrain

The Assets panel's Create items include "New Terrain", a modal of its own. The form takes a name, a Flat or Heightmap
shape and a voxel size in meters. Flat also takes a footprint in meters. A heightmap adds an image picker and a height
scale, and its footprint is the image size times the voxel size. Sizes convert at `worldUnitsPerMeter`.

[TerrainCreateFlow.h](../../source/libs/editor/TerrainCreateFlow.h) holds the request, validation, heightmap decode
and
generated volume. Validation checks a free display name, finite positive numbers, a voxel size in the valid range
and a
chunk estimate within `maxCreateChunks` (4096) before anything is allocated. The cap sits well under the server's
`maxEditChunks` and `maxAddedTerrainChunks`, which stay. A heightmap decodes through `stbi_load_16` as one channel
(8-bit values scaled by 257). The volume is `fillFlat` over a few voxels of solid or `fillFromHeightmap`, with one
palette entry, "Ground", without textures, whose flat color is the renderer's first default volume color
(`vke::s_defaultVolumeColors[0]`). On an untitled template the item calls
`SaveUI::blockAssetWrites` instead, since the terrain would have no folder.

`EditorApp::onCreateTerrain` sends the `addAsset` (so the editor's own store gets the empty volume), restores the
generated chunks into the store and queues them on the upload. It records the asset for undo once the chunks are in
the
store, then sends a placement batch (a root object with a Terrain component) as the next undo entry. The object is
selected once the server's rebroadcast brings it in, waiting up to 10 s. A queued upload whose terrain a snapshot no
longer holds is dropped with a warning (`forgetUnknownTerrains`), except for a terrain created within a few seconds
and for any snapshot sent before the server applied this editor's own project load.

### Terrain mode and the brush

Terrain mode is the viewport brush for the one selected terrain object. `EditorApp` owns a `TerrainToolState` and
builds its `TerrainModeContext` each frame: exactly one selected object whose Terrain names a volume in the editor's
store, an editable server and a stopped scene. A change of selection, a lost connection, a started Play or a vanished
volume leaves the mode and ends any stroke. The mode is entered from the Sculpt checkbox in the Terrain section (not
shown for a prefab body) or with the `terrainMode` keybind.

- **Tools:** Add, Subtract, Smooth, Flatten, Paint, with Radius, Strength and Falloff per tool. Paint has no strength
  or falloff (its template forces 1 and 0). Add, Flatten and Paint show a Material row of swatches for the palette.
  `activeMaterial` is a session choice that `clampMaterial` bounds, and a new brush starts on material 0. Add and
  Flatten write the material into the ground they raise, and Paint into existing ground.
- **Preferences** are user settings, not project data (`EditorTerrainSettings` in `ECS3DSettings`, keys
  `editor.terrain.<tool>.radius|strength|falloff` and `editor.terrain.tool`). Defaults: radius 10, strength 0.5
  (Subtract 0.1), falloff 0.5. The tool keybinds (`terrainAdd` through `terrainPaint`) only switch the tool, and
  `terrainRadiusUp`/`terrainRadiusDown` scale the radius by 1.25 or 0.8. A radius above `maxBrushRadiusVoxels`
  voxels is
  clamped when a stroke begins and when the ring is drawn.
- **The cursor** (`TerrainCursor.h`, from the scene overlay callback inside a `Terrain mode` profiler scope): the
  pointer ray moves into the terrain's local frame (position and orientation, no scale), `terrain::raycast` finds the
  hit, and `brushRing` draws 48 points in the plane perpendicular to the hit normal. No hit draws nothing and begins
  nothing. Looking through a scene camera hides the cursor and blocks strokes while the mode stays on. While the
  mode is
  on the editor owns the left button over the scene: the transform gizmo draws nothing and picking refuses every
  click.
  The right-drag camera fly is untouched.
- **The stroke session** (`TerrainBrushSession`, `TerrainStroke.h`): a stroke begins on a fresh press over the scene
  that has a hit, and reads the brush template once at that press. While held, each frame performs the applications
  `TerrainStroke` spaces a quarter radius apart: `applyBrush`, record, `terrain::commit` on the editor's own volume
  (the
  prediction) and a `terrainEdit` brush. A frame with no usable hit calls `breakPath`, so the next hit starts a new
  segment. Release, leaving the mode, a lost connection or a replaced volume ends the stroke with the redistance and
  chunk request described under Replication. A stroke with no editing is dropped and sends nothing.
  `strokeRedistances`
  makes a Paint release send no redistance, and `strokeAim` keeps its cursor on the starting surface.
- The unsaved flag is held (`SaveUI::beginUncommittedEdit`) from the press until the stroke ends.

### Materials and the palette inspector

The Terrain section draws a Materials block (`TerrainPaletteEditor.h`): a bordered list of one line per entry,
scrolling
beyond `maxVisibleRows` (8), with Add material (disabled at `maxPaletteSize`), and for the selected entry a name
field,
a Color or Texture choice, a specular slot, Move up, Move down and Remove. The selected entry is `activeMaterial`, so
clicking a line also picks the paint material. A material is a flat Color while its albedo is nil (derived, not
stored). A new entry is "Material N" and takes `vke::s_defaultVolumeColors` by index.

- **Gate.** Editing needs an editable connection, a stopped scene and a terrain the store holds, since a palette edit
  during Play would outlive Stop on the server while the play history is discarded. Intents that refuse raise a
  `MaterialNote` beside Remove.
- **Add and plain edits** send a palette `addAsset` through `applyTerrainPalette`, built from the pre-edit store with
  `commandForTerrainPalette`, applied locally through `applyAddAssetWithTerrain`, then recorded for undo. Only one
  edit
  applies per frame, and every intent is built from the palette the store holds when it runs. A name or dragged color
  is a pending field that commits one edit when it settles.
- **Remove and Move** keep painted ground looking the same: `remove` and `move` return the remap table beside the
  palette and `sendTerrainRemap` predicts both halves locally (`edits::predictTerrainRemap`), sends one
  `remapMaterials` edit and records one undo entry. They are refused unless the ordinary gate passes, the view holds
  the whole terrain (`holdsWholeTerrain`, so `materialsInUse` and the undo capture see every chunk) and no stroke is
  active or awaiting its final chunks. Removing an entry that solid ground uses first opens a `MaterialRemovePrompt`
  for what that ground becomes. The last material is never removed.
- Every local palette change (edit, remap, undo, redo) is tracked in `TerrainPalettePending` until the server
  answers.

## Undo and redo

The generic model is in [undo-redo.md](undo-redo.md). Terrain adds four entry shapes, all validated against the
`TerrainStore` passed as the last argument of `EditHistory::undo` and `redo` (a null store or unknown terrain is
`targetMissing`).

**Stroke entries.** A finished stroke is one `terrainStroke` command (`EditCommand::terrainStroke`): the uuid and, for
each chunk the stroke changed, the chunk from before and after (pointers, null is air). `commandForTerrainStroke`
([RecordTerrainEdits.h](../../source/libs/data/edits/RecordTerrainEdits.h)) drops chunks whose hash did not change and
records nothing for a stroke that changed nothing. Undo and redo require the live chunk to hash as the recorded after
(undo) or before (redo) chunk, else `targetChanged`. Null and air compare as the same chunk. The payload
(`PayloadForm::terrainChunks`,
`HistoryOutcome::terrainPayload`) is a `TerrainSetChunks` that the editor sends with `packSetChunksEdits` and applies
to its own volume with `predictSetChunks`, before the next undo or redo validates. The factory throws
`std::invalid_argument` for an empty list, a repeated coordinate or one beyond `maxChunkCoord`. `recordBatch` refuses
a `terrainStroke`.

**History budget.** A stroke pins every chunk it touched, so depth alone does not bound memory.
`EditCommand::pinnedBytes()` sums `byteSize()` of those chunks (no deduplication), and `EditHistory` keeps the total
over both stacks. When recording leaves it over `maxPinnedBytes` (512 MiB), the oldest undo entries are trimmed
until it
fits. The entry just recorded is never trimmed.

**In the editor.** `TerrainBrushSession::finish` adds every chunk the release redistance changed that no brush
touched.
`EditorApp::finishTerrainStroke` records the command on the play history, so a stroke drawn while playing lands on the
history that Stop discards. Every end of a stroke goes through it (release, leaving the mode, a replaced volume, lost
editing, a lost connection, a throwing send). `TerrainUndoState` (headless) refuses every undo and redo while a stroke
is active ("finish the terrain stroke first"). While the released stroke's final state has not arrived, it refuses
only
a request whose top entry is a `terrainStroke` of the brush session's terrain. The terrain a request changed is bound
to the in-flight gate, and the server's matching hash-only echo releases it (`noteTerrainChunks`).

**Palette entries.** A palette edit is a `replaceAsset` of the terrain record (`commandForTerrainPalette`, holding the
description body before and after). Undo and redo send an `addAsset` carrying the body and validate by comparing the
live palette (`targetChanged` when it is not the command's after or before palette). The editor applies the payload
locally first (`TerrainPaletteUndo::appliesLocally`). A material removal or move is one `terrainPaletteRemap` entry
for both halves, which carries a `TerrainPaletteRemap` (palette before and after, the table, and the inverse table and
restore). Its undo and redo are `remapMaterials` edits of the whole terrain (`packTerrainStep`,
`predictTerrainStep`), and validation compares only the palette, so a chunk painted or sculpted since keeps that edit.
When a removal's restore does not fit one message, it is still applied and sent but not recorded, and the play history
is cleared so no older entry applies pre-removal indices. A restore cannot tell apart a sample that another editor
later painted with the replacement material. `TerrainRemapUndoTest.cpp` walks both directions against a server.

**Asset entries.** A volume lives outside the asset registry, so `addAsset` and `removeAsset` commands hold a
`TerrainRestore` ([TerrainRestore.h](../../source/libs/data/edits/TerrainRestore.h)): the description, a chunk-map
snapshot (shared, nothing copied) and the display name. `makeTerrainRestore` sets the description's chunk count to the
chunks held, since a count left from before a sculpt would hold Play on chunks that never arrive. Recording reads
the store when the op is sent:

- `commandForRemoveAsset` records a terrain only when the store holds its description and a volume that
  `holdsWholeTerrain`. Otherwise the delete is not recorded (logged at info, the project still turns dirty).
- A create is two entries, the asset and then the placement object (the first Ctrl+Z removes the object, the next the
  terrain asset). They cannot be grouped, since a group must be all `sceneEdit` kinds.
- Undo of a delete and redo of a create call `restoreTerrainAndSend`: the restore is applied to the editor's registry
  and store through `applyTerrainRestore` (the same `applyAddAssetWithTerrain` a create uses), the `addAsset` is sent,
  and the chunks are queued on the upload. The server expects them, so Play waits for the re-upload. Any throw rolls
  registry, store and queue back, clears the history and, after a send, also sends the `removeAsset`. Undo of a create
  and redo of a delete send the `removeAsset` and set `HistoryOutcome::terrainRemoved`, which drops the pending
  upload.
- Undo of a create validates the store (`targetChanged` when it already holds the uuid), not the volume, since later
  strokes sit above it and undo first.

## Limits and constants

| Name | Value | Where |
|------|-------|-------|
| `chunkSize` | 32 | `TerrainTypes.h` |
| `bandVoxels` | 4 | `TerrainTypes.h` |
| `distanceScale` | 8191 | `TerrainTypes.h` |
| `reservedMaterial` | 255 | `TerrainTypes.h` |
| `maxChunkCoord` | 2^24 | `TerrainTypes.h` |
| `minVoxelSize` / `maxVoxelSize` | 0.001 / 1000 | `TerrainStore.h` |
| `maxPaletteSize` | 16 | `TerrainStore.h` |
| `maxMaterialNameLength` | 256 | `TerrainStore.h` |
| `maxEditChunks` | 16384 | `TerrainOps.h` |
| `maxRedistanceSamples` | 160^3 | `TerrainOps.h` |
| `maxBrushRadiusVoxels` | 64 | `TerrainBrush.h` |
| `brushBorderVoxels` | 2 | `TerrainBrush.h` |
| `maxAddedTerrainChunks` | 2^20 | `TerrainAddition.h` |
| `maxTerrainChunksEntries` | 1024 | `TerrainReplication.h` |
| `defaultStreamBudgetBytes` | 256 KiB per pump | `TerrainStreamPlan.h` |
| `terrainEchoInterval` | 50 ms | `TerrainEditEcho.h` |
| `loadingRadius` | 64 m (320 units) | `render/SceneLoading.h` |
| `loadingTimeLimitSeconds` | 15 s | `render/SceneLoading.h` |
| `playerCameraGraceSeconds` | 1 s | `render/SceneLoading.h` |
| `loadingFrameSeconds` | 30 ms | `render/FrameBudget.h` |
| `minLoadBudgetSeconds`, `maxLoadBudgetSeconds` | 4 ms, 25 ms | `render/FrameBudget.h` |
| `coveredMinLoadBudgetSeconds` | 15 ms | `render/FrameBudget.h` |
| `HiddenSceneWalks::framesPerWalk` | 8 | `render/HiddenSceneWalks.h` |
| `firstLoadBudgetSeconds` | 8 ms | `render/GpuAssetCache.cpp` |
| `maxRestoreChunks` / `maxRestoreBytes` | 16384 / 16 MiB | `TerrainMaterialRemap.h` |
| `maxSetChunksMessageBytes` | 32 MiB | `edits/TerrainSetChunks.h` |
| `maxPinnedBytes` | 512 MiB | `edits/EditHistory.h` |
| `regionSize` / `terrainFormatVersion` / `codecVersion` | 8 / 1 / 1 | `TerrainFormat.h`, `TerrainCodec.h` |
| `maxIndexBytes` / `maxRegions` | 8 MiB / 65536 | `TerrainFormat.h` |
| `maxLiteralRunSamples` | 128 | `TerrainCodec.h` |
| `maxTerrainManifolds` | 4 | `sim/collisions/TerrainContact.h` |
| `maxTerrainQueryPoints` | 512 | `sim/collisions/TerrainContactInternal.h` |
| `deepVoxels` | 3.9 | `sim/collisions/TerrainContactInternal.h` |
| `surfaceBoundsStep` | 64 samples | `render/TerrainSurfaceSampling.h` |
| `maxSurfaceChunks` | 32768 | `render/TerrainSurfaceSampling.h` |
| `maxTerrainPaletteMaterials` | 16 | `render/TerrainPaletteBinding.h` |
| `terrainTextureRepeatsPerUnit` | 0.1 | `render/TerrainPaletteBinding.h` |
| `maxCreateChunks` | 4096 | `editor/TerrainCreateFlow.h` |
| `maxSnapshotsUnanswered` | 64 | `editor/TerrainPalettePending.h` |
| `awaitTimeout` | 5 s | `editor/TerrainBrushSession.h` |
| `maxVisibleRows` | 8 | `editor/TerrainPaletteEditor.h` |
