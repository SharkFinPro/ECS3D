#include <gtest/gtest.h>

#include "TestScene.h"
#include <ComponentRegistry.h>
#include <ObjectChoices.h>
#include <ObjectTreeOrder.h>
#include <ScriptObjectReferences.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Script.h>
#include <nlohmann/json.hpp>

#include <cstddef>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include <uuid.h>

namespace {
  using nlohmann::json;

  json entry(const std::string& name, const std::string& value, const bool marked = true)
  {
    json field = { { "name", name }, { "type", "string" }, { "value", value } };
    if (marked)
    {
      field["object"] = true;
    }

    return field;
  }

  std::shared_ptr<Script> addFields(const fixtures::Scene& scene, const std::shared_ptr<Object>& object,
                                    const json& fields)
  {
    const auto script = std::dynamic_pointer_cast<Script>(scene.componentRegistry->create("Script"));
    object->addComponent(script);
    script->setClassName("Door");
    script->setFields(fields);

    return script;
  }

  std::string valueOf(const std::shared_ptr<Object>& object, const std::size_t field)
  {
    const auto script = std::dynamic_pointer_cast<Script>(object->getScripts().at(0));

    return script->getFields().at(field).at("value").get<std::string>();
  }

  std::string text(const std::shared_ptr<Object>& object)
  {
    return uuids::to_string(object->getUUID());
  }

  std::string braced(const std::shared_ptr<Object>& object)
  {
    std::string upper = text(object);
    for (auto& character : upper)
    {
      character = character >= 'a' && character <= 'f' ? static_cast<char>(character - 'a' + 'A') : character;
    }

    return "{" + upper + "}";
  }

  // A group whose child holds every kind of value: a reference to the root, to itself, outside, and unmarked text.
  struct Group {
    fixtures::Scene scene = fixtures::makeScene();
    std::shared_ptr<Object> outside = fixtures::addObject(scene, "Outside");
    std::shared_ptr<Object> root = fixtures::addObject(scene, "Root");
    std::shared_ptr<Object> child = fixtures::addChildObject(scene, "Child", root);

    Group()
    {
      addFields(scene, child, json::array({ entry("up", text(root)), entry("self", braced(child)),
                                            entry("away", text(outside)), entry("plain", text(root), false) }));
      addFields(scene, root, json::array({ entry("down", text(child)) }));
    }

    void expectRetargeted(const std::shared_ptr<Object>& copy) const
    {
      const auto copiedChild = copy->getChildren().at(0);
      EXPECT_EQ(valueOf(copy, 0), text(copiedChild));
      EXPECT_EQ(valueOf(copiedChild, 0), text(copy));
      EXPECT_EQ(valueOf(copiedChild, 1), text(copiedChild));
      EXPECT_EQ(valueOf(copiedChild, 2), text(outside));
      EXPECT_EQ(valueOf(copiedChild, 3), text(root));
    }
  };

  TEST(ScriptObjectReference, ACopyRetargetsReferencesInListsAndStructs)
  {
    const auto scene = fixtures::makeScene();
    const auto root = fixtures::addObject(scene, "Root");
    const auto outside = fixtures::addObject(scene, "Outside");
    const json member = { { "name", "target" }, { "type", "string" }, { "object", true } };
    const json structure = { { "type", "struct" }, { "fields", { member, { { "name", "text" },
                                                                          { "type", "string" } } } } };
    const json value = { { "target", text(root) }, { "text", text(root) } };
    json list = { { "name", "waves" }, { "type", "list" }, { "element", structure },
                  { "value", { value, { { "target", text(outside) } } } } };
    json single = structure;
    single["name"] = "spawn";
    single["value"] = value;
    const json plain = { { "name", "buttons" }, { "type", "list" },
                         { "element", { { "type", "string" }, { "object", true } } },
                         { "value", { text(root) } } };
    addFields(scene, root, json::array({ list, single, plain }));

    scene.objectManager->duplicateObject(root);
    const auto copy = scene.objectManager->getObjects().back();

    const auto fields = std::dynamic_pointer_cast<Script>(copy->getScripts().at(0))->getFields();
    EXPECT_EQ(fields.at(0).at("value").at(0), (json{ { "target", text(copy) }, { "text", text(root) } }));
    EXPECT_EQ(fields.at(0).at("value").at(1).at("target"), text(outside));
    EXPECT_EQ(fields.at(1).at("value").at("target"), text(copy));
    EXPECT_EQ(fields.at(2).at("value").at(0), text(copy));
  }

  TEST(ScriptObjectReference, ADuplicateNamesItsOwnObjects)
  {
    const Group group;

    group.scene.objectManager->duplicateObject(group.root);

    const auto& roots = group.scene.objectManager->getObjects();
    ASSERT_EQ(roots.size(), 3u);
    group.expectRetargeted(roots.back());
    EXPECT_EQ(valueOf(group.root, 0), text(group.child));
  }

  // A hand-edited prefab can repeat a uuid.
  TEST(ScriptObjectReference, AReferenceToARepeatedUuidNamesTheFirstObjectHoldingIt)
  {
    const Group group;
    fixtures::addChildObject(group.scene, "Twin", group.root);
    auto body = group.root->serialize();
    body["children"][1]["uuid"] = body["children"][0]["uuid"];

    const auto spawned = group.scene.objectManager->instantiate(body);

    ASSERT_NE(spawned, nullptr);
    EXPECT_EQ(valueOf(spawned, 0), text(spawned->getChildren().at(0)));
  }

  TEST(ScriptObjectReference, RenamingAnObjectKeepsTheReference)
  {
    const Group group;
    const auto value = valueOf(group.root, 0);

    group.child->setName("Renamed");

    EXPECT_EQ(valueOf(group.root, 0), value);
    EXPECT_EQ(objectChoices::referenceLabel(group.scene.objectManager.get(), value), "Root / Renamed");
  }

  TEST(ScriptObjectReference, ASpawnedPrefabBodyNamesItsOwnObjects)
  {
    const Group group;
    const auto body = group.root->serialize();

    const auto spawned = group.scene.objectManager->instantiate(body);

    ASSERT_NE(spawned, nullptr);
    group.expectRetargeted(spawned);
  }

  TEST(ScriptObjectReference, OnlyAMarkedStringEntryIsRetargeted)
  {
    const std::unordered_map<std::string, std::string> renamed{ { "123e4567-e89b-12d3-a456-426614174000", "new" } };
    const std::string old = "123e4567-e89b-12d3-a456-426614174000";

    auto marked = entry("a", old);
    retargetScriptObjectReference(marked, renamed);
    EXPECT_EQ(marked.at("value"), "new");

    json number = { { "type", "int" }, { "object", true }, { "value", old } };
    json wrongMark = { { "type", "string" }, { "object", "yes" }, { "value", old } };
    for (auto* other : { &number, &wrongMark })
    {
      retargetScriptObjectReference(*other, renamed);
      EXPECT_EQ(other->at("value"), old);
    }
  }

  TEST(ObjectChoicesReference, ListsEveryObjectTheOwnerIncludedAfterNone)
  {
    const Group group;

    const auto choices = objectChoices::buildChoices(group.scene.objectManager.get(), {}, objectChoices::noneLabel);

    ASSERT_EQ(choices.size(), 4u);
    EXPECT_EQ(choices[0].label, objectChoices::noneLabel);
    EXPECT_EQ(objectChoices::referenceValue(choices[0].uuid), "");
    EXPECT_EQ(objectChoices::referenceValue(choices[3].uuid), text(group.child));
  }

  TEST(ObjectChoicesReference, LabelsAFieldByWhatItHolds)
  {
    const Group group;
    const auto* manager = group.scene.objectManager.get();

    EXPECT_EQ(objectChoices::referenceLabel(manager, ""), objectChoices::noneLabel);
    EXPECT_EQ(objectChoices::referenceLabel(manager, braced(group.child)), "Root / Child");
    EXPECT_EQ(objectChoices::referenceLabel(manager, "door"), objectChoices::missingLabel);
    EXPECT_EQ(objectChoices::referenceLabel(manager, "123e4567-e89b-12d3-a456-426614174000"),
              objectChoices::missingLabel);
  }

  TEST(ObjectChoicesReference, TakesADropOnlyOfAnObjectOfTheTree)
  {
    const Group group;
    const auto* manager = group.scene.objectManager.get();

    EXPECT_EQ(objectChoices::droppedReference(manager, text(group.child)), text(group.child));
    EXPECT_FALSE(objectChoices::droppedReference(manager, "123e4567-e89b-12d3-a456-426614174000").has_value());
    EXPECT_FALSE(objectChoices::droppedReference(manager, "not a uuid").has_value());
    EXPECT_FALSE(objectChoices::droppedReference(nullptr, text(group.child)).has_value());
  }

  TEST(ObjectTreePress, APlainPressSelectsOnReleaseAndADragCancelsIt)
  {
    using objectTreeOrder::HeldPress;

    EXPECT_TRUE(objectTreeOrder::selectsOnRelease(true, false, false));
    EXPECT_FALSE(objectTreeOrder::selectsOnRelease(false, false, false));
    EXPECT_FALSE(objectTreeOrder::selectsOnRelease(true, true, false));
    EXPECT_FALSE(objectTreeOrder::selectsOnRelease(true, false, true));

    EXPECT_EQ(objectTreeOrder::heldPress(false, true, false), HeldPress::wait);
    EXPECT_EQ(objectTreeOrder::heldPress(false, false, true), HeldPress::select);
    EXPECT_EQ(objectTreeOrder::heldPress(true, true, false), HeldPress::cancel);
    EXPECT_EQ(objectTreeOrder::heldPress(true, false, true), HeldPress::cancel);
    EXPECT_EQ(objectTreeOrder::heldPress(false, false, false), HeldPress::cancel);
  }
}
