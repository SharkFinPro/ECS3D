#include "TestScene.h"

#include "BindingContext.h"
#include "StructuralChanges.h"
#include "WorldBindings.h"

#include "NewUuid.h"
#include "OneShotSound.h"
#include "PlayerSlots.h"
#include "assets/AssetRegistry.h"
#include "objects/components/AudioSource.h"
#include "objects/ObjectManager.h"

#include <Log.h>
#include <Protocol.h>
#include <RingBufferSink.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {
  constexpr float notANumber = std::numeric_limits<float>::quiet_NaN();
  constexpr float unbounded = std::numeric_limits<float>::infinity();

  OneShotSound someSound()
  {
    return { .clip = newUuid(), .position = { 1.0f, -2.0f, 3.5f }, .volume = 0.25f, .group = AudioGroup::voice,
             .shape = { .minDistance = 12.0f, .maxDistance = 34.0f, .pitch = 1.5f } };
  }

  net::Message withPayload(const std::span<const uint8_t> bytes)
  {
    return { net::MessageType::playSound, bytes };
  }

  class PlaySoundBindingTest : public ::testing::Test {
  protected:
    void SetUp() override
    {
      scene.objectManager->start();
      BindingContext::discardSounds();
      BindingContext::setObjectManager(scene.objectManager.get());
      BindingContext::setAssetRegistry(&registry);
      registry.registerAsset({ .uuid = clip, .type = AssetType::Audio, .path = "boom.wav" });
      m_sink = std::make_shared<RingBufferSink>(64);
      Log::addSink(m_sink);
    }

    void TearDown() override
    {
      Log::removeSink(m_sink);
      BindingContext::discardSounds();
      BindingContext::setObjectManager(nullptr);
      BindingContext::setAssetRegistry(nullptr);
    }

    bool play(const std::string& clipText, const float x = 0.0f, const float volume = 1.0f, const uint8_t group = 1)
    {
      return bindings.playSound(clipText.c_str(), x, 0.0f, 0.0f, volume, group);
    }

    [[nodiscard]] std::size_t capWarnings() const
    {
      const auto entries = m_sink->snapshot();
      return static_cast<std::size_t>(std::ranges::count_if(entries, [](const LogEntry& entry) {
        return entry.message.find("sounds in one tick") != std::string::npos;
      }));
    }

    fixtures::Scene scene = fixtures::makeScene();
    AssetRegistry registry;
    uuids::uuid clip = newUuid();
    std::string clipText = uuids::to_string(clip);
    WorldBindings bindings = WorldBindingsProvider::getBindings();
    std::shared_ptr<RingBufferSink> m_sink;
  };
}

TEST(PlaySoundMessage, RoundTripsEveryField)
{
  const auto sent = someSound();
  const auto received = replication::readPlaySound(replication::buildPlaySound(sent));

  EXPECT_EQ(received.clip, sent.clip);
  EXPECT_EQ(received.position, sent.position);
  EXPECT_EQ(received.volume, sent.volume);
  EXPECT_EQ(received.group, sent.group);
  EXPECT_EQ(received.shape.minDistance, sent.shape.minDistance);
  EXPECT_EQ(received.shape.maxDistance, sent.shape.maxDistance);
  EXPECT_EQ(received.shape.pitch, sent.shape.pitch);
}

TEST(PlaySoundMessage, AcceptsTheLimitsAndEqualDistances)
{
  const auto accepted = [](const SoundShape& shape) {
    auto sound = someSound();
    sound.shape = shape;
    EXPECT_NO_THROW(static_cast<void>(replication::readPlaySound(replication::buildPlaySound(sound))));
  };

  accepted({ .minDistance = AudioSource::shortestDistance, .maxDistance = AudioSource::longestDistance,
             .pitch = AudioSource::minPitch });
  accepted({ .minDistance = 7.0f, .maxDistance = 7.0f, .pitch = AudioSource::maxPitch });
}

TEST(PlaySoundMessage, CarriesTheAmbienceGroup)
{
  auto sent = someSound();
  sent.group = AudioGroup::ambience;

  EXPECT_EQ(replication::readPlaySound(replication::buildPlaySound(sent)).group, AudioGroup::ambience);
}

TEST(PlaySoundMessage, RefusesEveryTruncationAndATrailingByte)
{
  const auto whole = replication::buildPlaySound(someSound());
  EXPECT_NO_THROW(static_cast<void>(replication::readPlaySound(withPayload(whole.bytes()))));

  for (std::size_t length = 0; length < whole.size(); ++length)
  {
    EXPECT_THROW(static_cast<void>(replication::readPlaySound(withPayload(whole.bytes().first(length)))),
                 net::MessageError) << length;
  }

  std::vector<uint8_t> longer(whole.bytes().begin(), whole.bytes().end());
  longer.push_back(0);
  EXPECT_THROW(static_cast<void>(replication::readPlaySound(withPayload(longer))), net::MessageError);
}

TEST(PlaySoundMessage, RefusesBadValues)
{
  const auto refused = [](const auto& spoil) {
    auto sound = someSound();
    spoil(sound);
    EXPECT_THROW(static_cast<void>(replication::readPlaySound(replication::buildPlaySound(sound))), net::MessageError);
  };

  refused([](OneShotSound& s) { s.clip = {}; });
  refused([](OneShotSound& s) { s.position.x = notANumber; });
  refused([](OneShotSound& s) { s.position.y = unbounded; });
  refused([](OneShotSound& s) { s.position.z = -unbounded; });
  refused([](OneShotSound& s) { s.volume = notANumber; });
  refused([](OneShotSound& s) { s.volume = unbounded; });
  refused([](OneShotSound& s) { s.volume = -0.5f; });
  refused([](OneShotSound& s) { s.volume = 1.5f; });
  refused([](OneShotSound& s) { s.group = static_cast<AudioGroup>(audioGroupCount); });
  refused([](OneShotSound& s) { s.shape.minDistance = notANumber; });
  refused([](OneShotSound& s) { s.shape.minDistance = 0.0f; });
  refused([](OneShotSound& s) { s.shape.minDistance = -1.0f; });
  refused([](OneShotSound& s) { s.shape.maxDistance = notANumber; });
  refused([](OneShotSound& s) { s.shape.maxDistance = unbounded; });
  refused([](OneShotSound& s) { s.shape.maxDistance = AudioSource::longestDistance * 2.0f; });
  refused([](OneShotSound& s) { s.shape.maxDistance = s.shape.minDistance - 1.0f; });
  refused([](OneShotSound& s) { s.shape.pitch = notANumber; });
  refused([](OneShotSound& s) { s.shape.pitch = 0.0f; });
  refused([](OneShotSound& s) { s.shape.pitch = AudioSource::maxPitch * 2.0f; });
}

TEST_F(PlaySoundBindingTest, QueuesInOrderWithoutMakingAnObject)
{
  const auto before = scene.objectManager->getAllObjects().size();

  EXPECT_TRUE(play(clipText, 1.0f, 0.5f, 0));
  EXPECT_TRUE(play(clipText, 2.0f, 7.0f, 2));
  EXPECT_TRUE(play(clipText, 3.0f, -1.0f));

  const auto sounds = BindingContext::takeSounds();
  ASSERT_EQ(sounds.size(), 3u);
  EXPECT_EQ(sounds[0].clip, clip);
  EXPECT_EQ(sounds[0].position, glm::vec3(1.0f, 0.0f, 0.0f));
  EXPECT_EQ(sounds[0].volume, 0.5f);
  EXPECT_EQ(sounds[0].group, AudioGroup::music);
  EXPECT_EQ(sounds[1].position.x, 2.0f);
  EXPECT_EQ(sounds[1].volume, 1.0f);
  EXPECT_EQ(sounds[1].group, AudioGroup::voice);
  EXPECT_EQ(sounds[2].volume, 0.0f);

  EXPECT_TRUE(BindingContext::takeSounds().empty());
  EXPECT_EQ(scene.objectManager->getAllObjects().size(), before);
  EXPECT_TRUE(BindingContext::takeSpawned().empty());
}

TEST_F(PlaySoundBindingTest, RefusesBadClipsValuesAndGroups)
{
  const auto model = newUuid();
  registry.registerAsset({ .uuid = model, .type = AssetType::Model, .path = "a.obj" });

  EXPECT_FALSE(play(uuids::to_string(newUuid())));
  EXPECT_FALSE(play(uuids::to_string(model)));
  EXPECT_FALSE(play("not-a-uuid"));
  EXPECT_FALSE(bindings.playSound(nullptr, 0, 0, 0, 1, 1));
  EXPECT_FALSE(play(clipText, notANumber));
  EXPECT_FALSE(bindings.playSound(clipText.c_str(), 0, unbounded, 0, 1, 1));
  EXPECT_FALSE(bindings.playSound(clipText.c_str(), 0, 0, notANumber, 1, 1));
  EXPECT_FALSE(play(clipText, 0.0f, notANumber));
  EXPECT_FALSE(play(clipText, 0.0f, 1.0f, static_cast<uint8_t>(audioGroupCount)));
  EXPECT_TRUE(BindingContext::takeSounds().empty());

  EXPECT_TRUE(play(clipText));
  EXPECT_EQ(BindingContext::takeSounds().size(), 1u);
}

TEST_F(PlaySoundBindingTest, QueuesTheDefaultShapeUnlessGivenOne)
{
  EXPECT_TRUE(play(clipText));
  EXPECT_TRUE(bindings.playSoundFor(1, clipText.c_str(), 0, 0, 0, 1, 1));
  EXPECT_TRUE(bindings.playSoundShaped(clipText.c_str(), 0, 0, 0, 1, 1, { 12.0f, 34.0f, 1.5f }));
  EXPECT_TRUE(bindings.playSoundShapedFor(2, clipText.c_str(), 0, 0, 0, 1, 1, { 2.0f, 8.0f, 0.5f }));

  const auto sounds = BindingContext::takeSounds();
  ASSERT_EQ(sounds.size(), 4u);
  for (const std::size_t i : { 0u, 1u })
  {
    EXPECT_EQ(sounds[i].shape.minDistance, AudioSource::defaultMinDistance);
    EXPECT_EQ(sounds[i].shape.maxDistance, AudioSource::defaultMaxDistance);
    EXPECT_EQ(sounds[i].shape.pitch, 1.0f);
  }

  EXPECT_EQ(sounds[2].shape.minDistance, 12.0f);
  EXPECT_EQ(sounds[2].shape.maxDistance, 34.0f);
  EXPECT_EQ(sounds[2].shape.pitch, 1.5f);
  EXPECT_FALSE(sounds[2].playerSlot.has_value());
  EXPECT_EQ(sounds[3].shape.minDistance, 2.0f);
  EXPECT_EQ(sounds[3].shape.maxDistance, 8.0f);
  EXPECT_EQ(sounds[3].shape.pitch, 0.5f);
  EXPECT_EQ(sounds[3].playerSlot, 2);
}

TEST_F(PlaySoundBindingTest, ClampsAShapeToTheAudioSourceLimits)
{
  EXPECT_TRUE(bindings.playSoundShaped(clipText.c_str(), 0, 0, 0, 1, 1, { -3.0f, -4.0f, 0.0f }));
  EXPECT_TRUE(bindings.playSoundShaped(clipText.c_str(), 0, 0, 0, 1, 1, { 40.0f, 10.0f, 100.0f }));
  EXPECT_TRUE(bindings.playSoundShaped(clipText.c_str(), 0, 0, 0, 1, 1, { 1.0e9f, 1.0e9f, -2.0f }));

  const auto sounds = BindingContext::takeSounds();
  ASSERT_EQ(sounds.size(), 3u);
  EXPECT_EQ(sounds[0].shape.minDistance, AudioSource::shortestDistance);
  EXPECT_EQ(sounds[0].shape.maxDistance, AudioSource::shortestDistance);
  EXPECT_EQ(sounds[0].shape.pitch, AudioSource::minPitch);
  EXPECT_EQ(sounds[1].shape.minDistance, 40.0f);
  EXPECT_EQ(sounds[1].shape.maxDistance, 40.0f);
  EXPECT_EQ(sounds[1].shape.pitch, AudioSource::maxPitch);
  EXPECT_EQ(sounds[2].shape.minDistance, AudioSource::longestDistance);
  EXPECT_EQ(sounds[2].shape.maxDistance, AudioSource::longestDistance);
  EXPECT_EQ(sounds[2].shape.pitch, AudioSource::minPitch);

  for (const auto& sound : sounds)
  {
    EXPECT_NO_THROW(static_cast<void>(replication::readPlaySound(replication::buildPlaySound(sound))));
  }
}

TEST_F(PlaySoundBindingTest, RefusesANonFiniteShape)
{
  const auto shaped = [this](const SoundShape& shape) {
    return bindings.playSoundShaped(clipText.c_str(), 0, 0, 0, 1, 1, shape);
  };

  EXPECT_FALSE(shaped({ notANumber, 10.0f, 1.0f }));
  EXPECT_FALSE(shaped({ 1.0f, unbounded, 1.0f }));
  EXPECT_FALSE(shaped({ 1.0f, 10.0f, notANumber }));
  EXPECT_FALSE(bindings.playSoundShapedFor(0, clipText.c_str(), 0, 0, 0, 1, 1, { 1.0f, 10.0f, -unbounded }));
  EXPECT_TRUE(BindingContext::takeSounds().empty());

  EXPECT_TRUE(shaped({ 1.0f, 10.0f, 1.0f }));
  EXPECT_EQ(BindingContext::takeSounds().size(), 1u);
}

TEST_F(PlaySoundBindingTest, IsRefusedWhileTheSceneIsStopped)
{
  scene.objectManager->stop();
  EXPECT_FALSE(play(clipText));
  EXPECT_TRUE(BindingContext::takeSounds().empty());

  scene.objectManager->start();
  EXPECT_TRUE(play(clipText));
}

TEST_F(PlaySoundBindingTest, CapsATickAndWarnsOncePerSceneRun)
{
  const auto fill = [this] {
    for (std::size_t i = 0; i < BindingContext::maxSoundsPerTick; ++i)
    {
      EXPECT_TRUE(play(clipText));
    }
  };

  fill();
  EXPECT_EQ(capWarnings(), 0u);
  EXPECT_FALSE(play(clipText));
  EXPECT_FALSE(play(clipText));
  EXPECT_EQ(capWarnings(), 1u);

  // The next tick has room again, without the earlier sounds being lost, and does not warn again.
  BindingContext::beginSoundTick();
  fill();
  EXPECT_FALSE(play(clipText));
  EXPECT_EQ(capWarnings(), 1u);
  EXPECT_EQ(BindingContext::takeSounds().size(), 2 * BindingContext::maxSoundsPerTick);

  BindingContext::discardSounds();
  fill();
  EXPECT_FALSE(play(clipText));
  EXPECT_EQ(capWarnings(), 2u);
}

TEST_F(PlaySoundBindingTest, AStoppedOrChangedSceneDropsTheQueuedSounds)
{
  EXPECT_TRUE(play(clipText));
  BindingContext::discardSounds();
  EXPECT_TRUE(BindingContext::takeSounds().empty());

  EXPECT_TRUE(play(clipText));
  EXPECT_EQ(BindingContext::takeSounds().size(), 1u);
}

TEST(PlaySoundReplication, SendsInOrderToTheJoinedConnectionsOnly)
{
  std::vector<std::pair<std::vector<int32_t>, OneShotSound>> sent;
  const auto send = [&sent](const std::vector<int32_t>& connections, const net::Message& message) {
    sent.emplace_back(connections, replication::readPlaySound(message));
  };
  const auto first = someSound();
  const auto second = someSound();

  const auto nobody = [](int32_t) { return std::optional<int32_t>(); };

  replicateSounds({ first, second }, {}, nobody, send);
  EXPECT_TRUE(sent.empty());

  replicateSounds({ first, second }, { 4, 7 }, nobody, send);
  ASSERT_EQ(sent.size(), 2u);
  EXPECT_EQ(sent[0].first, (std::vector<int32_t>{ 4, 7 }));
  EXPECT_EQ(sent[0].second.clip, first.clip);
  EXPECT_EQ(sent[1].second.clip, second.clip);
}

TEST(PlaySoundReplication, ASlotsSoundGoesOnlyToTheJoinedConnectionHoldingIt)
{
  PlayerSlotTable slots;
  ASSERT_EQ(slots.assign(4), 0);
  ASSERT_EQ(slots.assign(7), 1);
  ASSERT_EQ(slots.assign(9), 2);
  const auto holder = [&slots](const int32_t slot) { return slots.connectionOf(slot); };

  std::vector<std::pair<std::vector<int32_t>, uuids::uuid>> sent;
  const auto send = [&sent](const std::vector<int32_t>& connections, const net::Message& message) {
    sent.emplace_back(connections, replication::readPlaySound(message).clip);
  };

  auto forSecond = someSound();
  forSecond.playerSlot = 1;
  const auto forAll = someSound();
  auto forNotJoined = someSound();
  forNotJoined.playerSlot = 2;
  auto forUnheld = someSound();
  forUnheld.playerSlot = 3;

  replicateSounds({ forSecond, forNotJoined, forUnheld, forAll }, { 4, 7 }, holder, send);

  ASSERT_EQ(sent.size(), 2u);
  EXPECT_EQ(sent[0].first, (std::vector<int32_t>{ 7 }));
  EXPECT_EQ(sent[0].second, forSecond.clip);
  EXPECT_EQ(sent[1].first, (std::vector<int32_t>{ 4, 7 }));
  EXPECT_EQ(sent[1].second, forAll.clip);
}

TEST_F(PlaySoundBindingTest, QueuesASlotsSoundWithItsSlot)
{
  EXPECT_TRUE(bindings.playSoundFor(2, clipText.c_str(), 0, 0, 0, 1, 1));
  EXPECT_TRUE(play(clipText));

  const auto sounds = BindingContext::takeSounds();
  ASSERT_EQ(sounds.size(), 2u);
  EXPECT_EQ(sounds[0].playerSlot, 2);
  EXPECT_FALSE(sounds[1].playerSlot.has_value());
}

TEST_F(PlaySoundBindingTest, RefusesASlotNobodyCanHoldAndTheSameBadArguments)
{
  EXPECT_FALSE(bindings.playSoundFor(-1, clipText.c_str(), 0, 0, 0, 1, 1));
  EXPECT_FALSE(bindings.playSoundFor(maxPlayerSlot + 1, clipText.c_str(), 0, 0, 0, 1, 1));
  EXPECT_FALSE(bindings.playSoundFor(0, nullptr, 0, 0, 0, 1, 1));
  EXPECT_FALSE(bindings.playSoundFor(0, clipText.c_str(), notANumber, 0, 0, 1, 1));
  EXPECT_TRUE(BindingContext::takeSounds().empty());

  EXPECT_TRUE(bindings.playSoundFor(maxPlayerSlot, clipText.c_str(), 0, 0, 0, 1, 1));
  EXPECT_EQ(BindingContext::takeSounds().size(), 1u);
}
