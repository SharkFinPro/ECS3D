# Tests that step whole scenes or body simulations for seconds, or generate a whole built-in terrain. What they share
# with ECS3DTests comes from ECS3DTestSupport.
add_executable(ECS3DIntegrationTests
  BasinBenchmarkTest.cpp
  CoinRushSamplePhysicsTest.cpp
  CollisionIslandTest.cpp
  DefaultTerrainTest.cpp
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
  ProcessCpuClock.h
)

# These are the long tests, so a parallel run starts them ahead of the unit suite.
ecs3d_add_test_setup(ECS3DIntegrationTests integration 100)
