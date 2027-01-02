#include <gtest/gtest.h>

#include <ClipboardText.h>
#include <ComponentClipboard.h>
#include <ComponentRegistration.h>
#include <ComponentRegistry.h>
#include <objects/components/AudioSource.h>
#include <objects/components/FixedJoint.h>
#include <objects/components/HingeJoint.h>
#include <objects/components/ParticleEmitter.h>
#include <objects/components/RigidBody.h>
#include <objects/components/Script.h>
#include <objects/components/collisions/BoxCollider.h>
#include <objects/components/collisions/SphereCollider.h>
#include <nlohmann/json.hpp>
#include <uuid.h>

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
  using componentClipboard::kindMismatch;
  using componentClipboard::pastedState;
  using componentClipboard::unfitValue;

  const auto ownerId = uuids::uuid::from_string("11111111-1111-4111-8111-111111111111").value();
  const auto otherId = uuids::uuid::from_string("22222222-2222-4222-8222-222222222222").value();

  // Copies `source` and pastes it onto `target` the way the Inspector does.
  void copyAndPaste(Component& source, Component& target)
  {
    const auto text = componentClipboard::copyText(source);
    ASSERT_TRUE(text.has_value());

    const auto parsed = clipboardText::parse(*text, componentClipboard::clipboardKind);
    ASSERT_TRUE(parsed.content.has_value()) << parsed.error;

    const auto before = target.serialize();
    ASSERT_EQ(kindMismatch(before, *parsed.content), std::nullopt);
    ASSERT_EQ(unfitValue(before, *parsed.content), std::nullopt);
    target.loadFromJSON(pastedState(before, *parsed.content, ownerId));
  }

  nlohmann::json field(const std::string& name, const std::string& type, const nlohmann::json& value)
  {
    return { { "name", name }, { "type", type }, { "value", value } };
  }

  nlohmann::json scriptState(const nlohmann::json& fields, const std::string& className = "Mover")
  {
    return { { "type", "Script" }, { "className", className }, { "fields", fields } };
  }

  // Settings away from their defaults, per registry key, for the types where a few are cheap to write.
  std::map<std::string, nlohmann::json> nonDefaultSettings()
  {
    const nlohmann::json collider = { { "isTrigger", true }, { "layer", 31 }, { "mask", 4294967295u } };
    const nlohmann::json tetrahedron = {
      { "vertices", { 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1 } }, { "indices", { 0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3 } }
    };

    return {
      { "Transform", { { "position", { 1, 2, 3 } } } },
      { "RigidBody", { { "mass", 12.0 } } },
      { "ModelRenderer", { { "hiddenFromOwnCamera", true }, { "visibleToPlayers", 9223372036854775809ull } } },
      { "ParticleEmitter", { { "visibleToPlayers", 5 }, { "speed", 2.0 } } },
      { "Box", collider },
      { "Sphere", collider },
      { "Capsule", collider },
      { "Cylinder", collider },
      { "ConvexMesh", tetrahedron },
      { "Terrain", { { "openSides", 5 }, { "mask", 4294967295u } } },
      { "PlayerController", { { "playerSlot", 2147483647 } } },
      { "PostProcessing", { { "priority", -2147483647 } } },
      { "AudioSource", { { "volume", 0.5 } } },
      { "Script", scriptState(nlohmann::json::array({ field("speed", "float", 9.0), field("count", "int", -3) })) }
    };
  }

  void expectWholeCopy(Component& source, Component& target)
  {
    const auto text = componentClipboard::copyText(source);
    ASSERT_TRUE(text.has_value());
    const auto parsed = clipboardText::parse(*text, componentClipboard::clipboardKind);
    ASSERT_TRUE(parsed.content.has_value()) << parsed.error;

    const auto before = target.serialize();
    ASSERT_EQ(kindMismatch(before, *parsed.content), std::nullopt);
    ASSERT_EQ(unfitValue(before, *parsed.content), std::nullopt);

    auto expected = source.serialize();
    if (before.contains("restartSequence"))
    {
      expected["restartSequence"] = before.at("restartSequence");
    }

    const auto pasted = pastedState(before, *parsed.content, ownerId);
    EXPECT_EQ(pasted, expected);
    target.loadFromJSON(pasted);
    EXPECT_EQ(target.serialize(), expected);
  }
}

TEST(ComponentClipboard, EveryRegisteredComponentPastesAtItsDefaults)
{
  ComponentRegistry registry;
  registerDataComponents(registry);
  ASSERT_TRUE(registry.isRegistered("Script"));

  for (const auto& name : registry.registeredNames())
  {
    SCOPED_TRACE(name);
    expectWholeCopy(*registry.create(name), *registry.create(name));
  }
}

TEST(ComponentClipboard, RegisteredComponentsPasteTheirSettings)
{
  ComponentRegistry registry;
  registerDataComponents(registry);

  for (const auto& [name, settings] : nonDefaultSettings())
  {
    SCOPED_TRACE(name);
    const auto source = registry.create(name);
    const auto target = registry.create(name);

    auto state = source->serialize();
    for (const auto& [key, value] : settings.items())
    {
      ASSERT_TRUE(state.contains(key)) << key;
      state[key] = value;
    }
    source->loadFromJSON(state);
    ASSERT_NE(source->serialize(), target->serialize());

    // Script fields are only pasted onto fields the target already has.
    if (name == "Script")
    {
      target->loadFromJSON(scriptState(nlohmann::json::array({ field("speed", "float", 1.0),
                                                              field("count", "int", 0) })));
    }

    expectWholeCopy(*source, *target);
  }
}

TEST(ComponentClipboard, EveryRigidBodyValueArrives)
{
  RigidBody source;
  RigidBody target;
  source.loadFromJSON({ { "type", "RigidBody" }, { "velocity", { 1, 2, 3 } }, { "angularVelocity", { 4, 5, 6 } },
                        { "friction", 0.25 }, { "doGravity", false }, { "gravity", -3.5 }, { "mass", 12.0 },
                        { "linearDamping", 0.75 }, { "angularDamping", 1.5 },
                        { "lockedMovement", { false, false, true } }, { "lockedRotation", { true, false, false } },
                        { "centerOfMass", { 0.5, -1.0, 0.25 } }, { "kinematic", true } });
  const auto defaults = target.serialize();
  const auto state = source.serialize();
  for (const auto& [key, value] : state.items())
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
                        { "renderCollider", true }, { "isTrigger", true }, { "layer", 3 }, { "mask", 5 },
                        { "bounciness", 0.5f }, { "material", "123e4567-e89b-12d3-a456-426614174000" } });
  const auto defaults = target.serialize();
  const auto state = source.serialize();
  for (const auto& [key, value] : state.items())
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

TEST(ComponentClipboard, AScriptFieldTakesOnlyWhatItsDeclaredTypeHolds)
{
  const auto target = scriptState({ field("small", "int", 1), field("fraction", "int", 2), field("huge", "float", 3.0),
                                    field("whole", "float", 4), field("flag", "bool", true),
                                    field("path", "vector3", { 0, 0, 0 }) });
  const auto source = scriptState({ field("small", "int", 3000000000u), field("fraction", "int", 2.5),
                                    field("huge", "float", 1e300), field("whole", "float", 4.5),
                                    field("flag", "bool", 0), field("path", "vector3", { 1, 1e300, 1 }) });
  auto expected = target;
  expected["fields"][3]["value"] = 4.5;

  EXPECT_EQ(pastedState(target, source, ownerId), expected);
}

TEST(ComponentClipboard, VectorTwoAndEnumScriptFieldsTakeOnlyWhatTheyHold)
{
  auto mode = field("mode", "enum", "Idle");
  mode["options"] = { "Idle", "Chase" };
  auto stale = mode;
  stale["name"] = "stale";
  const auto target = scriptState({ mode, stale, field("cell", "vector2", { 0, 0 }),
                                    field("long", "vector2", { 0, 0 }) });

  auto sourceMode = mode;
  sourceMode["value"] = "Chase";
  auto sourceStale = stale;
  sourceStale["value"] = "Flee";
  const auto source = scriptState({ sourceMode, sourceStale, field("cell", "vector2", { 1.5, 2 }),
                                    field("long", "vector2", { 1, 2, 3 }) });

  auto expected = target;
  expected["fields"][0]["value"] = "Chase";
  expected["fields"][2]["value"] = { 1.5, 2 };

  EXPECT_EQ(pastedState(target, source, ownerId), expected);
}

TEST(ComponentClipboard, AnObjectReferenceIsPastedAsItIsAndOnlyOntoAReferenceField)
{
  auto button = field("button", "string", "");
  button["object"] = true;
  const auto target = scriptState({ button, field("text", "string", "") });

  auto sourceButton = button;
  sourceButton["value"] = uuids::to_string(ownerId);
  auto sourceText = field("text", "string", uuids::to_string(ownerId));
  sourceText["object"] = true;

  auto expected = target;
  expected["fields"][0]["value"] = uuids::to_string(ownerId);

  EXPECT_EQ(pastedState(target, scriptState({ sourceButton, sourceText }), ownerId), expected);
}

TEST(ComponentClipboard, AListIsPastedOnlyOntoOneDescribedAlike)
{
  auto ints = field("waves", "list", { 1 });
  ints["element"] = { { "type", "int" } };
  auto other = ints;
  other["name"] = "other";
  const auto target = scriptState({ ints, other });

  auto sourceInts = ints;
  sourceInts["value"] = { 2, 3 };
  auto sourceOther = other;
  sourceOther["element"] = { { "type", "float" } };
  sourceOther["value"] = { 0.5 };

  auto expected = target;
  expected["fields"][0]["value"] = { 2, 3 };

  EXPECT_EQ(pastedState(target, scriptState({ sourceInts, sourceOther }), ownerId), expected);
}

TEST(ComponentClipboard, ANullPartOfAScriptFieldIsNotPasted)
{
  auto spawn = field("spawn", "struct", { { "count", 5.0 }, { "size", 1.0 } });
  spawn["fields"] = { { { "name", "count" }, { "type", "float" } }, { { "name", "size" }, { "type", "float" } } };
  const auto target = scriptState({ spawn, field("tint", "vector3", { 5.0, 2.0, 3.0 }),
                                    field("speed", "float", 4.0) });

  auto sourceSpawn = spawn;
  sourceSpawn["value"] = { { "count", nullptr }, { "size", 9.0 } };
  const auto source = scriptState({ sourceSpawn, field("tint", "vector3", { nullptr, 7.0, 8.0 }),
                                    field("speed", "float", nullptr) });

  auto expected = target;
  expected["fields"][0]["value"] = { { "count", 5.0 }, { "size", 9.0 } };
  expected["fields"][1]["value"] = { 5.0, 7.0, 8.0 };

  EXPECT_EQ(pastedState(target, source, ownerId), expected);
}

TEST(ComponentClipboard, ANullListElementIsNotPasted)
{
  // Braces around one value would pass the value itself instead of an array of it.
  auto sizes = field("sizes", "list", nlohmann::json::array({ 5.0 }));
  sizes["element"] = { { "type", "float" } };
  const auto target = scriptState(nlohmann::json::array({ sizes }));

  auto source = sizes;
  source["value"] = { nullptr, nullptr };

  auto expected = target;
  expected["fields"][0]["value"] = { 5.0, 0.0 };

  EXPECT_EQ(pastedState(target, scriptState(nlohmann::json::array({ source })), ownerId), expected);
}

TEST(ComponentClipboard, ANumberThatDoesNotFitIsReported)
{
  const nlohmann::json target = { { "layer", 1u }, { "slot", -1 }, { "mass", 1.0 }, { "position", { 0.0, 0.0 } },
                                  { "indices", { 0u, 1u } }, { "vertices", nlohmann::json::array() } };
  const nlohmann::json fitting = { { "layer", 4294967295u }, { "slot", -2147483647 }, { "mass", 3 },
                                   { "position", { 1, 2.5 } }, { "indices", { 2u, 3u, 4u } },
                                   { "vertices", { 1.5 } } };
  EXPECT_EQ(unfitValue(target, fitting), std::nullopt);

  const std::vector<std::pair<std::string, nlohmann::json>> misfits = {
    { "layer", -1 }, { "layer", 4294967296ull }, { "layer", 1.5 }, { "slot", 2147483648u }, { "mass", 1e39 },
    { "mass", "heavy" }, { "position", { 0.0, 1e300 } }, { "indices", { 0u, 1u, -1 } }, { "vertices", { 1e300 } }
  };
  for (const auto& [key, value] : misfits)
  {
    auto source = fitting;
    source[key] = value;

    const auto reason = unfitValue(target, source);
    ASSERT_TRUE(reason.has_value()) << key << " " << value.dump();
    EXPECT_NE(reason->find(key), std::string::npos) << *reason;
  }
}

TEST(ComponentClipboard, TheRestartSequenceIsNotPasted)
{
  AudioSource sound;
  ParticleEmitter emitter;
  for (Component* component : { static_cast<Component*>(&sound), static_cast<Component*>(&emitter) })
  {
    const auto target = component->serialize();
    auto source = target;
    source["restartSequence"] = 5;
    source["playOnStart"] = !target.at("playOnStart").get<bool>();

    const auto result = pastedState(target, source, ownerId);

    EXPECT_EQ(result.at("restartSequence"), target.at("restartSequence"));
    EXPECT_EQ(result.at("playOnStart"), source.at("playOnStart"));
  }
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
