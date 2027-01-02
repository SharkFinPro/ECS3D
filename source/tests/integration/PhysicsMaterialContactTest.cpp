#include <gtest/gtest.h>

#include "CollisionSystem.h"
#include "ContactMaterials.h"
#include "Log.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "RingBufferSink.h"
#include "TestScene.h"
#include "assets/AssetRegistry.h"
#include "assets/PhysicsMaterial.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "objects/components/collisions/StaticMeshCollider.h"
#include "objects/components/collisions/Terrain.h"
#include "terrain/TerrainChunk.h"
#include "terrain/TerrainStore.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <uuid.h>

namespace {
  using fixtures::addObject;
  using fixtures::positionOf;
  using fixtures::transformOf;
  using physicsFixtures::addBody;

  constexpr float tick = 1.0f / 50.0f;
  constexpr int ticksPerSecond = 50;

  const auto ice = uuids::uuid::from_string("aaaaaaaa-0000-0000-0000-000000000001").value();
  const auto rough = uuids::uuid::from_string("aaaaaaaa-0000-0000-0000-000000000002").value();
  const auto rubber = uuids::uuid::from_string("aaaaaaaa-0000-0000-0000-000000000003").value();
  const auto terrainId = uuids::uuid::from_string("aaaaaaaa-0000-0000-0000-000000000004").value();

  struct Body {
    std::shared_ptr<Object> object;
    std::shared_ptr<RigidBody> body;
    std::shared_ptr<Collider> collider;

    [[nodiscard]] glm::vec3 position() const
    {
      return positionOf(object);
    }
  };

  struct World {
    fixtures::Scene scene = fixtures::makeScene();
    CollisionSystem collisions;
    AssetRegistry assets;
    std::shared_ptr<PhysicsMaterialTable> table = std::make_shared<PhysicsMaterialTable>();
    std::shared_ptr<terrain::TerrainStore> terrains = std::make_shared<terrain::TerrainStore>();

    World()
    {
      collisions.setMaterialSources(table, terrains);
      set(ice, "Ice", 0.02f, 0.0f);
      set(rough, "Rough", 2.0f, 0.0f);
      set(rubber, "Rubber", 0.5f, 0.8f);
    }

    void set(const uuids::uuid& uuid, const std::string& name, const float friction, const float bounciness)
    {
      assets.registerAsset({ .uuid = uuid, .type = AssetType::PhysicsMaterial, .path = name,
                             .body = PhysicsMaterial{ friction, bounciness }.serialize().dump() });
    }

    // A static box whose top is the plane through the origin, turned about z.
    std::shared_ptr<Collider> addFloor(const float degrees = 0.0f)
    {
      const auto object = addObject(scene, "Floor", { 0, -1, 0 }, { 200, 1, 20 });
      transformOf(object)->setRotation({ 0, 0, degrees });

      return fixtures::addBoxCollider(object);
    }

    // The same floor as a static mesh of two triangles.
    std::shared_ptr<Collider> addMeshFloor()
    {
      const auto object = addObject(scene, "Floor");
      auto collider = std::make_shared<StaticMeshCollider>();
      object->addComponent(collider);
      EXPECT_TRUE(collider->setMesh({ { -200, 0, -20 }, { -200, 0, 20 }, { 200, 0, -20 }, { 200, 0, 20 } },
                                    { 0, 1, 2, 2, 1, 3 }));

      return collider;
    }

    // Two units a side.
    Body box(const glm::vec3& position, const float friction, const float degrees = 0.0f)
    {
      const auto object = addObject(scene, "Box", position, glm::vec3(1));
      transformOf(object)->setRotation({ 0, 0, degrees });
      const auto collider = fixtures::addBoxCollider(object);
      const auto body = addBody(object, true);
      body->setFriction(friction);

      return { object, body, collider };
    }

    Body ball(const glm::vec3& position)
    {
      const auto object = addObject(scene, "Ball", position);
      const auto collider = fixtures::addSphereCollider(object, 1.0f);

      return { object, addBody(object, true), collider };
    }

    void step()
    {
      table->refresh(assets);
      PhysicsSystem::fixedUpdate(*scene.objectManager, tick);
      collisions.fixedUpdate(*scene.objectManager, tick);
    }

    void run(const int ticks)
    {
      for (int i = 0; i < ticks; ++i)
      {
        step();
      }
    }
  };

  // How far a box sent along a level floor slides before it stops.
  float slideDistance(World& world, const Body& box)
  {
    world.run(ticksPerSecond);
    const float start = box.position().x;
    box.body->setVelocity({ 20.0f * tick, 0, 0 });
    world.run(20 * ticksPerSecond);

    return box.position().x - start;
  }

  // v^2 / (2 mu g), at 49.05 units per second squared, from 20 units a second.
  float expectedSlide(const float friction)
  {
    return 20.0f * 20.0f / (2.0f * friction * 49.05f);
  }

  // The distance is in world units. A sample takes material 0 or 1, as which says for its position.
  std::shared_ptr<terrain::TerrainVolume> addGround(World& world, const uuids::uuid& first, const uuids::uuid& second,
                                                    const std::function<uint8_t(glm::vec3)>& which,
                                                    const std::function<float(glm::vec3)>& distance)
  {
    terrain::TerrainDescription description;
    description.uuid = terrainId;
    description.palette.push_back({ .name = "First", .physicsMaterial = first });
    description.palette.push_back({ .name = "Second", .physicsMaterial = second });
    const auto volume = world.terrains->create(description);

    for (const terrain::ChunkCoord coord : terrain::chunksTouched({ { -32, -32, -32 }, { 64, 32, 32 } }))
    {
      std::vector<int16_t> distances(terrain::samplesPerChunk);
      std::vector<uint8_t> materials(terrain::samplesPerChunk);
      const glm::ivec3 origin = terrain::chunkOrigin(coord);
      for (int i = 0; i < terrain::samplesPerChunk; ++i)
      {
        const glm::ivec3 sample = origin + glm::ivec3(i % 32, (i / 32) % 32, i / (32 * 32));
        const auto position = glm::vec3(sample) * volume->voxelSize();
        distances[static_cast<size_t>(i)] = terrain::encodeDistance(distance(position) / volume->voxelSize());
        materials[static_cast<size_t>(i)] = which(position);
      }
      volume->setChunk(coord, terrain::TerrainChunk::dense(std::move(distances), std::move(materials)));
    }

    const auto object = addObject(world.scene, "Terrain");
    const auto component = std::make_shared<Terrain>();
    object->addComponent(component);
    component->setTerrainUUID(terrainId);
    component->setVolume(volume);

    return volume;
  }

  float flat(const glm::vec3& position)
  {
    return position.y;
  }

  // Flat ground with the low material where x is under the split and the high one from it on.
  void splitGround(World& world, const uuids::uuid& low, const uuids::uuid& high, const float split)
  {
    addGround(world, low, high, [split](const glm::vec3& p) { return static_cast<uint8_t>(p.x < split ? 0 : 1); }, flat);
  }

  // The vertical velocity a ball has after the tick or two in which it meets the ground.
  float reboundOf(World& world, const glm::vec3& position, const glm::vec3& velocity)
  {
    const auto ball = world.ball(position);
    ball.body->setDoGravity(false);
    ball.body->setVelocity(velocity);
    world.run(3);

    return ball.body->getVelocity().y;
  }
}

TEST(PhysicsMaterialContact, ABoxOfIceSlidesDownARampARoughOneStaysOn)
{
  World world;
  world.addFloor(20.0f);
  const glm::vec3 up(-std::sin(glm::radians(20.0f)), std::cos(glm::radians(20.0f)), 0.0f);
  const auto slippery = world.box(up + glm::vec3(0, 0, -5), 1.0f, 20.0f);
  const auto plain = world.box(up + glm::vec3(0, 0, 5), 1.0f, 20.0f);
  slippery.collider->setMaterial(ice);

  const float slipperyStart = slippery.position().x;
  const float plainStart = plain.position().x;
  world.run(2 * ticksPerSecond);

  EXPECT_LT(slippery.position().x, slipperyStart - 10.0f);
  EXPECT_NEAR(plain.position().x, plainStart, 0.1f);
}

TEST(PhysicsMaterialContact, AStaticSideTakesPartOnlyWithAMaterial)
{
  struct Case {
    const char* what;
    bool onBox;
    bool onFloor;
    // The pair's.
    float friction;
  };

  // The body's friction is 0.5, the floor's material and the box's both 0.08.
  for (const auto& sample : {
         Case{ "neither", false, false, 0.5f }, Case{ "floor", false, true, std::sqrt(0.5f * 0.08f) },
         Case{ "box", true, false, 0.08f }, Case{ "both", true, true, 0.08f } })
  {
    SCOPED_TRACE(sample.what);
    World world;
    world.set(terrainId, "Wax", 0.08f, 0.0f);
    const auto floor = world.addFloor();
    const auto box = world.box({ -40, 1, 0 }, 0.5f);
    box.collider->setMaterial(sample.onBox ? terrainId : uuids::uuid{});
    floor->setMaterial(sample.onFloor ? terrainId : uuids::uuid{});

    const float expected = expectedSlide(sample.friction);
    EXPECT_NEAR(slideDistance(world, box), expected, 0.08f * expected);
  }
}

TEST(PhysicsMaterialContact, ABodyWithAMaterialMixesWithOneWithout)
{
  World world;
  world.addFloor()->setMaterial(rough);
  // Two boxes on the rough floor, a plain one of friction 0.125 and one of ice.
  const auto plain = world.box({ -40, 1, -5 }, 0.125f);
  const auto iced = world.box({ -40, 1, 5 }, 0.125f);
  iced.collider->setMaterial(ice);

  world.run(ticksPerSecond);
  plain.body->setVelocity({ 20.0f * tick, 0, 0 });
  iced.body->setVelocity({ 20.0f * tick, 0, 0 });
  const float start = plain.position().x;
  world.run(20 * ticksPerSecond);

  // sqrt(0.125 * 2) and sqrt(0.02 * 2).
  EXPECT_NEAR(plain.position().x - start, expectedSlide(0.5f), 0.08f * expectedSlide(0.5f));
  EXPECT_NEAR(iced.position().x - start, expectedSlide(0.2f), 0.08f * expectedSlide(0.2f));
}

TEST(PhysicsMaterialContact, AKinematicBodysColliderMaterialDecidesItsFrictionAsForAnyBody)
{
  for (const bool waxed : { false, true })
  {
    SCOPED_TRACE(waxed);
    World world;
    world.set(terrainId, "Wax", 0.0f, 0.0f);
    const auto platform = addObject(world.scene, "Platform", { 0, -1, 0 }, { 20, 1, 20 });
    fixtures::addBoxCollider(platform)->setMaterial(waxed ? terrainId : uuids::uuid{});
    const auto driven = addBody(platform, false);
    driven->setKinematic(true);
    const auto box = world.box({ 0, 1, 0 }, 1.0f);
    world.run(ticksPerSecond);

    driven->setVelocity({ 2.0f * tick, 0, 0 });
    world.run(ticksPerSecond);

    EXPECT_NEAR(box.body->getVelocity().x, waxed ? 0.0f : 2.0f * tick, 0.05f * tick);
  }
}

TEST(PhysicsMaterialContact, TheMaterialsBouncinessReplacesTheCollidersAndTheLargerCounts)
{
  World world;
  const auto floor = world.addFloor();
  floor->setMaterial(rough);
  floor->setBounciness(1.0f);
  const auto dull = world.ball({ -20, 11, 0 });
  dull.collider->setBounciness(1.0f);
  dull.collider->setMaterial(rough);
  const auto lively = world.ball({ 20, 11, 0 });
  lively.collider->setMaterial(rubber);

  float dullHighest = 0.0f;
  float livelyHighest = 0.0f;
  for (int i = 0; i < 3 * ticksPerSecond; ++i)
  {
    world.step();
    // Past the first landing.
    if (i > 40)
    {
      dullHighest = std::max(dullHighest, dull.position().y);
      livelyHighest = std::max(livelyHighest, lively.position().y);
    }
  }

  EXPECT_LT(dullHighest, 1.1f);
  EXPECT_GT(livelyHighest, 5.0f);
}

TEST(PhysicsMaterialContact, EditingTheAssetMovesEveryUserTheNextTickAndWakesThem)
{
  World world;
  world.addFloor(20.0f);
  const glm::vec3 up(-std::sin(glm::radians(20.0f)), std::cos(glm::radians(20.0f)), 0.0f);
  std::vector<Body> users;
  for (const float z : { -6.0f, 0.0f, 6.0f })
  {
    users.push_back(world.box(up + glm::vec3(0, 0, z), 0.0f, 20.0f));
    users.back().collider->setMaterial(rough);
  }
  const auto other = world.box(up + glm::vec3(30.0f * up.y, -30.0f * up.x, 0), 2.0f, 20.0f);
  world.run(3 * ticksPerSecond);
  for (const auto& user : users)
  {
    ASSERT_TRUE(user.body->isAsleep());
  }
  ASSERT_TRUE(other.body->isAsleep());

  // An edit of an asset none of them uses changes nothing.
  world.set(rubber, "Rubber", 0.1f, 0.1f);
  world.step();
  EXPECT_TRUE(users[0].body->isAsleep());

  world.set(rough, "Rough", 0.02f, 0.0f);
  world.step();
  for (const auto& user : users)
  {
    EXPECT_FALSE(user.body->isAsleep());
    // One tick of gravity down the slope, which friction of 2 would have held entirely.
    EXPECT_LT(user.body->getVelocity().x, -0.005f);
  }
  EXPECT_TRUE(other.body->isAsleep());
}

TEST(PhysicsMaterialContact, EditingTheGroundsAssetWakesWhatRestsOnIt)
{
  World world;
  const auto floor = world.addFloor(20.0f);
  floor->setMaterial(rough);
  const glm::vec3 up(-std::sin(glm::radians(20.0f)), std::cos(glm::radians(20.0f)), 0.0f);
  const auto box = world.box(up, 2.0f, 20.0f);
  world.run(3 * ticksPerSecond);
  ASSERT_TRUE(box.body->isAsleep());

  world.set(rough, "Rough", 0.02f, 0.0f);
  world.run(5);

  EXPECT_FALSE(box.body->isAsleep());
  // Four ticks of gravity down the slope, which friction of 2 would have held entirely.
  EXPECT_LT(box.body->getVelocity().x, -0.008f);
}

TEST(PhysicsMaterialContact, ARemovedAssetCountsAsNoneAndIsReportedOnceUntilItReturns)
{
  World world;
  world.addFloor();
  const auto box = world.box({ -40, 1, 0 }, 0.5f);
  box.collider->setMaterial(ice);

  const auto sink = std::make_shared<RingBufferSink>();
  Log::addSink(sink);
  world.assets.removeAsset(ice);
  const float without = slideDistance(world, box);
  Log::removeSink(sink);

  EXPECT_NEAR(without, expectedSlide(0.5f), 0.08f * expectedSlide(0.5f));
  const auto entries = sink->snapshot();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].category, LogCategory::physics);
  EXPECT_NE(entries[0].message.find(uuids::to_string(ice)), std::string::npos);

  // As an undo of the delete does.
  world.set(ice, "Ice", 0.02f, 0.0f);
  box.body->setVelocity({ 20.0f * tick, 0, 0 });
  const float start = box.position().x;
  world.run(ticksPerSecond);
  EXPECT_GT(box.position().x - start, 18.0f);
}

TEST(PhysicsMaterialContact, AStaticMeshsMaterialSetsItsFrictionAsABoxFloorsDoes)
{
  for (const auto& material : { ice, rough })
  {
    World onBox;
    onBox.addFloor()->setMaterial(material);
    World onMesh;
    onMesh.addMeshFloor()->setMaterial(material);

    const float wanted = slideDistance(onBox, onBox.box({ 0, 1, 0 }, 0.5f));

    EXPECT_NEAR(slideDistance(onMesh, onMesh.box({ 0, 1, 0 }, 0.5f)), wanted, 0.05f * wanted);
  }
}

TEST(PhysicsMaterialContact, ABallBouncesOffARubberStaticMesh)
{
  World world;
  world.addMeshFloor()->setMaterial(rubber);
  const Body ball = world.ball({ 0, 6, 0 });

  float highestSpeedUp = 0.0f;
  for (int i = 0; i < 2 * ticksPerSecond; ++i)
  {
    world.step();
    highestSpeedUp = std::max(highestSpeedUp, ball.body->getVelocity().y);
  }

  EXPECT_GT(highestSpeedUp, 0.2f);
}

TEST(PhysicsMaterialContact, ABoxSlidesOnOneTerrainMaterialAndStopsOnTheOther)
{
  World world;
  splitGround(world, ice, rough, 30.0f);
  const auto box = world.box({ 0, 1, 40 }, 0.5f);
  world.run(ticksPerSecond);

  box.body->setVelocity({ 30.0f * tick, 0, 0 });
  world.run(ticksPerSecond / 2);
  // Ice: sqrt(0.5 * 0.02) is a tenth, which takes under 3 units a second off in half a second.
  EXPECT_GT(box.body->getVelocity().x / tick, 26.0f);

  world.run(5 * ticksPerSecond);
  // Past the split, sqrt(0.5 * 2) stops it within 30 * 30 / 98 units.
  EXPECT_NEAR(box.body->getVelocity().x, 0.0f, 0.01f);
  EXPECT_GT(box.position().x, 30.0f);
  EXPECT_LT(box.position().x, 41.0f);
}

TEST(PhysicsMaterialContact, ABallBouncesOnOneTerrainMaterialOnly)
{
  World world;
  splitGround(world, rubber, rough, 30.0f);
  const auto onRubber = world.ball({ 10, 11, 40 });
  const auto onRough = world.ball({ 50, 11, 40 });

  float rubberHighest = 0.0f;
  float roughHighest = 0.0f;
  for (int i = 0; i < 3 * ticksPerSecond; ++i)
  {
    world.step();
    if (i > 40)
    {
      rubberHighest = std::max(rubberHighest, onRubber.position().y);
      roughHighest = std::max(roughHighest, onRough.position().y);
    }
  }

  EXPECT_GT(rubberHighest, 5.0f);
  EXPECT_LT(roughHighest, 1.1f);
}

TEST(PhysicsMaterialContact, APaletteGivenAnotherMaterialWakesWhatRestsOnIt)
{
  World world;
  splitGround(world, rough, rough, 30.0f);
  const auto ball = world.box({ 10, 1, 40 }, 0.5f);
  world.run(3 * ticksPerSecond);
  ASSERT_TRUE(ball.body->isAsleep());

  auto description = *world.terrains->description(terrainId);
  description.palette[0].physicsMaterial = ice;
  ASSERT_TRUE(world.terrains->applyDescription(description));
  world.step();

  EXPECT_FALSE(ball.body->isAsleep());
}

TEST(PhysicsMaterialContact, AThinTopLayerDecidesTheBounceOfABallStillShortOfIt)
{
  const auto top = [](const glm::vec3& p) { return static_cast<uint8_t>(p.y > -1.0f ? 0 : 1); };

  World rubberOnRock;
  addGround(rubberOnRock, rubber, rough, top, flat);
  World rockOnRubber;
  addGround(rockOnRubber, rough, rubber, top, flat);

  EXPECT_GT(reboundOf(rubberOnRock, { 10, 3.9f, 40 }, { 0, -1.5f, 0 }), 0.5f);
  EXPECT_LT(reboundOf(rockOnRubber, { 10, 3.9f, 40 }, { 0, -1.5f, 0 }), 0.1f);
}

TEST(PhysicsMaterialContact, AFastDiagonalHitReadsTheGroundWhereItLands)
{
  // The ball is still over x = 27 on the tick that lands it at x = 32.
  World ontoRubber;
  splitGround(ontoRubber, rough, rubber, 30.0f);
  World ontoRock;
  splitGround(ontoRock, rubber, rough, 30.0f);

  EXPECT_GT(reboundOf(ontoRubber, { 19, 14, 40 }, { 8, -8, 0 }), 4.0f);
  EXPECT_LT(reboundOf(ontoRock, { 19, 14, 40 }, { 8, -8, 0 }), 0.5f);
}

TEST(PhysicsMaterialContact, APatchWhoseMiddleHangsOverATrenchReadsItsDeepestPoint)
{
  World world;
  // A trench 10 wide and 15 deep across x = 30, with rock on the near side and rubber on the far one.
  addGround(world, rough, rubber, [](const glm::vec3& p) { return static_cast<uint8_t>(p.x < 30.0f ? 0 : 1); },
            [](const glm::vec3& p) { return std::max(p.y, -std::max(std::abs(p.x - 30.0f) - 5.0f, -15.0f - p.y)); });
  world.table->refresh(world.assets);
  std::shared_ptr<Collider> ground;
  for (const auto& object : world.scene.objectManager->getAllObjects())
  {
    ground = object->getComponent<Collider>(ComponentType::collider);
  }
  ASSERT_TRUE(ground && ground->isTerrain());
  ContactMaterials materials;
  materials.setSources(world.table, world.terrains);
  EXPECT_EQ(materials.resolve(*ground), nullptr);

  // A patch with a point on each side of the trench, the far one deeper.
  collisions::Contact contact{ { 0, 0.01f, 0 }, { 40, -0.01f, 40 } };
  contact.points = { glm::vec3(20, 0, 40), glm::vec3(40, -0.01f, 40) };
  contact.depths = { 0.0f, 0.01f };
  contact.pointCount = 2;
  std::vector<ContactPair> pairs{ { .other = ground.get(), .contact = contact } };
  materials.applyGround(pairs);

  ASSERT_NE(pairs[0].otherMaterial, nullptr);
  EXPECT_EQ(*pairs[0].otherMaterial, *world.table->find(rubber));
}
