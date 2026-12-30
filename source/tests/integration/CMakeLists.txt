# Tests that step whole scenes or body simulations for seconds, generate the Terrain Basin tiles, or start a
# server. What they share with ECS3DTests comes from ECS3DTestSupport.
add_executable(ECS3DIntegrationTests
  BasinBenchmarkTest.cpp
  CoinRushSamplePhysicsTest.cpp
  CollisionIslandTest.cpp
  DefaultTerrainCavesTest.cpp
  DefaultTerrainCavesPhysicsTest.cpp
  DefaultTerrainTilesTest.cpp
  DefaultTerrainTilesPhysicsTest.cpp
  DefaultWelcomePhysicsTest.cpp
  FastBodyTest.cpp
  PhysicsGenericRestingParityTest.cpp
  PhysicsGenericRestingShapesTest.cpp
  PhysicsPlaygroundSamplePhysicsTest.cpp
  PhysicsPlaygroundSamplePyramidTest.cpp
  PhysicsPlaygroundSampleRaceTest.cpp
  PhysicsSlopeStackTest.cpp
  PhysicsStackingTest.cpp
  PhysicsTippingTest.cpp
  PhysicsTwoBodyTest.cpp
  TerrainGateTest.cpp
  TerrainMeasurementTest.cpp
  TerrainPhysicsTest.cpp
  TerrainPredictionTest.cpp
  TerrainRestingTest.cpp
  TerrainSeamNormalsTest.cpp
  DefaultTerrainTilesFixture.h
  PhysicsGenericRestingFixtures.h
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
