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
  Base64Test.cpp
  AudioListenerSelectionTest.cpp
  AudioListenerTest.cpp
  AudioOneShotTest.cpp
  AudioSourceTest.cpp
  EntryChangesTest.cpp
  EnvironmentTest.cpp
  BackgroundReadsTest.cpp
  BadMessageLimiterTest.cpp
  BouncinessTest.cpp
  BoundsTreeTest.cpp
  ColliderPersistenceTest.cpp
  ColliderCacheTest.cpp
  ClipboardTextTest.cpp
  ComponentClipboardInspectorTest.cpp
  ComponentClipboardTest.cpp
  ComponentSnapshotTest.cpp
  ColliderBoundsTest.cpp
  CapsuleColliderTest.cpp
  CoinRushSampleTest.cpp
  CoinRushTestHelpers.h
  CapsuleGizmoTest.cpp
  CapsuleNarrowPhaseTest.cpp
  CapsulePhysicsTest.cpp
  CapsuleRestingTest.cpp
  CapsuleRollingTest.cpp
  CapsuleSceneQueryTest.cpp
  CylinderColliderTest.cpp
  CylinderPenetrationTest.cpp
  CylinderGizmoTest.cpp
  CylinderNarrowPhaseTest.cpp
  CylinderPhysicsTest.cpp
  CylinderRollingTest.cpp
  CylinderSceneQueryTest.cpp
  ComponentLookupTest.cpp
  ChecksumScheduleTest.cpp
  CameraCutTest.cpp
  CameraRangeTest.cpp
  CameraSelectionTest.cpp
  FixedJointTest.cpp
  ParticleEffectTest.cpp
  AnimationTransitionTest.cpp
  AnimationPlaybackTest.cpp
  AnimationPoseTest.cpp
  AnimationTimelineTest.cpp
  AnimatorClipChoicesTest.cpp
  AnimatorBindingsTest.cpp
  AnimatorEditTest.cpp
  AnimatorPreviewTest.cpp
  AnimatorTest.cpp
  SkeletonTest.cpp
  SkeletonMatchTest.cpp
  AnimationClipTest.cpp
  AnimationCodecTest.cpp
  ClipEventsTest.cpp
  AnimationAssetDetailsTest.cpp
  AnimationAssetsTest.cpp
  RagdollCodecTest.cpp
  RagdollStarterTest.cpp
  RagdollTest.cpp
  RagdollAssetTest.cpp
  RagdollEditsTest.cpp
  BoneTransformTest.cpp
  PoseMathTest.cpp
  HingeJointFixtures.h
  KinematicFixtures.h
  HingeJointLimitsTest.cpp
  HingeJointRowsTest.cpp
  HingeJointTest.cpp
  HingeJointEditorTest.cpp
  HingeJointInspectorTest.cpp
  ComponentRegistryTest.cpp
  AssetBroadcastTest.cpp
  AssetRegistryTest.cpp
  ParticleEffectAssetTest.cpp
  AssetDragDropTest.cpp
  UndoRequestGateTest.cpp
  ConsoleViewTest.cpp
  KeyHoldRepeatTest.cpp
  ChordKeyFilterTest.cpp
  AssetReferencesTest.cpp
  AssetWireTypeTest.cpp
  UnsavedChangesTest.cpp
  ModalPopupsTest.cpp
  AssetFilterTest.cpp
  AssetGridRowsTest.cpp
  AssetImportTest.cpp
  AssetRemovalTest.cpp
  ConsolePanelLayoutTest.cpp
  SettingsPanelLayoutTest.cpp
  FrameBudgetTest.cpp
  HiddenSceneWalksTest.cpp
  FramePacingNotesTest.cpp
  DashedBoxLayoutTest.cpp
  AccentSliderLayoutTest.cpp
  GuiComponentsTest.cpp
  ObjectClipboardPanelTest.cpp
  ObjectClipboardTest.cpp
  ObjectTreeDragTest.cpp
  ObjectTreeMoveTest.cpp
  ObjectTreeOrderTest.cpp
  ObjectTreeRowCullingTest.cpp
  ObjectTreeSearchPanelTest.cpp
  ObjectTreeSearchTest.cpp
  OutlineColorsTest.cpp
  ComponentEditTest.cpp
  MissedComponentEditLogTest.cpp
  ComponentVariableTest.cpp
  ConstantMotionBindingsTest.cpp
  ConstantMotionSegmentsTest.cpp
  ConstantMotionTest.cpp
  ConstantMotionViewTest.cpp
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
  MeshGizmoCacheTest.cpp
  MeshMotionTest.cpp
  HullVerificationTest.cpp
  NonFiniteValuesTest.cpp
  FiniteRendererValuesTest.cpp
  EditHistoryRoundTripTest.cpp
  EditHistoryRoundTripSubtreeTest.cpp
  EditHistorySubtreeTest.cpp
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
  SceneQueryTreeTest.cpp
  ShapeQueryRandomTest.cpp
  ShapeQueryTest.cpp
  ColliderWorldTransformTest.cpp
  StaticMeshColliderTest.cpp
  StaticMeshInspectorTest.cpp
  StaticMeshQueryTest.cpp
  StaticMeshQueryTestHelpers.h
  StaticMeshRebuildTest.cpp
  StaticMeshSphereQueryTest.cpp
  StoredComponentTest.cpp
  TriangleMeshTest.cpp
  RotationConventionTest.cpp
  TransformHierarchyTest.cpp
  ColliderBindingsTest.cpp
  ColliderOffsetMigrationTest.cpp
  ColliderOffsetTest.cpp
  WorldBindingsTest.cpp
  ModelFileReferencesTest.cpp
  ModelFramingTest.cpp
  WorldDestroyTest.cpp
  WorldQueryBindingsTest.cpp
  WorldSceneBindingsTest.cpp
  MeshCheckTest.cpp
  ModelImportCheckTest.cpp
  ProjectErrorListTest.cpp
  ModelRendererBindingsTest.cpp
  ModelPreloadTest.cpp
  ModelThumbnailTest.cpp
  ModelSurfaceTest.cpp
  ModelSkeletonTest.cpp
  TransformRigidBodyBindingsTest.cpp
  PhysicsCombinationTest.cpp
  RiggedModelAssetsTest.cpp
  RiggedModelKindsTest.cpp
  RigEditsTest.cpp
  RigImportFlowTest.cpp
  RigImportTest.cpp
  RigidBodyAxisLockDataTest.cpp
  RigidBodyAxisLockTest.cpp
  RigidBodyCenterOfMassTest.cpp
  RigidBodyDampingTest.cpp
  ObjectHandlesTest.cpp
  LightRendererTest.cpp
  LiveComponentFieldsTest.cpp
  ParticleEmitterTest.cpp
  ParticleEmitterInspectorTest.cpp
  LightRendererBindingsTest.cpp
  ParticleEmitterBindingsTest.cpp
  AudioSourceBindingsTest.cpp
  AudioListenerBindingsTest.cpp
  EnvironmentBindingsTest.cpp
  PostProcessingBindingsTest.cpp
  PlayerControllerBindingsTest.cpp
  PlaySoundTest.cpp
  SoundPreloadTest.cpp
  LogTest.cpp
  LogFilterTest.cpp
  LogBindingsTest.cpp
  ScriptFieldAssetTest.cpp
  ScriptFieldColorTest.cpp
  ScriptFieldDescriptionTest.cpp
  ScriptFaultFeedTest.cpp
  ScriptFaultViewTest.cpp
  ScriptFaultWireTest.cpp
  ScriptFieldEditTest.cpp
  ScriptDirectoriesTest.cpp
  ScriptFieldLabelTest.cpp
  ScriptFieldListTest.cpp
  ScriptFieldWidgetsTest.cpp
  ScriptHierarchyTest.cpp
  AttachedScriptsTest.cpp
  AudioBenchmarkTest.cpp
  AudioClipCacheTest.cpp
  AudioClipTest.cpp
  AudioEngineTest.cpp
  StaApartmentTest.cpp
  AudioParamsTest.cpp
  AudioPlaybackTest.cpp
  AudioSettingsTest.cpp
  AudioSpatialTest.cpp
  AudioSystemTest.cpp
  AudioTestHelpers.h
  ScriptClassAssetsTest.cpp
  ScriptSystemLifecycleTest.cpp
  ScriptSystemFaultsTest.cpp
  ScriptSystemSceneChangeTest.cpp
  ScriptSystemSceneScriptTest.cpp
  ScriptSystemOrphanSweepTest.cpp
  ScriptSystemSceneEventsTest.cpp
  ScriptSystemSpawnTest.cpp
  ScriptSystemFieldsAndReloadTest.cpp
  ScriptSystemTickNeedsTest.cpp
  ScriptTickBenchmarkTest.cpp
  ScriptTimesTest.cpp
  UnresolvedScriptsTest.cpp
  ScriptBindingGapsTest.cpp
  ScriptedPlayerTest.cpp
  CollisionContactTest.cpp
  CollisionEventFeedTest.cpp
  CollisionEventTest.cpp
  CollisionLoopFailureTest.cpp
  CollisionProfileTest.cpp
  ContactSolverTest.cpp
  CompoundBodyCollisionTest.cpp
  CompoundFlushTest.cpp
  SettingsStoreTest.cpp
  RecentProjectsTest.cpp
  RecentProjectRecordingTest.cpp
  RefusalLogTest.cpp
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
  TexturePreviewTest.cpp
  ThumbnailAtlasTest.cpp
  ThumbnailDecoderTest.cpp
  AtlasPageWriterTest.cpp
  ThumbnailWorkerTest.cpp
  LightGizmoVisibilityTest.cpp
  LightPlacementTest.cpp
  AnimationSystemTest.cpp
  ParticleLifetimeSystemTest.cpp
  ParticlePlaybackTest.cpp
  ParticleDescriptionTest.cpp
  EditorConnectionStateTest.cpp
  PlayControlsTest.cpp
  SceneStatusLayoutTest.cpp
  EditorTitleBarLayoutTest.cpp
  DockLayoutFitTest.cpp
  DropFlowTest.cpp
  ObjectReferenceTest.cpp
  DefaultDockLayoutTest.cpp
  GlmConventionsTest.cpp
  GridVisibilityTest.cpp
  OrbitCameraTest.cpp
  GizmoVisibilityTest.cpp
  EditorViewportSettingsTest.cpp
  ClientDisplaySettingsTest.cpp
  FramePacingSettingsTest.cpp
  GraphicsQualityConversionTest.cpp
  GraphicsQualityPresetTest.cpp
  GraphicsQualitySettingsTest.cpp
  InterpolationSettingsTest.cpp
  PostProcessingSettingsTest.cpp
  PostProcessingConversionTest.cpp
  PostProcessingBlendTest.cpp
  PostProcessingTest.cpp
  RenderingSettingsTest.cpp
  RenderLimitsTest.cpp
  RenderQualitySettingsTest.cpp
  RenderQualityConversionTest.cpp
  SkyConversionTest.cpp
  FogConversionTest.cpp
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
  SeparationTurnTest.cpp
  SerializationRoundTripTest.cpp
  ProjectSerializerLogTest.cpp
  ObjectIdsTest.cpp
  StateDeltaTest.cpp
  TransformWireTest.cpp
  StateDeltaPartsTest.cpp
  StateDeltaStreamTest.cpp
  TransformInterpolatorTest.cpp
  StatusPayloadTest.cpp
  SceneCarryTest.cpp
  SceneDeleteTest.cpp
  SceneLoadingTest.cpp
  SceneManagerTest.cpp
  SceneRenameTest.cpp
  ScenePreviewRequestsTest.cpp
  ScenePreviewTest.cpp
  ScenePreviewWireTest.cpp
  SceneScriptListTest.cpp
  SceneScriptEditTest.cpp
  SceneScriptUndoTest.cpp
  SceneScriptsPanelTest.cpp
  ScenePreviewBoxLayoutTest.cpp
  ScenePreviewControlTest.cpp
  ScenePreviewOverlayTest.cpp
  AssetNameFieldTest.cpp
  AssetNamingTest.cpp
  AssetCreateFlowTest.cpp
  ParticleEffectEditsTest.cpp
  ParticleCurveEditTest.cpp
  ParticlePreviewControlsTest.cpp
  ClipPreviewClockTest.cpp
  PreviewRenderGateTest.cpp
  ObjectNameFieldTest.cpp
  PrefabTest.cpp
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
  RendererTimingsTest.cpp
  InertiaTensorBehaviorTest.cpp
  InertiaTensorTests.cpp
  PhysicsIntegrationTest.cpp
  PhysicsLandingTest.cpp
  PhysicsSlopeTest.cpp
  FirstPersonTemplateTest.cpp
  FirstPersonTemplateAssetsTest.cpp
  PhysicsPlaygroundSampleTest.cpp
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
  MeshContactCasesTest.cpp
  MeshContactFixtures.h
  MeshContactTest.cpp
  MeshCutTest.cpp
  MeshFacesTest.cpp
  MeshFixtures.h
  MeshGeometry.h
  MeshPhysicsGroundTest.cpp
  MeshPhysicsLedgeTest.cpp
  MeshPhysicsTest.cpp
  MeshSideContactTest.cpp
  MeshRimTest.cpp
  MeshBodyTest.cpp
  MeshThrowTest.cpp
  MeshTouchTest.cpp
  MeshWorld.h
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
  TerrainGeneratorsTest.cpp
  TerrainMaterialRemapTest.cpp
  TerrainMaterialRestoreTest.cpp
  TerrainOpsTest.cpp
  TerrainPaletteBindingTest.cpp
  TerrainPaletteEditorTest.cpp
  TerrainPalettePendingTest.cpp
  TerrainPaletteTest.cpp
  TerrainPaletteUndoApplyTest.cpp
  TerrainPlaySnapshotTest.cpp
  TerrainProjectLoadTest.cpp
  TerrainProjectSaveTest.cpp
  TerrainRaycastLastLayerTest.cpp
  TerrainReadoutTest.cpp
  TerrainRedistanceTest.cpp
  TerrainRegionFormatTest.cpp
  TerrainRemapCommandTest.cpp
  TerrainRemapEditTest.cpp
  TerrainRemapFlowFixtures.h
  TerrainRemapUndoTest.cpp
  TerrainRestingFixtures.h
  TerrainReplicationTest.cpp
  TerrainRuntimeCreateTest.cpp
  TerrainSceneQueryTest.cpp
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
  TimelineCodecTest.cpp
  TimelineTracksTest.cpp
  ProjectCheckerTest.cpp
  ProjectChecksumTest.cpp
  ProjectFieldReferenceTest.cpp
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
  PhysicsSleepTest.cpp
  PhysicsFrictionHoldTest.cpp
  PhysicsMaterialAssetTest.cpp
  PhysicsMaterialEditsTest.cpp
  PhysicsMaterialUseTest.cpp
  EmptyTemplateTest.cpp
  DefaultShapesTest.cpp
  ShapeDropTest.cpp
  RuntimeComponentTest.cpp
  ScriptComponentOpsTest.cpp
  ObjectComponentsChangedTest.cpp
  RuntimeObjectTest.cpp
  ObjectHierarchyTest.cpp
  MixedFieldNamingTest.cpp
  MixedWidgetTest.cpp
  MultiEditGestureTest.cpp
  MultiSelectEditTest.cpp
  ObjectManagerLifecycleTest.cpp
  ObjectManagerInstantiationTest.cpp
  ObjectManagerLookupTest.cpp
  ObjectJournalTest.cpp
  ObjectManagerScriptPassTest.cpp
  ObjectsWithComponentTest.cpp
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
  CursorLockReplicationTest.cpp
  CursorLockTest.cpp
  InputStateTest.cpp
  InputUtilsBindingsTest.cpp
  KeyEventLogTest.cpp
  ScriptKeyEnumTest.cpp
  PlayerSlotsTest.cpp
  PlayerVisibilityTest.cpp
  WireTypesTest.cpp
  WireTruncation.h
  WireTruncationFixtures.h
  MessageQueueTest.cpp
  FailedAssetListTest.cpp
  MissingAssetFallbackTest.cpp
  RenderComponentsTest.cpp
  RenderSceneCacheTest.cpp
  RetainedSubmissionsFixtures.h
  RetainedSubmissionsTest.cpp
  LiveObjectTrackerTest.cpp
  SubmissionBatchTest.cpp
  TransformPushGateTest.cpp
  TransportLogTest.cpp
  SharedAssetLoadsTest.cpp
  SmokeTest.cpp
  TestPrinters.h
  TestScene.h
  EditHistoryFixtures.h
  ObjectManagerFixtures.h
  SceneEditFixtures.h
  EditBroadcastFixtures.h
  RecordEditsFixtures.h
  GizmoFixtures.h
  PhysicsTestHelpers.h
  TerrainFilesFixtures.h
  TerrainFormatFixtures.h
  TerrainStreamerFixtures.h
  TerrainRaycastFixtures.h
  MeshRimFixtures.h
  ObjectClipboardFixtures.h
  ShapeQueryRandomFixtures.h
  MeshCutFixtures.h
  MeshThrowFixtures.h
  MeshPhysicsFixtures.h
  BouncinessFixtures.h
  CylinderPenetrationFixtures.h
  ModelThumbnailFixtures.h
  SceneQueryTreeFixtures.h
  MeshCheckFixtures.h
  RigidBodyAxisLockFixtures.h
  ProjectCheckerFixtures.h
  PhysicsCombinationFixtures.h
  MeshSideContactFixtures.h
  TerrainRedistanceFixtures.h

  # What is left here needs ImGui. Everything else headless is in the *Core libraries.

  # The real handler, driven by HingeJointEditorTest.
  ../libs/editor/ComponentEditor.cpp
  ../libs/editor/components/HingeJointEditor.cpp
  ../libs/editor/components/AnimatorPreviewControls.cpp

  # Drawn by ScriptFieldWidgetsTest, which stands in for the asset slot and its renderer.
  ../libs/editor/components/ScriptEditor.cpp

  # ImGui's core is backend-free and needs no window or GPU, so it compiles in with the Objects panel, the Inspector's
  # object view, the viewport gizmo and its ImGui renderer to let the suite drive real frames headlessly. The glfw and
  # Vulkan backends stay out.
  # A library holding these would have to link the imgui target, which brings Vulkan and glfw.
  ../libs/editor/ImGuiGizmoRenderer.cpp
  ../libs/editor/ObjectInspector.cpp
  ../libs/editor/ObjectIcon.cpp
  ../libs/editor/ObjectGUIManager.cpp
  ../libs/editor/ViewportGizmo.cpp
  ${ECS3D_IMGUI_SOURCES}

  # The engine's validator, which checks that every loadable particle layer is accepted by the renderer.
  ${ECS3D_VULKANENGINE_SOURCE_DIR}/source/components/assets/particleSystems/ParticleEmitterDescription.cpp
)


# VulkanEngine finds stb (vcpkg's port) or fetches it, and caches the headers' directory either way, whichever
# directory scope that happened in.
if(NOT VKE_STB_INCLUDE_DIR)
  message(FATAL_ERROR "VulkanEngine did not provide stb; ECS3DTests needs it for the tests that read and write images")
endif()
set(ECS3D_STB_SOURCE_DIR "${VKE_STB_INCLUDE_DIR}")

add_subdirectory(player)

# The renderer's resolution and sample count headers use Vulkan's types. Headers only: nothing links the loader.
find_package(Vulkan REQUIRED)

# What ECS3DTests and ECS3DIntegrationTests share, compiled once for both.
add_library(ECS3DTestSupport STATIC
  TestScene.cpp

  # The engine's headless surface extractor and chunk grid, so the tests can mesh terrain exactly as the renderer does.
  ${ECS3D_VULKANENGINE_SOURCE_DIR}/source/components/assets/volume/MarchingCubesExtractor.cpp
  ${ECS3D_VULKANENGINE_SOURCE_DIR}/source/components/assets/volume/VolumeChunking.cpp
)

target_include_directories(ECS3DTestSupport PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${ECS3D_STB_SOURCE_DIR}
  ${ECS3D_IMGUI_SOURCE_DIR}
  ${ECS3D_VULKANENGINE_INCLUDE}
  # VulkanEngine's files include each other by paths rooted at its source/ directory, which the engine target
  # exports; the tests compile engine sources without linking it, so this adds that root itself.
  ${ECS3D_VULKANENGINE_SOURCE_DIR}/source
  ${Vulkan_INCLUDE_DIRS}
)

# The *Core and ClrHelp libraries are the headless parts of the code. Do not link their parents, which would bring
# CoreCLR hosting, the C# assemblies or Vulkan into the suite.
target_link_libraries(ECS3DTestSupport PUBLIC
  ECS3DData
  ECS3DClrHelp
  ECS3DEditorCore
  ECS3DNetCore
  ECS3DRenderCore
  ECS3DScriptingCore
  ECS3DServerCore
  ECS3DLog
  ECS3DNetProtocol
  ECS3DProfile
  ECS3DSettings
  ECS3DAudio
  ECS3DSim
  ECS3DTestPlayerCore
  GTest::gtest
  Threads::Threads
)

# The suite is hundreds of small translation units, which makes up most of a Release build's compile time, and
# the code it runs hot lives in the libraries it links, which stay optimized. The tests themselves are compiled
# without optimization in Release, where the optimizer would otherwise cost about a third of each unit's time.
# The flags variables are directory scoped, so this has to precede add_subdirectory(integration).
if (MSVC)
  # cl warns (D9025) when /Od is added on top of the /O2 the Release flags already carry, so drop that first.
  string(REGEX REPLACE "/O[12bdistxy]+" "" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
  string(REGEX REPLACE "/O[12bdistxy]+" "" CMAKE_CXX_FLAGS_RELWITHDEBINFO "${CMAKE_CXX_FLAGS_RELWITHDEBINFO}")
endif()

function(ecs3d_disable_test_optimization target)
  target_compile_options(${target} PRIVATE
    $<$<AND:$<CONFIG:Release>,$<CXX_COMPILER_ID:MSVC>>:/Od>
    $<$<AND:$<CONFIG:Release>,$<NOT:$<CXX_COMPILER_ID:MSVC>>>:-O0>
  )
endfunction()

ecs3d_disable_test_optimization(ECS3DTestSupport)

include(GoogleTest)

# Under the sanitize and coverage presets every process pays a large fixed startup cost (the sanitizer
# runtime, coverage counters), so one process per case spends most of the run starting up. In that mode
# each executable registers one CTest test per GoogleTest suite instead, and the cases of a suite share a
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

# The setup every GoogleTest executable needs. Its CTest entries are labeled `label`; a parallel ctest run with no
# recorded timings starts the entries with the higher `cost` first.
function(ecs3d_add_test_setup target label cost)
  target_link_libraries(${target} PRIVATE ECS3DTestSupport GTest::gtest_main)

  # Kept out of bin/, which is the shipped executable layout.
  set_target_properties(${target} PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests
    RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/tests
    RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/tests
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${CMAKE_BINARY_DIR}/tests
  )

  ecs3d_disable_test_optimization(${target})

  # PresetsTest and AgentDocsTest read CMakePresets.json and the agent docs from the repo root, which is
  # CMAKE_SOURCE_DIR since these directories are only added when ECS3D is top-level.
  target_compile_definitions(${target} PRIVATE ECS3D_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

  # Same UTF-8 code page as the apps (the helper is defined by apps/CMakeLists.txt, which is added first).
  ecs3d_add_utf8_manifest(${target})

  if(ECS3D_TEST_PER_SUITE)
    # Multi-config generators get one file per configuration, picked by the configuration ctest runs with
    # (-C, which the check target passes). A single-config build uses one fixed name, since ctest run
    # without -C leaves CTEST_CONFIGURATION_TYPE empty.
    if(CMAKE_CONFIGURATION_TYPES)
      set(suitesFile "${CMAKE_CURRENT_BINARY_DIR}/${target}_suites_$<CONFIG>.cmake")
      set(suffix "_\${CTEST_CONFIGURATION_TYPE}")
    else()
      set(suitesFile "${CMAKE_CURRENT_BINARY_DIR}/${target}_suites.cmake")
      set(suffix "")
    endif()

    # Same 120 second allowance as DISCOVERY_TIMEOUT in the per-case branch below, for the same reason. The
    # working directory is gtest_discover_tests' default, so both modes run tests from the same place.
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND}
        -D "TEST_EXECUTABLE=$<TARGET_FILE:${target}>"
        -D "OUTPUT_FILE=${suitesFile}"
        -D "WORKING_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}"
        -D "TEST_ENVIRONMENT=${ECS3D_TEST_ENVIRONMENT}"
        -D "TEST_LABEL=${label}"
        -D "TEST_COST=${cost}"
        -D "TIMEOUT=120"
        -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/cmake/RegisterTestSuites.cmake"
      BYPRODUCTS "${suitesFile}"
      COMMENT "Registering ${target} test suites"
      VERBATIM
    )

    # Before the first build the file does not exist, so ctest sees a failing placeholder test that
    # says the suite is not built.
    set(includeFile "${CMAKE_CURRENT_BINARY_DIR}/${target}_suites_include.cmake")
    file(WRITE "${includeFile}"
      "set(suitesFile \"${CMAKE_CURRENT_BINARY_DIR}/${target}_suites${suffix}.cmake\")\n"
      "if(EXISTS \"\${suitesFile}\")\n"
      "  include(\"\${suitesFile}\")\n"
      "else()\n"
      "  add_test(${target}_NOT_BUILT ${target}_NOT_BUILT)\n"
      "endif()\n")
    set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "${includeFile}")
  else()
    # DISCOVERY_TIMEOUT is raised from the five second default because discovery runs the freshly linked test
    # binary to list its cases, and a cold Windows Debug executable with a large PDB can spend longer than
    # that just starting. It surfaces as the *build* failing with "Process terminated due to timeout" and no
    # output, which reads like a test hanging rather than a binary that had not finished loading - and it is
    # borderline rather than deterministic, so it comes and goes with the size of the suite.
    gtest_discover_tests(${target} DISCOVERY_TIMEOUT 120
      PROPERTIES ENVIRONMENT "${ECS3D_TEST_ENVIRONMENT}" LABELS "${label}" COST ${cost})
  endif()
endfunction()

ecs3d_add_test_setup(${PROJECT_NAME} unit 0)

# The slow tests. The native ones have their own executable, so a build that does not run them does not compile them
# either. The option also registers the managed tests, below.
option(ECS3D_INTEGRATION_TESTS "Build and register ECS3DIntegrationTests and register the managed tests" ON)
if(ECS3D_INTEGRATION_TESTS)
  add_subdirectory(integration)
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
set_tests_properties(ECS3DTestSuiteRegistration PROPERTIES LABELS "unit")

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
set_tests_properties(ECS3DVcpkgManifest PROPERTIES LABELS "unit")

# Runs FindDotnet.cmake against a fake dotnet, since the machine's own SDK only ever passes the check.
add_test(
  NAME ECS3DDotnetVersion
  COMMAND ${CMAKE_COMMAND}
    -D "MODULE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/../libs/clrHost/cmake"
    -D "WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/dotnet-version"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/DotnetVersionTest.cmake"
)
set_tests_properties(ECS3DDotnetVersion PROPERTIES LABELS "unit")

# Ninja and Makefile configures emit compile_commands.json when the top-level project enables the export.
# sha256sum fails on a missing file and prints one short line, unlike cat of a multi-megabyte database.
if(CMAKE_EXPORT_COMPILE_COMMANDS AND CMAKE_GENERATOR MATCHES "^(Ninja|Unix Makefiles)$")
  add_test(
    NAME ECS3DCompileCommandsExported
    COMMAND ${CMAKE_COMMAND} -E sha256sum "${CMAKE_BINARY_DIR}/compile_commands.json"
  )
  set_tests_properties(ECS3DCompileCommandsExported PROPERTIES LABELS "unit")
endif()

# The managed (C#) test project, run through `dotnet test` rather than a native executable - registered
# as its own CTest test so `check` (and CI) covers the managed assemblies the same way it covers the
# native ones. Registered only with the integration tests, since each entry is long. Guarded on DOTNET_EXE
# (set by find_package(Dotnet REQUIRED), which every managed-assembly-owning lib already pulls in via
# clrHost/cmake/loadCS.cmake by the time this directory is processed - libs/ is added before tests/ in
# source/CMakeLists.txt) rather than unconditionally, mirroring how the suite above is gated on
# BUILD_TESTING: a configure that somehow never reached the managed toolchain skips this test instead of
# failing here on an unset DOTNET_EXE.
if(DOTNET_EXE AND ECS3D_INTEGRATION_TESTS)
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
      LABELS "integration;managed"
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

# Builds the configured suites and runs them through CTest in one command. --test-dir keeps it to these rather
# than every test in the tree. --no-tests=error is the difference between a red build and a green one
# when nothing registers: ctest exits 0 on an empty test set, which is how this step reported success
# before the suite was wired up. COMMAND_EXPAND_LISTS is what splits the conditional --build-config into
# two arguments; without it the pair arrives as one semicolon-joined argument that ctest rejects. The
# tests run in parallel because most of their time is per-process startup across the ~5,600 test cases,
# which the per-suite registration above cuts to one process per suite.
add_custom_target(check
  COMMAND ${CMAKE_CTEST_COMMAND} --test-dir "${CMAKE_CURRENT_BINARY_DIR}" --output-on-failure
    --no-tests=error --parallel "$<$<BOOL:$<CONFIG>>:--build-config;$<CONFIG>>"
  USES_TERMINAL
  VERBATIM
  COMMAND_EXPAND_LISTS
)

add_dependencies(check ${PROJECT_NAME})
if(ECS3D_INTEGRATION_TESTS)
  add_dependencies(check ECS3DIntegrationTests)
endif()
