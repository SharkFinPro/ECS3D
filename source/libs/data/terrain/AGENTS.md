# AGENTS.md - terrain data

Agents load this file when they read a file in `source/libs/data/terrain/`. It holds what a change here must keep.
The design is in [docs/architecture/terrain.md](../../../../docs/architecture/terrain.md); update it in the same
change.

- A published chunk is immutable. `TerrainChunk` has no mutable accessor, and an edit builds new chunks and swaps
  pointers into the volume (copy on write). Undo, the play snapshot and the worker threads rely on that.
- An operation (`applyBrush`, `redistance`, `remapMaterials`, a generator) is a pure function from a volume to
  `ChunkEdits`. It never mutates the volume. Its result never depends on thread count, so the server and an editor's
  prediction produce identical chunks.
- Every server-side change to a volume goes through `TerrainStore::setChunk` (or is followed by `stampAllChunks`), so
  the per-chunk revisions describe the volume. A view applies a chunk only when its revision is higher.
- Chunk data never goes into the project snapshot or a scene. The snapshot carries each terrain's description only,
  and
  chunks travel in `terrainChunks` messages.
- A wire reader bounds only what the wire can say. The apply step bounds what depends on the volume. A new
  `terrainEdit` kind needs both, a hash check for every chunk it carries, and an echo path.
- A `Sampler` caches chunks, so build a new one after an edit.
- Changing `encodeChunk` output bumps `codecVersion`, and changing the files bumps `terrainFormatVersion`, since
  region
  file names hash the codec. An optional key that an older file simply lacks needs no bump: `TerrainFormat` refuses
  every version but its own, so a bump stops existing projects from loading. A save writes region files first, replaces `terrain.json` after them, and deletes
  unreferenced files only once
  the index has landed, so it never overwrites a file the current index names.
- This folder takes no Vulkan, ImGui or sim include, like the rest of `ECS3DData`.
