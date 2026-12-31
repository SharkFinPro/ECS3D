#include <gtest/gtest.h>

#include "Base64.h"
#include "CollisionSystem.h"
#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "ShapeQueryTestHelpers.h"
#include "objects/ComponentFieldDelta.h"
#include "TestPrinters.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/StaticMeshCollider.h"

#include "WireTypes.h"

#include <Protocol.h>
#include <glm/common.hpp>
#include <glm/matrix.hpp>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
  using fixtures::expectNear;

  constexpr float tolerance = 1e-4f;

  const std::vector<glm::vec3> positions{ { -1, 0, -2 }, { 3, 0, -2 }, { -1, 1, 4 } };
  const std::vector<uint32_t> indices{ 0, 2, 1 };

  std::pair<std::shared_ptr<Object>, std::shared_ptr<StaticMeshCollider>> makeCollider(const bool withMesh = true)
  {
    auto object = std::make_shared<Object>("Collider");
    auto collider = std::make_shared<StaticMeshCollider>();
    object->addComponent(collider);
    if (withMesh)
    {
      EXPECT_TRUE(collider->setMesh(positions, indices));
    }

    return { object, collider };
  }

  void configure(StaticMeshCollider& collider)
  {
    collider.setPosition({ 1, 2, 3 });
    collider.setRotation({ 10, 20, 30 });
    collider.setScale({ 2, -3, 4 });
    collider.setSourceModel(*uuids::uuid::from_string("12345678-1234-1234-1234-123456789abc"));
    collider.setRenderCollider(true);
    collider.setLayer(5);
    collider.setMask(0x21u);
    collider.setBounciness(0.7f);
    collider.setMaterial(*uuids::uuid::from_string("87654321-4321-4321-4321-cba987654321"));
  }

  net::Message packed(const StaticMeshCollider& collider)
  {
    net::Message message(net::MessageType::undefined);
    collider.pack(message);
    return message;
  }

  // pack writes the type discriminator first; unpack expects the reader positioned after it.
  void unpackInto(StaticMeshCollider& collider, const net::Message& message)
  {
    net::MessageReader reader(message);
    EXPECT_EQ(reader.read<ComponentType>(), ComponentType::SubComponentType_staticMeshCollider);
    collider.unpack(reader);
  }

  void expectBox(StaticMeshCollider& collider, const glm::vec3& low, const glm::vec3& high)
  {
    const BoundingBox& box = collider.getBoundingBox();
    expectNear("min", { box.minX, box.minY, box.minZ }, low, tolerance);
    expectNear("max", { box.maxX, box.maxY, box.maxZ }, high, tolerance);
  }

  std::string encodedMesh(const std::vector<glm::vec3>& points, const std::vector<uint32_t>& triangles)
  {
    std::vector<uint8_t> bytes(points.size() * sizeof(glm::vec3) + triangles.size() * sizeof(uint32_t));
    std::memcpy(bytes.data(), points.data(), points.size() * sizeof(glm::vec3));
    std::memcpy(bytes.data() + points.size() * sizeof(glm::vec3), triangles.data(),
                triangles.size() * sizeof(uint32_t));
    return base64Encode(bytes);
  }

  // A wire payload with the given counts and mesh bytes, offsets and flags as given.
  net::Message payload(const uint32_t vertexCount, const uint32_t triangleCount, const std::vector<uint8_t>& mesh,
                       const bool isTrigger = false, const float offset = 0.0f, const float bounciness = 0.0f)
  {
    net::Message message(net::MessageType::undefined);
    message.write(ComponentType::SubComponentType_staticMeshCollider);
    message.write(false);
    message.write(glm::vec3(offset));
    message.write(glm::vec3(1));
    message.write(glm::vec3(0));
    message.write(uuids::uuid{});
    message.write(vertexCount);
    message.write(triangleCount);
    message.appendBytes(mesh);
    message.write(isTrigger);
    message.write(uint32_t{ 0 });
    message.write(uint32_t{ 1 });
    message.write(bounciness);
    message.write(uuids::uuid{});
    return message;
  }
}

TEST(StaticMeshCollider, IsRegisteredAndNamed)
{
  ComponentRegistry registry;
  registerDataComponents(registry);
  const auto component = std::dynamic_pointer_cast<StaticMeshCollider>(registry.create("StaticMesh"));
  ASSERT_NE(component, nullptr);

  EXPECT_EQ(component->getType(), ComponentType::collider);
  EXPECT_EQ(component->getPackedType(), ComponentType::SubComponentType_staticMeshCollider);
  EXPECT_EQ(componentTypeToRegistryKey.at(component->getPackedType()), "StaticMesh");
  EXPECT_EQ(componentTypeToString.at(component->getPackedType()), "Static Mesh Collider");
  EXPECT_EQ(subComponentTypeToParent.at(component->getPackedType()), ComponentType::collider);
}

TEST(StaticMeshCollider, StartsWithNoMeshAndIsAStaticSurfaceThatIsNeverATrigger)
{
  auto [object, collider] = makeCollider(false);
  object->getComponent<Transform>(ComponentType::transform)->setPosition({ 4, 5, 6 });

  EXPECT_EQ(collider->getMesh(), nullptr);
  EXPECT_TRUE(collider->isStaticSurface());
  EXPECT_FALSE(collider->isTerrain());
  collider->setIsTrigger(true);
  EXPECT_FALSE(collider->isTrigger());
  expectBox(*collider, { 4, 5, 6 }, { 4, 5, 6 });
}

TEST(StaticMeshCollider, RefusesAnInvalidMeshAndKeepsTheOneItHas)
{
  auto [object, collider] = makeCollider();
  const auto held = collider->getMesh();

  EXPECT_FALSE(collider->setMesh(positions, { 0, 1, 9 }));
  EXPECT_EQ(collider->getMesh(), held);

  collider->clearMesh();
  EXPECT_EQ(collider->getMesh(), nullptr);
}

TEST(StaticMeshCollider, BoundsFollowTheRootBoxThroughOffsetsRotationAndNegativeScale)
{
  auto [object, collider] = makeCollider();
  const auto transform = object->getComponent<Transform>(ComponentType::transform);
  expectBox(*collider, { -1, 0, -2 }, { 3, 1, 4 });

  transform->setPosition({ 10, 0, 0 });
  expectBox(*collider, { 9, 0, -2 }, { 13, 1, 4 });

  transform->setScale({ -2, 3, 1 });
  expectBox(*collider, { 4, 0, -2 }, { 12, 3, 4 });
  EXPECT_LT(glm::determinant(glm::mat3(collider->getWorldMatrix())), 0.0f);

  collider->setScale({ 1, 1, 2 });
  expectBox(*collider, { 4, 0, -4 }, { 12, 3, 8 });

  transform->setScale({ 1, 1, 1 });
  collider->setScale({ 1, 1, 1 });
  transform->setRotation({ 0, 90, 0 });
  expectBox(*collider, { 8, 0, -3 }, { 14, 1, 1 });

  collider->setPosition({ 0, 5, 0 });
  expectBox(*collider, { 8, 5, -3 }, { 14, 6, 1 });

  EXPECT_TRUE(collider->setMesh({ { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } }, { 0, 1, 2 }));
  expectBox(*collider, { 10, 5, -1 }, { 10, 6, 0 });
}

TEST(StaticMeshCollider, KeepsItsMeshAndSettingsThroughJsonAndTheWire)
{
  auto [object, collider] = makeCollider();
  configure(*collider);
  const nlohmann::json json = collider->serialize();
  EXPECT_EQ(json.at("vertexCount"), 3);
  EXPECT_EQ(json.at("triangleCount"), 1);
  EXPECT_EQ(json.at("mesh"), encodedMesh(positions, indices));
  EXPECT_EQ(json.at("bounciness"), 0.7f);
  EXPECT_EQ(json.at("material"), "87654321-4321-4321-4321-cba987654321");

  auto [loadedObject, loaded] = makeCollider(false);
  loaded->loadFromJSON(json);
  EXPECT_EQ(loaded->serialize(), json);
  EXPECT_EQ(loaded->getMesh(), collider->getMesh()) << "an equal mesh must not be built again";

  auto [wiredObject, wired] = makeCollider(false);
  unpackInto(*wired, packed(*collider));
  EXPECT_EQ(wired->serialize(), json);
  EXPECT_EQ(wired->getMesh(), collider->getMesh());

  loaded->loadFromJSON(json);
  EXPECT_EQ(loaded->getMesh(), collider->getMesh());
}

TEST(StaticMeshCollider, NoMeshRoundTripsAndReplacesAHeldOne)
{
  auto [object, empty] = makeCollider(false);
  const nlohmann::json json = empty->serialize();
  EXPECT_EQ(json.at("vertexCount"), 0);
  EXPECT_EQ(json.at("mesh"), "");

  auto [loadedObject, loaded] = makeCollider();
  loaded->loadFromJSON(json);
  EXPECT_EQ(loaded->getMesh(), nullptr);

  auto [wiredObject, wired] = makeCollider();
  unpackInto(*wired, packed(*empty));
  EXPECT_EQ(wired->getMesh(), nullptr);
}

TEST(StaticMeshCollider, RefusesHostileJsonAndChangesNothing)
{
  auto [object, collider] = makeCollider();
  configure(*collider);
  const nlohmann::json good = collider->serialize();
  const float nan = std::numeric_limits<float>::quiet_NaN();

  const std::vector<std::pair<std::string, nlohmann::json>> changes{
    { "vertexCount", -1 }, { "vertexCount", 3.5 }, { "vertexCount", 4000000000u }, { "vertexCount", 4 },
    { "vertexCount", 0 }, { "triangleCount", maxTriangleMeshTriangles + 1 }, { "triangleCount", "1" },
    { "mesh", "" }, { "mesh", std::string(64, '*') }, { "mesh", 7 },
    { "mesh", encodedMesh(positions, { 0, 1, 3 }) },
    { "mesh", encodedMesh({ { nan, 0, 0 }, { 1, 0, 0 }, { 0, 0, 1 } }, indices) },
    { "isTrigger", true }
  };

  for (const auto& [key, value] : changes)
  {
    nlohmann::json bad = good;
    bad[key] = value;
    bad["layer"] = 9;
    EXPECT_ANY_THROW(collider->loadFromJSON(bad)) << key << " " << value;
    EXPECT_EQ(collider->serialize(), good) << key;
  }

  nlohmann::json missing = good;
  missing.erase("mesh");
  EXPECT_ANY_THROW(collider->loadFromJSON(missing));
}

TEST(StaticMeshCollider, RefusesHostileWirePayloadsAndChangesNothing)
{
  auto [object, collider] = makeCollider();
  const nlohmann::json good = collider->serialize();
  const uint32_t huge = std::numeric_limits<uint32_t>::max();
  const auto bytes = base64Decode(encodedMesh(positions, indices)).value();
  const auto badIndex = base64Decode(encodedMesh(positions, { 0, 1, 3 })).value();

  for (const auto& message : { payload(huge, 1, bytes), payload(1, huge, bytes), payload(huge, huge, bytes),
                               payload(0, 1, {}), payload(3, 2, bytes), payload(3, 1, badIndex),
                               payload(3, 1, bytes, true),
                               payload(3, 1, bytes, false, std::numeric_limits<float>::infinity()),
                               payload(3, 1, bytes, false, 0.0f, std::numeric_limits<float>::quiet_NaN()) })
  {
    EXPECT_ANY_THROW(unpackInto(*collider, message));
    EXPECT_EQ(collider->serialize(), good);
  }

  unpackInto(*collider, payload(3, 1, bytes));
  EXPECT_EQ(collider->serialize().at("mask"), 1u);
}

TEST(StaticMeshCollider, RefusesEveryPrefixOfItsPayload)
{
  auto [object, collider] = makeCollider();
  const net::Message whole = packed(*collider);
  auto [targetObject, target] = makeCollider(false);
  const nlohmann::json before = target->serialize();

  for (std::size_t size = 0; size < whole.size(); ++size)
  {
    const net::Message prefix(whole.getType(), whole.bytes().first(size));
    EXPECT_ANY_THROW(unpackInto(*target, prefix)) << size;
  }
  EXPECT_EQ(target->serialize(), before);
}

TEST(StaticMeshCollider, ItsObjectsRigidBodyIsIgnored)
{
  const auto scene = fixtures::makeScene();
  const auto mesh = fixtures::addObject(scene, "Mesh");
  auto collider = std::make_shared<StaticMeshCollider>();
  mesh->addComponent(collider);
  ASSERT_TRUE(collider->setMesh(positions, indices));
  const auto meshBody = physicsFixtures::addBody(mesh, true);
  const auto falling = fixtures::addObject(scene, "Falling", { 20, 0, 0 });
  fixtures::addBoxCollider(falling);
  physicsFixtures::addBody(falling, true);

  EXPECT_EQ(PhysicsSystem::simulatedBodyOf(*mesh), nullptr);
  meshBody->setVelocity({ 1, 0, 0 });

  CollisionSystem collisions;
  for (int tick = 0; tick < 5; ++tick)
  {
    PhysicsSystem::fixedUpdate(*scene.objectManager, physicsFixtures::dt);
    collisions.fixedUpdate(*scene.objectManager, physicsFixtures::dt);
  }

  expectNear(fixtures::positionOf(mesh), glm::vec3(0));
  EXPECT_LT(fixtures::positionOf(falling).y, 0.0f);
}

TEST(StaticMeshCollider, WithoutAMeshItTakesPartInNoPair)
{
  const auto scene = fixtures::makeScene();
  const auto mesh = fixtures::addObject(scene, "Mesh");
  mesh->addComponent(std::make_shared<StaticMeshCollider>());
  const auto inside = fixtures::addObject(scene, "Inside", { 0, 0.5f, 0 });
  fixtures::addBoxCollider(inside);
  physicsFixtures::addBody(inside, false);

  CollisionSystem collisions;
  collisions.fixedUpdate(*scene.objectManager, physicsFixtures::dt);

  EXPECT_TRUE(collisions.getCollisionEnters().empty());
  expectNear(fixtures::positionOf(inside), { 0, 0.5f, 0 });
}

TEST(StaticMeshCollider, OnlyASphereShapeOverlapsItAndNoCastMeetsIt)
{
  const auto scene = fixtures::makeScene();
  const auto mesh = fixtures::addObject(scene, "Mesh");
  auto collider = std::make_shared<StaticMeshCollider>();
  mesh->addComponent(collider);
  ASSERT_TRUE(collider->setMesh(positions, indices));

  // Over the world's origin, where the narrow phase's stand-in for a mesh is.
  const glm::vec3 center(0.5f);
  EXPECT_EQ(shapeFixtures::overlapping(scene, shapeFixtures::sphereShape(center, 2.0f)).size(), 1u);
  EXPECT_TRUE(shapeFixtures::overlapping(scene, shapeFixtures::boxShape(center, glm::vec3(1))).empty());
  EXPECT_TRUE(shapeFixtures::overlapping(scene, shapeFixtures::capsuleShape(center, 1.0f)).empty());

  for (const auto& shape : { shapeFixtures::sphereShape({ 0.5f, 5, 0 }), shapeFixtures::boxShape({ 0.5f, 5, 0 }),
                             shapeFixtures::capsuleShape({ 0.5f, 5, 0 }) })
  {
    EXPECT_FALSE(shapeFixtures::cast(scene, shape, { 0, -1, 0 }).has_value());
  }
}

namespace {
  // A bumpy grid.
  std::pair<std::vector<glm::vec3>, std::vector<uint32_t>> hundredThousandTriangles()
  {
    constexpr uint32_t columns = 250;
    constexpr uint32_t rows = 200;
    std::vector<glm::vec3> points;
    std::vector<uint32_t> triangles;
    for (uint32_t z = 0; z <= rows; ++z)
    {
      for (uint32_t x = 0; x <= columns; ++x)
      {
        points.emplace_back(static_cast<float>(x), static_cast<float>((x * 7 + z * 13) % 11) * 0.02f,
                            static_cast<float>(z));
      }
    }
    for (uint32_t z = 0; z < rows; ++z)
    {
      for (uint32_t x = 0; x < columns; ++x)
      {
        const uint32_t i = z * (columns + 1) + x;
        const uint32_t next = i + columns + 1;
        triangles.insert(triangles.end(), { i, next, i + 1, i + 1, next, next + 1 });
      }
    }

    return { points, triangles };
  }
}

// Run with --gtest_also_run_disabled_tests --gtest_filter=StaticMeshCollider.DISABLED_*
TEST(StaticMeshCollider, DISABLED_TimesAHundredThousandTriangles)
{
  // Named one by one, as older clang captures no structured binding in a lambda.
  const auto grid = hundredThousandTriangles();
  const auto& points = grid.first;
  const auto& triangles = grid.second;

  const auto time = [](const char* what, const auto& work)
  {
    const auto start = std::chrono::steady_clock::now();
    work();
    const std::chrono::duration<double, std::milli> taken = std::chrono::steady_clock::now() - start;
    std::printf("%-40s %9.3f ms\n", what, taken.count());
  };

  const auto held = makeCollider(false);
  const auto otherHeld = makeCollider(false);
  const auto& collider = held.second;
  const auto& other = otherHeld.second;
  nlohmann::json json;
  nlohmann::json copy;
  net::Message message(net::MessageType::undefined);

  time("build", [&] { ASSERT_TRUE(collider->setMesh(points, triangles)); });
  time("build again (cache hit)", [&] { ASSERT_TRUE(other->setMesh(points, triangles)); });
  time("first serialize (encodes)", [&] { json = collider->serialize(); });
  time("serialize", [&] { json = collider->serialize(); });
  time("copy the json", [&] { copy = json; });
  time("compare the json", [&] { EXPECT_EQ(copy, json); });
  time("serialize and compare", [&] { EXPECT_EQ(collider->serialize(), json); });
  time("load, same mesh held by this component", [&] { collider->loadFromJSON(json); });
  other->clearMesh();
  time("load, mesh held by another component", [&] { other->loadFromJSON(json); });
  time("dump the json", [&] { static_cast<void>(json.dump()); });
  time("pack", [&] { message = packed(*collider); });
  time("unpack (cache hit)", [&] { unpackInto(*other, message); });
  collider->clearMesh();
  other->clearMesh();
  time("load from nothing (builds)", [&] { collider->loadFromJSON(json); });
  std::printf("base64 %zu bytes, wire %zu bytes\n", json.at("mesh").get_ref<const std::string&>().size(),
              message.size());
}

TEST(StaticMeshCollider, AnEditOfOneMeshCarriesItsDataCountsAndSourceToAnother)
{
  StaticMeshCollider primary;
  ASSERT_TRUE(primary.setMesh(positions, indices));
  const nlohmann::json before = primary.serialize();
  // The same counts, so that only the data differs.
  auto moved = positions;
  moved[0].y = 5.0f;
  ASSERT_TRUE(primary.setMesh(moved, indices));
  const nlohmann::json after = primary.serialize();

  StaticMeshCollider target;
  ASSERT_TRUE(target.setMesh({ { 0, 0, 0 }, { 0, 0, 1 }, { 1, 0, 0 }, { 1, 0, 1 } }, { 0, 1, 2, 2, 1, 3 }));
  target.setLayer(3);

  const auto changed = componentFieldDelta::changedTopLevelKeys(before, after);
  ASSERT_EQ(changed, std::vector<std::string>{ "mesh" });
  const auto linked = componentFieldDelta::withLinkedKeys(changed, after);
  for (const auto* key : { "mesh", "vertexCount", "triangleCount", "sourceModel" })
  {
    EXPECT_NE(std::ranges::find(linked, std::string(key)), linked.end()) << key;
  }

  ASSERT_NO_THROW(target.loadFromJSON(componentFieldDelta::applyKeyDelta(target.serialize(), before, after, linked)));
  ASSERT_NE(target.getMesh(), nullptr);
  EXPECT_EQ(target.getMesh()->positions(), moved);
  EXPECT_EQ(target.getMesh()->indices(), indices);
  EXPECT_EQ(target.getLayer(), 3u);
}
