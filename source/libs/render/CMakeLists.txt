project(ECS3DRender)

add_library(${PROJECT_NAME}
  AtlasPageSchedule.h
  AtlasPageWriter.cpp
  AtlasPageWriter.h
  CameraCut.h
  PostProcessingConversion.h
  RenderSystem.cpp
  RenderSystem.h
  RenderComponents.h
  LiveObjectTracker.h
  TransformPushGate.h
  GpuAssetCache.cpp
  GpuAssetCache.h
  Billboard.cpp
  Billboard.h
  CapsuleGizmo.h
  ContentHash.h
  CylinderGizmo.h
  LightGizmoVisibility.h
  LightPlacement.h
  GridVisibility.h
  HullGizmoMesh.h
  InputCapture.cpp
  InputCapture.h
  InputFocus.cpp
  InputFocus.h
  InputView.cpp
  InputView.h
  KeyEventLog.h
  KeyEventRecorder.cpp
  KeyEventRecorder.h
  FailedAssetList.h
  MissingAssetFallback.h
  ParticleBridge.cpp
  ParticleBridge.h
  ParticleDescription.cpp
  ParticleDescription.h
  OrbitCamera.h
  OutlineColors.h
  ProfilerChartLayout.h
  ProfilerCharts.cpp
  ProfilerCharts.h
  SharedAssetLoads.h
  StatsOverlay.h
  TerrainPaletteBinding.h
  TerrainShadowVotes.h
  TerrainSideVotes.h
  TerrainSurfaceFeed.h
  TerrainSurfacePlan.h
  TerrainSurfaceSampling.cpp
  TerrainSurfaceSampling.h
  TerrainVolumeSource.cpp
  TerrainVolumeSource.h
  TextureThumbnail.cpp
  TextureThumbnail.h
  TextureThumbnails.cpp
  TextureThumbnails.h
  ThumbnailAtlas.cpp
  ThumbnailAtlas.h
  ThumbnailCell.h
  ThumbnailImage.cpp
  ThumbnailImage.h
  ThumbnailPageLoader.cpp
  ThumbnailPageLoader.h
  ThumbnailStore.cpp
  ThumbnailStore.h
  ThumbnailWorker.cpp
  ThumbnailWorker.h
)

target_include_directories(${PROJECT_NAME} PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
)

target_include_directories(${PROJECT_NAME} PUBLIC
  ${ECS3D_VULKANENGINE_INCLUDE}
)

target_link_libraries(${PROJECT_NAME} PUBLIC
  ECS3DData
  ECS3DProfile
  VulkanEngine
)

# RenderSystem is complete: ModelRenderer drawing (via GpuAssetCache), LightRenderer point/spot/directional light
# submission (cached per object), the pick-feedback bool + selected-object outline, the collider
# debug gizmo (the shape outlined when "Render Collider" is on), and the editor-only light gizmo (a
# camera-facing, constant-screen-size billboard per light, via drawLightGizmos).
