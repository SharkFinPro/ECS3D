#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "Replication.h"
#include "TestScene.h"
#include "WireTypes.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/ParticleEmitter.h"

#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <uuid.h>

namespace {
  uuids::uuid someUUID()
  {
    return uuids::uuid::from_string("123e4567-e89b-12d3-a456-426614174000").value();
  }

  constexpr float notANumber = std::numeric_limits<float>::quiet_NaN();
  constexpr std::uint32_t maxSequence = std::numeric_limits<std::uint32_t>::max();

  // Every field away from its default.
  std::shared_ptr<ParticleEmitter> customized()
  {
    auto emitter = std::make_shared<ParticleEmitter>();
    emitter->setEffect(someUUID());
    emitter->setPlayOnStart(false);
    emitter->setPlaying(false);
    emitter->setRestartSequence(7);
    emitter->setSpeed(2.5f);
    emitter->setDestroyWhenFinished(true);

    return emitter;
  }

  void expectSameEmitter(const ParticleEmitter& actual, const ParticleEmitter& expected)
  {
    EXPECT_EQ(actual.getEffect(), expected.getEffect());
    EXPECT_EQ(actual.getPlayOnStart(), expected.getPlayOnStart());
    EXPECT_EQ(actual.getPlaying(), expected.getPlaying());
    EXPECT_EQ(actual.getRestartSequence(), expected.getRestartSequence());
    EXPECT_FLOAT_EQ(actual.getSpeed(), expected.getSpeed());
    EXPECT_EQ(actual.getDestroyWhenFinished(), expected.getDestroyWhenFinished());
  }

  // The state the refusal tests start from and must find again afterwards.
  std::shared_ptr<ParticleEmitter> baseline()
  {
    auto emitter = std::make_shared<ParticleEmitter>();
    emitter->setEffect(someUUID());
    emitter->setPlayOnStart(true);
    emitter->setPlaying(true);
    emitter->setRestartSequence(3);
    emitter->setSpeed(4.0f);
    emitter->setDestroyWhenFinished(false);

    return emitter;
  }

  void expectBaseline(const ParticleEmitter& emitter)
  {
    expectSameEmitter(emitter, *baseline());
  }

  // Fields in pack order after the discriminator, so a test can corrupt one.
  net::Message payload(const float speed)
  {
    net::Message message(net::MessageType::undefined);
    message.write(someUUID());
    message.write(false);
    message.write(false);
    message.write(std::uint32_t{ 9 });
    message.write(speed);
    message.write(true);
    message.write(false);
    message.write(PlayerVisibility::everyPlayer);

    return message;
  }

  net::Message withoutTheLastBytes(const net::Message& source, const std::size_t dropped)
  {
    net::Message result(net::MessageType::undefined);

    const auto bytes = source.bytes();
    for (std::size_t i = 0; i + dropped < bytes.size(); ++i)
    {
      result.write(bytes[i]);
    }

    return result;
  }

  std::shared_ptr<ParticleEmitter> emitterOf(const std::shared_ptr<Object>& object)
  {
    return object->getComponent<ParticleEmitter>(ComponentType::particleEmitter);
  }
}

TEST(ParticleEmitter, ItStartsWithItsDefaults)
{
  const ParticleEmitter emitter;

  EXPECT_TRUE(emitter.getEffect().is_nil());
  EXPECT_TRUE(emitter.getPlayOnStart());
  EXPECT_TRUE(emitter.getPlaying());
  EXPECT_EQ(emitter.getRestartSequence(), 0u);
  EXPECT_FLOAT_EQ(emitter.getSpeed(), 1.0f);
  EXPECT_FALSE(emitter.getDestroyWhenFinished());
  EXPECT_EQ(emitter.getPackedType(), ComponentType::particleEmitter);
}

TEST(ParticleEmitter, TheRegistryCreatesOneByItsKeyAndTheTypeMapsAgree)
{
  ComponentRegistry registry;
  registerDataComponents(registry);

  const auto component = registry.create("ParticleEmitter");
  ASSERT_NE(component, nullptr);
  EXPECT_NE(std::dynamic_pointer_cast<ParticleEmitter>(component), nullptr);
  EXPECT_EQ(componentTypeToRegistryKey.at(ComponentType::particleEmitter), "ParticleEmitter");
  EXPECT_EQ(componentTypeToString.at(ComponentType::particleEmitter), "Particle Emitter");
  EXPECT_EQ(component->getPackedType(), ComponentType::particleEmitter);

  // The packed value is the wire discriminator, so it sits after every existing type.
  EXPECT_GT(static_cast<std::uint8_t>(ComponentType::particleEmitter),
            static_cast<std::uint8_t>(ComponentType::fixedJoint));
  EXPECT_LT(static_cast<std::uint8_t>(ComponentType::particleEmitter),
            static_cast<std::uint8_t>(ComponentType::count));

  // Positive control: another key does not make one.
  EXPECT_EQ(std::dynamic_pointer_cast<ParticleEmitter>(registry.create("FixedJoint")), nullptr);
}

TEST(ParticleEmitter, ItsJsonRoundTripsEveryFieldThroughTheRegistryByTypeName)
{
  ComponentRegistry registry;
  registerDataComponents(registry);

  const auto source = customized();
  const auto saved = source->serialize();

  EXPECT_EQ(saved.at("type"), "ParticleEmitter");
  EXPECT_EQ(saved.at("effect"), uuids::to_string(someUUID()));

  const auto created = registry.create(saved.at("type").get<std::string>());
  ASSERT_NE(created, nullptr);
  created->loadFromJSON(saved);

  const auto loaded = std::dynamic_pointer_cast<ParticleEmitter>(created);
  ASSERT_NE(loaded, nullptr);
  expectSameEmitter(*loaded, *source);

  // Positive control: a default emitter differs from the saved one in every field.
  const ParticleEmitter untouched;
  EXPECT_NE(untouched.getEffect(), source->getEffect());
  EXPECT_NE(untouched.getPlayOnStart(), source->getPlayOnStart());
  EXPECT_NE(untouched.getPlaying(), source->getPlaying());
  EXPECT_NE(untouched.getRestartSequence(), source->getRestartSequence());
  EXPECT_NE(untouched.getSpeed(), source->getSpeed());
  EXPECT_NE(untouched.getDestroyWhenFinished(), source->getDestroyWhenFinished());

  // An empty string is nil.
  const auto nilSaved = ParticleEmitter().serialize();
  EXPECT_EQ(nilSaved.at("effect"), "");
  created->loadFromJSON(nilSaved);
  EXPECT_TRUE(loaded->getEffect().is_nil());
}

TEST(ParticleEmitter, AbsentKeysKeepTheCurrentValues)
{
  ParticleEmitter emitter;
  emitter.loadFromJSON(customized()->serialize());

  emitter.loadFromJSON(nlohmann::json{ { "type", "ParticleEmitter" } });
  expectSameEmitter(emitter, *customized());

  emitter.loadFromJSON(nlohmann::json{ { "speed", 6.0 } });
  EXPECT_FLOAT_EQ(emitter.getSpeed(), 6.0f);
  EXPECT_EQ(emitter.getEffect(), someUUID());
  EXPECT_EQ(emitter.getRestartSequence(), 7u);
  EXPECT_TRUE(emitter.getDestroyWhenFinished());
}

TEST(ParticleEmitter, ItsJsonDoesNotCarryPlaying)
{
  const auto saved = customized()->serialize();
  EXPECT_FALSE(saved.contains("playing"));

  // Positive control: the other runtime-seeded key is written.
  EXPECT_TRUE(saved.contains("playOnStart"));
}

TEST(ParticleEmitter, ALoadWithOnlyPlayOnStartSeedsPlaying)
{
  for (const bool playOnStart : { true, false })
  {
    ParticleEmitter emitter;
    emitter.setPlayOnStart(!playOnStart);

    nlohmann::json data = nlohmann::json::object();
    data["playOnStart"] = playOnStart;
    emitter.loadFromJSON(data);

    EXPECT_EQ(emitter.getPlayOnStart(), playOnStart);
    EXPECT_EQ(emitter.getPlaying(), playOnStart);

    emitter.start();
    EXPECT_EQ(emitter.getPlaying(), playOnStart);
  }
}

TEST(ParticleEmitter, ALoadIgnoresAStalePlayingKey)
{
  nlohmann::json stale = nlohmann::json::object();
  stale["playOnStart"] = false;
  stale["playing"] = true;

  ParticleEmitter emitter;
  emitter.loadFromJSON(stale);
  emitter.start();
  EXPECT_FALSE(emitter.getPlaying());

  // Even a wrongly typed value is ignored rather than refused.
  stale["playing"] = "yes";
  EXPECT_NO_THROW(emitter.loadFromJSON(stale));

  // Positive control: the same blob without the conflict, the other way round.
  ParticleEmitter playing;
  nlohmann::json otherWay = nlohmann::json::object();
  otherWay["playOnStart"] = true;
  otherWay["playing"] = false;
  playing.setPlayOnStart(false);
  playing.loadFromJSON(otherWay);
  playing.start();
  EXPECT_TRUE(playing.getPlaying());
}

TEST(ParticleEmitter, SpeedClampsToItsRangeAndIgnoresNonFiniteInput)
{
  ParticleEmitter emitter;

  emitter.setSpeed(3.0f);
  EXPECT_FLOAT_EQ(emitter.getSpeed(), 3.0f);

  emitter.setSpeed(-5.0f);
  EXPECT_FLOAT_EQ(emitter.getSpeed(), ParticleEmitter::minSpeed);

  emitter.setSpeed(100.0f);
  EXPECT_FLOAT_EQ(emitter.getSpeed(), ParticleEmitter::maxSpeed);

  emitter.setSpeed(3.0f);
  emitter.setSpeed(notANumber);
  emitter.setSpeed(std::numeric_limits<float>::infinity());
  emitter.setSpeed(-std::numeric_limits<float>::infinity());
  EXPECT_FLOAT_EQ(emitter.getSpeed(), 3.0f);
}

TEST(ParticleEmitter, ItsJsonLoadClampsAndDropsNonFiniteSpeed)
{
  ParticleEmitter emitter;

  emitter.loadFromJSON(nlohmann::json{ { "speed", 99.0 } });
  EXPECT_FLOAT_EQ(emitter.getSpeed(), ParticleEmitter::maxSpeed);

  // A non-finite float saves as null; it must not change the speed.
  nlohmann::json notNumbers = nlohmann::json::object();
  notNumbers["speed"] = nullptr;
  emitter.loadFromJSON(notNumbers);
  notNumbers["speed"] = "fast";
  emitter.loadFromJSON(notNumbers);
  EXPECT_FLOAT_EQ(emitter.getSpeed(), ParticleEmitter::maxSpeed);

  emitter.loadFromJSON(nlohmann::json{ { "speed", 2.0 } });
  EXPECT_FLOAT_EQ(emitter.getSpeed(), 2.0f);
}

TEST(ParticleEmitter, ItsJsonLoadRefusesMalformedFieldsAndChangesNothing)
{
  const std::pair<std::string, nlohmann::json> bad[] = {
    { "effect", nlohmann::json("not-a-uuid") },
    { "effect", nlohmann::json(7) },
    { "playOnStart", nlohmann::json("yes") },
    { "destroyWhenFinished", nlohmann::json(nullptr) },
    { "restartSequence", nlohmann::json(-1) },
    { "restartSequence", nlohmann::json(1.5) },
    { "restartSequence", nlohmann::json("3") },
    { "restartSequence", nlohmann::json(std::uint64_t{ 4294967296ULL }) }
  };

  for (const auto& [key, value] : bad)
  {
    // The bad field rides with otherwise valid values that would change the component if they were applied.
    auto data = customized()->serialize();
    data[key] = value;

    const auto emitter = baseline();
    EXPECT_THROW(emitter->loadFromJSON(data), RefusedPayload) << key << " " << value.dump();
    expectBaseline(*emitter);
  }

  // Positive control: the same blob with every field valid changes them.
  const auto emitter = baseline();
  EXPECT_NO_THROW(emitter->loadFromJSON(customized()->serialize()));
  expectSameEmitter(*emitter, *customized());

  // The largest sequence still loads.
  EXPECT_NO_THROW(emitter->loadFromJSON(nlohmann::json{ { "restartSequence", maxSequence } }));
  EXPECT_EQ(emitter->getRestartSequence(), maxSequence);
}

TEST(ParticleEmitter, ItRoundTripsThroughTheWire)
{
  const auto source = customized();

  net::Message message(net::MessageType::undefined);
  source->pack(message);

  net::MessageReader reader(message);
  EXPECT_EQ(reader.read<ComponentType>(), ComponentType::particleEmitter);

  ParticleEmitter loaded;
  loaded.unpack(reader);
  expectSameEmitter(loaded, *source);

  const ParticleEmitter untouched;
  EXPECT_NE(untouched.getEffect(), source->getEffect());
  EXPECT_NE(untouched.getRestartSequence(), source->getRestartSequence());
}

TEST(ParticleEmitter, TheWireRefusesANonFiniteSpeedAndAssignsNothing)
{
  for (const float speed : { notANumber, std::numeric_limits<float>::infinity() })
  {
    const auto message = payload(speed);
    net::MessageReader reader(message);

    const auto emitter = baseline();
    EXPECT_THROW(emitter->unpack(reader), RefusedPayload);
    expectBaseline(*emitter);
  }

  // Positive control: a finite speed in the same payload applies every field, clamped.
  const auto message = payload(50.0f);
  net::MessageReader reader(message);

  const auto emitter = baseline();
  emitter->unpack(reader);
  EXPECT_EQ(emitter->getRestartSequence(), 9u);
  EXPECT_FALSE(emitter->getPlayOnStart());
  EXPECT_FLOAT_EQ(emitter->getSpeed(), ParticleEmitter::maxSpeed);
  EXPECT_TRUE(emitter->getDestroyWhenFinished());
}

TEST(ParticleEmitter, ATruncatedWirePayloadThrowsAndAssignsNothing)
{
  const auto full = payload(2.0f);

  for (const std::size_t dropped : { std::size_t{ 1 }, std::size_t{ 5 }, std::size_t{ 20 } })
  {
    const auto cut = withoutTheLastBytes(full, dropped);
    net::MessageReader reader(cut);

    const auto emitter = baseline();
    EXPECT_ANY_THROW(emitter->unpack(reader)) << dropped;
    expectBaseline(*emitter);
  }

  // Positive control: the complete payload reads.
  net::MessageReader reader(full);
  const auto emitter = baseline();
  EXPECT_NO_THROW(emitter->unpack(reader));
  EXPECT_FLOAT_EQ(emitter->getSpeed(), 2.0f);
}

TEST(ParticleEmitter, RestartIncrementsTheSequenceAndWrapsAtTheMaximum)
{
  ParticleEmitter emitter;

  emitter.restart();
  emitter.restart();
  EXPECT_EQ(emitter.getRestartSequence(), 2u);

  emitter.setRestartSequence(maxSequence);
  emitter.restart();
  EXPECT_EQ(emitter.getRestartSequence(), 0u);
}

TEST(ParticleEmitter, PlayOnStartSeedsTheAuthoredPlayingSoAStartedSceneBeginsAsAsked)
{
  for (const bool playOnStart : { true, false })
  {
    ParticleEmitter emitter;
    emitter.setPlayOnStart(!playOnStart);
    emitter.setPlayOnStart(playOnStart);
    EXPECT_EQ(emitter.getPlaying(), playOnStart);

    emitter.start();
    EXPECT_EQ(emitter.getPlaying(), playOnStart);

    // While live, setPlayOnStart does not reseed playing: the seed (playOnStart) differs from the live value.
    emitter.setPlaying(!playOnStart);
    emitter.setPlayOnStart(playOnStart);
    EXPECT_EQ(emitter.getPlaying(), !playOnStart);

    // A live playOnStart change stays live too; stopping brings both authored values back.
    emitter.setPlayOnStart(!playOnStart);
    EXPECT_EQ(emitter.getPlayOnStart(), !playOnStart);
    EXPECT_EQ(emitter.getPlaying(), !playOnStart);

    emitter.stop();
    EXPECT_EQ(emitter.getPlaying(), playOnStart);
    EXPECT_EQ(emitter.getPlayOnStart(), playOnStart);

    // An explicit playing set after playOnStart while stopped wins over it.
    emitter.setPlaying(!playOnStart);
    emitter.start();
    EXPECT_EQ(emitter.getPlaying(), !playOnStart);
  }
}

TEST(ParticleEmitter, RuntimeChangesStayOutOfTheSavedValuesAndStopRestoresThem)
{
  const auto emitter = customized();
  const auto authored = emitter->serialize();

  emitter->start();
  EXPECT_FALSE(emitter->getPlaying());

  emitter->setEffect(uuids::uuid{});
  emitter->setSpeed(9.0f);
  emitter->restart();
  emitter->setDestroyWhenFinished(false);
  emitter->setPlaying(true);

  EXPECT_FLOAT_EQ(emitter->getSpeed(), 9.0f);
  EXPECT_EQ(emitter->getRestartSequence(), 8u);
  EXPECT_TRUE(emitter->getPlaying());
  EXPECT_EQ(emitter->serialize(), authored);

  emitter->stop();
  EXPECT_EQ(emitter->getEffect(), someUUID());
  EXPECT_FLOAT_EQ(emitter->getSpeed(), 2.5f);
  EXPECT_EQ(emitter->getRestartSequence(), 7u);
  EXPECT_TRUE(emitter->getDestroyWhenFinished());
  EXPECT_FALSE(emitter->getPlaying());
}

TEST(ParticleEmitter, AnEmitterAddedToARunningObjectStartsPlayingFromPlayOnStart)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Fire");
  scene.objectManager->start();

  const auto idle = std::make_shared<ParticleEmitter>();
  idle->setPlayOnStart(false);
  object->addComponent(idle);
  EXPECT_FALSE(idle->getPlaying());

  const auto other = fixtures::addObject(scene, "Smoke");
  const auto playing = std::make_shared<ParticleEmitter>();
  playing->setPlayOnStart(false);
  playing->setPlayOnStart(true);
  other->addComponent(playing);
  EXPECT_TRUE(playing->getPlaying());
}

TEST(ParticleEmitter, ARunningObjectsSnapshotKeepsTheServersLivePlaying)
{
  for (const bool playOnStart : { true, false })
  {
    for (const bool livePlaying : { true, false })
    {
      const auto source = fixtures::makeScene();
      const auto sourceObject = fixtures::addObject(source, "Fire");
      const auto sourceEmitter = std::make_shared<ParticleEmitter>();
      sourceEmitter->setPlayOnStart(playOnStart);
      sourceObject->addComponent(sourceEmitter);
      source.objectManager->start();
      sourceEmitter->setPlaying(livePlaying);

      net::Message message(net::MessageType::undefined);
      sourceObject->pack(message);

      // The receiving side is running too and starts from a different authored state.
      const auto target = fixtures::makeScene();
      const auto targetObject = fixtures::addObject(target, "Fire");
      const auto targetEmitter = std::make_shared<ParticleEmitter>();
      targetEmitter->setPlayOnStart(!playOnStart);
      targetObject->addComponent(targetEmitter);
      target.objectManager->start();

      net::MessageReader reader(message);
      targetObject->unpack(reader);

      const auto received = emitterOf(targetObject);
      ASSERT_NE(received, nullptr);
      EXPECT_EQ(received->getPlaying(), livePlaying) << playOnStart << " " << livePlaying;
      EXPECT_EQ(received->getPlayOnStart(), playOnStart);
    }
  }
}

TEST(ParticleEmitter, AnObjectWithOneRoundTripsThroughItsJson)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Fire");
  const auto source = customized();
  object->addComponent(source);

  const auto loadedObject = std::make_shared<Object>(object->serialize(), scene.objectManager.get());

  const auto loaded = emitterOf(loadedObject);
  ASSERT_NE(loaded, nullptr);
  expectSameEmitter(*loaded, *source);
}

TEST(ParticleEmitter, AnEditComponentMessageAppliesToAStoppedEmitterAndARefusedOneChangesNothing)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Fire");
  const auto emitter = baseline();
  object->addComponent(emitter);

  const auto source = customized();
  const auto edit = replication::buildComponentEdit(object->getUUID(), source);

  EXPECT_EQ(replication::applyComponentEdit(*scene.objectManager, edit), replication::ComponentEditResult::applied);
  expectSameEmitter(*emitter, *source);

  // A refused payload reports as malformed and leaves the fields alone.
  emitter->setSpeed(4.0f);
  net::Message bad(net::MessageType::editComponent);
  bad.writeString(uuids::to_string(object->getUUID()));
  bad.write(ComponentType::particleEmitter);
  bad.write(uuids::uuid{});
  bad.write(true);
  bad.write(true);
  bad.write(std::uint32_t{ 1 });
  bad.write(notANumber);
  bad.write(false);
  bad.write(false);
  bad.write(PlayerVisibility::everyPlayer);

  EXPECT_EQ(replication::applyComponentEdit(*scene.objectManager, bad),
            replication::ComponentEditResult::malformedPayload);
  EXPECT_FLOAT_EQ(emitter->getSpeed(), 4.0f);
  EXPECT_EQ(emitter->getEffect(), someUUID());
  EXPECT_EQ(emitter->getRestartSequence(), 7u);
}

TEST(ParticleEmitter, AnEditComponentMessageOnARunningEmitterWritesLiveFieldsAndStopRestoresTheAuthoredOnes)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Fire");
  const auto emitter = baseline();
  object->addComponent(emitter);
  scene.objectManager->start();
  EXPECT_TRUE(emitter->getPlaying());

  const auto source = customized();
  const auto edit = replication::buildComponentEdit(object->getUUID(), source);
  EXPECT_EQ(replication::applyComponentEdit(*scene.objectManager, edit), replication::ComponentEditResult::applied);

  expectSameEmitter(*emitter, *source);
  EXPECT_FALSE(emitter->getPlaying());

  scene.objectManager->stop();
  expectBaseline(*emitter);
}