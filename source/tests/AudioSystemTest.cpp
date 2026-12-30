#include "AudioTestHelpers.h"

#include "ComponentRegistry.h"
#include "NewUuid.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/AudioSource.h"
#include "objects/components/Transform.h"

#include <AudioSystem.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace audioFixtures;

namespace {
  constexpr float silence = 1.0e-5f;

  struct Placed {
    std::shared_ptr<Object> object;
    std::shared_ptr<AudioSource> source;
  };

  class RefusingEngine final : public AudioEngine {
  public:
    using AudioEngine::AudioEngine;

    VoiceId play(const AudioClipHandle& clip, const VoiceParams& params) override
    {
      ++plays;
      return refuses ? VoiceId{} : AudioEngine::play(clip, params);
    }

    bool refuses = true;
    int plays = 0;
  };

  class AudioSystemTest : public AudioTest {
  protected:
    void SetUp() override
    {
      AudioTest::SetUp();
      m_head = addClip("head.wav", true, true, 0.25f);
      m_left = addClip("left.wav", true, false, 1.0f);
      m_right = addClip("right.wav", false, true, 1.0f);
    }

    // One second of stereo: a tone on the chosen channels for toneSeconds, then silence.
    uuids::uuid addClip(const std::string& name, const bool left, const bool right, const float toneSeconds)
    {
      std::string data;
      for (std::uint32_t frame = 0; frame < sampleRate; ++frame)
      {
        const double phase = 2.0 * 3.14159265358979 * 440.0 * frame / sampleRate;
        const bool toned = static_cast<float>(frame) < toneSeconds * sampleRate;
        const auto sample = static_cast<std::uint16_t>(
          static_cast<std::int16_t>(toned ? std::lround(8192.0 * std::sin(phase)) : 0));
        append(data, left ? sample : 0, 2);
        append(data, right ? sample : 0, 2);
      }

      writeWav(m_directory / name, 1, 2, sampleRate, data);
      return addClip(m_engine.loadClip(m_directory / name));
    }

    uuids::uuid addClip(const AudioClipHandle& clip)
    {
      const auto uuid = newUuid();
      m_clips[uuid] = clip;
      return uuid;
    }

    Placed add(const uuids::uuid& clip, const float volume = 1.0f, const std::shared_ptr<Object>& parent = nullptr)
    {
      const auto object = parent ? fixtures::addChildObject(m_scene, "Sound", parent)
                                 : fixtures::addObject(m_scene, "Sound");
      auto source = std::dynamic_pointer_cast<AudioSource>(m_scene.componentRegistry->create("AudioSource"));
      source->setClip(clip);
      source->setVolume(volume);
      source->setSpatial(false);
      source->setMinDistance(1.0f);
      source->setMaxDistance(20.0f);
      object->addComponent(source);
      return { object, source };
    }

    Placed addLoop(const uuids::uuid& clip, const float volume = 1.0f)
    {
      const Placed placed = add(clip, volume);
      placed.source->setLoop(true);
      return placed;
    }

    // As many loops as may play at once.
    std::vector<Placed> fill(const float volume)
    {
      std::vector<Placed> sounds;
      for (std::size_t i = 0; i < AudioSystem::maxVoices; ++i)
      {
        sounds.push_back(addLoop(m_left, volume));
      }

      return sounds;
    }

    void frame(const SceneStatus status = SceneStatus::running)
    {
      m_system->update(status, m_sceneId, *m_scene.objectManager, m_listener, [this](const uuids::uuid& uuid) {
        const auto found = m_clips.find(uuid);
        return found == m_clips.end() ? std::nullopt : std::optional(found->second);
      });
    }

    // Updates, then the level of the next tenth of a second or so.
    Level heard(const SceneStatus status = SceneStatus::running)
    {
      frame(status);
      return measure(m_engine);
    }

    bool audible(const SceneStatus status = SceneStatus::running)
    {
      return heard(status).left > silence;
    }

    // Half a second each, which is past the tone in head.wav; three are past every clip.
    void advance(const int halfSeconds = 1)
    {
      render(m_engine, static_cast<std::size_t>(halfSeconds) * sampleRate / 2);
    }

    fixtures::Scene m_scene = fixtures::makeScene();
    std::unordered_map<uuids::uuid, AudioClipHandle> m_clips;
    std::optional<AudioSystem> m_system{ std::in_place, m_engine };
    std::optional<AudioListenerPose> m_listener = AudioListenerPose{};
    AudioSceneId m_sceneId;
    uuids::uuid m_head;
    uuids::uuid m_left;
    uuids::uuid m_right;
  };
}

TEST_F(AudioSystemTest, PausingHoldsVoicesInPlaceAndStartsNothingNew)
{
  add(m_head);
  frame(SceneStatus::paused);
  EXPECT_EQ(m_engine.voiceCount(), 0u);
  frame();
  add(m_head);

  EXPECT_FALSE(audible(SceneStatus::paused));
  advance();
  EXPECT_EQ(m_engine.voiceCount(), 1u);

  EXPECT_TRUE(audible());
  EXPECT_EQ(m_engine.voiceCount(), 2u);
}

TEST_F(AudioSystemTest, AStoppedSceneHasNoVoicesAndADifferentSceneStartsOver)
{
  add(m_head);
  EXPECT_FALSE(audible(SceneStatus::stopped));
  EXPECT_EQ(m_engine.voiceCount(), 0u);
  EXPECT_TRUE(audible());
  advance();
  EXPECT_FALSE(audible(SceneStatus::stopped));
  EXPECT_EQ(m_engine.voiceCount(), 0u);
  EXPECT_TRUE(audible());

  advance();
  EXPECT_FALSE(audible());
  m_sceneId.scene = m_head;
  EXPECT_TRUE(audible());
  advance();
  m_sceneId.projectLoad = m_head;
  EXPECT_TRUE(audible());
  EXPECT_EQ(m_engine.voiceCount(), 1u);
}

TEST_F(AudioSystemTest, TheAmbienceVolumeChangesOnlyAmbienceSounds)
{
  const Placed sound = addLoop(m_left);
  const float full = heard().left;
  ASSERT_GT(full, 0.05f);

  m_system->setGroupVolume(AudioGroup::ambience, 0.0f);
  for (const auto group : { AudioGroup::music, AudioGroup::effects, AudioGroup::voice })
  {
    sound.source->setGroup(group);
    EXPECT_NEAR(heard().left, full, full * 0.02f) << audioGroupName(group);
  }

  sound.source->setGroup(AudioGroup::ambience);
  EXPECT_FALSE(audible());

  m_system->setGroupVolume(AudioGroup::ambience, 0.5f);
  EXPECT_NEAR(heard().left, full * 0.5f, full * 0.02f);
}

TEST_F(AudioSystemTest, VolumeGroupVolumePitchAndLoopApplyWhilePlaying)
{
  const Placed sound = addLoop(m_left);
  sound.source->setGroup(AudioGroup::music);
  const float full = heard().left;
  ASSERT_GT(full, 0.05f);

  sound.source->setVolume(0.5f);
  EXPECT_NEAR(heard().left, full * 0.5f, full * 0.02f);

  m_system->setGroupVolume(AudioGroup::music, 0.5f);
  m_system->setGroupVolume(AudioGroup::effects, 0.0f);
  m_system->setGroupVolume(AudioGroup::music, std::numeric_limits<float>::quiet_NaN());
  EXPECT_NEAR(heard().left, full * 0.25f, full * 0.02f);

  m_system->setGroupVolume(AudioGroup::music, 7.0f);
  EXPECT_NEAR(heard().left, full * 0.5f, full * 0.02f);

  m_system->setGroupVolume(AudioGroup::music, -1.0f);
  EXPECT_FALSE(audible());

  m_system->setGroupVolume(AudioGroup::music, 1.0f);
  sound.source->setLoop(false);
  sound.source->setPitch(4.0f);
  frame();
  advance();
  EXPECT_FALSE(audible());
  sound.source->setPitch(1.0f);
  sound.source->restart();
  frame();
  sound.source->setLoop(true);
  frame();
  advance(3);
  EXPECT_TRUE(audible());
}

TEST_F(AudioSystemTest, TheSoundFollowsAParentedObjectAndTheListener)
{
  const auto parent = fixtures::addObject(m_scene, "Parent", { 100.0f, 0.0f, 0.0f });
  const Placed sound = add(addClip(m_tone), 1.0f, parent);
  sound.source->setLoop(true);
  sound.source->setSpatial(true);
  fixtures::transformOf(sound.object)->setPosition({ 3.0f, 0.0f, 0.0f });
  EXPECT_FALSE(audible());
  sound.source->setMaxDistance(1000.0f);
  EXPECT_TRUE(audible());
  sound.source->setMaxDistance(20.0f);
  sound.source->setSpatial(false);
  EXPECT_TRUE(audible());
  sound.source->setSpatial(true);

  fixtures::transformOf(parent)->setPosition({ 0.0f, 0.0f, 0.0f });
  const float near = heard().right;
  sound.source->setMinDistance(10.0f);
  EXPECT_GT(heard().right, near);
  sound.source->setMinDistance(1.0f);
  const Level right = heard();
  EXPECT_GT(right.right, right.left * 2.0f);

  fixtures::transformOf(parent)->setRotation({ 0.0f, 180.0f, 0.0f });
  const Level left = heard();
  EXPECT_GT(left.left, left.right * 2.0f);

  m_listener->position = { 200.0f, 0.0f, 0.0f };
  EXPECT_FALSE(audible());

  m_listener.reset();
  EXPECT_FALSE(audible());
}

TEST_F(AudioSystemTest, AClipChangeOrRestartPlaysOnceAndTheFirstSequenceIsTheBaseline)
{
  const Placed sound = add(m_head);
  sound.source->setRestartSequence(5);
  EXPECT_TRUE(audible());
  advance();
  EXPECT_FALSE(audible());

  sound.source->restart();
  EXPECT_TRUE(audible());
  advance();
  EXPECT_FALSE(audible());

  sound.source->setClip(addClip(m_clips.at(m_head)));
  EXPECT_TRUE(audible());
  advance();
  EXPECT_FALSE(audible());

  sound.source->setPlaying(false);
  frame();
  EXPECT_EQ(m_engine.voiceCount(), 0u);
  sound.source->setPlaying(true);
  EXPECT_TRUE(audible());
}

TEST_F(AudioSystemTest, AFinishedSoundStaysFinishedUntilRestartedOrForgotten)
{
  const Placed sound = add(m_head);
  frame();
  advance(3);
  frame(SceneStatus::paused);
  sound.source->setLoop(true);
  EXPECT_FALSE(audible());
  EXPECT_EQ(m_engine.voiceCount(), 0u);

  sound.source->restart();
  EXPECT_TRUE(audible());

  sound.source->setLoop(false);
  frame();
  advance(3);
  EXPECT_FALSE(audible());
  sound.object->removeComponent(sound.source);
  frame();
  sound.object->addComponent(sound.source);
  EXPECT_TRUE(audible());
}

TEST_F(AudioSystemTest, AClipThatArrivesLateStartsUnlessTheSourceStopped)
{
  const auto late = addClip(AudioClipHandle{});
  const Placed restarted = add(late);
  const Placed stopped = add(late);
  frame();
  EXPECT_EQ(m_engine.voiceCount(), 0u);

  restarted.source->restart();
  stopped.source->setPlaying(false);
  frame();
  m_clips[late] = m_clips.at(m_head);
  EXPECT_TRUE(audible());
  EXPECT_EQ(m_engine.voiceCount(), 1u);

  advance(3);
  EXPECT_FALSE(audible());
  EXPECT_EQ(m_engine.voiceCount(), 0u);
}

TEST_F(AudioSystemTest, ASourceNeedsAClipAndATransformAndLosingEitherOrTheSystemStopsIt)
{
  add(uuids::uuid{});
  const Placed component = addLoop(m_left);
  const Placed object = addLoop(m_left);
  const Placed bare = addLoop(m_left);
  bare.object->removeComponent(fixtures::transformOf(bare.object));
  frame();
  ASSERT_EQ(m_engine.voiceCount(), 2u);

  bare.object->addComponent(m_scene.componentRegistry->create("Transform"));
  frame();
  EXPECT_EQ(m_engine.voiceCount(), 3u);

  component.object->removeComponent(component.source);
  m_scene.objectManager->removeSubtree(object.object);
  frame();
  EXPECT_EQ(m_engine.voiceCount(), 1u);

  m_system.reset();
  EXPECT_EQ(m_engine.voiceCount(), 0u);
}

TEST_F(AudioSystemTest, TheLimitKeepsTheMostAudible)
{
  fill(0.01f);
  addLoop(m_right, 0.005f);
  const Placed distant = addLoop(m_right);
  distant.source->setSpatial(true);
  fixtures::transformOf(distant.object)->setPosition({ 0.0f, 0.0f, -19.9f });

  const Level before = heard();
  EXPECT_EQ(m_engine.voiceCount(), AudioSystem::maxVoices);
  EXPECT_GT(before.left, 0.05f);
  EXPECT_LT(before.right, silence);

  fixtures::transformOf(distant.object)->setPosition({ 0.0f, 0.0f, -1.0f });
  EXPECT_GT(heard().right, 0.05f);
  EXPECT_EQ(m_engine.voiceCount(), AudioSystem::maxVoices);
}

TEST_F(AudioSystemTest, APlayingVoiceWinsANearTieButASilentOneHoldsNoPlace)
{
  const std::vector<Placed> playing = fill(0.5f);
  frame();
  const Placed newcomer = addLoop(m_right, 0.52f);
  EXPECT_LT(heard().right, silence);
  newcomer.source->setVolume(0.6f);
  EXPECT_GT(heard().right, 0.05f);

  for (const Placed& sound : playing)
  {
    sound.source->setVolume(0.0f);
  }

  newcomer.source->setVolume(0.01f);
  newcomer.source->restart();
  EXPECT_GT(heard().right, 0.001f);
}

TEST_F(AudioSystemTest, TheUuidBreaksExactTies)
{
  std::vector<Placed> sounds = fill(0.01f);
  sounds.push_back(addLoop(m_left, 0.01f));
  const auto byUuid = [](const Placed& a, const Placed& b) { return a.object->getUUID() < b.object->getUUID(); };
  const auto [lowest, highest] = std::ranges::minmax_element(sounds, byUuid);

  highest->source->setClip(m_right);
  EXPECT_LT(heard().right, silence);

  highest->source->setClip(m_left);
  lowest->source->setClip(m_right);
  EXPECT_GT(heard().right, 0.001f);
}

TEST_F(AudioSystemTest, ADroppedLoopStartsOverAndADroppedOneShotIsOver)
{
  const std::vector<Placed> louder = fill(1.0f);
  add(m_right, 0.5f);
  addLoop(m_head, 0.5f);
  frame();
  advance();

  for (const Placed& sound : louder)
  {
    sound.source->setPlaying(false);
  }

  EXPECT_TRUE(audible());
  EXPECT_EQ(m_engine.voiceCount(), 1u);
}

TEST_F(AudioSystemTest, ARemovedClipStopsItsVoiceUntilItReturnsButOneStillLoadingDoesNot)
{
  addLoop(m_left);
  frame();
  const AudioClipHandle clip = m_clips.at(m_left);

  m_clips[m_left] = nullptr;
  EXPECT_TRUE(audible());
  m_clips[m_left] = m_clips.at(m_right);
  EXPECT_LT(heard().right, silence);

  m_clips.erase(m_left);
  EXPECT_FALSE(audible());
  EXPECT_EQ(m_engine.voiceCount(), 0u);
  m_clips[m_left] = clip;
  EXPECT_TRUE(audible());
}

TEST_F(AudioSystemTest, AFinishedOneShotStaysFinishedWhenItsClipGoesAndReturns)
{
  add(m_head);
  add(m_head);
  frame();
  const AudioClipHandle clip = m_clips.at(m_head);

  // Both end; one is noticed by a running frame and the other by the pause.
  advance(3);
  frame(SceneStatus::paused);
  m_clips.erase(m_head);
  frame(SceneStatus::paused);
  frame();
  m_clips[m_head] = clip;
  EXPECT_FALSE(audible());
  EXPECT_EQ(m_engine.voiceCount(), 0u);
}

TEST_F(AudioSystemTest, ARebuiltTreeWithTheSameUuidsRestartsNothing)
{
  add(m_head);
  frame();
  advance(3);
  frame();
  add(m_head);
  frame();
  advance();

  // Both are past the tone in head.wav, so it is heard again only if one restarts.
  m_scene.objectManager->restoreFromJSON(m_scene.objectManager->serialize().at("objects"));
  EXPECT_FALSE(audible());
  EXPECT_EQ(m_engine.voiceCount(), 1u);
}

TEST_F(AudioSystemTest, APlayingOneShotThatLosesItsPlaceIsOver)
{
  add(m_right, 0.5f);
  EXPECT_GT(heard().right, 0.01f);
  const std::vector<Placed> louder = fill(1.0f);
  frame();

  for (const Placed& sound : louder)
  {
    sound.source->setPlaying(false);
  }

  EXPECT_FALSE(audible());
  EXPECT_LT(heard().right, silence);
  EXPECT_EQ(m_engine.voiceCount(), 0u);
}

TEST_F(AudioSystemTest, ARefusedPlayIsNotRetriedUntilARestart)
{
  RefusingEngine engine{ AudioEngineConfig{ AudioOutput::none, sampleRate, 2 } };
  m_system.emplace(engine);
  const Placed sound = addLoop(m_left);
  frame();
  frame();
  EXPECT_EQ(engine.plays, 1);

  engine.refuses = false;
  frame();
  EXPECT_EQ(engine.voiceCount(), 0u);
  sound.source->restart();
  frame();
  EXPECT_EQ(engine.voiceCount(), 1u);
  m_system.reset();
}

TEST_F(AudioSystemTest, TheKeptSoundsFollowTheListenerAndTheLastUsablePositionStays)
{
  for (const Placed& sound : fill(1.0f))
  {
    sound.source->setSpatial(true);
  }

  const Placed distant = addLoop(m_right);
  distant.source->setSpatial(true);
  fixtures::transformOf(distant.object)->setPosition({ 100.0f, 0.0f, -1.0f });
  EXPECT_LT(heard().right, silence);

  m_listener->position = { 100.0f, 0.0f, 0.0f };
  EXPECT_GT(heard().right, 0.05f);

  // The far ones hold every place first, so the near one gets in only if it still ranks above them.
  const auto rejoin = [&](const std::optional<AudioListenerPose>& pose) {
    distant.source->setPlaying(false);
    frame();
    m_listener = pose;
    distant.source->setPlaying(true);
    EXPECT_GT(heard().right, 0.05f);
  };
  rejoin(std::nullopt);
  rejoin(AudioListenerPose{ .position = glm::vec3(std::numeric_limits<float>::quiet_NaN()) });
}

TEST_F(AudioSystemTest, SourcesAmongManySilentObjectsPlayAndAreAskedForInListOrder)
{
  const auto early = fixtures::addObject(m_scene, "Early");
  const auto fillObjects = [this] {
    for (int i = 0; i < 100; ++i)
    {
      fixtures::addObject(m_scene, "Silent");
    }
  };

  fillObjects();
  const Placed middle = addLoop(m_left);
  fillObjects();
  const Placed last = addLoop(m_right);
  fillObjects();

  // Given its source last, but first in the object list.
  auto source = std::dynamic_pointer_cast<AudioSource>(m_scene.componentRegistry->create("AudioSource"));
  source->setClip(m_head);
  source->setSpatial(false);
  early->addComponent(source);

  std::vector<uuids::uuid> asked;
  const auto update = [this, &asked] {
    asked.clear();
    m_system->update(SceneStatus::running, m_sceneId, *m_scene.objectManager, m_listener,
                     [this, &asked](const uuids::uuid& uuid) {
                       asked.push_back(uuid);
                       return std::optional(m_clips.at(uuid));
                     });
  };

  update();
  EXPECT_EQ(asked, (std::vector{ m_head, m_left, m_right }));
  EXPECT_EQ(m_engine.voiceCount(), 3u);

  m_scene.objectManager->removeObject(middle.object);
  m_scene.objectManager->deleteObjectsMarkedForDeletion();
  update();
  EXPECT_EQ(asked, (std::vector{ m_head, m_right }));
  EXPECT_EQ(m_engine.voiceCount(), 2u);

  last.object->removeComponent(last.source);
  update();
  EXPECT_EQ(asked, (std::vector{ m_head }));
  EXPECT_EQ(m_engine.voiceCount(), 1u);
}
