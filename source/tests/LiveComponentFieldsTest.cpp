#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "WireTypes.h"
#include "objects/LiveComponentFields.h"
#include "objects/components/Animator.h"
#include "objects/components/AudioGroup.h"
#include "objects/components/AudioSource.h"
#include "objects/components/Environment.h"
#include "objects/components/ParticleEmitter.h"
#include "objects/components/PlayerController.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Script.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/StaticMeshCollider.h"

#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace {
  using liveComponentFields::Values;
  using liveComponentFields::Writer;

  ComponentRegistry makeRegistry()
  {
    ComponentRegistry registry;
    registerDataComponents(registry);

    return registry;
  }

  std::vector<uint8_t> payloadOf(const Component& component)
  {
    net::Message message;
    component.pack(message);

    const auto bytes = message.bytes();
    return { bytes.begin(), bytes.end() };
  }

  constexpr const char* someUuid = "11111111-2222-3333-4444-555555555555";
  constexpr const char* otherUuid = "66666666-7777-8888-9999-aaaaaaaaaaaa";

  uuids::uuid asUuid(const char* text)
  {
    return uuids::uuid::from_string(text).value();
  }

  void setColliderState(Component& component)
  {
    const auto collider = dynamic_cast<Collider*>(&component);
    if (!collider)
    {
      return;
    }

    collider->setRenderCollider(true);
    collider->setLayer(3);
    collider->setMask(5);
    collider->setBounciness(0.5f);
    collider->setMaterial(asUuid(someUuid));

    if (const auto box = dynamic_cast<BoxCollider*>(collider))
    {
      box->setPosition({ 1.0f, 2.0f, 3.0f });
    }
    else if (const auto hull = dynamic_cast<ConvexMeshCollider*>(collider))
    {
      hull->setSourceModel(asUuid(someUuid));
    }
    else if (const auto mesh = dynamic_cast<StaticMeshCollider*>(collider))
    {
      static_cast<void>(mesh->setMesh({ { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } }, { 0, 1, 2 }));
      mesh->setSourceModel(asUuid(someUuid));
    }
  }

  // State the file format does not carry, which only a started component has.
  void setRuntimeState(Component& component)
  {
    if (const auto emitter = dynamic_cast<ParticleEmitter*>(&component))
    {
      emitter->setPlaying(false);
      emitter->restart();
    }
    else if (const auto source = dynamic_cast<AudioSource*>(&component))
    {
      source->setPlaying(false);
      source->restart();
    }
    else if (const auto animator = dynamic_cast<Animator*>(&component))
    {
      animator->resetForStart(5);
      animator->play(asUuid(someUuid), 0.5f, 0.25f, 9);
    }
  }

  void setValues(Component& component)
  {
    if (const auto emitter = dynamic_cast<ParticleEmitter*>(&component))
    {
      emitter->setSpeed(2.0f);
    }
    else if (const auto source = dynamic_cast<AudioSource*>(&component))
    {
      source->setVolume(0.3f);
    }
    else if (const auto body = dynamic_cast<RigidBody*>(&component))
    {
      body->setVelocity({ 1.0f, 2.0f, 3.0f });
      body->setAngularVelocity({ 0.5f, 0.0f, 0.0f });
    }
    else if (const auto transform = dynamic_cast<Transform*>(&component))
    {
      transform->setPosition({ 4.0f, 5.0f, 6.0f });
    }
    else if (const auto player = dynamic_cast<PlayerController*>(&component))
    {
      player->setPlayerSlot(3);
    }

    setColliderState(component);
  }

  // A component with non-default values; a started one also differs from what was authored, runtime state included.
  std::shared_ptr<Component> makeComponent(const ComponentRegistry& registry, const std::string& name,
                                           const bool isStarted = true)
  {
    auto component = registry.create(name);
    if (isStarted)
    {
      component->start();
      setRuntimeState(*component);
    }

    setValues(*component);

    return component;
  }

  nlohmann::json changedString(const std::string& key, const std::string& value)
  {
    if (key == "lightType")
    {
      return value == "spot" ? "point" : "spot";
    }

    if (key == "group")
    {
      return value == "voice" ? "music" : "voice";
    }

    if (key == "toneMap")
    {
      return value == "reinhard" ? "clamp" : "reinhard";
    }

    if (key == "repeat")
    {
      return value == "restart" ? "backAndForth" : "restart";
    }

    return value == otherUuid ? someUuid : otherUuid;
  }

  nlohmann::json changed(const std::string& key, const nlohmann::json& value)
  {
    if (value.is_string())
    {
      return changedString(key, value.get<std::string>());
    }

    if (value.is_boolean())
    {
      return !value.get<bool>();
    }

    // Down rather than up, since a mask of every layer has nothing above it.
    if (value.is_number_unsigned())
    {
      const auto number = value.get<std::uint64_t>();
      return number > 0 ? number - 1 : number + 1;
    }

    if (value.is_number_integer())
    {
      return value.get<std::int64_t>() + 1;
    }

    if (value.is_number())
    {
      return value.get<double>() + 0.25;
    }

    nlohmann::json result = value;
    for (auto& element : result)
    {
      element = changed(key, element);
    }

    return result;
  }

  // The payload after loading the component's JSON with one value changed, as reading a file does.
  std::vector<uint8_t> payloadAfterLoading(const ComponentRegistry& registry, const Component& component,
                                           const std::string& key, const nlohmann::json& value)
  {
    net::Message payload;
    component.pack(payload);
    net::MessageReader reader(payload);
    static_cast<void>(reader.read<ComponentType>());

    const auto twin = registry.create(componentTypeToRegistryKey.at(component.getPackedType()));
    twin->unpack(reader);
    auto data = liveComponentFields::values(component, registry);
    data[key] = value;
    twin->loadFromJSON(data);

    return payloadOf(*twin);
  }

  // Writes the field and then its old value back, which must restore every byte.
  int writeAndRestore(const ComponentRegistry& registry, Component& component, Writer& writer,
                      const liveComponentFields::Field& field)
  {
    const auto payload = payloadOf(component);
    auto expected = liveComponentFields::values(component, registry);
    std::string problem;
    const auto value = changed(field.name, field.value);
    const auto asLoaded = payloadAfterLoading(registry, component, field.name, value);

    const bool wrote = writer.write(component, { { field.name, value } }, &problem);
    EXPECT_EQ(problem, "");
    if (!component.isStarted())
    {
      EXPECT_EQ(payloadOf(component), asLoaded);
    }

    if (!wrote)
    {
      return 0;
    }

    auto actual = liveComponentFields::values(component, registry);
    expected.erase(field.name);
    actual.erase(field.name);
    EXPECT_EQ(actual, expected);
    EXPECT_TRUE(writer.write(component, { { field.name, field.value } }, &problem));
    EXPECT_EQ(payloadOf(component), payload);
    EXPECT_EQ(problem, "");

    return 1;
  }

  // The problem a write reports, after expecting it to change nothing.
  std::string refusal(Component& component, Writer& writer, const Values& values)
  {
    const auto before = payloadOf(component);
    std::string problem;

    EXPECT_FALSE(writer.write(component, values, &problem));
    EXPECT_EQ(payloadOf(component), before);

    return problem;
  }
}

TEST(LiveComponentFields, WritingOwnValuesChangesNothing)
{
  const auto registry = makeRegistry();

  for (const auto& name : registry.registeredNames())
  {
    SCOPED_TRACE(name);
    const auto component = makeComponent(registry, name);
    Writer writer(*component, registry);

    const auto data = liveComponentFields::values(*component, registry);
    Values values;
    for (const auto& [key, value] : data.items())
    {
      const bool isRefused = name == "Animator" && (key == "clip" || key == "speed" || key == "loop" || key == "layers");
      if (key != "type" && key != "subType" && !isRefused)
      {
        values.emplace_back(key, value);
      }
    }

    const auto before = payloadOf(*component);
    std::string problem;

    EXPECT_FALSE(writer.write(*component, values, &problem));
    EXPECT_EQ(payloadOf(*component), before);
    EXPECT_EQ(problem, component->getType() == ComponentType::script
      ? "a Script's fields are written through its instance" : "");
  }
}

TEST(LiveComponentFields, AChangedFieldLeavesTheOtherLiveValuesAlone)
{
  const auto registry = makeRegistry();
  int writes = 0;
  int strings = 0;

  for (const bool isStarted : { true, false })
  {
    for (const auto& name : registry.registeredNames())
    {
      const auto component = makeComponent(registry, name, isStarted);
      Writer writer(*component, registry);

      for (const auto& field : liveComponentFields::list(*component, registry))
      {
        // A static surface refuses to be a trigger.
        if (field.name == "isTrigger" && (name == "StaticMesh" || name == "Terrain"))
        {
          continue;
        }

        SCOPED_TRACE(name + "." + field.name + (isStarted ? " started" : " stopped"));
        const int wrote = writeAndRestore(registry, *component, writer, field);
        writes += wrote;
        strings += field.value.is_string() ? wrote : 0;
      }
    }
  }

  EXPECT_GT(writes, 150);
  EXPECT_GT(strings, 20);
}

TEST(LiveComponentFields, KeepsWhatAScriptChangedAndTheAuthoredValues)
{
  const auto registry = makeRegistry();
  const auto component = makeComponent(registry, "AudioSource");
  auto& source = static_cast<AudioSource&>(*component);
  Writer writer(source, registry);

  EXPECT_TRUE(writer.write(source, { { "pitch", 2.0f } }));

  EXPECT_FLOAT_EQ(source.getPitch(), 2.0f);
  EXPECT_FLOAT_EQ(source.getVolume(), 0.3f);
  EXPECT_FALSE(source.getPlaying());

  source.stop();

  EXPECT_FLOAT_EQ(source.getPitch(), AudioSource::defaultPitch);
  EXPECT_FLOAT_EQ(source.getVolume(), AudioSource::maxVolume);
  EXPECT_TRUE(source.getPlaying());
}

TEST(LiveComponentFields, KeepsAnAnimatorsPlayingState)
{
  const auto registry = makeRegistry();
  const auto component = makeComponent(registry, "Animator");
  auto& animator = static_cast<Animator&>(*component);
  const auto state = animator.getState();
  Writer writer(animator, registry);

  EXPECT_TRUE(writer.write(animator, { { "playOnStart", false } }));

  EXPECT_FALSE(animator.getPlayOnStart());
  EXPECT_EQ(animator.getState(), state);
  // Still raised in tick 9, so this keeps the fade of the sequence play started.
  animator.setPhase(0.5f, 0.0f, 9);
  EXPECT_FLOAT_EQ(animator.getState().blendSeconds, 0.5f);
}

TEST(LiveComponentFields, KeepsARigidBodysSweep)
{
  const auto registry = makeRegistry();
  const auto component = makeComponent(registry, "RigidBody");
  auto& body = static_cast<RigidBody&>(*component);
  body.setLastSweep({ glm::vec3(1.0f), glm::vec3(2.0f) });
  Writer writer(body, registry);

  EXPECT_TRUE(writer.write(body, { { "friction", 0.9f } }));

  ASSERT_TRUE(body.getLastSweep().has_value());
  EXPECT_EQ(body.getLastSweep()->position, glm::vec3(2.0f));
}

// The serialized max is raised to the min, which loading would then store.
TEST(LiveComponentFields, WritingOwnValueLeavesAMaxDistanceBelowTheMin)
{
  const auto registry = makeRegistry();
  AudioSource source;
  source.start();
  source.setMinDistance(20.0f);
  source.setMaxDistance(10.0f);
  const auto before = payloadOf(source);
  Writer writer(source, registry);

  EXPECT_FALSE(writer.write(source, { { "volume", source.getVolume() } }));
  EXPECT_EQ(payloadOf(source), before);
}

TEST(LiveComponentFields, RefusesWhatItCannotWrite)
{
  const auto registry = makeRegistry();
  const auto component = makeComponent(registry, "LightRenderer");
  Writer writer(*component, registry);
  const auto before = payloadOf(*component);

  constexpr auto infinity = std::numeric_limits<double>::infinity();
  const std::vector<Values> refused {
    { { "brightness", 1.0 } },
    { { "diffuse", true } },
    { { "diffuse", "1" } },
    { { "castsShadows", 1 } },
    { { "color", { 1.0, 1.0 } } },
    { { "color", { 1.0, true, 1.0 } } },
    { { "diffuse", std::numeric_limits<double>::quiet_NaN() } },
    { { "diffuse", 1e300 } },
    { { "color", { 1.0, infinity, 1.0 } } },
    { { "lightType", "sun" } }
  };

  for (const auto& values : refused)
  {
    SCOPED_TRACE(values.front().first + " " + values.front().second.dump());
    std::string problem;

    EXPECT_FALSE(writer.write(*component, values, &problem));
    EXPECT_NE(problem, "");
    EXPECT_EQ(payloadOf(*component), before);
  }

  std::string problem;
  EXPECT_TRUE(writer.write(*component, { { "brightness", 1.0 }, { "diffuse", 0.125 } }, &problem));
  EXPECT_NE(problem.find("brightness"), std::string::npos);
  EXPECT_EQ(liveComponentFields::values(*component, registry).at("diffuse"), 0.125);
}

TEST(LiveComponentFields, AStoppedComponentIsWrittenAsAFileLoads)
{
  const auto registry = makeRegistry();
  ParticleEmitter emitter;
  AudioSource source;
  Writer emitterWriter(emitter, registry);
  Writer sourceWriter(source, registry);

  EXPECT_TRUE(emitterWriter.write(emitter, { { "playOnStart", false } }));
  EXPECT_TRUE(sourceWriter.write(source, { { "playOnStart", false } }));

  EXPECT_FALSE(emitter.getPlaying());
  EXPECT_FALSE(source.getPlaying());
}

TEST(LiveComponentFields, RefusesAnIntegerTheFieldCannotHold)
{
  const auto registry = makeRegistry();
  BoxCollider box;
  PlayerController player;
  ParticleEmitter emitter;
  Writer boxWriter(box, registry);
  Writer playerWriter(player, registry);
  Writer emitterWriter(emitter, registry);

  EXPECT_NE(refusal(box, boxWriter, { { "mask", 4294967296.0 } }), "");
  EXPECT_NE(refusal(box, boxWriter, { { "mask", std::uint64_t{ 4294967296 } } }), "");
  EXPECT_NE(refusal(box, boxWriter, { { "layer", -1 } }), "");
  EXPECT_NE(refusal(player, playerWriter, { { "playerSlot", 3e9 } }), "");
  EXPECT_NE(refusal(player, playerWriter, { { "playerSlot", std::int64_t{ -3000000000 } } }), "");
  EXPECT_NE(refusal(emitter, emitterWriter, { { "visibleToPlayers", -1 } }), "");

  // The visibility mask is 64 bits wide.
  EXPECT_TRUE(emitterWriter.write(emitter, { { "visibleToPlayers", 1099511627776.0 } }));
  EXPECT_EQ(emitter.getVisibility().visibleToPlayers, std::uint64_t{ 1 } << 40);
  EXPECT_TRUE(emitterWriter.write(emitter, { { "visibleToPlayers", PlayerVisibility::everyPlayer } }));
  EXPECT_EQ(emitter.getVisibility().visibleToPlayers, PlayerVisibility::everyPlayer);
}

TEST(LiveComponentFields, KeepsAStoredMaxDistanceUnlessItIsGiven)
{
  const auto registry = makeRegistry();
  AudioSource source;
  source.start();
  source.setMinDistance(20.0f);
  source.setMaxDistance(10.0f);
  Writer writer(source, registry);

  EXPECT_TRUE(writer.write(source, { { "volume", 0.5f } }));
  EXPECT_FLOAT_EQ(source.getStoredMaxDistance(), 10.0f);
  EXPECT_TRUE(writer.write(source, { { "minDistance", 30.0f } }));
  EXPECT_FLOAT_EQ(source.getStoredMaxDistance(), 10.0f);
  EXPECT_TRUE(writer.write(source, { { "maxDistance", 40.0f } }));
  EXPECT_FLOAT_EQ(source.getStoredMaxDistance(), 40.0f);
}

TEST(LiveComponentFields, ARefusedValueDoesNotDropTheOthers)
{
  const auto registry = makeRegistry();
  const auto component = makeComponent(registry, "LightRenderer");
  Writer writer(*component, registry);
  std::string problem;

  EXPECT_TRUE(writer.write(*component, { { "diffuse", 0.125 }, { "lightType", "sun" }, { "ambient", 0.25 } },
                           &problem));

  const auto data = liveComponentFields::values(*component, registry);
  EXPECT_EQ(data.at("diffuse"), 0.125);
  EXPECT_EQ(data.at("ambient"), 0.25);
  EXPECT_NE(problem.find("'lightType'"), std::string::npos);
  EXPECT_EQ(problem.find("'diffuse'"), std::string::npos);
}

TEST(LiveComponentFields, RefusesAReferenceThatIsNotAUuid)
{
  const auto registry = makeRegistry();

  for (const auto& [kind, key] : { std::pair{ "Box", "material" }, std::pair{ "ConvexMesh", "sourceModel" },
                                   std::pair{ "StaticMesh", "sourceModel" },
                                   std::pair{ "ModelRenderer", "textureUUID" } })
  {
    SCOPED_TRACE(kind);
    const auto component = makeComponent(registry, kind);
    Writer writer(*component, registry);
    ASSERT_TRUE(writer.write(*component, { { key, otherUuid } }));

    EXPECT_NE(refusal(*component, writer, { { key, "junk" } }).find(key), std::string::npos);

    // The same uuid spelled otherwise is taken and changes nothing.
    std::string upper = otherUuid;
    std::ranges::replace(upper, 'a', 'A');
    std::string problem;
    EXPECT_FALSE(writer.write(*component, { { key, upper } }, &problem));
    EXPECT_TRUE(writer.write(*component, { { key, "" } }, &problem));
    EXPECT_EQ(problem, "");
    EXPECT_EQ(liveComponentFields::values(*component, registry).at(key), "");
  }
}

TEST(LiveComponentFields, RefusesWhatDoesNotChangeAnAnimatorsPlaying)
{
  const auto registry = makeRegistry();
  const auto component = makeComponent(registry, "Animator");
  Writer writer(*component, registry);

  EXPECT_NE(refusal(*component, writer, { { "clip", otherUuid } }).find("plays"), std::string::npos);
  EXPECT_NE(refusal(*component, writer, { { "speed", 2.0 } }).find("plays"), std::string::npos);
  EXPECT_NE(refusal(*component, writer, { { "loop", false } }).find("plays"), std::string::npos);
  const auto layer = nlohmann::json::array({ nlohmann::json::object() });
  EXPECT_NE(refusal(*component, writer, { { "layers", layer } }).find("by name"), std::string::npos);

  const auto fields = liveComponentFields::list(*component, registry);
  ASSERT_EQ(fields.size(), 1u);
  EXPECT_EQ(fields.front().name, "playOnStart");
}

TEST(LiveComponentFields, DoesNotListAColliderMesh)
{
  const auto registry = makeRegistry();

  for (const std::string kind : { "StaticMesh", "ConvexMesh" })
  {
    SCOPED_TRACE(kind);
    const auto fields = liveComponentFields::list(*makeComponent(registry, kind), registry);
    const auto has = [&fields](const std::string& name)
    {
      return std::ranges::any_of(fields, [&name](const auto& field) { return field.name == name; });
    };

    EXPECT_TRUE(has("position"));
    for (const auto* name : { "mesh", "vertexCount", "triangleCount", "vertices", "indices" })
    {
      EXPECT_FALSE(has(name)) << name;
    }
  }
}

TEST(LiveComponentFields, RefusesScriptsAndOtherKinds)
{
  const auto registry = makeRegistry();
  Script script("Spinner");
  Transform transform;
  Writer scriptWriter(script, registry);
  Writer lightWriter(*registry.create("LightRenderer"), registry);
  std::string problem;

  EXPECT_FALSE(scriptWriter.write(script, { { "className", "Other" } }, &problem));
  EXPECT_NE(problem.find("Script"), std::string::npos);
  EXPECT_TRUE(liveComponentFields::list(script, registry).empty());

  problem.clear();
  EXPECT_FALSE(lightWriter.write(transform, { { "position", { 1, 2, 3 } } }, &problem));
  EXPECT_NE(problem, "");
}

TEST(LiveComponentFields, RoundsAFloatGivenForAnInteger)
{
  const auto registry = makeRegistry();
  PlayerController player;
  Writer writer(player, registry);

  EXPECT_TRUE(writer.write(player, { { "playerSlot", 2.6 } }));
  EXPECT_EQ(player.getPlayerSlot(), 3);
  EXPECT_FALSE(writer.write(player, { { "playerSlot", 3.4 } }));
  EXPECT_TRUE(writer.write(player, { { "playerSlot", -1.6 } }));
  EXPECT_EQ(player.getPlayerSlot(), -2);
}

TEST(LiveComponentFields, ATransformWriteMovesOnlyItsPart)
{
  const auto registry = makeRegistry();
  Transform transform;
  transform.start();
  Writer writer(transform, registry);

  const auto position = transform.getPositionUpdateID();
  const auto rotation = transform.getRotationUpdateID();
  const auto scale = transform.getScaleUpdateID();
  const auto marked = transform.getMarkedUpdateID();

  EXPECT_TRUE(writer.write(transform, { { "rotation", { 0.0, 90.0, 0.0 } }, { "scale", { 1, 1, 1 } } }));

  EXPECT_EQ(transform.getLocalRotation(), glm::vec3(0.0f, 90.0f, 0.0f));
  EXPECT_NE(transform.getRotationUpdateID(), rotation);
  EXPECT_EQ(transform.getPositionUpdateID(), position);
  EXPECT_EQ(transform.getScaleUpdateID(), scale);
  EXPECT_EQ(transform.getMarkedUpdateID(), marked);
}

TEST(LiveComponentFields, ReadsTheLiveValues)
{
  const auto registry = makeRegistry();
  AudioSource source;
  source.start();
  source.setVolume(0.25f);
  Script script("Spinner");

  EXPECT_EQ(liveComponentFields::values(source, registry).at("volume"), 0.25);
  EXPECT_TRUE(liveComponentFields::values(script, registry).empty());
  EXPECT_TRUE(liveComponentFields::list(script, registry).empty());
}

TEST(LiveComponentFields, ListsTheAnimatableFields)
{
  const auto registry = makeRegistry();
  const auto names = [&registry](const std::string& kind)
  {
    std::vector<std::string> result;
    for (const auto& field : liveComponentFields::list(*registry.create(kind), registry))
    {
      result.push_back(field.name);
    }

    return result;
  };

  using Names = std::vector<std::string>;
  EXPECT_EQ(names("LightRenderer"), (Names{ "ambient", "castsShadows", "color", "coneAngle", "diffuse", "direction",
    "lightType", "range", "shadowDistance", "shadowSoftness", "specular" }));
  EXPECT_EQ(names("Camera"), (Names{ "active", "direction", "farPlane", "fov", "nearPlane" }));
  EXPECT_EQ(names("Transform"), (Names{ "position", "rotation", "scale" }));
  EXPECT_EQ(names("Environment"), (Names{ "discColor", "discDirection", "discGlow", "discGlowFalloff", "discRadius",
    "fogAmbient", "fogAnisotropy", "fogBaseHeight", "fogColor", "fogDensity", "fogHeightFalloff", "fogMaxDistance",
    "groundColor", "horizonColor", "horizonFalloff", "starDensity", "starIntensity", "zenithColor" }));
}
