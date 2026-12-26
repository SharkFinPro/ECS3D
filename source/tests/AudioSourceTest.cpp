#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "Replication.h"
#include "TestScene.h"
#include "WireTypes.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/AudioSource.h"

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
  constexpr float infinity = std::numeric_limits<float>::infinity();
  constexpr std::uint32_t maxSequence = std::numeric_limits<std::uint32_t>::max();

  // Every field away from its default.
  std::shared_ptr<AudioSource> customized()
  {
    auto source = std::make_shared<AudioSource>();
    source->setClip(someUUID());
    source->setGroup(AudioGroup::voice);
    source->setLoop(true);
    source->setVolume(0.25f);
    source->setPitch(2.0f);
    source->setSpatial(false);
    source->setMinDistance(10.0f);
    source->setMaxDistance(100.0f);
    source->setPlayOnStart(false);
    source->setRestartSequence(7);

    return source;
  }

  void expectSameSource(const AudioSource& actual, const AudioSource& expected)
  {
    EXPECT_EQ(actual.getClip(), expected.getClip());
    EXPECT_EQ(actual.getGroup(), expected.getGroup());
    EXPECT_EQ(actual.getLoop(), expected.getLoop());
    EXPECT_FLOAT_EQ(actual.getVolume(), expected.getVolume());
    EXPECT_FLOAT_EQ(actual.getPitch(), expected.getPitch());
    EXPECT_EQ(actual.getSpatial(), expected.getSpatial());
    EXPECT_FLOAT_EQ(actual.getMinDistance(), expected.getMinDistance());
    EXPECT_FLOAT_EQ(actual.getMaxDistance(), expected.getMaxDistance());
    EXPECT_EQ(actual.getPlayOnStart(), expected.getPlayOnStart());
    EXPECT_EQ(actual.getPlaying(), expected.getPlaying());
    EXPECT_EQ(actual.getRestartSequence(), expected.getRestartSequence());
  }

  // Fields in pack order after the discriminator, so a test can corrupt one.
  struct Payload {
    AudioGroup group = AudioGroup::music;
    float volume = 0.5f;
    float pitch = 1.5f;
    float minDistance = 20.0f;
    float maxDistance = 30.0f;
  };

  net::Message pack(const Payload& fields)
  {
    net::Message message(net::MessageType::undefined);
    message.write(someUUID());
    message.write(fields.group);
    message.write(true);
    message.write(fields.volume);
    message.write(fields.pitch);
    message.write(false);
    message.write(fields.minDistance);
    message.write(fields.maxDistance);
    message.write(false);
    message.write(false);
    message.write(std::uint32_t{ 9 });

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

}

TEST(AudioSource, ItStartsWithItsDefaults)
{
  const AudioSource source;

  EXPECT_TRUE(source.getClip().is_nil());
  EXPECT_EQ(source.getGroup(), AudioGroup::effects);
  EXPECT_FALSE(source.getLoop());
  EXPECT_FLOAT_EQ(source.getVolume(), 1.0f);
  EXPECT_FLOAT_EQ(source.getPitch(), 1.0f);
  EXPECT_TRUE(source.getSpatial());
  EXPECT_FLOAT_EQ(source.getMinDistance(), 5.0f);
  EXPECT_FLOAT_EQ(source.getMaxDistance(), 250.0f);
  EXPECT_TRUE(source.getPlayOnStart());
  EXPECT_TRUE(source.getPlaying());
  EXPECT_EQ(source.getRestartSequence(), 0u);
  EXPECT_EQ(source.getPackedType(), ComponentType::audioSource);
}

TEST(AudioGroup, NamesConvertBothWaysAndUnknownOnesAreRefused)
{
  EXPECT_EQ(audioGroupCount, 4u);
  EXPECT_EQ(static_cast<std::uint8_t>(AudioGroup::ambience), 3u);
  EXPECT_EQ(audioGroupName(AudioGroup::music), "music");
  EXPECT_EQ(audioGroupName(AudioGroup::effects), "effects");
  EXPECT_EQ(audioGroupName(AudioGroup::voice), "voice");
  EXPECT_EQ(audioGroupName(AudioGroup::ambience), "ambience");

  for (std::size_t i = 0; i < audioGroupCount; ++i)
  {
    const auto group = static_cast<AudioGroup>(i);
    EXPECT_EQ(audioGroupFromName(audioGroupName(group)), group);
  }

  EXPECT_FALSE(audioGroupFromName("Music").has_value());
  EXPECT_FALSE(audioGroupFromName("").has_value());

  const auto outside = static_cast<AudioGroup>(audioGroupCount);
  EXPECT_FALSE(isAudioGroup(outside));
  EXPECT_TRUE(audioGroupName(outside).empty());

  AudioSource source;
  source.setGroup(AudioGroup::voice);
  source.setGroup(outside);
  EXPECT_EQ(source.getGroup(), AudioGroup::voice);
}

TEST(AudioSource, TheRegistryCreatesOneByItsKeyAndTheTypeMapsAgree)
{
  ComponentRegistry registry;
  registerDataComponents(registry);

  const auto component = registry.create("AudioSource");
  EXPECT_NE(std::dynamic_pointer_cast<AudioSource>(component), nullptr);
  EXPECT_EQ(componentTypeToRegistryKey.at(ComponentType::audioSource), "AudioSource");
  EXPECT_EQ(componentTypeToString.at(ComponentType::audioSource), "Audio Source");

  // The packed value is the wire discriminator, so it sits after every earlier type.
  EXPECT_GT(static_cast<std::uint8_t>(ComponentType::audioSource),
            static_cast<std::uint8_t>(ComponentType::audioListener));

  // Positive control: another key does not make one.
  EXPECT_EQ(std::dynamic_pointer_cast<AudioSource>(registry.create("AudioListener")), nullptr);
}

TEST(AudioSource, VolumeAndPitchClampAndIgnoreNonFiniteInput)
{
  AudioSource source;

  source.setVolume(-1.0f);
  EXPECT_FLOAT_EQ(source.getVolume(), AudioSource::minVolume);
  source.setVolume(3.0f);
  EXPECT_FLOAT_EQ(source.getVolume(), AudioSource::maxVolume);
  source.setPitch(0.0f);
  EXPECT_FLOAT_EQ(source.getPitch(), AudioSource::minPitch);
  source.setPitch(50.0f);
  EXPECT_FLOAT_EQ(source.getPitch(), AudioSource::maxPitch);

  source.setVolume(0.5f);
  source.setPitch(2.0f);
  source.setMinDistance(10.0f);
  source.setMaxDistance(20.0f);
  for (const float value : { notANumber, infinity, -infinity })
  {
    source.setVolume(value);
    source.setPitch(value);
    source.setMinDistance(value);
    source.setMaxDistance(value);
  }

  EXPECT_FLOAT_EQ(source.getVolume(), 0.5f);
  EXPECT_FLOAT_EQ(source.getPitch(), 2.0f);
  EXPECT_FLOAT_EQ(source.getMinDistance(), 10.0f);
  EXPECT_FLOAT_EQ(source.getMaxDistance(), 20.0f);
}

TEST(AudioSource, DistancesClampAndTheMaximumReadsAsAtLeastTheMinimumInEitherOrder)
{
  AudioSource source;
  source.setMinDistance(0.0f);
  EXPECT_FLOAT_EQ(source.getMinDistance(), AudioSource::shortestDistance);
  source.setMaxDistance(1.0e9f);
  EXPECT_FLOAT_EQ(source.getMaxDistance(), AudioSource::longestDistance);

  AudioSource minFirst;
  minFirst.setMinDistance(400.0f);
  minFirst.setMaxDistance(500.0f);

  AudioSource maxFirst;
  maxFirst.setMaxDistance(500.0f);
  maxFirst.setMinDistance(400.0f);

  EXPECT_FLOAT_EQ(minFirst.getMinDistance(), 400.0f);
  EXPECT_FLOAT_EQ(maxFirst.getMinDistance(), 400.0f);
  EXPECT_FLOAT_EQ(minFirst.getMaxDistance(), 500.0f);
  EXPECT_FLOAT_EQ(maxFirst.getMaxDistance(), 500.0f);

  AudioSource inverted;
  inverted.setMaxDistance(8.0f);
  inverted.setMinDistance(40.0f);
  EXPECT_FLOAT_EQ(inverted.getMaxDistance(), 40.0f);
  EXPECT_FLOAT_EQ(inverted.serialize().at("maxDistance").get<float>(), 40.0f);
}

TEST(AudioSource, ALoadOrUnpackOfBothDistancesIgnoresTheHeldValues)
{
  for (const float held : { 1.0f, 1000.0f })
  {
    AudioSource loaded;
    loaded.setMinDistance(held);
    loaded.setMaxDistance(held);
    loaded.loadFromJSON(nlohmann::json{ { "minDistance", 40.0 }, { "maxDistance", 8.0 } });
    EXPECT_FLOAT_EQ(loaded.getMinDistance(), 40.0f);
    EXPECT_FLOAT_EQ(loaded.getMaxDistance(), 40.0f);

    AudioSource unpacked;
    unpacked.setMinDistance(held);
    unpacked.setMaxDistance(held);
    const auto message = pack({ .minDistance = 40.0f, .maxDistance = 80.0f });
    net::MessageReader reader(message);
    unpacked.unpack(reader);
    EXPECT_FLOAT_EQ(unpacked.getMinDistance(), 40.0f);
    EXPECT_FLOAT_EQ(unpacked.getMaxDistance(), 80.0f);
  }
}

TEST(AudioSource, ItsJsonRoundTripsEveryFieldButPlaying)
{
  const auto source = customized();
  const auto saved = source->serialize();

  EXPECT_EQ(saved.at("type"), "AudioSource");
  EXPECT_EQ(saved.at("clip"), uuids::to_string(someUUID()));
  EXPECT_EQ(saved.at("group"), "voice");
  EXPECT_FALSE(saved.contains("playing"));
  EXPECT_TRUE(saved.contains("playOnStart"));

  AudioSource loaded;
  loaded.loadFromJSON(saved);
  expectSameSource(loaded, *source);

  loaded.loadFromJSON(nlohmann::json::object());
  expectSameSource(loaded, *source);

  // An empty string is nil.
  const auto defaults = AudioSource().serialize();
  EXPECT_EQ(defaults.at("clip"), "");
  loaded.loadFromJSON(defaults);
  EXPECT_TRUE(loaded.getClip().is_nil());
}

TEST(AudioSource, TheAmbienceGroupRoundTripsThroughJsonAndTheWire)
{
  AudioSource source;
  source.setGroup(AudioGroup::ambience);

  const auto saved = source.serialize();
  EXPECT_EQ(saved.at("group"), "ambience");

  AudioSource fromJSON;
  fromJSON.loadFromJSON(saved);
  EXPECT_EQ(fromJSON.getGroup(), AudioGroup::ambience);

  net::Message message(net::MessageType::undefined);
  source.pack(message);
  net::MessageReader reader(message);
  EXPECT_EQ(reader.read<ComponentType>(), ComponentType::audioSource);

  AudioSource fromWire;
  fromWire.unpack(reader);
  EXPECT_EQ(fromWire.getGroup(), AudioGroup::ambience);
}

TEST(AudioSource, ItsJsonLoadClampsAndKeepsTheHeldValueForNonNumbers)
{
  AudioSource source;
  source.loadFromJSON(nlohmann::json{ { "volume", 9.0 }, { "pitch", 0.0 } });
  EXPECT_FLOAT_EQ(source.getVolume(), AudioSource::maxVolume);
  EXPECT_FLOAT_EQ(source.getPitch(), AudioSource::minPitch);

  const auto held = customized();
  for (const char* key : { "volume", "pitch", "minDistance", "maxDistance" })
  {
    for (const nlohmann::json& value : { nlohmann::json(nullptr), nlohmann::json("loud"), nlohmann::json(1e39) })
    {
      nlohmann::json data = nlohmann::json::object();
      data[key] = value;
      EXPECT_NO_THROW(held->loadFromJSON(data)) << key << " " << value.dump();
    }
  }

  expectSameSource(*held, *customized());
}

TEST(AudioSource, ALoadKeepsAHeldMaximumThatIsBelowTheMinimum)
{
  AudioSource source;
  source.setMaxDistance(8.0f);
  source.setMinDistance(40.0f);

  nlohmann::json data = nlohmann::json::object();
  data["maxDistance"] = nullptr;
  source.loadFromJSON(data);
  source.setMinDistance(5.0f);

  EXPECT_FLOAT_EQ(source.getMaxDistance(), 8.0f);
}

TEST(AudioSource, ItsJsonLoadRefusesMalformedFieldsAndChangesNothing)
{
  const std::pair<std::string, nlohmann::json> bad[] = {
    { "clip", nlohmann::json("not-a-uuid") },
    { "clip", nlohmann::json(7) },
    { "group", nlohmann::json("ambience") },
    { "group", nlohmann::json(1) },
    { "loop", nlohmann::json("yes") },
    { "spatial", nlohmann::json(1) },
    { "playOnStart", nlohmann::json(nullptr) },
    { "restartSequence", nlohmann::json(-1) },
    { "restartSequence", nlohmann::json(1.5) },
    { "restartSequence", nlohmann::json(std::uint64_t{ 4294967296ULL }) }
  };

  for (const auto& [key, value] : bad)
  {
    auto data = customized()->serialize();
    data[key] = value;

    AudioSource source;
    EXPECT_THROW(source.loadFromJSON(data), RefusedPayload) << key << " " << value.dump();
    expectSameSource(source, AudioSource());
  }

  // Positive control: the same blob with every field valid changes them.
  AudioSource source;
  source.loadFromJSON(customized()->serialize());
  expectSameSource(source, *customized());

  source.loadFromJSON(nlohmann::json{ { "restartSequence", maxSequence } });
  EXPECT_EQ(source.getRestartSequence(), maxSequence);
}

TEST(AudioSource, ItRoundTripsThroughTheWireIncludingPlaying)
{
  const auto source = customized();
  source->setPlaying(true);

  net::Message message(net::MessageType::undefined);
  source->pack(message);

  net::MessageReader reader(message);
  EXPECT_EQ(reader.read<ComponentType>(), ComponentType::audioSource);

  AudioSource loaded;
  loaded.unpack(reader);
  expectSameSource(loaded, *source);
}

TEST(AudioSource, TheWireSendsTheStoredMaximum)
{
  AudioSource source;
  source.setMaxDistance(8.0f);
  source.setMinDistance(40.0f);

  net::Message message(net::MessageType::undefined);
  source.pack(message);

  net::MessageReader reader(message);
  EXPECT_EQ(reader.read<ComponentType>(), ComponentType::audioSource);

  AudioSource loaded;
  loaded.unpack(reader);
  EXPECT_FLOAT_EQ(loaded.getMaxDistance(), 40.0f);

  // A raised min must not have replaced the peer's max.
  loaded.setMinDistance(5.0f);
  EXPECT_FLOAT_EQ(loaded.getMaxDistance(), 8.0f);
}

TEST(AudioSource, TheWireRefusesBadValuesAndAssignsNothing)
{
  const Payload bad[] = {
    { .group = static_cast<AudioGroup>(audioGroupCount) },
    { .group = static_cast<AudioGroup>(255) },
    { .volume = notANumber },
    { .pitch = infinity },
    { .minDistance = -infinity },
    { .maxDistance = notANumber }
  };

  for (const auto& fields : bad)
  {
    const auto message = pack(fields);
    net::MessageReader reader(message);

    const auto source = customized();
    EXPECT_THROW(source->unpack(reader), RefusedPayload);
    expectSameSource(*source, *customized());
  }

  // Positive control: the same payload with good values applies every field.
  const auto message = pack({});
  net::MessageReader reader(message);

  AudioSource source;
  source.unpack(reader);
  EXPECT_EQ(source.getClip(), someUUID());
  EXPECT_EQ(source.getGroup(), AudioGroup::music);
  EXPECT_TRUE(source.getLoop());
  EXPECT_FLOAT_EQ(source.getVolume(), 0.5f);
  EXPECT_FLOAT_EQ(source.getPitch(), 1.5f);
  EXPECT_FALSE(source.getSpatial());
  EXPECT_FLOAT_EQ(source.getMinDistance(), 20.0f);
  EXPECT_FLOAT_EQ(source.getMaxDistance(), 30.0f);
  EXPECT_FALSE(source.getPlayOnStart());
  EXPECT_FALSE(source.getPlaying());
  EXPECT_EQ(source.getRestartSequence(), 9u);
}

TEST(AudioSource, ATruncatedWirePayloadThrowsAndAssignsNothing)
{
  const auto full = pack({});

  for (const std::size_t dropped : { std::size_t{ 1 }, std::size_t{ 5 }, std::size_t{ 20 } })
  {
    const auto cut = withoutTheLastBytes(full, dropped);
    net::MessageReader reader(cut);

    AudioSource source;
    EXPECT_ANY_THROW(source.unpack(reader)) << dropped;
    expectSameSource(source, AudioSource());
  }

  // Positive control: the complete payload reads.
  net::MessageReader reader(full);
  AudioSource source;
  EXPECT_NO_THROW(source.unpack(reader));
  EXPECT_EQ(source.getRestartSequence(), 9u);
}

TEST(AudioSource, RestartIncrementsTheSequenceAndWrapsAtTheMaximum)
{
  AudioSource source;

  source.restart();
  source.restart();
  EXPECT_EQ(source.getRestartSequence(), 2u);

  source.setRestartSequence(maxSequence);
  source.restart();
  EXPECT_EQ(source.getRestartSequence(), 0u);
}

TEST(AudioSource, PlayOnStartSeedsTheAuthoredPlayingSoAStartedSceneBeginsAsAsked)
{
  for (const bool playOnStart : { true, false })
  {
    AudioSource source;
    source.setPlayOnStart(!playOnStart);
    source.setPlayOnStart(playOnStart);
    EXPECT_EQ(source.getPlaying(), playOnStart);

    source.start();
    EXPECT_EQ(source.getPlaying(), playOnStart);

    // While live, setPlayOnStart does not reseed playing: the seed (playOnStart) differs from the live value.
    source.setPlaying(!playOnStart);
    source.setPlayOnStart(playOnStart);
    EXPECT_EQ(source.getPlaying(), !playOnStart);

    // A live playOnStart change stays live too; stopping brings both authored values back.
    source.setPlayOnStart(!playOnStart);
    EXPECT_EQ(source.getPlayOnStart(), !playOnStart);
    EXPECT_EQ(source.getPlaying(), !playOnStart);

    source.stop();
    EXPECT_EQ(source.getPlaying(), playOnStart);
    EXPECT_EQ(source.getPlayOnStart(), playOnStart);

    // An explicit playing set after playOnStart while stopped wins over it.
    source.setPlaying(!playOnStart);
    source.start();
    EXPECT_EQ(source.getPlaying(), !playOnStart);
  }
}

TEST(AudioSource, ASourceAddedToARunningObjectStartsPlayingFromPlayOnStart)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Fire");
  scene.objectManager->start();

  const auto idle = std::make_shared<AudioSource>();
  idle->setPlayOnStart(false);
  object->addComponent(idle);
  EXPECT_FALSE(idle->getPlaying());

  const auto other = fixtures::addObject(scene, "Smoke");
  const auto playing = std::make_shared<AudioSource>();
  playing->setPlayOnStart(false);
  playing->setPlayOnStart(true);
  other->addComponent(playing);
  EXPECT_TRUE(playing->getPlaying());
}

TEST(AudioSource, ARunningObjectsSnapshotKeepsTheServersLivePlaying)
{
  for (const bool playOnStart : { true, false })
  {
    for (const bool livePlaying : { true, false })
    {
      const auto origin = fixtures::makeScene();
      const auto sourceObject = fixtures::addObject(origin, "Fire");
      const auto sourceAudio = std::make_shared<AudioSource>();
      sourceAudio->setPlayOnStart(playOnStart);
      sourceObject->addComponent(sourceAudio);
      origin.objectManager->start();
      sourceAudio->setPlaying(livePlaying);

      net::Message message(net::MessageType::undefined);
      sourceObject->pack(message);

      // The receiving side is running too and starts from a different authored state.
      const auto target = fixtures::makeScene();
      const auto targetObject = fixtures::addObject(target, "Fire");
      const auto targetAudio = std::make_shared<AudioSource>();
      targetAudio->setPlayOnStart(!playOnStart);
      targetObject->addComponent(targetAudio);
      target.objectManager->start();

      net::MessageReader reader(message);
      targetObject->unpack(reader);

      const auto received = targetObject->getComponent<AudioSource>(ComponentType::audioSource);
      ASSERT_NE(received, nullptr);
      EXPECT_EQ(received->getPlaying(), livePlaying) << playOnStart << " " << livePlaying;
      EXPECT_EQ(received->getPlayOnStart(), playOnStart);
    }
  }
}

TEST(AudioSource, RuntimeChangesStayOutOfTheSavedValuesAndStopRestoresThem)
{
  const auto source = customized();
  const auto authored = source->serialize();

  source->start();
  EXPECT_FALSE(source->getPlaying());

  source->setClip(uuids::uuid{});
  source->setGroup(AudioGroup::music);
  source->setLoop(false);
  source->setVolume(0.75f);
  source->setPitch(3.0f);
  source->setSpatial(true);
  source->setMinDistance(20.0f);
  source->setMaxDistance(30.0f);
  source->restart();
  source->setPlayOnStart(true);
  source->setPlaying(true);

  EXPECT_TRUE(source->getPlayOnStart());
  EXPECT_FLOAT_EQ(source->getVolume(), 0.75f);
  EXPECT_EQ(source->getRestartSequence(), 8u);
  EXPECT_EQ(source->serialize(), authored);

  source->stop();
  expectSameSource(*source, *customized());
}

TEST(AudioSource, AnEditComponentMessageAppliesAndARefusedOneChangesNothing)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Radio");
  const auto source = std::make_shared<AudioSource>();
  object->addComponent(source);

  const auto edit = replication::buildComponentEdit(object->getUUID(), customized());
  EXPECT_EQ(replication::applyComponentEdit(*scene.objectManager, edit), replication::ComponentEditResult::applied);
  expectSameSource(*source, *customized());

  net::Message bad(net::MessageType::editComponent);
  bad.writeString(uuids::to_string(object->getUUID()));
  bad.write(ComponentType::audioSource);
  const auto body = pack({ .volume = notANumber });
  for (const std::uint8_t byte : body.bytes())
  {
    bad.write(byte);
  }

  EXPECT_EQ(replication::applyComponentEdit(*scene.objectManager, bad),
            replication::ComponentEditResult::malformedPayload);
  expectSameSource(*source, *customized());
}
