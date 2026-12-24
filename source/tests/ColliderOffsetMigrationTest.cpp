#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "ProjectSerializer.h"
#include "TemplateTestHelpers.h"
#include "TestScene.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/Collider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneManager.h"

#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <cstddef>
#include <filesystem>
#include <map>
#include <memory>
#include <string>

namespace {
  using fixtures::expectNear;
  using fixtures::transformOf;

  constexpr float tolerance = 1e-3f;
  const glm::vec3 offset{ 1.0f, 2.0f, 3.0f };

  const uuids::uuid sceneUUID = uuids::uuid::from_string("11111111-1111-4111-8111-111111111111").value();
  const uuids::uuid prefabUUID = uuids::uuid::from_string("22222222-2222-4222-8222-222222222222").value();

  struct Project {
    std::shared_ptr<ComponentRegistry> componentRegistry = std::make_shared<ComponentRegistry>();
    AssetRegistry assets;
    SceneManager scenes;
    ProjectSerializer serializer{ &assets, &scenes, componentRegistry };

    Project()
    {
      registerDataComponents(*componentRegistry);
    }
  };

  void place(const std::shared_ptr<Object>& object, const glm::vec3& position, const glm::vec3& rotation,
             const glm::vec3& scale)
  {
    transformOf(object)->setPosition(position);
    transformOf(object)->setRotation(rotation);
    transformOf(object)->setScale(scale);
  }

  template <typename Shape>
  std::shared_ptr<Object> addShape(ObjectManager& manager, const std::string& name,
                                   const std::shared_ptr<Object>& parent = nullptr)
  {
    auto object = std::make_shared<Object>(name);
    object->setParent(parent);
    manager.addObject(object);

    auto collider = std::make_shared<Shape>();
    collider->setPosition(offset);
    object->addComponent(collider);

    return object;
  }

  // Where the world-axis rule put each collider: the offset added to the object's world position.
  std::map<std::string, glm::vec3> additiveCenters(const ObjectManager& manager)
  {
    std::map<std::string, glm::vec3> centers;
    for (const auto& object : manager.getAllObjects())
    {
      centers.emplace(object->getName(), transformOf(object)->getPosition() + offset);
    }

    return centers;
  }

  std::map<std::string, glm::vec3> colliderCenters(const ObjectManager& manager)
  {
    std::map<std::string, glm::vec3> centers;
    for (const auto& object : manager.getAllObjects())
    {
      if (const auto collider = object->getComponent<Collider>(ComponentType::collider))
      {
        centers.emplace(object->getName(), collider->getPosition());
      }
    }

    return centers;
  }

  void expectSameCenters(const std::map<std::string, glm::vec3>& actual,
                         const std::map<std::string, glm::vec3>& expected)
  {
    ASSERT_EQ(actual.size(), expected.size());
    for (const auto& [name, center] : expected)
    {
      ASSERT_TRUE(actual.contains(name)) << name;
      expectNear(name.c_str(), actual.at(name), center, tolerance);
    }
  }

  void buildScene(ObjectManager& manager)
  {
    place(addShape<BoxCollider>(manager, "Box"), { 4, 0, 0 }, { 30, 40, 50 }, { 2, 3, 4 });
    place(addShape<SphereCollider>(manager, "Sphere"), { 0, 5, 0 }, { 0, 90, 0 }, { 2, 2, 2 });
    place(addShape<ConvexMeshCollider>(manager, "Hull"), { 0, 0, 6 }, { 10, 20, 30 }, { 1, 2, 1 });

    const auto parent = addShape<CylinderCollider>(manager, "Parent");
    place(parent, { -3, 1, 2 }, { 0, 45, 90 }, { 2, 1, 3 });
    place(addShape<CapsuleCollider>(manager, "Child", parent), { 1, 2, 3 }, { 15, 0, 25 }, { 0.5f, 2, 1 });
  }

  // A version-0 file: what the current serializer writes, without the key that marks it.
  nlohmann::json versionZero(const Project& project)
  {
    auto json = project.serializer.serialize();
    json.erase("formatVersion");

    return json;
  }

  const ObjectManager& sceneObjects(const Project& project)
  {
    return *project.scenes.getScene(sceneUUID)->getObjectManager();
  }

  // The prefab body as a live tree, the way a drop into a scene builds it.
  std::map<std::string, glm::vec3> prefabCenters(const Project& project)
  {
    ObjectManager scratch(project.componentRegistry);
    static_cast<void>(scratch.restoreSubtree(project.assets.getPrefabBody(prefabUUID), nullptr, 0));

    return colliderCenters(scratch);
  }

  struct Saved {
    nlohmann::json json;
    std::map<std::string, glm::vec3> scene;
    std::map<std::string, glm::vec3> prefab;
  };

  Saved savedProject()
  {
    Project source;
    const auto scene = std::make_shared<SceneAsset>(sceneUUID, "Scene", source.componentRegistry);
    buildScene(*scene->getObjectManager());
    source.scenes.addScene(scene);

    ObjectManager scratch(source.componentRegistry);
    const auto root = addShape<BoxCollider>(scratch, "Root");
    place(root, { 1, 1, 1 }, { 0, 90, 0 }, { 3, 3, 3 });
    place(addShape<SphereCollider>(scratch, "Leaf", root), { 0, 2, 0 }, { 45, 0, 0 }, { 1, 2, 1 });
    source.assets.registerAsset({ .uuid = prefabUUID, .type = AssetType::Prefab, .path = "Prefab",
                                  .body = root->serialize().dump() });

    return { versionZero(source), additiveCenters(*scene->getObjectManager()), additiveCenters(scratch) };
  }

  nlohmann::json localOffset(const std::shared_ptr<Object>& object)
  {
    return object->getComponent<Collider>(ComponentType::collider)->serialize().at("position");
  }
}

TEST(ColliderOffsetMigration, AProjectWithoutAVersionKeepsEveryColliderWhereItWas)
{
  const auto saved = savedProject();
  Project loaded;
  loaded.serializer.deserialize(saved.json);

  expectSameCenters(colliderCenters(sceneObjects(loaded)), saved.scene);
  expectSameCenters(prefabCenters(loaded), saved.prefab);

  // Positive control: the offsets themselves had to change to stay put.
  for (const auto& object : sceneObjects(loaded).getAllObjects())
  {
    EXPECT_NE(localOffset(object), nlohmann::json({ 1.0f, 2.0f, 3.0f })) << object->getName();
  }
}

TEST(ColliderOffsetMigration, SavingWritesTheVersionAndLoadingAgainConvertsNothing)
{
  const auto saved = savedProject();
  Project first;
  first.serializer.deserialize(saved.json);
  const auto resaved = first.serializer.serialize();
  ASSERT_EQ(resaved.at("formatVersion"), projectFormatVersion);

  Project second;
  second.serializer.deserialize(resaved);

  expectSameCenters(colliderCenters(sceneObjects(second)), saved.scene);
  expectSameCenters(prefabCenters(second), saved.prefab);
}

TEST(ColliderOffsetMigration, AZeroScaleAxisKeepsTheTurnedOffsetAndStaysFinite)
{
  Project source;
  const auto scene = std::make_shared<SceneAsset>(sceneUUID, "Scene", source.componentRegistry);
  place(addShape<BoxCollider>(*scene->getObjectManager(), "Flat"), { 0, 0, 0 }, { 0, 0, 0 }, { 0, 2, 2 });
  source.scenes.addScene(scene);

  Project loaded;
  loaded.serializer.deserialize(versionZero(source));

  const auto box = sceneObjects(loaded).getAllObjects().front()->getComponent<BoxCollider>(ComponentType::collider);
  expectNear("offset", box->getLocalPosition(), { 1.0f, 1.0f, 1.5f });
}

TEST(ColliderOffsetMigration, APrefabWithNothingToConvertKeepsItsBody)
{
  Project source;
  ObjectManager scratch(source.componentRegistry);
  const auto root = std::make_shared<Object>("Plain");
  scratch.addObject(root);
  root->addComponent(std::make_shared<BoxCollider>());
  const std::string body = root->serialize().dump(2);
  const std::string broken = R"({"name":"Broken"})";
  source.assets.registerAsset({ .uuid = prefabUUID, .type = AssetType::Prefab, .path = "Plain", .body = body });
  source.assets.registerAsset({ .uuid = sceneUUID, .type = AssetType::Prefab, .path = "Broken", .body = broken });

  Project loaded;
  loaded.serializer.deserialize(versionZero(source));

  ASSERT_NE(loaded.assets.getByUUID(prefabUUID), nullptr);
  ASSERT_NE(loaded.assets.getByUUID(sceneUUID), nullptr);
  // The file embeds the body as JSON, so compare it parsed.
  EXPECT_EQ(nlohmann::json::parse(loaded.assets.getByUUID(prefabUUID)->body), nlohmann::json::parse(body));
  EXPECT_EQ(nlohmann::json::parse(loaded.assets.getByUUID(sceneUUID)->body), nlohmann::json::parse(broken));
}

TEST(ColliderOffsetMigration, TheShippedTemplatesAreCurrentAndHoldNoOffsets)
{
  std::size_t colliders = 0;
  for (const auto& entry : std::filesystem::directory_iterator(templateTest::sourceRoot / "templates"))
  {
    if (!entry.is_directory())
    {
      continue;
    }

    SCOPED_TRACE(entry.path().filename().string());
    EXPECT_EQ(templateTest::projectJson(entry.path()).at("formatVersion"), projectFormatVersion);

    templateTest::LoadedTemplate loaded(entry.path());
    ASSERT_TRUE(loaded.loaded);

    for (const auto& [uuid, scene] : loaded.sceneManager.getScenes())
    {
      for (const auto& object : scene->getObjectManager()->getAllObjects())
      {
        const auto collider = object->getComponent<Collider>(ComponentType::collider);
        if (collider && !collider->isTerrain())
        {
          expectNear(object->getName().c_str(), collider->getPosition(), transformOf(object)->getPosition());
          ++colliders;
        }
      }
    }
  }

  EXPECT_GT(colliders, 0u);
}
