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
#include <ObjectChoices.h>

#include <nlohmann/json.hpp>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <uuid.h>

// Joints and script fields that name objects, when those objects are copied or renamed.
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

  std::string text(const std::shared_ptr<Object>& object)
  {
    return uuids::to_string(object->getUUID());
  }

  json naming(const std::shared_ptr<Object>& object)
  {
    return { { "target", text(object) } };
  }

  // A list of structs that each name an object.
  json spots(const json& value)
  {
    const json member = { { "name", "target" }, { "type", "string" }, { "object", true } };

    return { { "name", "spots" }, { "type", "list" }, { "value", value },
             { "element", { { "type", "struct" }, { "fields", { member } } } } };
  }

  json valueOf(const std::shared_ptr<Object>& object, const std::size_t index)
  {
    const auto script = std::dynamic_pointer_cast<Script>(object->getScripts().at(0));

    return script->getFields().at(index).at("value");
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

  // A door and a button, a child of the panel, that name each other, and an object no copy takes along.
  struct Doorway {
    Scene scene = makeScene();
    std::shared_ptr<Object> outside = addObject(scene, "Outside");
    std::shared_ptr<Object> door = addObject(scene, "Door");
    std::shared_ptr<Object> panel = addObject(scene, "Panel");
    std::shared_ptr<Object> button = addChildObject(scene, "Button", panel);

    Doorway()
    {
      addScript(scene, door, json::array({ field("button", button->getUUID()), field("away", outside->getUUID()),
                                           field("plain", button->getUUID(), false),
                                           spots({ naming(button), naming(outside) }) }));
      addScript(scene, button, json::array({ field("door", door->getUUID()), field("panel", panel->getUUID()) }));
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
      EXPECT_EQ(valueOf(newDoor, 3), (json{ naming(newButton), naming(outside) }));
      EXPECT_EQ(valueOf(newButton, 0), text(newDoor));
      EXPECT_EQ(valueOf(newButton, 1), text(newPanel));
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

  TEST(ObjectReference, CopiesNameEachOtherInEitherSelectionOrder)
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

  TEST(ObjectReference, UndoRemovesTheCopiesAndRedoMakesTheSameReferences)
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

  TEST(ObjectReference, ARunningSceneMovesTheAuthoredAndTheLiveConnection)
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

  TEST(ObjectReference, ASpawnedPrefabNamesItsOwnObjectsAndTheFirstOfARepeatedUuid)
  {
    const Doorway doorway;
    addChildObject(doorway.scene, "Twin", doorway.panel);
    addJoint<HingeJoint>(doorway.panel, doorway.button->getUUID());
    auto body = doorway.panel->serialize();
    body["children"][1]["uuid"] = body["children"][0]["uuid"];

    const auto spawned = doorway.scene.objectManager->instantiate(body);

    ASSERT_NE(spawned, nullptr);
    const auto newButton = spawned->getChildren().at(0);
    EXPECT_EQ(hingeOf(spawned), newButton->getUUID());
    EXPECT_EQ(valueOf(newButton, 1), text(spawned));
    EXPECT_EQ(valueOf(newButton, 0), text(doorway.door));
  }

  TEST(ObjectReference, AFieldShowsTheNewNameOfARenamedObject)
  {
    const Doorway doorway;

    doorway.button->setName("Lever");

    EXPECT_EQ(objectChoices::referenceLabel(doorway.scene.objectManager.get(), valueOf(doorway.door, 0)),
              "Panel / Lever");
  }
}
