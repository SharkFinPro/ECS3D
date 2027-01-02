# AGENTS.md - ECS3DRender

Agents load this file when they read a file in `source/libs/render/`. It holds what a change here must keep. The full
notes are in the ECS3DRender section of
[docs/architecture/library-reference.md](../../../docs/architecture/library-reference.md).

Related design notes: [camera-and-input.md](../../../docs/architecture/camera-and-input.md),
[viewport-gizmos.md](../../../docs/architecture/viewport-gizmos.md),
[particles.md](../../../docs/architecture/particles.md).

- The server does not link this library. `ECS3DRenderCore` holds the sources that need no Vulkan or engine library,
  and the test suite links it. Logic worth testing goes there or in a headless header (`Billboard.h`,
  `CapsuleGizmo.h`, `ModelThumbnail.h`, `ThumbnailDecoder.h`, `HullGizmoMesh.h`, `MeshGizmoCache.h`, `SharedAssetLoads.h`, `MissingAssetFallback.h`, `GridVisibility.h`,
  `LightGizmoVisibility.h`, `LightPlacement.h`, `ModelPreload.h`, `ScenePreviewOverlay.h`, `OutlineColors.h`, `InputView.h`, `InputFocus.h`, `CursorLock.h`, `KeyEventLog.h`, `ProfilerChartLayout.h`,
  `StatsOverlay.h`, `RendererTimings.h`, `RenderComponents.h`, `RenderSceneCache.h`, `ModelSurface.h`, `PlayerViews.h`, `LiveObjectTracker.h`, `TransformPushGate.h`, `TerrainSurfaceSampling.h`, `TerrainPaletteBinding.h`, `TerrainSurfacePlan.h`, `TerrainSurfaceFeed.h`, `TerrainShadowVotes.h`, `TerrainSideVotes.h`, `TerrainVolumeSource.h`, `ParticlePlayback.h`, `ParticleDescription.h`, `OrbitCamera.h`, `ModelFraming.h`, `ThumbnailWorker.h`, `ThumbnailAtlas.h`, `AtlasPageWriter.h`, `ContentHash.h`, `TextureThumbnail.h`, `ThumbnailStore.h`, `TextureThumbnails.h`, `TexturePreview.h`, `CameraCut.h`, `PostProcessingConversion.h`, `PostProcessingBlend.h`, `SkyConversion.h`, `FogConversion.h`, `RenderLimits.h`, `SceneLoading.h`, `AssetLoadStatus.h`, `FrameBudget.h`, `HiddenSceneWalks.h`, `BackgroundReads.h`, `SubmissionBatch.h`, `RetainedSubmissions.h`, `EntryChanges.h`, `RigImport.h`, `AnimationTimeline.h`, `AnimationTransition.h`, `RiggedModelKinds.h`, `AnimationPose.h`) that the test suite builds without Vulkan.
- The engine's loaders throw rather than return null. `GpuAssetCache` loads through `SharedAssetLoads.h`, which logs a
  failed load once and remembers it, so `getModel` and `getTexture` return null instead, and every caller tolerates
  that. `getDrawnObject` alone substitutes the magenta and black `missing_model.glb` and `missing_texture.png`
  (built-in files, never registered in a project), so a missing asset is visible rather than invisible.
- Model uploads, textures, model render objects and terrain palettes charge `GpuAssetCache`'s `FrameBudget` through
  `run` (never nested) and wait for a later frame once it is spent. Gizmos, placeholders, terrain surfaces and
  particle textures are not deferred.
- A scene preview's values never enter the replicated scene (Save serializes it, the drift checksum hashes it): they
  live in `ScenePreviewOverlay`, which only drawing reads, through `applyPreview`, reached by
  `RenderSceneCache::previewed` or, for the post-processing blend, by `gatherRenderComponents`.
- `vke::raii` owns Vulkan handles. Release GPU objects through the engine's deferred release, which waits for the last
  frame that could use them; a project root change applies that way (`applyPendingReset`, before any submission).
- Render objects given to `Renderer3D::renderObjects` (the tail of `RetainedSubmissions`, and every model while a scene
  repeats a uuid) are borrowed until `render()` returns; those in its `vke::ObjectBatch` are shared. Between the
  submission and `render()`, hand one that may be borrowed to `AssetManager::release`, never drop it; pruning may drop,
  as it only touches objects outside the gathered scene. A scene that repeats a uuid can release one during the gather,
  so `m_keptObjects` holds those until the next frame.
- `RenderSystem` keeps each entry's `PreparedEntry` and submission until it is redone. Anything new that decides how an
  entry is drawn must note it in `objectJournal`, be one of `EntryInputs` (or the highlighted uuids), which redo every
  entry, or keep the entry unsettled (`EntryRedoList::settle`); otherwise static objects keep their old look. A kept
  render object pointer borrows the asset cache's entry: whatever replaces or drops one must redo the entries holding
  it before the pointer is read again.
- An entry drawn as a rig never settles (`entryNeedsVisit`): its pose changes with the shown tick, with no component
  changing, and it is submitted apart from the batch.
- `RenderSystem::prepareEntry` runs on the renderer's job pool, many scene entries at once. It reads the scene and
  writes only its `PreparedEntry` and what its uuid owns: the cached render object, that object's `TransformPushGate`,
  for a rig its `RigPlayback` and `Animator`,
  and the owner of the uuid's preview components (`applyPreview` calls `setOwner`). Entries repeating a uuid
  (`RenderSceneCache::repeatedUuids`) run after the workers and take no cached render object there. Loading,
  submitting and any other shared write stay in `variableUpdate`, on the calling thread.
- A view's motion history restarts on a camera cut: `RenderSystem` decides through `CameraCut.h`, so give it
  `setShownScene` each frame before the camera call. `View::setPostProcessSettings` throws too. Its fog belongs to the
  scene's `Environment` (`RenderSystem`, through `FogConversion.h`) and the rest to the user's preferences, built with
  `PostProcessingConversion.h`, which, like `PostProcessingBlend.h` (the scene's `PostProcessing` over those
  preferences), only the apps include (this library does not depend on `ECS3DSettings`). Each writer keeps the other's
  part.
- `View::setProjectionParameters` throws for a degenerate fov/near/far triple. `RenderSystem` pushes the projection
  only when it changes, and catches and logs that throw once.
- The engine's light setters throw for a non-finite value and a zero direction. Put anything a scene can make so
  through `LightPlacement.h` first: a throw from the frame loop closes the app.
