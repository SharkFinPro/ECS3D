#include <gtest/gtest.h>

#include "Replication.h"
#include <Protocol.h>
#include "TestScene.h"
#include "edits/EditCommand.h"
#include "edits/RecordEdits.h"
#include "edits/StoredComponent.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/collisions/StaticMeshCollider.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <string>

namespace {
  nlohmann::json meshBlob(const int layer, const char letter)
  {
    return { { "type", "Collider" }, { "subType", "StaticMesh" }, { "layer", layer },
             { "mesh", std::string(4000, letter) } };
  }
}

TEST(StoredComponent, GivesTheBlobBack)
{
  const auto mesh = meshBlob(1, 'a');
  EXPECT_EQ(edits::StoredComponent(mesh).json(), mesh);
  EXPECT_FALSE(edits::StoredComponent(mesh).fields().contains("mesh"));

  const nlohmann::json box{ { "type", "Collider" }, { "subType", "Box" } };
  EXPECT_EQ(edits::StoredComponent(box).json(), box);
  EXPECT_EQ(edits::StoredComponent(box).meshText(), nullptr);

  const nlohmann::json none{ { "subType", "StaticMesh" }, { "mesh", "" } };
  EXPECT_EQ(edits::StoredComponent(none).json(), none);
}

TEST(StoredComponent, HoldsOneCopyOfEqualMeshText)
{
  const edits::StoredComponent before(meshBlob(1, 'a'));
  const edits::StoredComponent after(meshBlob(2, 'a'));
  const edits::StoredComponent other(meshBlob(1, 'b'));

  ASSERT_NE(before.meshText(), nullptr);
  EXPECT_EQ(before.meshText(), after.meshText());
  EXPECT_NE(before.meshText(), other.meshText());

  EXPECT_EQ(before, edits::StoredComponent(meshBlob(1, 'a')));
  EXPECT_NE(before, after);
  EXPECT_NE(before, other);
}

TEST(StoredComponent, AnAddedComponentIsRedoneWithTheDataItArrivedWith)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Room");
  const uuids::uuid model = *uuids::uuid::from_string("12345678-1234-1234-1234-123456789abc");

  StaticMeshCollider collider;
  collider.setSourceModel(model);
  ASSERT_TRUE(collider.setMesh({ { 0, 0, 0 }, { 1, 0, 0 }, { 0, 0, 1 } }, { 0, 1, 2 }));
  const nlohmann::json data = collider.serialize();

  const auto command = edits::commandForSceneEdit(
    replication::buildAddComponent(object->getUUID(), "StaticMesh", &data), *scene.objectManager);
  ASSERT_TRUE(command.has_value());

  const auto redo = command->buildRedoJSON(*scene.objectManager);
  ASSERT_TRUE(redo.contains("data"));
  EXPECT_EQ(redo.at("data"), data);

  // The model is a reference of the step, as it is of a removal.
  const auto targets = command->targets();
  EXPECT_TRUE(std::ranges::any_of(targets, [&model](const auto& target) { return target.uuid == model; }));
}

namespace {
  nlohmann::json meshCollider(const float size)
  {
    StaticMeshCollider collider;
    static_cast<void>(collider.setMesh({ { 0, 0, 0 }, { size, 0, 0 }, { 0, 0, size } }, { 0, 1, 2 }));
    return collider.serialize();
  }
}

TEST(StoredComponent, UndoAndRedoOfAMeshComponentEditSendTheMeshText)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Room");
  const auto before = meshCollider(1.0f);
  const auto after = meshCollider(2.0f);

  const auto command = edits::EditCommand::componentEdit(object->getUUID(), before, after);
  const auto undo = command.buildUndoMessage(*scene.objectManager);
  const auto redo = command.buildRedoMessage(*scene.objectManager);

  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager,
                                        replication::buildAddComponent(object->getUUID(), "StaticMesh", &after)),
            replication::SceneEditResult::applied);

  replication::applyComponentEdit(*scene.objectManager, undo);
  EXPECT_EQ(object->getComponent<Collider>(ComponentType::collider)->serialize(), before);

  replication::applyComponentEdit(*scene.objectManager, redo);
  EXPECT_EQ(object->getComponent<Collider>(ComponentType::collider)->serialize(), after);
}

TEST(StoredComponent, UndoOfARemovalPutsTheMeshBack)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Room");
  const auto data = meshCollider(1.0f);
  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager,
                                        replication::buildAddComponent(object->getUUID(), "StaticMesh", &data)),
            replication::SceneEditResult::applied);

  const auto remove = replication::buildRemoveComponent(object->getUUID(),
                                                        object->getComponent<Collider>(ComponentType::collider));
  const auto command = edits::commandForSceneEdit(remove, *scene.objectManager);
  ASSERT_TRUE(command.has_value());
  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, remove), replication::SceneEditResult::applied);

  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, command->buildUndoJSON(*scene.objectManager)),
            replication::SceneEditResult::applied);
  EXPECT_EQ(object->getComponent<Collider>(ComponentType::collider)->serialize(), data);

  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, command->buildRedoJSON(*scene.objectManager)),
            replication::SceneEditResult::applied);
  EXPECT_EQ(object->getComponent<Collider>(ComponentType::collider), nullptr);
}
