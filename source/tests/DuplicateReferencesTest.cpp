#include <gtest/gtest.h>

#include "TestScene.h"
#include "ComponentRegistry.h"
#include "ObjectManagerFixtures.h"
#include "Replication.h"
#include "edits/EditHistory.h"
#include "edits/RecordEdits.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/FixedJoint.h"
#include "objects/components/HingeJoint.h"
#include "objects/components/Script.h"

#include <nlohmann/json.hpp>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <uuid.h>

// References between objects duplicated by one batch move to the copies.
namespace {
  using namespace objectManagerFixtures;
  using nlohmann::json;
  using replication::SceneEditResult;

  json field(const std::string& name, const uuids::uuid& target, const bool marked = true)
  {
    json entry = { { "name", name }, { "type", "string" }, { "value", uuids::to_string(target) } };
    if (marked)
    {
      entry["object"] = true;
    }

    return entry;
  }

  std::string valueOf(const std::shared_ptr<Object>& object, const std::size_t index)
  {
    const auto script = std::dynamic_pointer_cast<Script>(object->getScripts().at(0));

    return script->getFields().at(index).at("value").get<std::string>();
  }

  std::string text(const std::shared_ptr<Object>& object)
  {
    return uuids::to_string(object->getUUID());
  }

  void addScript(const Scene& scene, const std::shared_ptr<Object>& object, const json& fields)
  {
    const auto script = std::dynamic_pointer_cast<Script>(scene.componentRegistry->create("Script"));
    object->addComponent(script);
    script->setClassName("Door");
    script->setFields(fields);
  }

  template <typename Joint>
  std::shared_ptr<Joint> addJoint(const std::shared_ptr<Object>& object, const uuids::uuid& target)
  {
    const auto joint = std::make_shared<Joint>();
    object->addComponent(joint);
    joint->setConnectedObject(target);

    return joint;
  }

  template <typename Joint>
  uuids::uuid connected(const std::shared_ptr<Object>& object, const ComponentType type)
  {
    return object->getComponent<Joint>(type)->getConnectedObject();
  }

  uuids::uuid hingeOf(const std::shared_ptr<Object>& object)
  {
    return connected<HingeJoint>(object, ComponentType::hingeJoint);
  }

  uuids::uuid weldOf(const std::shared_ptr<Object>& object)
  {
    return connected<FixedJoint>(object, ComponentType::fixedJoint);
  }

  // A door and a button, a child of the button, that name each other, and an object neither copy takes along.
  struct Doorway {
    Scene scene = makeScene();
    std::shared_ptr<Object> outside = addObject(scene, "Outside");
    std::shared_ptr<Object> door = addObject(scene, "Door");
    std::shared_ptr<Object> panel = addObject(scene, "Panel");
    std::shared_ptr<Object> button = addChildObject(scene, "Button", panel);

    Doorway()
    {
      addScript(scene, door, json::array({ field("button", button->getUUID()), field("away", outside->getUUID()),
                                           field("plain", button->getUUID(), false) }));
      addScript(scene, button, json::array({ field("door", door->getUUID()) }));
      addJoint<HingeJoint>(door, button->getUUID());
      addJoint<FixedJoint>(button, door->getUUID());
    }

    // The batch duplicating the two selected roots, in the order given.
    [[nodiscard]] json duplicateBoth(const bool doorFirst) const
    {
      std::vector<json> ops;
      for (const auto& source : { doorFirst ? door : panel, doorFirst ? panel : door })
      {
        const auto copy = source == door ? doorCopy : panelCopy;
        ops.push_back(replication::buildDuplicateObject(source->getUUID(), &copy));
      }

      return replication::buildBatch(ops);
    }

    void expectCopiesNameEachOther() const
    {
      const auto newDoor = scene.objectManager->getObjectByUUID(doorCopy);
      const auto newPanel = scene.objectManager->getObjectByUUID(panelCopy);
      ASSERT_TRUE(newDoor && newPanel);
      const auto newButton = newPanel->getChildren().at(0);

      EXPECT_EQ(valueOf(newDoor, 0), text(newButton));
      EXPECT_EQ(valueOf(newDoor, 1), text(outside));
      EXPECT_EQ(valueOf(newDoor, 2), text(button));
      EXPECT_EQ(valueOf(newButton, 0), text(newDoor));
      EXPECT_EQ(hingeOf(newDoor), newButton->getUUID());
      EXPECT_EQ(weldOf(newButton), newDoor->getUUID());
    }

    void expectOriginalsUnchanged() const
    {
      EXPECT_EQ(valueOf(door, 0), text(button));
      EXPECT_EQ(valueOf(button, 0), text(door));
      EXPECT_EQ(hingeOf(door), button->getUUID());
      EXPECT_EQ(weldOf(button), door->getUUID());
    }

    const uuids::uuid doorCopy = uuids::uuid::from_string("123e4567-e89b-12d3-a456-426614174001").value();
    const uuids::uuid panelCopy = uuids::uuid::from_string("123e4567-e89b-12d3-a456-426614174002").value();
  };

  TEST(DuplicateReferences, CopiesNameEachOtherInEitherSelectionOrder)
  {
    for (const bool doorFirst : { true, false })
    {
      SCOPED_TRACE(doorFirst);
      const Doorway doorway;

      ASSERT_EQ(replication::applySceneEdit(*doorway.scene.objectManager, doorway.duplicateBoth(doorFirst)),
                SceneEditResult::applied);

      doorway.expectCopiesNameEachOther();
      doorway.expectOriginalsUnchanged();
    }
  }

  TEST(DuplicateReferences, UndoRemovesTheCopiesAndRedoMakesTheSameReferences)
  {
    const Doorway doorway;
    auto& objects = *doorway.scene.objectManager;
    const auto batch = doorway.duplicateBoth(true);
    const auto commands = edits::commandsForSceneEdit(batch, objects);
    ASSERT_TRUE(commands.has_value());
    ASSERT_EQ(replication::applySceneEdit(objects, batch), SceneEditResult::applied);
    const auto buttonCopy = objects.getObjectByUUID(doorway.panelCopy)->getChildren().at(0)->getUUID();

    edits::EditHistory history;
    history.recordBatch(*commands);

    const auto undone = history.undo(objects);
    ASSERT_TRUE(undone.ok());
    ASSERT_EQ(replication::applySceneEdit(objects, *undone.jsonPayload), SceneEditResult::applied);
    EXPECT_FALSE(objects.getObjectByUUID(doorway.doorCopy));
    EXPECT_FALSE(objects.getObjectByUUID(buttonCopy));

    const auto redone = history.redo(objects);
    ASSERT_TRUE(redone.ok());
    ASSERT_EQ(replication::applySceneEdit(objects, *redone.jsonPayload), SceneEditResult::applied);
    EXPECT_TRUE(objects.getObjectByUUID(buttonCopy));
    doorway.expectCopiesNameEachOther();
  }

  TEST(DuplicateReferences, ARunningSceneMovesTheAuthoredAndTheLiveConnection)
  {
    const Doorway doorway;
    auto& objects = *doorway.scene.objectManager;
    // Authored to an outside object, connected to the button only since the scene started.
    doorway.door->getComponent<HingeJoint>(ComponentType::hingeJoint)->setConnectedObject(doorway.outside->getUUID());
    objects.start();
    doorway.door->getComponent<HingeJoint>(ComponentType::hingeJoint)->setConnectedObject(doorway.button->getUUID());

    ASSERT_EQ(replication::applySceneEdit(objects, doorway.duplicateBoth(false)), SceneEditResult::applied);

    const auto newDoor = objects.getObjectByUUID(doorway.doorCopy);
    const auto newButton = objects.getObjectByUUID(doorway.panelCopy)->getChildren().at(0);
    EXPECT_EQ(hingeOf(newDoor), newButton->getUUID());
    EXPECT_EQ(weldOf(newButton), newDoor->getUUID());
    EXPECT_EQ(valueOf(newDoor, 0), text(newButton));

    const auto weld = newButton->getComponent<FixedJoint>(ComponentType::fixedJoint)->serialize();
    EXPECT_EQ(weld.at("connectedObject"), text(newDoor));
    const auto hinge = newDoor->getComponent<HingeJoint>(ComponentType::hingeJoint)->serialize();
    EXPECT_EQ(hinge.at("connectedObject"), text(doorway.outside));
  }

  TEST(DuplicateReferences, ReferencesInsideStructsAndListsMoveToTheCopies)
  {
    const Doorway doorway;
    auto& objects = *doorway.scene.objectManager;
    const json member = { { "name", "target" }, { "type", "string" }, { "object", true } };
    const json spot = { { "type", "struct" }, { "fields", { member } } };
    const auto naming = [](const std::shared_ptr<Object>& object) { return json{ { "target", text(object) } }; };
    json single = spot;
    single["name"] = "spot";
    single["value"] = naming(doorway.button);
    const json spots = { { "name", "spots" }, { "type", "list" }, { "element", spot },
                         { "value", { naming(doorway.button), naming(doorway.outside) } } };
    const json buttons = { { "name", "buttons" }, { "type", "list" },
                           { "element", { { "type", "string" }, { "object", true } } },
                           { "value", { text(doorway.button) } } };
    const auto script = std::dynamic_pointer_cast<Script>(doorway.door->getScripts().at(0));
    script->setFields(json::array({ single, spots, buttons }));

    ASSERT_EQ(replication::applySceneEdit(objects, doorway.duplicateBoth(true)), SceneEditResult::applied);

    const auto newButton = objects.getObjectByUUID(doorway.panelCopy)->getChildren().at(0);
    const auto copy = objects.getObjectByUUID(doorway.doorCopy);
    const auto fields = std::dynamic_pointer_cast<Script>(copy->getScripts().at(0))->getFields();
    EXPECT_EQ(fields.at(0).at("value"), naming(newButton));
    EXPECT_EQ(fields.at(1).at("value"), (json{ naming(newButton), naming(doorway.outside) }));
    EXPECT_EQ(fields.at(2).at("value"), json::array({ text(newButton) }));
    EXPECT_EQ(script->getFields().at(0).at("value"), naming(doorway.button));
  }

  // The editor never selects both, but the server takes what it is sent.
  TEST(DuplicateReferences, ABatchNamingAParentAndItsChildKeepsEachCopyToItself)
  {
    for (const bool parentFirst : { true, false })
    {
      SCOPED_TRACE(parentFirst);
      const Doorway doorway;
      auto& objects = *doorway.scene.objectManager;
      addJoint<HingeJoint>(doorway.panel, doorway.button->getUUID());
      const auto childCopy = uuids::uuid::from_string("123e4567-e89b-12d3-a456-426614174003").value();
      const auto parent = replication::buildDuplicateObject(doorway.panel->getUUID(), &doorway.panelCopy);
      const auto child = replication::buildDuplicateObject(doorway.button->getUUID(), &childCopy);
      const auto door = replication::buildDuplicateObject(doorway.door->getUUID(), &doorway.doorCopy);

      ASSERT_EQ(replication::applySceneEdit(objects, replication::buildBatch(
                  { parentFirst ? parent : child, parentFirst ? child : parent, door })), SceneEditResult::applied);

      const auto newPanel = objects.getObjectByUUID(doorway.panelCopy);
      EXPECT_EQ(hingeOf(newPanel), newPanel->getChildren().at(0)->getUUID());

      // The door names the copy of the button that the first of the two operations made.
      const auto named = parentFirst ? newPanel->getChildren().at(0)->getUUID() : childCopy;
      const auto newDoor = objects.getObjectByUUID(doorway.doorCopy);
      EXPECT_EQ(hingeOf(newDoor), named);
      EXPECT_EQ(valueOf(newDoor, 0), uuids::to_string(named));
    }
  }

  TEST(DuplicateReferences, ACopiedChildPromotedLaterInTheBatchStillNamesTheOtherCopy)
  {
    const Doorway doorway;
    auto& objects = *doorway.scene.objectManager;

    // The button is promoted out of the panel's copy, which a later operation removes.
    ASSERT_EQ(replication::applySceneEdit(objects, replication::buildBatch(
                { replication::buildDuplicateObject(doorway.panel->getUUID(), &doorway.panelCopy),
                  replication::buildDuplicateObject(doorway.door->getUUID(), &doorway.doorCopy),
                  replication::buildRemoveObject(doorway.panelCopy) })),
              SceneEditResult::applied);

    ASSERT_FALSE(objects.getObjectByUUID(doorway.panelCopy));
    std::shared_ptr<Object> promoted;
    for (const auto& root : objects.getObjects())
    {
      if (root->getName() == "Button")
      {
        promoted = root;
      }
    }
    ASSERT_TRUE(promoted);
    EXPECT_EQ(weldOf(promoted), doorway.doorCopy);
    EXPECT_EQ(valueOf(promoted, 0), uuids::to_string(doorway.doorCopy));
  }

  TEST(DuplicateReferences, DuplicatingACopyMadeByTheSameBatchLeavesItsOwnReferences)
  {
    const Doorway doorway;
    auto& objects = *doorway.scene.objectManager;
    const auto again = uuids::uuid::from_string("123e4567-e89b-12d3-a456-426614174003").value();
    addJoint<HingeJoint>(doorway.panel, doorway.button->getUUID());

    ASSERT_EQ(replication::applySceneEdit(objects, replication::buildBatch(
                { replication::buildDuplicateObject(doorway.panel->getUUID(), &doorway.panelCopy),
                  replication::buildDuplicateObject(doorway.panelCopy, &again) })),
              SceneEditResult::applied);

    for (const auto& uuid : { doorway.panelCopy, again })
    {
      const auto copy = objects.getObjectByUUID(uuid);
      EXPECT_EQ(hingeOf(copy), copy->getChildren().at(0)->getUUID());
    }
  }
}
