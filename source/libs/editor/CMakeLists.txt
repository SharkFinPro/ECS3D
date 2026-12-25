project(ECS3DEditorLib)

# The sources that need neither ImGui nor Vulkan, so the test suite links them without either.
add_library(ECS3DEditorCore STATIC
  AssetReferences.cpp
  AssetReferences.h
  GizmoEditSending.cpp
  GizmoEditSending.h
  ProfilerCapture.cpp
  ProfilerCapture.h
  TerrainCreateFlow.cpp
  TerrainCreateFlow.h
  TerrainSaving.cpp
  TerrainSaving.h
  TransientObject.cpp
  TransientObject.h
  components/ConvexHullRebuild.cpp
  components/ConvexHullRebuild.h
)

target_include_directories(ECS3DEditorCore PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${ECS3D_VULKANENGINE_INCLUDE}
)

target_include_directories(ECS3DEditorCore PRIVATE
  ${VKE_STB_INCLUDE_DIR}
)

target_link_libraries(ECS3DEditorCore PUBLIC
  ECS3DData
  ECS3DLog
  ECS3DProfile
)

# Matches what the parent library compiles with, so a source means the same thing on either side.
target_compile_definitions(ECS3DEditorCore PRIVATE GLM_FORCE_DEPTH_ZERO_TO_ONE)

add_library(${PROJECT_NAME}
  ComponentEditor.cpp
  ComponentEditor.h
  EditorTheme.h
  GuiComponents.h
  MixedFields.h
  ObjectGUIManager.cpp
  ObjectGUIManager.h
  ObjectTreeMove.h
  ObjectTreeOrder.h
  ObjectTreeSortMode.h
  InspectorPanel.cpp
  InspectorPanel.h
  ObjectInspector.cpp
  ObjectInspector.h
  ObjectNameField.h
  NameInput.h
  AddComponentOffer.h
  AudioSourceEdits.h
  HingeJointChoices.h
  AssetInspector.cpp
  AssetInspector.h
  ParticleEffectInspector.cpp
  ParticleEffectInspector.h
  ParticleCurveEditor.cpp
  ParticleCurveEditor.h
  ParticleGradientEditor.cpp
  ParticleGradientEditor.h
  DroppedFiles.h
  DropFlow.h
  FileDropDialog.cpp
  FileDropDialog.h
  ImportBatch.h
  PrefabBodyEdits.h
  ParticleEffectEdits.h
  ParticleCurveEdit.h
  ParticlePreviewControls.h
  AssetDisplay.h
  Selection.h
  PickClick.h
  AccentSliderLayout.h
  AssetBrowserPanel.cpp
  AssetBrowserPanel.h
  AssetDragDrop.h
  AssetFilter.h
  DashedBoxLayout.h
  SaveUI.cpp
  SaveUI.h
  UnsavedChanges.h
  ModalPopups.h
  UndoRequestGate.h
  EditorConnectionState.h
  PlayControls.h
  SceneStatusLayout.h
  EditorTitleBarLayout.h
  DockLayoutFit.h
  DefaultDockLayout.h
  SettingsPanel.cpp
  SettingsPanel.h
  SettingsPanelLayout.h
  FramePacing.h
  FramePacingNotes.h
  RayTracingApply.h
  ConsolePanel.cpp
  ConsolePanel.h
  ConsolePanelLayout.h
  ConsoleView.h
  OpenFolder.cpp
  OpenFolder.h
  ProfilerPanel.cpp
  ProfilerPanel.h
  ProfilerPanelState.h
  ProfilerReadout.h
  TerrainReadout.h
  TerrainBrushSession.h
  TerrainCursor.h
  TerrainMaterialPrompts.h
  TerrainPaletteEditor.h
  TerrainPalettePending.h
  TerrainPaletteUndo.h
  TerrainStroke.h
  TerrainToolState.h
  TerrainUndoState.h
  SceneScriptsPanel.cpp
  SceneScriptsPanel.h
  SceneScriptsPanelLogic.h
  AssetNaming.h
  AssetCreateFlow.h
  ModelImportCheck.h
  ProjectErrorList.h
  KeybindDispatcher.cpp
  KeybindDispatcher.h
  KeybindCaptureFrame.h
  KeybindRebindFlow.h
  KeyCapture.h
  KeyHoldRepeat.h
  Gizmo.cpp
  Gizmo.h
  GizmoVisibility.h
  GizmoRenderer.h
  ImGuiGizmoRenderer.cpp
  ImGuiGizmoRenderer.h
  ViewportGizmo.cpp
  ViewportGizmo.h
  components/TransformEditor.cpp
  components/TransformEditor.h
  components/RigidBodyEditor.cpp
  components/RigidBodyEditor.h
  components/ModelRendererEditor.cpp
  components/ModelRendererEditor.h
  components/AssetSlot.cpp
  components/AssetSlot.h
  components/ConvexHullFromModel.cpp
  components/ConvexHullFromModel.h
  components/LightRendererEditor.cpp
  components/LightRendererEditor.h
  components/ColliderEditor.cpp
  components/ColliderEditor.h
  components/ScriptEditor.cpp
  components/ScriptEditor.h
  components/ScriptFieldAsset.h
  components/ScriptFieldLabel.h
  components/PlayerControllerEditor.cpp
  components/PlayerControllerEditor.h
  components/AudioListenerEditor.cpp
  components/AudioListenerEditor.h
  components/AudioSourceEditor.cpp
  components/AudioSourceEditor.h
  components/CameraEditor.cpp
  components/CameraEditor.h
  components/HingeJointEditor.cpp
  components/HingeJointEditor.h
  components/ParticleEmitterEditor.cpp
  components/ParticleEmitterEditor.h
)

target_link_libraries(${PROJECT_NAME} PUBLIC
  ECS3DEditorCore
  ECS3DData
  ECS3DRender    # pulls imgui transitively via VulkanEngine, which the component editors + GuiComponents use
  ECS3DSettings  # the settings panel reads and writes user preferences directly - they are not replicated
  nfd::nfd       # native file dialogs for SaveUI
  ECS3DLog
)
