project(ECS3DRender)

# Headers only, for RigImport.h.
find_package(Vulkan REQUIRED)

# The sources that link neither Vulkan nor the engine library (only some of their headers), so the test suite links
# them without a window or GPU.
add_library(ECS3DRenderCore
  AtlasPageWriter.cpp
  AtlasPageWriter.h
  AssetLoadStatus.h
  BackgroundReads.h
  Billboard.cpp
  Billboard.h
  CursorLock.cpp
  CursorLock.h
  EntryChanges.cpp
  EntryChanges.h
  FrameBudget.h
  HiddenSceneWalks.h
  InputFocus.cpp
  InputFocus.h
  InputView.cpp
  InputView.h
  ModelThumbnail.cpp
  ModelThumbnail.h
  ParticleDescription.cpp
  ParticleDescription.h
  RenderComponents.h
  RenderSceneCache.cpp
  RenderSceneCache.h
  RigImport.cpp
  RigImport.h
  SceneLoading.cpp
  SceneLoading.h
  ScenePreviewOverlay.h
  TerrainSurfaceSampling.cpp
  TerrainSurfaceSampling.h
  TerrainVolumeSource.cpp
  TerrainVolumeSource.h
  TexturePreview.cpp
  TexturePreview.h
  TextureThumbnail.cpp
  TextureThumbnail.h
  TextureThumbnails.cpp
  TextureThumbnails.h
  ThumbnailAtlas.cpp
  ThumbnailAtlas.h
  ThumbnailDecoder.cpp
  ThumbnailDecoder.h
  ThumbnailImage.cpp
  ThumbnailImage.h
  ThumbnailStore.cpp
  ThumbnailStore.h
  ThumbnailWorker.cpp
  ThumbnailWorker.h
)

target_include_directories(ECS3DRenderCore PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${ECS3D_VULKANENGINE_INCLUDE}
  # RigImport.h: the reader's header includes others rooted here, and Vulkan's types.
  ${ECS3D_VULKANENGINE_INCLUDE}/VulkanEngine
  ${Vulkan_INCLUDE_DIRS}
)

# Those types are built with designated initializers, as the engine compiles them.
target_compile_definitions(ECS3DRenderCore PUBLIC VULKAN_HPP_NO_STRUCT_CONSTRUCTORS)

target_include_directories(ECS3DRenderCore PRIVATE
  ${VKE_STB_INCLUDE_DIR}
)

target_link_libraries(ECS3DRenderCore PUBLIC
  ECS3DData
  ECS3DLog
)

# Matches what the parent library compiles with, so a source means the same thing on either side.
target_compile_definitions(ECS3DRenderCore PRIVATE GLM_FORCE_DEPTH_ZERO_TO_ONE)

add_library(${PROJECT_NAME}
  AssetThumbnailDecoder.cpp
  AssetThumbnailDecoder.h
  AtlasPageSchedule.h
  CameraCut.h
  FogConversion.h
  GraphicsQualityConversion.h
  PostProcessingBlend.h
  PostProcessingConversion.h
  RenderLimits.h
  RenderQualityConversion.h
  SkyConversion.h
  RenderSystem.cpp
  RenderSystem.h
  ImGuiContextAdoption.h
  ModelPreload.h
  ModelSurface.h
  LiveObjectTracker.h
  TransformPushGate.h
  GpuAssetCache.cpp
  GpuAssetCache.h
  CapsuleGizmo.h
  ContentHash.h
  CursorGrab.cpp
  CursorGrab.h
  CylinderGizmo.h
  LightGizmoVisibility.h
  LightPlacement.h
  MeshGizmoCache.h
  GridVisibility.h
  HullGizmoMesh.h
  InputCapture.cpp
  InputCapture.h
  KeyEventLog.h
  KeyEventRecorder.cpp
  KeyEventRecorder.h
  FailedAssetList.h
  MissingAssetFallback.h
  ParticleBridge.cpp
  ParticleBridge.h
  ModelFraming.h
  OrbitCamera.h
  OutlineColors.h
  ProfilerChartLayout.h
  ProfilerCharts.cpp
  ProfilerCharts.h
  RendererTimings.h
  RetainedSubmissions.h
  SharedAssetLoads.h
  StatsOverlay.h
  SubmissionBatch.h
  TerrainPaletteBinding.h
  TerrainShadowVotes.h
  TerrainSideVotes.h
  TerrainSurfaceFeed.h
  TerrainSurfacePlan.h
  ThumbnailCell.h
  ThumbnailPageLoader.cpp
  ThumbnailPageLoader.h
)

target_link_libraries(${PROJECT_NAME} PUBLIC
  ECS3DRenderCore
  ECS3DData
  ECS3DProfile
  VulkanEngine
)

# RenderSystem is complete: ModelRenderer drawing (via GpuAssetCache), LightRenderer point/spot/directional light
# submission (cached per object), the pick-feedback bool + selected-object outline, the collider
# debug gizmo (the shape outlined when "Render Collider" is on), and the editor-only light gizmo (a
# camera-facing, constant-screen-size billboard per light, via drawLightGizmos).
