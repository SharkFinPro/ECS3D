project(ECS3DTests)

include(FetchContent)

# The MessageQueue tests run real producer/consumer threads of their own.
find_package(Threads REQUIRED)

# GoogleTest is the only test-only dependency, so it is declared here rather than alongside the shared
# runtime deps in libs/: a build with BUILD_TESTING off never fetches it.
# Looked up first only under the vcpkg toolchain, as in libs/CMakeLists.txt.
if (VCPKG_TOOLCHAIN)
  set(ECS3D_FIND_GOOGLETEST FIND_PACKAGE_ARGS NAMES GTest CONFIG GLOBAL)
endif()

FetchContent_Declare(
  googletest
  GIT_REPOSITORY https://github.com/google/googletest.git
  GIT_TAG v1.18.0
  GIT_SHALLOW TRUE
  ${ECS3D_FIND_GOOGLETEST}
)

# GoogleTest links the static MSVC runtime by default; the rest of the tree uses the dynamic one.
# These options apply to the FetchContent build only.
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(googletest)

FetchContent_GetProperties(googletest SOURCE_DIR ECS3D_GOOGLETEST_SOURCE_DIR)
if(ECS3D_GOOGLETEST_SOURCE_DIR)
  message(STATUS "googletest: fetched with FetchContent")
else()
  message(STATUS "googletest: found with find_package")
endif()

# VulkanEngine fetches imgui, which libs/ configures before this directory, unless vcpkg supplies it; then it
# fetches the same tag as imgui_backends for its Vulkan backend. Read the source directory from the global
# FetchContent property of whichever was fetched, as for stb below, and compile the core files directly: linking the
# imgui target would pull in Vulkan and glfw.
FetchContent_GetProperties(imgui SOURCE_DIR ECS3D_IMGUI_SOURCE_DIR)
if(NOT ECS3D_IMGUI_SOURCE_DIR)
  FetchContent_GetProperties(imgui_backends SOURCE_DIR ECS3D_IMGUI_SOURCE_DIR)
endif()
if(NOT ECS3D_IMGUI_SOURCE_DIR)
  message(FATAL_ERROR "imgui was not fetched; ECS3DTests needs it for ObjectGUIManager")
endif()

# The engine's headless surface extraction (no Vulkan) compiles in the same way, from its fetched source directory.
FetchContent_GetProperties(vulkanengine SOURCE_DIR ECS3D_VULKANENGINE_SOURCE_DIR)
if(NOT ECS3D_VULKANENGINE_SOURCE_DIR)
  message(FATAL_ERROR "VulkanEngine was not fetched; ECS3DTests needs its surface extractor")
endif()

set(ECS3D_IMGUI_SOURCES
  ${ECS3D_IMGUI_SOURCE_DIR}/imgui.cpp
  ${ECS3D_IMGUI_SOURCE_DIR}/imgui_draw.cpp
  ${ECS3D_IMGUI_SOURCE_DIR}/imgui_tables.cpp
  ${ECS3D_IMGUI_SOURCE_DIR}/imgui_widgets.cpp
)

add_executable(${PROJECT_NAME}
  AddAssetConflictLogTest.cpp
  AudioInspectorTest.cpp
  AudioListenerSelectionTest.cpp
  AudioListenerTest.cpp
  AudioSourceTest.cpp
  BadMessageLimiterTest.cpp
  BasinBenchmarkTest.cpp
  ColliderPersistenceTest.cpp
  ColliderCacheTest.cpp
  CapsuleColliderTest.cpp
  CoinRushSampleTest.cpp
  CoinRushSamplePhysicsTest.cpp
  CoinRushTestHelpers.h
  CapsuleGizmoTest.cpp
  CapsuleNarrowPhaseTest.cpp
  CapsulePhysicsTest.cpp
  CapsuleRestingTest.cpp
  CapsuleRollingTest.cpp
  CapsuleSceneQueryTest.cpp
  CylinderColliderTest.cpp
  CylinderGizmoTest.cpp
  CylinderNarrowPhaseTest.cpp
  CylinderPhysicsTest.cpp
  CylinderRollingTest.cpp
  CylinderSceneQueryTest.cpp
  ComponentFiniteValuesTest.cpp
  ComponentLookupTest.cpp
  ChecksumScheduleTest.cpp
  CameraCutTest.cpp
  CameraRangeTest.cpp
  CameraSelectionTest.cpp
  FixedJointTest.cpp
  ParticleEffectTest.cpp
  HingeJointCartTest.cpp
  HingeJointFixtures.h
  HingeJointLimitsTest.cpp
  HingeJointRowsTest.cpp
  HingeJointSolverTest.cpp
  HingeJointTest.cpp
  HingeJointInspectorTest.cpp
  ComponentRegistryTest.cpp
  AssetBroadcastTest.cpp
  AssetRegistryTest.cpp
  ParticleEffectAssetTest.cpp
  AssetDragDropTest.cpp
  UndoRequestGateTest.cpp
  ConsoleViewTest.cpp
  KeyHoldRepeatTest.cpp
  AssetReferencesTest.cpp
  AssetWireTypeTest.cpp
  UnsavedChangesTest.cpp
  ModalPopupsTest.cpp
  AssetFilterTest.cpp
  AssetImportTest.cpp
  ConsolePanelLayoutTest.cpp
  SettingsPanelLayoutTest.cpp
  FramePacingNotesTest.cpp
  DashedBoxLayoutTest.cpp
  AccentSliderLayoutTest.cpp
  ObjectTreeDragTest.cpp
  ObjectTreeMoveTest.cpp
  ObjectTreeOrderTest.cpp
  ObjectTreeRowCullingTest.cpp
  OutlineColorsTest.cpp
  ComponentEditTest.cpp
  MissedComponentEditLogTest.cpp
  ComponentVariableTest.cpp
  ConvexHullRebuildTest.cpp
  ConvexHullTest.cpp
  ConvexHullValidationTest.cpp
  ConvexMeshColliderTest.cpp
  ConvexMeshManifoldParityTest.cpp
  ConvexMeshNarrowPhaseTest.cpp
  ConvexMeshPhysicsTest.cpp
  ConvexMeshPlacementTest.cpp
  ConvexMeshQueryTest.cpp
  ConvexMultiSelectEditTest.cpp
  HullGizmoMeshTest.cpp
  HullVerificationTest.cpp
  NonFiniteValuesTest.cpp
  FiniteRendererValuesTest.cpp
  EditHistoryRoundTripTest.cpp
  EditHistoryRoundTripSubtreeTest.cpp
  EditHistoryLabelTest.cpp
  EditHistoryRefusalKindsTest.cpp
  EditHistoryRefusalTest.cpp
  EditHistoryStructuralRefusalTest.cpp
  EditHistoryBatchTest.cpp
  EditBroadcastCreatedTest.cpp
  EditHistoryComponentGroupTest.cpp
  EditBroadcastTest.cpp
  EditHistoryDependencyTest.cpp
  HistoryRejectionTest.cpp
  HistoryWireTest.cpp
  EditCommandTest.cpp
  EditHistoryPlayStopTest.cpp
  HistoryScopeTest.cpp
  PlaySessionHistoryTest.cpp
  RecordEditsAssetTest.cpp
  RecordEditsObjectTest.cpp
  RecordEditsReorderTest.cpp
  RedoDescendantUuidTest.cpp
  CollisionMathTest.cpp
  ContactManifoldTest.cpp
  SweepEquivalenceTest.cpp
  NarrowPhaseTest.cpp
  NarrowPhaseRotatedTest.cpp
  EpaConvergenceTest.cpp
  NarrowPhaseFaceManifoldTest.cpp
  EpaFlushContactTest.cpp
  SupportFacesTest.cpp
  SceneQueryTest.cpp
  ColliderWorldTransformTest.cpp
  TransformHierarchyTest.cpp
  ColliderBindingsTest.cpp
  ColliderOffsetMigrationTest.cpp
  ColliderOffsetTest.cpp
  WorldBindingsTest.cpp
  ModelFileReferencesTest.cpp
  WorldDestroyTest.cpp
  ModelImportCheckTest.cpp
  ProjectErrorListTest.cpp
  ModelRendererBindingsTest.cpp
  TransformRigidBodyBindingsTest.cpp
  LightRendererTest.cpp
  ParticleEmitterTest.cpp
  ParticleEmitterInspectorTest.cpp
  LightRendererBindingsTest.cpp
  ParticleEmitterBindingsTest.cpp
  AudioSourceBindingsTest.cpp
  AudioListenerBindingsTest.cpp
  PlayerControllerBindingsTest.cpp
  LogTest.cpp
  LogFilterTest.cpp
  LogBindingsTest.cpp
  ScriptFieldAssetTest.cpp
  ScriptFieldEditTest.cpp
  ScriptDirectoriesTest.cpp
  ScriptFieldLabelTest.cpp
  AttachedScriptsTest.cpp
  AudioClipCacheTest.cpp
  AudioClipTest.cpp
  AudioEngineTest.cpp
  AudioParamsTest.cpp
  AudioSpatialTest.cpp
  AudioSystemTest.cpp
  AudioTestHelpers.h
  ScriptClassAssetsTest.cpp
  ScriptSystemLifecycleTest.cpp
  ScriptSystemSceneScriptTest.cpp
  ScriptSystemSceneEventsTest.cpp
  ScriptSystemFieldsAndReloadTest.cpp
  UnresolvedScriptsTest.cpp
  ScriptBindingGapsTest.cpp
  CollisionEventTest.cpp
  CollisionIslandTest.cpp
  CollisionLoopFailureTest.cpp
  CollisionProfileTest.cpp
  ContactSolverTest.cpp
  CompoundBodyCollisionTest.cpp
  CompoundFlushTest.cpp
  SettingsStoreTest.cpp
  RecentProjectsTest.cpp
  RecentProjectRecordingTest.cpp
  FileReplacementTest.cpp
  FileSinkTest.cpp
  LogFileArchiveTest.cpp
  LogFilePathTest.cpp
  RemoteLogSinkTest.cpp
  KeybindsTest.cpp
  KeybindRebindFlowTest.cpp
  BillboardTest.cpp
  ThumbnailImageTest.cpp
  ThumbnailStoreTest.cpp
  TextureThumbnailsTest.cpp
  ThumbnailAtlasTest.cpp
  AtlasPageWriterTest.cpp
  ThumbnailWorkerTest.cpp
  LightGizmoVisibilityTest.cpp
  LightPlacementTest.cpp
  ParticleLifetimeSystemTest.cpp
  ParticlePlaybackTest.cpp
  ParticleDescriptionTest.cpp
  EditorConnectionStateTest.cpp
  PlayControlsTest.cpp
  SceneStatusLayoutTest.cpp
  EditorTitleBarLayoutTest.cpp
  DockLayoutFitTest.cpp
  DropFlowTest.cpp
  DefaultDockLayoutTest.cpp
  GridVisibilityTest.cpp
  OrbitCameraTest.cpp
  GizmoVisibilityTest.cpp
  EditorViewportSettingsTest.cpp
  ClientDisplaySettingsTest.cpp
  FramePacingSettingsTest.cpp
  PostProcessingSettingsTest.cpp
  PostProcessingConversionTest.cpp
  EditorLayoutSettingsTest.cpp
  EditorTerrainSettingsTest.cpp
  GizmoTest.cpp
  GizmoEditSendingTest.cpp
  ViewportGizmoTest.cpp
  GizmoDragTest.cpp
  GizmoDragParentedTest.cpp
  EditorSelectionTest.cpp
  PickClickTest.cpp
  TransientObjectTest.cpp
  PrefabBodyEditsTest.cpp
  ObjectSpawnTest.cpp
  ObjectDestroyedTest.cpp
  SerializationRoundTripTest.cpp
  ProjectSerializerLogTest.cpp
  StateDeltaTest.cpp
  StateDeltaStreamTest.cpp
  StatusPayloadTest.cpp
  SceneDeleteTest.cpp
  SceneManagerTest.cpp
  SceneRenameTest.cpp
  SceneScriptListTest.cpp
  SceneScriptEditTest.cpp
  SceneScriptUndoTest.cpp
  SceneScriptsPanelTest.cpp
  AssetNameFieldTest.cpp
  AssetNamingTest.cpp
  AssetCreateFlowTest.cpp
  ParticleEffectEditsTest.cpp
  ParticleCurveEditTest.cpp
  ParticlePreviewControlsTest.cpp
  ObjectNameFieldTest.cpp
  PrefabTest.cpp
  FastBodyTest.cpp
  FixedTimestepTest.cpp
  ProfileHistoryTest.cpp
  ProfileLaneTest.cpp
  ProfileOverheadTest.cpp
  ProfileStatsTest.cpp
  ProfilerViewTest.cpp
  ProfilerChartLayoutTest.cpp
  ProfilerPanelStateTest.cpp
  ProfilerReadoutTest.cpp
  ProfilerServerLaneTest.cpp
  ProfilerCaptureTest.cpp
  StatsOverlayTest.cpp
  InertiaTensorBehaviorTest.cpp
  InertiaTensorTests.cpp
  PhysicsIntegrationTest.cpp
  PhysicsLandingTest.cpp
  PhysicsSlopeTest.cpp
  PhysicsGenericRestingParityTest.cpp
  PhysicsGenericRestingShapesTest.cpp
  FirstPersonTemplateTest.cpp
  FirstPersonTemplateAssetsTest.cpp
  PhysicsPlaygroundSampleTest.cpp
  PhysicsPlaygroundSamplePhysicsTest.cpp
  PhysicsPlaygroundSamplePyramidTest.cpp
  PhysicsPlaygroundSampleRaceTest.cpp
  PhysicsPlaygroundSampleSpawnerTest.cpp
  PhysicsPlaygroundTestHelpers.h
  PlanarHullTest.cpp
  PresetsTest.cpp
  DotnetRuntimeHelpTest.cpp
  AgentDocsTest.cpp
  AppIconTest.cpp
  TemplateManifestTest.cpp
  TerrainAssetRestoreTest.cpp
  TerrainAssetUndoTest.cpp
  TerrainBindingTest.cpp
  TerrainBrushRefusalFlowTest.cpp
  TerrainBrushSessionFlowTest.cpp
  TerrainBrushSessionTest.cpp
  TerrainBrushSessionTestHelpers.h
  TerrainBrushSessionUndoTest.cpp
  TerrainBrushTest.cpp
  TerrainBrushWireTest.cpp
  TerrainChunkTest.cpp
  TerrainCodecTest.cpp
  TerrainComponentTest.cpp
  TerrainContactTest.cpp
  TerrainCreateFlowTest.cpp
  TerrainCreateHeightmapTest.cpp
  TerrainCreateTestHelpers.h
  TerrainCursorTest.cpp
  TerrainEditApplyTest.cpp
  TerrainEditEchoFixtures.h
  TerrainEditEchoFlushTest.cpp
  TerrainEditEchoTest.cpp
  TerrainEditFlowTest.cpp
  TerrainEditHistoryBudgetTest.cpp
  TerrainEditHistoryPlayTest.cpp
  TerrainEditHistoryTest.cpp
  TerrainEditTest.cpp
  TerrainFileRecoveryTest.cpp
  TerrainFilesTest.cpp
  TerrainFormatTest.cpp
  TerrainGateTest.cpp
  TerrainGeneratorsTest.cpp
  TerrainMaterialRemapTest.cpp
  TerrainMaterialRestoreTest.cpp
  TerrainMeasurementTest.cpp
  TerrainOpsTest.cpp
  TerrainPaletteBindingTest.cpp
  TerrainPaletteEditorTest.cpp
  TerrainPalettePendingTest.cpp
  TerrainPaletteTest.cpp
  TerrainPaletteUndoApplyTest.cpp
  TerrainPhysicsTest.cpp
  TerrainPlaySnapshotTest.cpp
  TerrainPredictionTest.cpp
  TerrainProjectLoadTest.cpp
  TerrainProjectSaveTest.cpp
  TerrainRaycastTest.cpp
  TerrainReadoutTest.cpp
  TerrainRedistanceTest.cpp
  TerrainRegionFormatTest.cpp
  TerrainRemapCommandTest.cpp
  TerrainRemapEditTest.cpp
  TerrainRemapFlowFixtures.h
  TerrainRemapUndoTest.cpp
  TerrainRestingFixtures.h
  TerrainRestingTest.cpp
  TerrainReplicationTest.cpp
  TerrainRuntimeCreateTest.cpp
  TerrainSamplingTest.cpp
  TerrainSceneQueryTest.cpp
  TerrainSeamNormalsTest.cpp
  TerrainShadowVotesTest.cpp
  TerrainSideVotesTest.cpp
  TerrainSnapshotTest.cpp
  TerrainStoreTest.cpp
  TerrainStreamFocusTest.cpp
  TerrainStreamPlanTest.cpp
  TerrainStreamerLifecycleTest.cpp
  TerrainStreamerTest.cpp
  TerrainStrokeEchoTest.cpp
  TerrainStrokeTest.cpp
  TerrainToolStateTest.cpp
  TerrainUndoStateTest.cpp
  TerrainUploadTest.cpp
  TerrainViewSyncTest.cpp
  TerrainWholeTerrainTest.cpp
  TerrainVolumeSourceTest.cpp
  TerrainVolumeTest.cpp
  ProjectChecksumTest.cpp
  ProjectFingerprintTest.cpp
  ProjectIdentityCheckTest.cpp
  ProjectLoadTrackerTest.cpp
  ProjectOriginTest.cpp
  ProjectPathsTest.cpp
  ProjectSaveTest.cpp
  ProjectScriptRootTest.cpp
  NonLatinProjectPathTest.cpp
  SceneLightingCheck.h
  TemplateValidation.h
  TemplateValidationTest.cpp
  PhysicsStackingTest.cpp
  PhysicsTippingTest.cpp
  PhysicsSleepTest.cpp
  PhysicsTwoBodyTest.cpp
  PhysicsFrictionHoldTest.cpp
  PhysicsSlopeStackTest.cpp
  DefaultParticlesTest.cpp
  DefaultProjectTest.cpp
  EmptyTemplateTest.cpp
  DefaultShapesTest.cpp
  DefaultTerrainCavesPhysicsTest.cpp
  DefaultTerrainCavesTest.cpp
  DefaultTerrainTest.cpp
  ProcessCpuClock.h
  DefaultTerrainTilesPhysicsTest.cpp
  DefaultTerrainTilesTest.cpp
  DefaultWelcomePhysicsTest.cpp
  DefaultWelcomeTest.cpp
  ShapeDropTest.cpp
  RuntimeComponentTest.cpp
  ScriptComponentOpsTest.cpp
  ObjectComponentsChangedTest.cpp
  RuntimeObjectTest.cpp
  ObjectHierarchyTest.cpp
  MultiEditGestureTest.cpp
  MultiSelectEditTest.cpp
  ObjectManagerLifecycleTest.cpp
  ObjectManagerInstantiationTest.cpp
  ObjectManagerScriptPassTest.cpp
  SceneEditValidationTest.cpp
  SceneEditReparentTest.cpp
  SceneEditRestoreTest.cpp
  SceneEditRestoreAdoptTest.cpp
  SceneEditCreateAndReorderTest.cpp
  SceneEditBatchTest.cpp
  SceneEditFailurePathsTest.cpp
  ProtocolFramingTest.cpp
  ServerPolicyTest.cpp
  RemoteStatsSummaryTest.cpp
  RemoteStatsTest.cpp
  ServerStatsFeedTest.cpp
  ServerStatsTest.cpp
  ServerUsageTest.cpp
  StatsSubscriptionsTest.cpp
  StatsSummaryTest.cpp
  TrafficCountersTest.cpp
  TrafficRatesTest.cpp
  SnapshotLogTest.cpp
  StructuralChangesTest.cpp
  ShutdownSignalTest.cpp
  ChildProcessTest.cpp
  EditTokenTest.cpp
  EditorConnectionsTest.cpp
  CommandLineSplitTest.cpp
  ServerArgumentsTest.cpp
  ServerConnectorTest.cpp
  ParentChannelTest.cpp
  PortFileTest.cpp
  ServerProcessTest.cpp
  ClientConnectionStateTest.cpp
  FakeTransports.h
  NetClientTest.cpp
  NetServerTest.cpp
  NewUuidTest.cpp
  InputStatePayloadTest.cpp
  InputFocusTest.cpp
  InputViewTest.cpp
  InputStateTest.cpp
  InputUtilsBindingsTest.cpp
  KeyEventLogTest.cpp
  PlayerSlotsTest.cpp
  WireTypesTest.cpp
  WireTruncationSweepTest.cpp
  WireTruncation.h
  WireTruncationFixtures.h
  MessageQueueTest.cpp
  FailedAssetListTest.cpp
  MissingAssetFallbackTest.cpp
  RenderComponentsTest.cpp
  LiveObjectTrackerTest.cpp
  TransformPushGateTest.cpp
  TransportLogTest.cpp
  SharedAssetLoadsTest.cpp
  SmokeTest.cpp
  TestScene.cpp
  TestPrinters.h
  TestScene.h
  EditHistoryFixtures.h
  ObjectManagerFixtures.h
  SceneEditFixtures.h
  EditBroadcastFixtures.h
  RecordEditsFixtures.h
  GizmoFixtures.h
  PhysicsTestHelpers.h
  PhysicsGenericRestingFixtures.h
  TerrainFilesFixtures.h
  TerrainFormatFixtures.h
  TerrainStreamerFixtures.h

  # The runtime help text is plain C++, compiled in so that linking ECS3DClrHost and nethost is not needed.
  ../libs/clrHost/DotnetRuntimeHelp.cpp
  # The CLR-free pieces of ECS3DNet are compiled in rather than linked: linking the library would pull
  # ManagedHost and the C# transport assembly into a suite that is headless by construction. That is
  # also the constraint the arrangement rests on - do not add ECS3DNet to the link libraries below, or
  # these objects and the library's duplicate. A net source joins them only if it makes no CLR call; the
  # CLR calls stay in ManagedServerTransport and ManagedClientTransport. TransportLog.cpp and ServerLog.cpp are
  # compiled in the same way, since both depend only on ECS3DLog + ECS3DNetProtocol. CommandLineSplit.cpp,
  # ClientConnectionState.cpp and EditorConnections.cpp are the CLR-free pieces split out of ServerProcess,
  # NetClient and NetServer. TrafficCounters.cpp, RemoteStats.cpp, ServerStats.cpp and StatsSubscriptions.cpp are
  # plain C++, and the header-only SnapshotLog.h needs no source.
  # NetServer.cpp and NetClient.cpp compile in too: they reach the C# transport
  # only through ServerTransport/ClientTransport, and the CLR-backed ManagedServerTransport and
  # ManagedClientTransport stay out (the tests drive a fake from FakeTransports.h).
  ../libs/net/MessageQueue.cpp
  ../libs/net/ChildProcess.cpp
  ../libs/net/CommandLineSplit.cpp
  ../libs/net/ClientConnectionState.cpp
  ../libs/net/EditorConnections.cpp
  ../libs/net/NetServer.cpp
  ../libs/net/NetClient.cpp
  ../libs/net/PortFile.cpp
  ../libs/net/ServerConnector.cpp
  ../libs/net/ServerProcess.cpp
  ../libs/net/TrafficCounters.cpp
  ../libs/net/RemoteStats.cpp
  ../libs/net/ServerStats.cpp
  ../libs/net/StatsSubscriptions.cpp
  # The Transform/RigidBody/Camera/InputUtils binding providers (and InputState, which InputUtilsBindings
  # reads) depend only on ECS3DData, so they are compiled in directly for the same reason as LogBindings.
  ../libs/scripting/bindings/TransformBindings.cpp
  ../libs/scripting/bindings/RigidBodyBindings.cpp
  ../libs/scripting/bindings/CameraBindings.cpp
  ../libs/scripting/bindings/InputUtilsBindings.cpp
  ../libs/scripting/bindings/InputState.cpp
  ../libs/net/ServerLog.cpp
  ../libs/scripting/bindings/ComponentOpsBindings.cpp
  ../libs/net/TransportLog.cpp
  # The asset reference count depends only on ECS3DData and json, so it is compiled in the same way.
  ../libs/editor/AssetReferences.cpp
  ../libs/scripting/bindings/ColliderBindings.cpp
  ../libs/scripting/bindings/WorldBindings.cpp
  ../libs/scripting/bindings/ModelRendererBindings.cpp

  # LogBindings depends only on ECS3DLog (no data/CLR includes), so it is compiled in directly rather
  # than pulling all of ECS3DScripting - and its ManagedHost/CLR dependency - into a headless suite.
  ../libs/scripting/bindings/LogBindings.cpp

  # BindingContext and the component binding providers depend only on ECS3DData, so they are compiled in
  # directly for the same reason as LogBindings.
  ../libs/scripting/bindings/BindingContext.cpp

  # ScriptFieldEdit depends only on json, so it is compiled in the same way.
  ../libs/scripting/ScriptFieldEdit.cpp
  ../libs/scripting/AttachedScripts.cpp
  ../libs/scripting/ScriptSystem.cpp
  ../libs/scripting/UnresolvedScripts.cpp
  ../libs/scripting/bindings/LightRendererBindings.cpp
  ../libs/scripting/bindings/ParticleEmitterBindings.cpp
  ../libs/scripting/bindings/AudioSourceBindings.cpp
  ../libs/scripting/bindings/AudioListenerBindings.cpp
  ../libs/scripting/bindings/PlayerControllerBindings.cpp

  # The server's built-in project is plain JSON over json, glm and uuid, so it is compiled in the same way
  # rather than linking the server app.
  ../apps/server/DefaultParticleEffects.cpp
  ../apps/server/DefaultParticleLayers.cpp
  ../apps/server/DefaultParticles.cpp
  ../apps/server/DefaultProject.cpp
  ../apps/server/DefaultScenes.cpp
  ../apps/server/DefaultShapes.cpp
  ../apps/server/DefaultTerrain.cpp
  ../apps/server/DefaultTerrainCaves.cpp
  ../apps/server/DefaultTerrainPaint.cpp
  ../apps/server/DefaultTerrainTiles.cpp
  ../apps/server/DefaultWelcome.cpp
  ../apps/server/ParentChannel.cpp
  ../apps/server/RestPose.cpp
  ../apps/server/ShutdownSignal.cpp

  # The gizmo core depends only on glm, so it is compiled in the same way rather than linking the whole
  # of ECS3DEditorLib (which pulls in Vulkan through ECS3DRender).
  ../libs/editor/Gizmo.cpp

  # The gizmo's edit sending depends only on ECS3DData, Gizmo.h and json.
  ../libs/editor/GizmoEditSending.cpp

  # The viewport gizmo and its ImGui renderer need only ImGui core, ECS3DData, Gizmo and GizmoEditSending, so a
  # headless ImGui context can drive them.
  ../libs/editor/ViewportGizmo.cpp
  ../libs/editor/ImGuiGizmoRenderer.cpp

  # The capture writer depends only on ECS3DProfile, json and the standard library.
  ../libs/editor/ProfilerCapture.cpp

  # TransientObject depends only on ECS3DData and json.
  ../libs/editor/TransientObject.cpp

  # The editor's terrain save step depends only on ECS3DData and ECS3DLog.
  ../libs/editor/TerrainSaving.cpp

  # The terrain create flow depends only on ECS3DData and stb_image, which it compiles in itself.
  ../libs/editor/TerrainCreateFlow.cpp

  # The convex hull rebuild step depends only on ECS3DData, glm and ECS3DLog.
  ../libs/editor/components/ConvexHullRebuild.cpp

  # The billboard math depends only on glm, compiled in rather than linking ECS3DRender, which pulls in
  # Vulkan.
  ../libs/render/Billboard.cpp

  # The focus rule and its gating are plain logic; only capture() needs GLFW and ImGui.
  ../libs/render/InputFocus.cpp

  # The view-block helper takes plain numbers and a uuid, so it compiles in without the capture code that
  # needs GLFW.
  ../libs/render/InputView.cpp

  # The terrain surface sampling helpers depend only on ECS3DData headers and glm.
  ../libs/render/TerrainSurfaceSampling.cpp

  # TerrainVolumeSource needs only the engine's header-only VolumeSource.h, no Vulkan.
  ../libs/render/TerrainVolumeSource.cpp

  # The engine's headless surface extractor and chunk grid, so the suite can mesh terrain exactly as the renderer does.
  ${ECS3D_VULKANENGINE_SOURCE_DIR}/source/components/assets/volume/MarchingCubesExtractor.cpp
  ${ECS3D_VULKANENGINE_SOURCE_DIR}/source/components/assets/volume/VolumeChunking.cpp

  # The layer-to-description mapping is plain data; with the engine's own validator it checks that every loadable layer
  # is accepted by the renderer.
  ../libs/render/ParticleDescription.cpp
  ${ECS3D_VULKANENGINE_SOURCE_DIR}/source/components/assets/particleSystems/ParticleEmitterDescription.cpp

  # The thumbnail letterbox and PNG encode depend only on the standard library and stb_image_write.
  ../libs/render/ThumbnailImage.cpp

  # The texture thumbnail decode and its disk cache depend only on ECS3DData and stb_image.
  ../libs/render/TextureThumbnail.cpp
  ../libs/render/ThumbnailStore.cpp
  ../libs/render/TextureThumbnails.cpp
  # The thumbnail atlas and its page writer depend only on the standard library.
  ../libs/render/AtlasPageWriter.cpp
  ../libs/render/ThumbnailAtlas.cpp
  # The thumbnail worker pool depends only on the standard library.
  ../libs/render/ThumbnailWorker.cpp

  # ImGui's core is backend-free and needs no window or GPU, so it compiles in with the Objects panel to
  # let the suite drive a real frame of it headlessly. The glfw and Vulkan backends stay out.
  ../libs/editor/ObjectGUIManager.cpp
  ${ECS3D_IMGUI_SOURCES}
)


# VulkanEngine finds stb (vcpkg's port) or fetches it, and caches the headers' directory either way, whichever
# directory scope that happened in.
if(NOT VKE_STB_INCLUDE_DIR)
  message(FATAL_ERROR "VulkanEngine did not provide stb; ECS3DTests needs it for ThumbnailImage")
endif()
set(ECS3D_STB_SOURCE_DIR "${VKE_STB_INCLUDE_DIR}")

target_include_directories(${PROJECT_NAME} PRIVATE
  ${ECS3D_STB_SOURCE_DIR}
  ${ECS3D_IMGUI_SOURCE_DIR}
  ${ECS3D_VULKANENGINE_INCLUDE}
  # VulkanEngine's files include each other by paths rooted at its source/ directory, which the engine target
  # exports; this target compiles engine sources and headers without linking it, so it adds that root itself.
  ${ECS3D_VULKANENGINE_SOURCE_DIR}/source
  ${CMAKE_CURRENT_SOURCE_DIR}/../apps/server
  ${CMAKE_CURRENT_SOURCE_DIR}/../libs/clrHost
  ${CMAKE_CURRENT_SOURCE_DIR}/../libs/net
  ${CMAKE_CURRENT_SOURCE_DIR}/../libs/scripting/bindings
  ${CMAKE_CURRENT_SOURCE_DIR}/../libs/scripting
  ${CMAKE_CURRENT_SOURCE_DIR}/../libs/editor
  ${CMAKE_CURRENT_SOURCE_DIR}/../libs/render
)

target_link_libraries(${PROJECT_NAME} PRIVATE
  ECS3DData
  ECS3DLog
  ECS3DNetProtocol
  ECS3DProfile
  ECS3DSettings
  ECS3DAudio
  ECS3DSim
  GTest::gtest_main
  Threads::Threads
)

# Kept out of bin/, which is the shipped executable layout.
set_target_properties(${PROJECT_NAME} PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests
  RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/tests
  RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/tests
  RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${CMAKE_BINARY_DIR}/tests
)

# The suite is hundreds of small translation units, which makes up most of a Release build's compile time, and
# the code it runs hot lives in the libraries it links, which stay optimized. The tests themselves are compiled
# without optimization in Release, where the optimizer would otherwise cost about a third of each unit's time.
if (MSVC)
  # cl warns (D9025) when /Od is added on top of the /O2 the Release flags already carry, so drop that first.
  string(REGEX REPLACE "/O[12bdistxy]+" "" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
  string(REGEX REPLACE "/O[12bdistxy]+" "" CMAKE_CXX_FLAGS_RELWITHDEBINFO "${CMAKE_CXX_FLAGS_RELWITHDEBINFO}")
endif()
target_compile_options(${PROJECT_NAME} PRIVATE
  $<$<AND:$<CONFIG:Release>,$<CXX_COMPILER_ID:MSVC>>:/Od>
  $<$<AND:$<CONFIG:Release>,$<NOT:$<CXX_COMPILER_ID:MSVC>>>:-O0>
)

# PresetsTest and AgentDocsTest read CMakePresets.json and the agent docs from the repo root, which is
# CMAKE_SOURCE_DIR since this directory is only added when ECS3D is top-level.
target_compile_definitions(${PROJECT_NAME} PRIVATE ECS3D_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

# For DotnetRuntimeHelp.cpp, matching what ECS3DClrHost compiles it with.
target_compile_definitions(${PROJECT_NAME} PRIVATE ECS3D_DOTNET_MAJOR=${ECS3D_DOTNET_MAJOR})

# Same UTF-8 code page as the apps (the helper is defined by apps/CMakeLists.txt, which is added first).
ecs3d_add_utf8_manifest(${PROJECT_NAME})

include(GoogleTest)

# Under the sanitize and coverage presets every process pays a large fixed startup cost (the sanitizer
# runtime, coverage counters), so one process per case spends most of the run starting up. In that mode
# the suite registers one CTest test per GoogleTest suite instead, and the cases of a suite share a
# process. CI turns it on for every row. IDE test explorers want per-case entries, so other builds default to
# gtest_discover_tests.
if(ECS3D_SANITIZE OR ECS3D_COVERAGE)
  set(ECS3D_TEST_PER_SUITE_DEFAULT ON)
else()
  set(ECS3D_TEST_PER_SUITE_DEFAULT OFF)
endif()
option(ECS3D_TEST_PER_SUITE "Register one CTest test per GoogleTest suite instead of one per case"
  ${ECS3D_TEST_PER_SUITE_DEFAULT})

# The collision loops ask for six OpenMP threads each, and idle ones spin by default. With several test processes
# sharing the cores that spinning is most of the work, so the tests make idle threads sleep.
set(ECS3D_TEST_ENVIRONMENT "OMP_WAIT_POLICY=PASSIVE")

if(ECS3D_TEST_PER_SUITE)
  # Multi-config generators get one file per configuration, picked by the configuration ctest runs with
  # (-C, which the check target passes). A single-config build uses one fixed name, since ctest run
  # without -C leaves CTEST_CONFIGURATION_TYPE empty.
  if(CMAKE_CONFIGURATION_TYPES)
    set(ECS3D_SUITES_FILE "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}_suites_$<CONFIG>.cmake")
    set(ECS3D_SUITES_FILE_SUFFIX "_\${CTEST_CONFIGURATION_TYPE}")
  else()
    set(ECS3D_SUITES_FILE "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}_suites.cmake")
    set(ECS3D_SUITES_FILE_SUFFIX "")
  endif()

  # Same 120 second allowance as DISCOVERY_TIMEOUT in the per-case branch below, for the same reason. The
  # working directory is gtest_discover_tests' default, so both modes run tests from the same place.
  add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND}
      -D "TEST_EXECUTABLE=$<TARGET_FILE:${PROJECT_NAME}>"
      -D "OUTPUT_FILE=${ECS3D_SUITES_FILE}"
      -D "WORKING_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}"
      -D "TEST_ENVIRONMENT=${ECS3D_TEST_ENVIRONMENT}"
      -D "TIMEOUT=120"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/RegisterTestSuites.cmake"
    BYPRODUCTS "${ECS3D_SUITES_FILE}"
    COMMENT "Registering ${PROJECT_NAME} test suites"
    VERBATIM
  )

  # Before the first build the file does not exist, so ctest sees a failing placeholder test that
  # says the suite is not built.
  set(ECS3D_SUITES_INCLUDE "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}_suites_include.cmake")
  file(WRITE "${ECS3D_SUITES_INCLUDE}"
    "set(suitesFile \"${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}_suites${ECS3D_SUITES_FILE_SUFFIX}.cmake\")\n"
    "if(EXISTS \"\${suitesFile}\")\n"
    "  include(\"\${suitesFile}\")\n"
    "else()\n"
    "  add_test(${PROJECT_NAME}_NOT_BUILT ${PROJECT_NAME}_NOT_BUILT)\n"
    "endif()\n")
  set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "${ECS3D_SUITES_INCLUDE}")
else()
  # DISCOVERY_TIMEOUT is raised from the five second default because discovery runs the freshly linked test
  # binary to list its cases, and a cold Windows Debug executable with a large PDB can spend longer than
  # that just starting. It surfaces as the *build* failing with "Process terminated due to timeout" and no
  # output, which reads like a test hanging rather than a binary that had not finished loading - and it is
  # borderline rather than deterministic, so it comes and goes with the size of the suite.
  gtest_discover_tests(${PROJECT_NAME} DISCOVERY_TIMEOUT 120
    PROPERTIES ENVIRONMENT "${ECS3D_TEST_ENVIRONMENT}")
endif()

# Runs in every configuration so the suite parser is proven by the ordinary rows before the sanitize
# and coverage rows depend on it.
add_test(
  NAME ECS3DTestSuiteRegistration
  COMMAND ${CMAKE_COMMAND}
    -D "REGISTER_SCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/cmake/RegisterTestSuites.cmake"
    -D "WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/suite-registration"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/RegisterTestSuitesTest.cmake"
)

# Fails when a version pinned in vcpkg.json drifts from the tag FetchContent fetches, since the two builds of a
# dependency must agree. The renderer's tags are read from its fetched source directory.
add_test(
  NAME ECS3DVcpkgManifest
  COMMAND ${CMAKE_COMMAND}
    -D "MANIFEST=${CMAKE_SOURCE_DIR}/vcpkg.json"
    -D "LIBS_CMAKE=${CMAKE_CURRENT_SOURCE_DIR}/../libs/CMakeLists.txt"
    -D "TESTS_CMAKE=${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt"
    -D "RENDERER_EXTERNAL_CMAKE=${ECS3D_VULKANENGINE_SOURCE_DIR}/source/cmake/External.cmake"
    -D "RENDERER_MANIFEST=${ECS3D_VULKANENGINE_SOURCE_DIR}/vcpkg.json"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/VcpkgManifestTest.cmake"
)

# Ninja and Makefile configures emit compile_commands.json when the top-level project enables the export.
# sha256sum fails on a missing file and prints one short line, unlike cat of a multi-megabyte database.
if(CMAKE_EXPORT_COMPILE_COMMANDS AND CMAKE_GENERATOR MATCHES "^(Ninja|Unix Makefiles)$")
  add_test(
    NAME ECS3DCompileCommandsExported
    COMMAND ${CMAKE_COMMAND} -E sha256sum "${CMAKE_BINARY_DIR}/compile_commands.json"
  )
endif()

# The managed (C#) test project, run through `dotnet test` rather than a native executable - registered
# as its own CTest test so `check` (and CI) covers the managed assemblies the same way it covers the
# native ones. Guarded on DOTNET_EXE (set by find_package(Dotnet REQUIRED), which every
# managed-assembly-owning lib already pulls in via clrHost/cmake/loadCS.cmake by the time this directory
# is processed - libs/ is added before tests/ in source/CMakeLists.txt) rather than unconditionally,
# mirroring how the suite above is gated on BUILD_TESTING: a configure that somehow never reached the
# managed toolchain skips this test instead of failing here on an unset DOTNET_EXE.
if(DOTNET_EXE)
  set(ECS3D_MANAGED_TESTS_ROOT "${CMAKE_BINARY_DIR}/ECS3DManagedTests")
  set(ECS3D_MANAGED_TESTS_CSPROJ "${CMAKE_CURRENT_SOURCE_DIR}/managed/ECS3DManagedTests.csproj")

  # Nothing here runs at CMake build time, only when ctest (directly, or through `check`) runs these tests. That
  # keeps a plain `cmake --build` from ever invoking a build-time `dotnet build` on the C# tree (AGENTS.md says never
  # to do that), and leaves nothing to chain into ECS3DManaged.cmake's serialized managed-assembly targets.
  # -p:BuildRoot isolates obj/bin under $(BuildRoot)obj/tests/ and $(BuildRoot)bin/tests/ (see
  # source/tests/managed/Directory.Build.props) from every other managed build in the tree, the same way
  # ecs3d_add_managed_assembly() isolates ScriptBridge/ECS3DNetTransport from each other and from a developer's own
  # `dotnet` invocations - the isolation CS0579 depends on.
  set(ECS3D_MANAGED_TESTS_ARGS
    -c Release
    -p:BuildRoot=${ECS3D_MANAGED_TESTS_ROOT}/
    --nologo
  )

  # A parallel ctest run starts tests in descending cost order. With no recorded timings (CI never has
  # them) the managed tests would otherwise start last and become the run's tail.
  function(ecs3d_add_managed_test name)
    add_test(NAME ${name} COMMAND ${DOTNET_EXE} ${ARGN})
    set_tests_properties(${name} PROPERTIES
      LABELS "managed"
      COST 1000
    )
  endfunction()

  if(ECS3D_COVERAGE)
    # One process, so the run leaves a single cobertura file. The collector ships with Microsoft.NET.Test.Sdk,
    # which the test project already references. The semicolon is escaped because this is a CMake list:
    # unescaped, it splits the collector argument in two.
    ecs3d_add_managed_test(ECS3DManagedTests
      test "${ECS3D_MANAGED_TESTS_CSPROJ}" ${ECS3D_MANAGED_TESTS_ARGS}
      --collect "Code Coverage\;Format=cobertura"
      --results-directory ${CMAKE_BINARY_DIR}/coverage/managed
    )
  else()
    # The loopback transport suites spend their time waiting on sockets and timeouts, and run one test at a time
    # because Transport's callbacks are process-wide statics. Separate processes let those waits overlap. The
    # project is built once, by a fixture, so the processes do not build over each other.
    ecs3d_add_managed_test(ECS3DManagedTests.Build
      build "${ECS3D_MANAGED_TESTS_CSPROJ}" ${ECS3D_MANAGED_TESTS_ARGS} --disable-build-servers
    )
    set_tests_properties(ECS3DManagedTests.Build PROPERTIES FIXTURES_SETUP ECS3DManagedBuild)

    set(ECS3D_MANAGED_TESTS_REST "")
    function(ecs3d_add_managed_shard name)
      set(filter "")
      foreach(class IN LISTS ARGN)
        list(APPEND filter "FullyQualifiedName~ECS3DManagedTests.${class}.")
        list(APPEND ECS3D_MANAGED_TESTS_REST "FullyQualifiedName!~ECS3DManagedTests.${class}.")
      endforeach()
      list(JOIN filter "|" filter)
      ecs3d_add_managed_test(${name}
        test "${ECS3D_MANAGED_TESTS_CSPROJ}" ${ECS3D_MANAGED_TESTS_ARGS} --no-build --filter "${filter}"
      )
      set_tests_properties(${name} PROPERTIES FIXTURES_REQUIRED ECS3DManagedBuild)
      set(ECS3D_MANAGED_TESTS_REST "${ECS3D_MANAGED_TESTS_REST}" PARENT_SCOPE)
    endfunction()

    ecs3d_add_managed_shard(ECS3DManagedTests.Heartbeat HeartbeatTests)
    ecs3d_add_managed_shard(ECS3DManagedTests.Loopback TcpBackendLoopbackTests WebSocketBackendLoopbackTests)

    # Everything no shard names, so a new test class runs without being listed here.
    list(JOIN ECS3D_MANAGED_TESTS_REST "&" ECS3D_MANAGED_TESTS_REST)
    ecs3d_add_managed_test(ECS3DManagedTests
      test "${ECS3D_MANAGED_TESTS_CSPROJ}" ${ECS3D_MANAGED_TESTS_ARGS} --no-build
      --filter "${ECS3D_MANAGED_TESTS_REST}"
    )
    set_tests_properties(ECS3DManagedTests PROPERTIES FIXTURES_REQUIRED ECS3DManagedBuild)
  endif()
endif()

# Builds the suite and runs it through CTest in one command. --test-dir keeps it to this suite rather
# than every test in the tree. --no-tests=error is the difference between a red build and a green one
# when nothing registers: ctest exits 0 on an empty test set, which is how this step reported success
# before the suite was wired up. COMMAND_EXPAND_LISTS is what splits the conditional --build-config into
# two arguments; without it the pair arrives as one semicolon-joined argument that ctest rejects. The
# suite runs in parallel because most of its time is per-process startup across the ~2,200 test cases,
# which the per-suite registration above cuts to one process per suite.
add_custom_target(check
  COMMAND ${CMAKE_CTEST_COMMAND} --test-dir "${CMAKE_CURRENT_BINARY_DIR}" --output-on-failure
    --no-tests=error --parallel "$<$<BOOL:$<CONFIG>>:--build-config;$<CONFIG>>"
  USES_TERMINAL
  VERBATIM
  COMMAND_EXPAND_LISTS
)

add_dependencies(check ${PROJECT_NAME})
