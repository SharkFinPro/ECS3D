#include <gtest/gtest.h>

#include <ClipboardText.h>
#include <ComponentClipboard.h>
#include <objects/components/FixedJoint.h>
#include <objects/components/HingeJoint.h>
#include <objects/components/RigidBody.h>
#include <objects/components/Script.h>
#include <objects/components/collisions/BoxCollider.h>
#include <objects/components/collisions/SphereCollider.h>
#include <nlohmann/json.hpp>
#include <uuid.h>

#include <string>

namespace {
  using componentClipboard::kindMismatch;
  using componentClipboard::pastedState;

  const auto ownerId = uuids::uuid::from_string("11111111-1111-4111-8111-111111111111").value();
  const auto otherId = uuids::uuid::from_string("22222222-2222-4222-8222-222222222222").value();

  // Copies `source` and pastes it onto `target` the way the Inspector does.
  void copyAndPaste(Component& source, Component& target)
  {
    const auto text = componentClipboard::copyText(source);
    ASSERT_TRUE(text.has_value());

    const auto read = clipboardText::read(*text, componentClipboard::clipboardKind);
    ASSERT_TRUE(read.content.has_value()) << read.error;

    const auto before = target.serialize();
    ASSERT_EQ(kindMismatch(before, *read.content), std::nullopt);
    target.loadFromJSON(pastedState(before, *read.content, ownerId));
  }

  nlohmann::json field(const std::string& name, const std::string& type, const nlohmann::json& value)
  {
    return { { "name", name }, { "type", type }, { "value", value } };
  }

  nlohmann::json scriptState(const nlohmann::json& fields, const std::string& className = "Mover")
  {
    return { { "type", "Script" }, { "className", className }, { "fields", fields } };
  }
}

TEST(ComponentClipboard, EveryRigidBodyValueArrives)
{
  RigidBody source;
  RigidBody target;
  source.loadFromJSON({ { "type", "RigidBody" }, { "velocity", { 1, 2, 3 } }, { "angularVelocity", { 4, 5, 6 } },
                        { "friction", 0.25 }, { "doGravity", false }, { "gravity", -3.5 }, { "mass", 12.0 } });
  const auto defaults = target.serialize();
  for (const auto& [key, value] : source.serialize().items())
  {
    if (key != "type")
    {
      ASSERT_NE(value, defaults.at(key)) << key;
    }
  }

  copyAndPaste(source, target);

  EXPECT_EQ(target.serialize(), source.serialize());
}

TEST(ComponentClipboard, EveryBoxColliderValueArrives)
{
  BoxCollider source;
  BoxCollider target;
  source.loadFromJSON({ { "position", { 1, 2, 3 } }, { "rotation", { 4, 5, 6 } }, { "scale", { 7, 8, 9 } },
                        { "renderCollider", true }, { "isTrigger", true }, { "layer", 3 }, { "mask", 5 } });
  const auto defaults = target.serialize();
  for (const auto& [key, value] : source.serialize().items())
  {
    if (key != "type" && key != "subType")
    {
      ASSERT_NE(value, defaults.at(key)) << key;
    }
  }

  copyAndPaste(source, target);

  EXPECT_EQ(target.serialize(), source.serialize());
}

TEST(ComponentClipboard, OnlyTheSameKindOfComponentIsAccepted)
{
  BoxCollider box;
  SphereCollider sphere;
  RigidBody body;
  Script mover("Mover");
  Script spinner("Spinner");

  EXPECT_EQ(kindMismatch(box.serialize(), box.serialize()), std::nullopt);
  EXPECT_EQ(kindMismatch(mover.serialize(), Script("Mover").serialize()), std::nullopt);

  const auto collider = kindMismatch(sphere.serialize(), box.serialize());
  ASSERT_TRUE(collider.has_value());
  EXPECT_NE(collider->find("Sphere"), std::string::npos) << *collider;

  EXPECT_TRUE(kindMismatch(body.serialize(), box.serialize()).has_value());
  EXPECT_TRUE(kindMismatch(spinner.serialize(), mover.serialize()).has_value());
  EXPECT_TRUE(kindMismatch(body.serialize(), nlohmann::json::array()).has_value());
}

TEST(ComponentClipboard, ScriptFieldsAreMergedByName)
{
  const auto target = scriptState({ field("speed", "float", 1.0), field("kept", "int", 4),
                                    field("retyped", "int", 7), field("path", "vector3", { 0, 0, 0 }),
                                    field("count", "float", 2.0) });
  const auto source = scriptState({ field("path", "vector3", { 1, 2 }), field("speed", "float", 9.0),
                                    field("added", "bool", true), field("retyped", "float", 1.5),
                                    field("count", "float", "many") });

  const auto result = pastedState(target, source, ownerId);

  const auto expected = scriptState({ field("speed", "float", 9.0), field("kept", "int", 4),
                                      field("retyped", "int", 7), field("path", "vector3", { 0, 0, 0 }),
                                      field("count", "float", 2.0) });
  EXPECT_EQ(result, expected);
}

TEST(ComponentClipboard, AScriptFieldKeepsItsOwnAssetKind)
{
  auto sound = field("clip", "string", "old");
  sound["asset"] = "audio";
  auto texture = field("clip", "string", "new");
  texture["asset"] = "texture";

  EXPECT_EQ(pastedState(scriptState(nlohmann::json::array({ sound })), scriptState(nlohmann::json::array({ texture })), ownerId), scriptState(nlohmann::json::array({ sound })));

  texture["asset"] = "audio";
  EXPECT_EQ(pastedState(scriptState(nlohmann::json::array({ sound })), scriptState(nlohmann::json::array({ texture })), ownerId).at("fields").at(0).at("value"),
            "new");
}

TEST(ComponentClipboard, AHingeJointIsNotJoinedToItself)
{
  HingeJoint source;
  HingeJoint target;
  source.setConnectedObject(ownerId);
  source.setBearingDamping(2.0f);
  target.setConnectedObject(otherId);

  copyAndPaste(source, target);

  EXPECT_EQ(target.getConnectedObject(), otherId);
  EXPECT_FLOAT_EQ(target.getBearingDamping(), 2.0f);

  source.setConnectedObject(otherId);
  target.setConnectedObject(uuids::uuid{});
  copyAndPaste(source, target);
  EXPECT_EQ(target.getConnectedObject(), otherId);
}

TEST(ComponentClipboard, AFixedJointIsNotJoinedToItself)
{
  FixedJoint source;
  FixedJoint target;
  source.setConnectedObject(ownerId);
  target.setConnectedObject(otherId);

  copyAndPaste(source, target);

  EXPECT_EQ(target.getConnectedObject(), otherId);
}

TEST(ComponentClipboard, AKeyTheSourceLacksKeepsTheTargetsValue)
{
  const nlohmann::json target = { { "type", "RigidBody" }, { "mass", 4 }, { "friction", 0.5 } };
  const nlohmann::json source = { { "type", "RigidBody" }, { "mass", 9 }, { "unknown", true } };

  const nlohmann::json expected = { { "type", "RigidBody" }, { "mass", 9 }, { "friction", 0.5 } };
  EXPECT_EQ(pastedState(target, source, ownerId), expected);
}
