#include <gtest/gtest.h>

#include "ObjectManagerFixtures.h"
#include <ClipboardText.h>
#include <ComponentRegistry.h>
#include <EditBroadcast.h>
#include <ObjectClipboard.h>
#include <Replication.h>
#include <edits/EditHistory.h>
#include <edits/RecordEdits.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/HingeJoint.h>
#include <objects/components/Script.h>
#include <objects/components/Transform.h>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <cmath>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
  using namespace objectManagerFixtures;
  using fixtures::transformOf;

  std::shared_ptr<HingeJoint> addJoint(const Scene& scene, const std::shared_ptr<Object>& object,
                                       const uuids::uuid& connected)
  {
    const auto joint = std::dynamic_pointer_cast<HingeJoint>(scene.componentRegistry->create("HingeJoint"));
    object->addComponent(joint);
    joint->setConnectedObject(connected);
    return joint;
  }

  void addReferenceScript(const Scene& scene, const std::shared_ptr<Object>& object, const uuids::uuid& target)
  {
    const auto script = std::dynamic_pointer_cast<Script>(scene.componentRegistry->create("Script"));
    object->addComponent(script);
    script->setClassName("Follower");
    script->setFields({ { { "name", "target" }, { "type", "string" }, { "value", uuids::to_string(target) } } });
  }

  std::string copied(const Scene& scene, const std::vector<uuids::uuid>& objects)
  {
    return objectClipboard::copyText(*scene.objectManager, objects).text.value();
  }

  nlohmann::json contentOf(const std::string& text)
  {
    return clipboardText::parse(text, objectClipboard::clipboardKind).content.value();
  }

  std::string copyError(const Scene& scene, const std::shared_ptr<Object>& object)
  {
    const auto copy = objectClipboard::copyText(*scene.objectManager, { object->getUUID() });
    EXPECT_FALSE(copy.text.has_value());
    return copy.error;
  }

  std::string textOf(const nlohmann::json& content)
  {
    return clipboardText::write(objectClipboard::clipboardKind, content).value();
  }

  nlohmann::json pasted(const Scene& scene, const std::string& text, const std::shared_ptr<Object>& parent = nullptr)
  {
    const auto paste = objectClipboard::pasteEdit(text, *scene.objectManager, parent);
    EXPECT_TRUE(paste.edit.has_value()) << paste.error;
    return paste.edit.value_or(nlohmann::json());
  }

  void applyEdit(const Scene& scene, const nlohmann::json& edit)
  {
    ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, edit), replication::SceneEditResult::applied);
  }

  std::string refusal(const Scene& scene, const std::string& text, const std::shared_ptr<Object>& parent = nullptr)
  {
    const auto paste = objectClipboard::pasteEdit(text, *scene.objectManager, parent);
    EXPECT_FALSE(paste.edit.has_value());
    return paste.error;
  }

  nlohmann::json rootsOf(const Scene& scene)
  {
    nlohmann::json roots = nlohmann::json::array();
    for (const auto& object : scene.objectManager->getObjects())
    {
      roots.push_back(object->serialize());
    }
    return roots;
  }

  void expectSameWorld(const std::shared_ptr<Object>& actual, const std::shared_ptr<Object>& expected)
  {
    const auto a = transformOf(actual);
    const auto e = transformOf(expected);
    EXPECT_LT(glm::distance(a->getPosition(), e->getPosition()), 1e-3f);
    EXPECT_LT(glm::distance(a->getScale(), e->getScale()), 1e-3f);
    EXPECT_GT(std::abs(glm::dot(a->getOrientation(), e->getOrientation())), 0.9999f);
  }

  std::shared_ptr<Object> addPlaced(const Scene& scene, const std::string& name,
                                    const std::shared_ptr<Object>& parent, const float offset)
  {
    auto object = parent ? addChildObject(scene, name, parent) : addObject(scene, name);
    const auto transform = transformOf(object);
    transform->setPosition({ offset, offset * 0.5f, -offset });
    transform->setRotation({ 10.0f * offset, 25.0f, 0.0f });
    transform->setScale(glm::vec3(1.0f + 0.25f * offset));
    return object;
  }
}

TEST(ObjectClipboard, CopiesTakeNewIdsAndReferencesInsideTheGroupFollowThem)
{
  const auto scene = makeScene();
  const auto outside = addObject(scene, "Outside");
  const auto first = addObject(scene, "First");
  const auto child = addChildObject(scene, "Child", first);
  const auto second = addObject(scene, "Second");
  addJoint(scene, first, second->getUUID());
  addJoint(scene, child, outside->getUUID());
  addReferenceScript(scene, second, child->getUUID());

  const auto edit = pasted(scene, copied(scene, { first->getUUID(), second->getUUID() }));
  ASSERT_NO_FATAL_FAILURE(applyEdit(scene, edit));

  const auto& roots = scene.objectManager->getObjects();
  ASSERT_EQ(roots.size(), 5u);
  const auto& firstCopy = roots[3];
  const auto& secondCopy = roots[4];
  ASSERT_EQ(firstCopy->getName(), "First");
  const auto& childCopy = firstCopy->getChildren().at(0);

  std::vector<uuids::uuid> source;
  std::vector<uuids::uuid> copies;
  collectUUIDs(first, source);
  collectUUIDs(second, source);
  collectUUIDs(firstCopy, copies);
  collectUUIDs(secondCopy, copies);
  EXPECT_TRUE(disjointUUIDs(source, copies));
  EXPECT_TRUE(noDuplicateUUIDs(copies));

  const auto jointOf = [](const std::shared_ptr<Object>& object) {
    return object->getComponent<HingeJoint>(ComponentType::hingeJoint)->getConnectedObject();
  };
  EXPECT_EQ(jointOf(firstCopy), secondCopy->getUUID());
  EXPECT_EQ(jointOf(childCopy), outside->getUUID());

  const auto script = std::dynamic_pointer_cast<Script>(secondCopy->getScripts().at(0));
  EXPECT_EQ(script->getFields().at(0).at("value"), uuids::to_string(childCopy->getUUID()));
}

TEST(ObjectClipboard, PastesIntoAnotherScene)
{
  const auto source = makeScene();
  const auto object = addPlaced(source, "Traveler", nullptr, 2.0f);
  addChildObject(source, "Passenger", object);
  const auto target = makeScene();

  ASSERT_NO_FATAL_FAILURE(applyEdit(target, pasted(target, copied(source, { object->getUUID() }))));

  const auto& roots = target.objectManager->getObjects();
  ASSERT_EQ(roots.size(), 1u);
  EXPECT_EQ(roots[0]->getName(), "Traveler");
  EXPECT_EQ(roots[0]->getChildren().at(0)->getName(), "Passenger");
  EXPECT_NE(roots[0]->getUUID(), object->getUUID());
  expectSameWorld(roots[0], object);
}

TEST(ObjectClipboard, PastingUnderTheSameParentKeepsTheLocalTransformExactly)
{
  const auto scene = makeScene();
  const auto parent = addPlaced(scene, "Parent", nullptr, 3.0f);
  const auto object = addPlaced(scene, "Object", parent, 1.3f);

  const auto edit = pasted(scene, copied(scene, { object->getUUID() }), parent);
  ASSERT_NO_FATAL_FAILURE(applyEdit(scene, edit));

  const auto copy = transformOf(parent->getChildren().at(1));
  EXPECT_EQ(copy->getLocalPosition(), transformOf(object)->getLocalPosition());
  EXPECT_EQ(copy->getLocalRotation(), transformOf(object)->getLocalRotation());
  EXPECT_EQ(copy->getLocalScale(), transformOf(object)->getLocalScale());
}

TEST(ObjectClipboard, PastingElsewhereKeepsTheWorldPlacement)
{
  const auto scene = makeScene();
  const auto parent = addPlaced(scene, "Parent", nullptr, 3.0f);
  const auto other = addPlaced(scene, "Other", nullptr, -1.5f);
  const auto object = addPlaced(scene, "Object", parent, 1.3f);
  const auto text = copied(scene, { object->getUUID() });

  ASSERT_NO_FATAL_FAILURE(applyEdit(scene, pasted(scene, text, other)));
  expectSameWorld(other->getChildren().at(0), object);

  ASSERT_NO_FATAL_FAILURE(applyEdit(scene, pasted(scene, text)));
  expectSameWorld(scene.objectManager->getObjects().back(), object);
  EXPECT_EQ(other->getChildren().size(), 1u);
}

TEST(ObjectClipboard, TakesTheTopmostObjectsInSceneOrderAndAppendsThem)
{
  const auto scene = makeScene();
  const auto first = addObject(scene, "First");
  const auto nested = addChildObject(scene, "Nested", first);
  const auto second = addObject(scene, "Second");
  const auto host = addObject(scene, "Host");
  addChildObject(scene, "Resident", host);

  const auto text = copied(scene, { second->getUUID(), nested->getUUID(), first->getUUID() });
  const auto edit = pasted(scene, text, host);

  ASSERT_EQ(edit.at("op"), "batch");
  const auto& ops = edit.at("ops");
  ASSERT_EQ(ops.size(), 2u);
  EXPECT_EQ(ops[0].at("body").at("name"), "First");
  EXPECT_EQ(ops[1].at("body").at("name"), "Second");
  EXPECT_EQ(ops[0].at("index"), 1);
  EXPECT_EQ(ops[1].at("index"), 2);
  EXPECT_EQ(ops[0].at("parent"), uuids::to_string(host->getUUID()));
}

TEST(ObjectClipboard, CopyOfNothingThatExistsIsEmpty)
{
  const auto scene = makeScene();
  addObject(scene, "Object");

  for (const auto& targets : { std::vector<uuids::uuid>{}, std::vector{ unknownUUID() } })
  {
    const auto copy = objectClipboard::copyText(*scene.objectManager, targets);
    EXPECT_FALSE(copy.text.has_value());
    EXPECT_EQ(copy.error, "The objects could not be copied. None of them exist anymore.");
  }
}

TEST(ObjectClipboard, CopyRefusesWhatAPasteWouldRefuse)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Object");
  addReferenceScript(scene, object, unknownUUID());
  ASSERT_TRUE(objectClipboard::copyText(*scene.objectManager, { object->getUUID() }).text.has_value());

  addReferenceScript(scene, object, unknownUUID());
  ASSERT_EQ(object->getScripts().size(), 2u);

  EXPECT_EQ(copyError(scene, object), "The objects could not be copied. An object has two Follower scripts.");
}

TEST(ObjectClipboard, CopyRefusesTextTooLargeToPaste)
{
  const auto scene = makeScene();
  const auto small = addObject(scene, "Small");
  const auto large = addObject(scene, std::string(replication::maxCreatedObjectBytes, 'a'));

  EXPECT_TRUE(objectClipboard::copyText(*scene.objectManager, { small->getUUID() }).text.has_value());
  EXPECT_NE(copyError(scene, large).find("more than 32 MiB"), std::string::npos);
}

TEST(ObjectClipboard, CopySaysWhyTextCannotBeWrittenOrReadBack)
{
  const auto scene = makeScene();
  const auto unwritable = addObject(scene, "Bad \xff name");
  EXPECT_NE(copyError(scene, unwritable).find("not valid UTF-8"), std::string::npos);

  const auto object = addObject(scene, "Object");
  addReferenceScript(scene, object, unknownUUID());
  nlohmann::json nested = nlohmann::json::array();
  for (int i = 0; i < clipboardText::maxNesting; ++i)
  {
    nested = nlohmann::json::array({ nested });
  }
  std::dynamic_pointer_cast<Script>(object->getScripts().at(0))->setFields(nested);
  EXPECT_NE(copyError(scene, object).find("nested too deeply"), std::string::npos);
}

TEST(ObjectClipboard, ABlankScriptClassIsRefusedOnlyBesideAnotherScript)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Object");
  addReferenceScript(scene, object, unknownUUID());
  auto content = contentOf(copied(scene, { object->getUUID() }));
  auto& scripts = content[0]["object"]["scripts"];
  const nlohmann::json named = scripts[0];
  scripts[0]["className"] = "";
  ASSERT_FALSE(pasted(scene, textOf(content)).is_null());

  scripts.push_back(named);

  EXPECT_NE(refusal(scene, textOf(content)).find("no class name"), std::string::npos);
}

TEST(ObjectClipboard, RefusesMalformedContentAsAWhole)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Object");
  addChildObject(scene, "Child", object);
  addJoint(scene, object, unknownUUID());
  const auto good = copied(scene, { object->getUUID() });
  const auto content = contentOf(good);
  ASSERT_FALSE(pasted(scene, good).is_null());

  using Spoil = std::function<void(nlohmann::json&)>;
  const std::vector<std::pair<std::string, Spoil>> cases = {
    { "no entries", [](nlohmann::json& c) { c = nlohmann::json::array(); } },
    { "not an array", [](nlohmann::json& c) { c = 3; } },
    { "no object", [](nlohmann::json& c) { c[0].erase("object"); } },
    { "no name", [](nlohmann::json& c) { c[0]["object"].erase("name"); } },
    { "bad uuid", [](nlohmann::json& c) { c[0]["object"]["uuid"] = "nonsense"; } },
    { "children", [](nlohmann::json& c) { c[0]["object"]["children"] = "none"; } },
    { "child", [](nlohmann::json& c) { c[0]["object"]["children"][0] = 4; } },
    { "scripts", [](nlohmann::json& c) { c[0]["object"]["scripts"] = { 1 }; } },
    { "unknown component", [](nlohmann::json& c) { c[0]["object"]["components"][0]["type"] = "Wormhole"; } },
    { "bad value", [](nlohmann::json& c) {
      for (auto& component : c[0]["object"]["components"])
      {
        if (component["type"] == "HingeJoint")
        {
          component["connectedObject"] = "nonsense";
        }
      }
    } },
    { "two of a type", [](nlohmann::json& c) {
      auto& components = c[0]["object"]["components"];
      components.push_back(components[0]);
    } },
    { "short placement", [](nlohmann::json& c) { c[0]["placement"]["scale"] = { 1, 1 }; } },
    { "infinite placement", [](nlohmann::json& c) { c[0]["placement"]["position"][1] = 1e300; } },
    { "text placement", [](nlohmann::json& c) { c[0]["placement"]["rotation"][0] = "north"; } },
    { "second entry", [](nlohmann::json& c) { c.push_back({ { "object", 1 } }); } }
  };

  for (const auto& [name, spoil] : cases)
  {
    SCOPED_TRACE(name);
    auto spoiled = content;
    spoil(spoiled);
    EXPECT_FALSE(refusal(scene, textOf(spoiled)).empty());
  }

  EXPECT_FALSE(refusal(scene, "hello").empty());
  EXPECT_FALSE(refusal(scene, "").empty());
  EXPECT_FALSE(refusal(scene, clipboardText::write("component", content).value()).empty());
  EXPECT_EQ(scene.objectManager->getAllObjects().size(), 2u);
}

TEST(ObjectClipboard, RefusesATreeThatWouldBeTooDeep)
{
  const auto scene = makeScene();
  auto deepest = addObject(scene, "Root");
  const auto root = deepest;
  for (std::size_t depth = 1; depth <= maxObjectDepth; ++depth)
  {
    deepest = addChildObject(scene, "Deeper", deepest);
  }
  const auto nextToDeepest = deepest->getParent();
  const auto pair = addObject(scene, "Pair");
  addChildObject(scene, "Leaf", pair);
  const auto text = copied(scene, { pair->getUUID() });

  ASSERT_FALSE(pasted(scene, text, nextToDeepest->getParent()).is_null());
  EXPECT_FALSE(refusal(scene, text, nextToDeepest).empty());

  auto content = contentOf(copied(scene, { root->getUUID() }));
  ASSERT_FALSE(pasted(scene, textOf(content)).is_null());

  nlohmann::json wrapper = content[0]["object"];
  wrapper["children"] = nlohmann::json::array({ content[0]["object"] });
  content[0]["object"] = wrapper;
  EXPECT_FALSE(refusal(scene, textOf(content)).empty());
}

TEST(ObjectClipboard, ARepeatedUuidInTheTextStillGivesEveryObjectItsOwn)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Object");
  addChildObject(scene, "Child", object);
  auto content = contentOf(copied(scene, { object->getUUID() }));
  content[0]["object"]["children"][0]["uuid"] = content[0]["object"]["uuid"];
  content.push_back(content[0]);

  const auto edit = pasted(scene, textOf(content));
  ASSERT_NO_FATAL_FAILURE(applyEdit(scene, edit));

  std::vector<uuids::uuid> ids;
  for (const auto& root : scene.objectManager->getObjects())
  {
    collectUUIDs(root, ids);
  }
  EXPECT_EQ(ids.size(), 6u);
  EXPECT_TRUE(noDuplicateUUIDs(ids));
}

TEST(ObjectClipboard, RefusesAScriptWithoutAClassAndTwoOfOneClass)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Object");
  addReferenceScript(scene, object, unknownUUID());
  const auto content = contentOf(copied(scene, { object->getUUID() }));
  const nlohmann::json script = content[0]["object"]["scripts"][0];
  auto listed = script;
  listed["type"] = "Script";

  auto other = content;
  other[0]["object"]["components"].push_back(listed);
  other[0]["object"]["components"].back()["className"] = "Leader";
  ASSERT_FALSE(pasted(scene, textOf(other)).is_null());

  auto unnamed = content;
  unnamed[0]["object"]["scripts"][0].erase("className");
  EXPECT_FALSE(refusal(scene, textOf(unnamed)).empty());

  auto numbered = content;
  numbered[0]["object"]["scripts"][0]["className"] = 7;
  EXPECT_FALSE(refusal(scene, textOf(numbered)).empty());

  auto twice = content;
  twice[0]["object"]["scripts"].push_back(script);
  EXPECT_NE(refusal(scene, textOf(twice)).find("two Follower scripts"), std::string::npos);

  auto across = content;
  across[0]["object"]["components"].push_back(listed);
  EXPECT_NE(refusal(scene, textOf(across)).find("two Follower scripts"), std::string::npos);
}

TEST(ObjectClipboard, RefusesAnEditThatOutgrowsWhatCanBeSent)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Object");
  addReferenceScript(scene, object, unknownUUID());
  auto content = contentOf(copied(scene, { object->getUUID() }));
  content[0]["object"]["scripts"][0]["fields"] = "@";
  const auto text = textOf(content);

  // 1e9 is written back as 1000000000.0, so the edit is about three times the text.
  const auto withFields = [&text](const std::size_t count) {
    std::string fields = "[";
    for (std::size_t i = 0; i < count; ++i)
    {
      fields += "1e9,";
    }
    fields.back() = ']';

    auto result = text;
    return result.replace(result.find("\"@\""), 3, fields);
  };

  ASSERT_FALSE(pasted(scene, withFields(10)).is_null());

  const auto large = withFields(3'000'000);
  ASSERT_LT(large.size(), replication::maxCreatedObjectBytes);
  EXPECT_NE(refusal(scene, large).find("too large"), std::string::npos);
}

TEST(ObjectClipboard, AnOverflowedWorldPlacementIsLeftOutAndTheObjectStillPastes)
{
  const auto scene = makeScene();
  const auto parent = addObject(scene, "Parent");
  const auto object = addChildObject(scene, "Object", parent);
  transformOf(parent)->setScale(glm::vec3(1e30f));
  ASSERT_NE(copied(scene, { object->getUUID() }).find("placement"), std::string::npos);
  transformOf(object)->setScale(glm::vec3(1e30f));

  const auto text = copied(scene, { object->getUUID() });

  EXPECT_EQ(text.find("placement"), std::string::npos);
  EXPECT_FALSE(pasted(scene, text).is_null());
}

TEST(ObjectClipboard, APasteIsOneUndoStep)
{
  for (const std::size_t count : { 1u, 3u })
  {
    SCOPED_TRACE(count);
    const auto scene = makeScene();
    std::vector<uuids::uuid> targets;
    for (std::size_t i = 0; i < count; ++i)
    {
      const auto object = addObject(scene, "Object " + std::to_string(i));
      addChildObject(scene, "Child", object);
      targets.push_back(object->getUUID());
    }
    const auto before = rootsOf(scene);
    const auto edit = pasted(scene, copied(scene, targets));
    edits::EditHistory history;

    auto commands = edits::commandsForSceneEdit(edit, *scene.objectManager);
    ASSERT_TRUE(commands.has_value());
    history.recordBatch(std::move(*commands));
    ASSERT_NO_FATAL_FAILURE(applyEdit(scene, edit));
    ASSERT_EQ(scene.objectManager->getObjects().size(), count * 2);
    ASSERT_EQ(history.undoDepth(), 1u);

    const auto outcome = history.undo(*scene.objectManager);
    ASSERT_TRUE(outcome.ok());
    ASSERT_NO_FATAL_FAILURE(applyEdit(scene, *outcome.jsonPayload));
    EXPECT_EQ(rootsOf(scene), before);
  }
}
