# AGENTS.md - ECS3DEditorLib

Agents load this file when they read a file in `source/libs/editor/`. It holds what a change here must keep. The full
notes are in [docs/architecture/editor.md](../../../docs/architecture/editor.md).

Related design notes: [undo-redo.md](../../../docs/architecture/undo-redo.md),
[viewport-gizmos.md](../../../docs/architecture/viewport-gizmos.md),
[prefabs.md](../../../docs/architecture/prefabs.md),
[camera-and-input.md](../../../docs/architecture/camera-and-input.md).

- The authoritative scene lives on the edit server. An edit becomes a command sent to it, not a local mutation, and
  the editor's view updates when the server rebroadcasts. Asset mutations are the exception: they apply locally first,
  then send.
- `EditorApp` records every mutation's undo command from the pre-edit replicated view before it sends
  (`edits/RecordEdits.h` in `ECS3DData`). A new mutation path does the same.
- A continuous edit, such as a slider drag, sends as it moves but records one before/after pair once no widget is
  active. A prefab body edit flushes to the network only then, since each flush carries the whole body.
- Keep decisions in headless headers (`ObjectTreeOrder.h`, `ObjectTreeMove.h`, `ObjectTreeSearch.h`, `PlayControls.h`, `SceneControlRequest.h`, `UnsavedChanges.h`,
  `UndoRequestGate.h`,
  `Gizmo.h`, `AssetFilter.h`, `AssetGridRows.h`, `ObjectNameField.h`, `HingeJointChoices.h`, `AddComponentOffer.h`, `AnimatorClipChoices.h`, `AnimatorPreview.h`, `ComponentSnapshot.h`, `components/StaticMeshRebuild.h`, `AudioSourceEdits.h`, `SettingsPanelLayout.h`, `DashedBoxLayout.h`,
  `ConsolePanelLayout.h`, `ConsoleView.h`, `FramePacingNotes.h`, `GizmoEditSending.h`, `SceneStatusLayout.h`, `EditorTitleBarLayout.h`,
  `PrefabBodyEdits.h`, `ParticleEffectEdits.h`, `RagdollEdits.h`, `ParticleCurveEdit.h`, `KeybindRebindFlow.h`, `AssetCreateFlow.h`, `ProfilerPanelState.h`, `ProfilerServerLane.h`,
  `ParticlePreviewControls.h`, `ScenePreviewControl.h`, `ScenePreviewBoxLayout.h`, `ChordKeyFilter.h`,
  `PreviewRenderGate.h`, `ClipPreviewClock.h`, `AnimationAssetDetails.h`,
  `ProfilerReadout.h`, `TerrainReadout.h`, `ProfilerCapture.h`, `EditorConnectionState.h`, `DockLayoutFit.h`, `TerrainPalettePending.h`,
  `DefaultDockLayout.h`, `PickClick.h`, `GizmoVisibility.h`, `TerrainStroke.h`, `TerrainToolState.h`,
  `TerrainBrushSession.h`, `TerrainCursor.h`, `TerrainCreateFlow.h`, `TerrainPaletteEditor.h`,
  `TerrainMaterialPrompts.h`, `TerrainPaletteUndo.h`,
  `ModelImportCheck.h`, `RigImportFlow.h`, `ImportBatch.h`, `DroppedFiles.h`, `DropFlow.h`) so the test suite compiles them without
  ImGui. The ImGui code draws. A source that needs no ImGui belongs to `ECS3DEditorCore`, which the suite links.
- A scene preview's values never enter the replicated scene (Save serializes it, the drift checksum hashes it): they
  only feed the render overlay.
- A component handler names each field its widgets edit through `MixedFields::edited` or `picked`, or the edit may not
  reach the rest of a multi-selection.
- A picture of a texture or model comes from `assetThumbnail` or `textureThumbnail` (`components/AssetSlot.h`),
  never from `GpuAssetCache::getTexture` or `getModel`, which load in full and keep it. See
  [editor.md](../../../docs/architecture/editor.md#asset-thumbnails).
- Numeric widgets come from `GuiComponents`, which refuse a non-finite entry.
- A custom-drawn widget colors its vertices with `gc::u32Dimmed`, or `BeginDisabled` does not dim it.
- Preferences read and write `ECS3DSettings` directly; they are local, not replicated.
- A file that uses ImGui internals such as `ImGui::GetActiveID` includes `<imgui_internal.h>` itself. MSVC compiles
  without it through a transitive include, but gcc and clang do not.
