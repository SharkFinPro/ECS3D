# Slow tests: ones that step whole scenes or body simulations for seconds, generate the Terrain Basin tiles, start a
# server, or would keep a unit suite over 5 seconds. What they share with ECS3DTests comes from ECS3DTestSupport.
add_executable(ECS3DIntegrationTests
  BasinBenchmarkTest.cpp
  BouncinessLongTest.cpp
  CoinRushSamplePhysicsTest.cpp
  CollisionIslandTest.cpp
  ComponentFiniteValuesTest.cpp
  CylinderFlushContactTest.cpp
  CylinderPenetrationLongTest.cpp
  DefaultParticlesTest.cpp
  DefaultProjectTest.cpp
  DefaultTerrainCavesTest.cpp
  DefaultTerrainCavesPhysicsTest.cpp
  DefaultTerrainTest.cpp
  DefaultTerrainTilesTest.cpp
  DefaultTerrainTilesPhysicsTest.cpp
  DefaultWelcomePhysicsTest.cpp
  DefaultWelcomeTest.cpp
  EntryChangesEquivalenceTest.cpp
  FastBodyTest.cpp
  HingeJointCartTest.cpp
  HingeJointSolverTest.cpp
  MeshCheckLongTest.cpp
  MeshCutLongTest.cpp
  MeshDropTest.cpp
  MeshFacesLongTest.cpp
  MeshGapTest.cpp
  MeshLipTest.cpp
  MeshOracleShapes.cpp
  MeshOracleTest.cpp
  MeshPhysicsLedgeLongTest.cpp
  MeshPhysicsLongTest.cpp
  MeshRimLongTest.cpp
  MeshSeamTest.cpp
  MeshSideContactLongTest.cpp
  MeshSmallBodyTest.cpp
  MeshThrowLongTest.cpp
  MeshValleyTest.cpp
  ModelThumbnailLongTest.cpp
  ObjectClipboardLongTest.cpp
  PhysicsCombinationLongTest.cpp
  PhysicsGenericRestingParityTest.cpp
  PhysicsGenericRestingShapesTest.cpp
  PhysicsMaterialContactTest.cpp
  PhysicsPlaygroundSamplePhysicsTest.cpp
  PhysicsPlaygroundSamplePyramidTest.cpp
  PhysicsPlaygroundSampleRaceTest.cpp
  PhysicsSlopeStackTest.cpp
  PhysicsStackingTest.cpp
  PhysicsTippingTest.cpp
  PhysicsTwoBodyTest.cpp
  ProjectCheckerLongTest.cpp
  RetainedSubmissionsRandomTest.cpp
  RigidBodyAxisLockLongTest.cpp
  RigidBodyKinematicSleepTest.cpp
  RigidBodyKinematicTest.cpp
  SceneQueryTreeLongTest.cpp
  ShapeQueryRandomLongTest.cpp
  StaticMeshShapeQueryTest.cpp
  StaticMeshShapeRandomTest.cpp
  TerrainContactTest.cpp
  TerrainFormatTest.cpp
  TerrainGateTest.cpp
  TerrainMeasurementTest.cpp
  TerrainPhysicsTest.cpp
  TerrainPredictionTest.cpp
  TerrainRaycastTest.cpp
  TerrainRedistanceLongTest.cpp
  TerrainRestingTest.cpp
  TerrainSamplingTest.cpp
  TerrainSeamNormalsTest.cpp
  TextureThumbnailsTest.cpp
  TriangleMeshLongTest.cpp
  WelcomeSoundsTest.cpp
  WireTruncationSweepTest.cpp
  DefaultTerrainTilesFixture.h
  MeshOracleShapes.h
  PhysicsGenericRestingFixtures.h
  ../ProcessCpuClock.h
)

# These are the long tests, so a parallel run starts them ahead of the unit suite.
ecs3d_add_test_setup(ECS3DIntegrationTests integration 100)

# Runs a real server and two ECS3DTestPlayer processes, in the builds that have the player (see ../player).
if(TARGET ECS3DTestPlayer)
  target_sources(ECS3DIntegrationTests PRIVATE ScriptedPlayersTest.cpp)
  target_compile_definitions(ECS3DIntegrationTests PRIVATE
    ECS3D_TEST_SERVER="$<TARGET_FILE:ECS3DServer>"
    ECS3D_TEST_PLAYER="$<TARGET_FILE:ECS3DTestPlayer>"
    ECS3D_TEST_DOTNET="${DOTNET_EXE}"
  )
  add_dependencies(ECS3DIntegrationTests ECS3DServer ECS3DTestPlayer)
endif()
