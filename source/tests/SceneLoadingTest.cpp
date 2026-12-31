#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "SceneLoading.h"
#include "TerrainSurfacePlan.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/Terrain.h"
#include "terrain/TerrainStore.h"

#include <glm/vec3.hpp>
#include <memory>
#include <optional>
#include <uuid.h>

namespace {
  const auto terrainUUID = uuids::uuid::from_string("11111111-1111-1111-1111-111111111111").value();

  // A chunk is 32 voxels of 2.5 world units, so 80 units a side.
  constexpr float voxelSize = 2.5f;
  constexpr terrain::ChunkCoord nearChunk{ 0, 0, 0 };
  constexpr terrain::ChunkCoord farChunk{ 20, 0, 0 };

  struct World {
    std::shared_ptr<ComponentRegistry> registry = std::make_shared<ComponentRegistry>();
    ObjectManager objects;
    terrain::TerrainStore store;
    float pending = 0.0f;
    int queries = 0;
    glm::vec3 queriedPoint{ 0.0f };

    World()
      : objects(registry)
    {
      registerDataComponents(*registry);
    }

    void addTerrain(const uint32_t chunkCount, const glm::vec3& position = glm::vec3(0.0f))
    {
      store.create({ .uuid = terrainUUID, .voxelSize = voxelSize, .chunkCount = chunkCount });

      const auto object = std::make_shared<Object>("Terrain");
      object->getComponent<Transform>(ComponentType::transform)->setPosition(position);
      const auto component = std::make_shared<Terrain>();
      component->setTerrainUUID(terrainUUID);
      object->addComponent(component);
      objects.addObject(object);
    }

    void receive(const terrain::ChunkCoord coord)
    {
      store.setChunk(terrainUUID, coord, terrain::TerrainChunk::uniform(-1, 0), 1);
    }

    [[nodiscard]] SceneLoadingStatus status(const glm::vec3& camera = glm::vec3(0.0f),
                                            const StreamFocuses& focuses = {})
    {
      return sceneLoadingStatus(objects, store, camera, focuses,
                                [this](const uuids::uuid&, const terrain::SampleBox&, const glm::vec3 point, float) {
                                  ++queries;
                                  queriedPoint = point;
                                  return pending;
                                });
    }
  };

  struct FakeClock {
    std::shared_ptr<double> now = std::make_shared<double>(100.0);

    [[nodiscard]] LoadingGate gate() const
    {
      return LoadingGate([time = now] { return *time; });
    }
  };

  constexpr SceneLoadingStatus ready{ true, 1.0f, false };
  constexpr SceneLoadingStatus notReady{ false, 0.5f, false };
  constexpr SceneLoadingStatus noPlayerYet{ true, 1.0f, true };

  const auto heldScene = uuids::uuid::from_string("22222222-2222-2222-2222-222222222222").value();
  const auto otherScene = uuids::uuid::from_string("33333333-3333-3333-3333-333333333333").value();

  // A gate that loaded its join, with a stream focus.
  LoadingGate loadedGate(const FakeClock& clock)
  {
    auto gate = clock.gate();
    gate.begin();
    gate.snapshotApplied({ { terrainUUID, glm::vec3(1.0f) } });
    gate.update(ready);
    gate.update(ready);

    return gate;
  }
}

TEST(SceneLoadingTest, ASceneWithoutTerrainIsReady)
{
  World world;

  const auto status = world.status();

  EXPECT_TRUE(status.ready);
  EXPECT_FLOAT_EQ(status.progress, 1.0f);
}

TEST(SceneLoadingTest, ATerrainWithNoChunkYetIsNotReady)
{
  World world;
  world.addTerrain(2);

  const auto status = world.status();

  EXPECT_FALSE(status.ready);
  EXPECT_LT(status.progress, 0.5f);
  EXPECT_EQ(world.queries, 0);
}

TEST(SceneLoadingTest, NearChunksCountAsArrivedOnlyOnceTheStreamHasPassedThem)
{
  World world;
  world.addTerrain(3);
  world.receive(nearChunk);

  EXPECT_FALSE(world.status().ready);

  world.receive(farChunk);

  EXPECT_TRUE(world.status().ready);
}

TEST(SceneLoadingTest, TheWholeCountIsArrivedWithoutAFartherChunk)
{
  World world;
  world.addTerrain(1);
  world.receive(nearChunk);

  EXPECT_TRUE(world.status().ready);
  EXPECT_EQ(world.queries, 1);
}

TEST(SceneLoadingTest, AnArrivedTerrainWaitsForItsSurface)
{
  World world;
  world.addTerrain(1);
  world.receive(nearChunk);
  world.pending = 0.5f;

  const auto building = world.status();
  EXPECT_FALSE(building.ready);
  EXPECT_FLOAT_EQ(building.progress, 0.75f);

  world.pending = 0.0f;
  EXPECT_TRUE(world.status().ready);
}

TEST(SceneLoadingTest, ATerrainFarFromTheCameraDoesNotWaitForItsSurface)
{
  World world;
  world.addTerrain(50);
  world.pending = 1.0f;
  world.receive(farChunk);

  EXPECT_TRUE(world.status().ready);
  EXPECT_EQ(world.queries, 0);
}

TEST(SceneLoadingTest, TheSurfaceIsAskedInTheTerrainsLocalSpace)
{
  World world;
  world.addTerrain(1, glm::vec3(1000.0f, 0.0f, 0.0f));
  world.receive(nearChunk);

  EXPECT_TRUE(world.status(glm::vec3(1010.0f, 5.0f, 0.0f)).ready);
  EXPECT_FLOAT_EQ(world.queriedPoint.x, 10.0f);
  EXPECT_FLOAT_EQ(world.queriedPoint.y, 5.0f);
}

TEST(SceneLoadingTest, AStreamOrderedFromElsewhereHasToPassTheCameraByThatMuchMore)
{
  World world;
  world.addTerrain(50);
  // Its center is 600 units past the camera: enough for a stream ordered from the camera only.
  world.receive({ 7, 0, 0 });

  EXPECT_TRUE(world.status().ready);
  EXPECT_FALSE(world.status(glm::vec3(0.0f), { { terrainUUID, glm::vec3(400.0f, 0.0f, 0.0f) } }).ready);
}

TEST(SceneLoadingTest, AJoinsFocusStaysWhereTheTerrainStoodAtTheJoin)
{
  World world;
  world.addTerrain(50, glm::vec3(100.0f, 0.0f, 0.0f));

  const auto focuses = streamFocuses(world.objects, world.store, glm::vec3(500.0f, 0.0f, 0.0f));

  ASSERT_TRUE(focuses.contains(terrainUUID));
  EXPECT_FLOAT_EQ(focuses.at(terrainUUID).x, 400.0f);

  for (const auto& object : world.objects.getAllObjects())
  {
    object->getComponent<Transform>(ComponentType::transform)->setPosition(glm::vec3(500.0f, 0.0f, 0.0f));
  }

  // With the focus recomputed the chunk would be past every near one.
  world.receive({ 7, 0, 0 });
  EXPECT_FALSE(world.status(glm::vec3(500.0f, 0.0f, 0.0f), focuses).ready);
  EXPECT_TRUE(world.status(glm::vec3(500.0f, 0.0f, 0.0f)).ready);
}

TEST(SceneLoadingTest, NearChunkBoundsCoverOnlyTheChunksWithinTheRadius)
{
  World world;
  world.addTerrain(2);
  const auto volume = world.store.find(terrainUUID);

  EXPECT_TRUE(nearChunkBounds(*volume, glm::vec3(0.0f), loadingRadius).empty());

  world.receive(nearChunk);
  world.receive(farChunk);
  const auto bounds = nearChunkBounds(*volume, glm::vec3(0.0f), loadingRadius);

  EXPECT_EQ(bounds.min, glm::ivec3(0));
  EXPECT_EQ(bounds.max, glm::ivec3(32));
}

TEST(SceneLoadingTest, ADrawnSurfaceHoldsWhatItsTerrainMeshesOfTheNearChunks)
{
  const terrain::SampleBox drawn{ glm::ivec3(1), glm::ivec3(31) };
  const terrain::SampleBox near{ glm::ivec3(0), glm::ivec3(32) };

  // An open side insets the desired bounds past the chunk's edge, which no surface meshes.
  EXPECT_TRUE(terrain::surfaceHolds(drawn, drawn, near));
  EXPECT_FALSE(terrain::surfaceHolds(drawn, { glm::ivec3(1), glm::ivec3(63) }, { glm::ivec3(0), glm::ivec3(64) }));
}

TEST(LoadingGateTest, CoversUntilAReadySceneHasHeldForTwoFrames)
{
  const FakeClock clock;
  auto gate = clock.gate();
  EXPECT_FALSE(gate.covering());

  gate.begin();
  EXPECT_EQ(gate.update(ready), LoadingGate::Event::none);
  EXPECT_EQ(gate.update(ready), LoadingGate::Event::none);
  EXPECT_TRUE(gate.awaitingSnapshot());

  gate.snapshotApplied({});
  EXPECT_EQ(gate.update(ready), LoadingGate::Event::none);
  EXPECT_EQ(gate.update(notReady), LoadingGate::Event::none);
  EXPECT_EQ(gate.update(ready), LoadingGate::Event::none);
  EXPECT_TRUE(gate.covering());

  EXPECT_EQ(gate.update(ready), LoadingGate::Event::loaded);
  EXPECT_FALSE(gate.covering());
  EXPECT_TRUE(gate.loaded());
  EXPECT_EQ(gate.update(notReady), LoadingGate::Event::none);
}

TEST(LoadingGateTest, TheTimeLimitReleasesOnce)
{
  const FakeClock clock;
  auto gate = clock.gate();
  gate.begin();

  *clock.now += loadingTimeLimitSeconds - 0.1;
  EXPECT_EQ(gate.update(notReady), LoadingGate::Event::none);

  *clock.now += 0.2;
  EXPECT_EQ(gate.update(notReady), LoadingGate::Event::timedOut);
  EXPECT_FALSE(gate.covering());
  EXPECT_FALSE(gate.loaded());
  EXPECT_EQ(gate.update(notReady), LoadingGate::Event::none);
}

TEST(LoadingGateTest, ProgressNeverFallsUntilTheNextBegin)
{
  const FakeClock clock;
  auto gate = clock.gate();
  gate.begin();
  EXPECT_FLOAT_EQ(gate.progress(), 0.0f);

  gate.snapshotApplied({});
  gate.update({ false, 0.5f, false });
  EXPECT_FLOAT_EQ(gate.progress(), 0.55f);

  gate.update({ false, 0.2f, false });
  EXPECT_FLOAT_EQ(gate.progress(), 0.55f);

  gate.begin();
  EXPECT_FLOAT_EQ(gate.progress(), 0.0f);
}

TEST(LoadingGateTest, TheTimeLimitStartsOverAtTheSnapshot)
{
  const FakeClock clock;
  auto gate = clock.gate();
  gate.begin();

  *clock.now += loadingTimeLimitSeconds - 0.1;
  gate.snapshotApplied({});

  *clock.now += loadingTimeLimitSeconds - 0.1;
  EXPECT_EQ(gate.update(notReady), LoadingGate::Event::none);

  *clock.now += 0.2;
  EXPECT_EQ(gate.update(notReady), LoadingGate::Event::timedOut);
}

TEST(LoadingGateTest, AMissingPlayerCameraIsWaitedForOnlyDuringTheGracePeriod)
{
  const FakeClock clock;
  auto gate = clock.gate();
  gate.begin();
  *clock.now += 5.0;
  gate.snapshotApplied({});

  *clock.now += playerCameraGraceSeconds - 0.1;
  EXPECT_EQ(gate.update(noPlayerYet), LoadingGate::Event::none);
  EXPECT_EQ(gate.update(noPlayerYet), LoadingGate::Event::none);

  *clock.now += 0.2;
  EXPECT_EQ(gate.update(noPlayerYet), LoadingGate::Event::none);
  EXPECT_EQ(gate.update(noPlayerYet), LoadingGate::Event::loaded);
}

namespace {
  SceneLoadingStatus loadingModels(const std::size_t loaded, const std::size_t total, const float progress = 1.0f,
                                   const std::size_t completed = 0)
  {
    return { true, progress, false, { loaded, total, false, completed } };
  }
}

TEST(LoadingGateTest, UnsettledAssetsKeepTheViewCovered)
{
  const FakeClock clock;
  auto gate = clock.gate();
  gate.begin();
  gate.snapshotApplied({});

  for (int frame = 0; frame < 3; ++frame)
  {
    EXPECT_EQ(gate.update(loadingModels(2, 2)), LoadingGate::Event::none);
  }

  EXPECT_EQ(gate.update(ready), LoadingGate::Event::none);
  EXPECT_EQ(gate.update(ready), LoadingGate::Event::loaded);
}

TEST(LoadingGateTest, ProgressFollowsTheSmallerOfTheSceneAndTheModels)
{
  const FakeClock clock;
  auto gate = clock.gate();
  gate.begin();
  gate.snapshotApplied({});

  gate.update(loadingModels(1, 4));
  EXPECT_FLOAT_EQ(gate.progress(), 0.325f);

  gate.update(loadingModels(4, 4, 0.5f));
  EXPECT_FLOAT_EQ(gate.progress(), 0.55f);

  gate.update(loadingModels(0, 0));
  EXPECT_FLOAT_EQ(gate.progress(), 1.0f);
}

TEST(LoadingGateTest, TheTimeLimitStartsOverWithEachLoadAndStillFires)
{
  const FakeClock clock;
  auto gate = clock.gate();
  gate.begin();
  gate.snapshotApplied({});

  // Every model is there, and textures are still arriving.
  for (std::size_t completed = 100; completed <= 102; ++completed)
  {
    *clock.now += loadingTimeLimitSeconds - 0.1;
    EXPECT_EQ(gate.update(loadingModels(4, 4, 1.0f, completed)), LoadingGate::Event::none);
  }

  *clock.now += loadingTimeLimitSeconds - 0.1;
  EXPECT_EQ(gate.update(loadingModels(4, 4, 1.0f, 102)), LoadingGate::Event::none);

  *clock.now += 0.2;
  EXPECT_EQ(gate.update(loadingModels(4, 4, 1.0f, 102)), LoadingGate::Event::timedOut);
}

TEST(LoadingGateTest, ALoadedModelDoesNotExtendTheGracePeriod)
{
  const FakeClock clock;
  auto gate = clock.gate();
  gate.begin();
  gate.snapshotApplied({});

  *clock.now += playerCameraGraceSeconds + 0.1;
  auto status = noPlayerYet;
  status.assets = { 1, 1, true, 1 };

  EXPECT_EQ(gate.update(status), LoadingGate::Event::none);
  EXPECT_EQ(gate.update(status), LoadingGate::Event::loaded);
}

TEST(LoadingTextTest, CountsTheModelsStillLoading)
{
  EXPECT_EQ(loadingText({ 12, 40, false }), "Loading models 12 of 40");
  EXPECT_EQ(loadingText({ 40, 40, false }), "Loading...");
  EXPECT_EQ(loadingText({}), "Loading...");
}

TEST(LoadingGateTest, KeepsTheStreamFocusOfTheAwaitedSnapshotOnly)
{
  const FakeClock clock;
  auto gate = clock.gate();
  gate.begin();
  gate.snapshotApplied({ { terrainUUID, glm::vec3(1.0f) } });
  gate.snapshotApplied({ { terrainUUID, glm::vec3(2.0f) } });

  ASSERT_TRUE(gate.focuses().contains(terrainUUID));
  EXPECT_FLOAT_EQ(gate.focuses().at(terrainUUID).x, 1.0f);

  gate.cancel();
  EXPECT_FALSE(gate.covering());
  EXPECT_FALSE(gate.loaded());

  gate.begin();
  EXPECT_TRUE(gate.focuses().empty());
}

TEST(LoadingGateTest, AnotherSceneCoversAgainAndKeepsTheStreamFocuses)
{
  const FakeClock clock;
  auto gate = loadedGate(clock);

  EXPECT_TRUE(gate.changeScene(heldScene, otherScene));

  EXPECT_TRUE(gate.covering());
  EXPECT_FALSE(gate.awaitingSnapshot());
  EXPECT_FALSE(gate.loaded());
  EXPECT_LT(gate.progress(), 0.5f);
  ASSERT_TRUE(gate.focuses().contains(terrainUUID));
  EXPECT_FLOAT_EQ(gate.focuses().at(terrainUUID).x, 1.0f);

  EXPECT_EQ(gate.update(ready), LoadingGate::Event::none);
  EXPECT_EQ(gate.update(ready), LoadingGate::Event::loaded);
}

TEST(LoadingGateTest, ASceneChangeWhileCoveringRestartsTheTimeLimit)
{
  const FakeClock clock;
  auto gate = clock.gate();
  gate.begin();
  gate.snapshotApplied({});

  *clock.now += loadingTimeLimitSeconds - 0.1;
  EXPECT_TRUE(gate.changeScene(heldScene, otherScene));

  *clock.now += loadingTimeLimitSeconds - 0.1;
  EXPECT_EQ(gate.update(notReady), LoadingGate::Event::none);

  *clock.now += 0.2;
  EXPECT_EQ(gate.update(notReady), LoadingGate::Event::timedOut);
}

TEST(LoadingGateTest, ASnapshotWithoutAnotherSceneLeavesALoadedViewAlone)
{
  const FakeClock clock;
  auto gate = loadedGate(clock);

  EXPECT_FALSE(gate.changeScene(heldScene, heldScene));
  // A view's first snapshot, and a project with no current scene.
  EXPECT_FALSE(gate.changeScene(std::nullopt, otherScene));
  EXPECT_FALSE(gate.changeScene(heldScene, std::nullopt));

  EXPECT_FALSE(gate.covering());
  EXPECT_TRUE(gate.loaded());
  EXPECT_FLOAT_EQ(gate.progress(), 1.0f);
  EXPECT_TRUE(gate.focuses().contains(terrainUUID));
}
