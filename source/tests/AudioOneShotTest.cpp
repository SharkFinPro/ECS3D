#include "AudioTestHelpers.h"

#include "ComponentRegistry.h"
#include "NewUuid.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/AudioSource.h"

#include <AudioSystem.h>

#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

using namespace audioFixtures;
using namespace std::chrono_literals;

namespace {
  constexpr float silence = 1.0e-5f;
  constexpr float nearby = AudioSource::defaultMinDistance;

  class AudioOneShotTest : public AudioTest {
  protected:
    void SetUp() override
    {
      AudioTest::SetUp();
      m_clip = newUuid();
      m_clips[m_clip] = m_tone;
    }

    void TearDown() override
    {
      m_system.reset();
      AudioTest::TearDown();
    }

    // At the listener's side unless placed elsewhere.
    void play(const float volume = 1.0f, const glm::vec3& position = { nearby, 0.0f, 0.0f },
              const AudioGroup group = AudioGroup::effects)
    {
      m_system->play({ .clip = m_clip, .position = position, .volume = volume, .group = group });
    }

    void playShaped(const glm::vec3& position, const SoundShape& shape)
    {
      m_system->play({ .clip = m_clip, .position = position, .shape = shape });
    }

    // Loops that are not spatial, so their score is their volume.
    void addLoops(const std::size_t count, const float volume)
    {
      for (std::size_t i = 0; i < count; ++i)
      {
        const auto object = fixtures::addObject(m_scene, "Sound");
        const auto source = std::dynamic_pointer_cast<AudioSource>(m_scene.componentRegistry->create("AudioSource"));
        source->setClip(m_clip);
        source->setVolume(volume);
        source->setSpatial(false);
        source->setLoop(true);
        object->addComponent(source);
      }
    }

    void frame(const SceneStatus status = SceneStatus::running, const std::chrono::milliseconds step = 0ms)
    {
      m_now += step;
      m_system->update(status, m_sceneId, *m_scene.objectManager, AudioListenerPose{},
                       [this](const uuids::uuid& uuid) {
                         const auto found = m_clips.find(uuid);
                         return found == m_clips.end() ? std::nullopt : std::optional(found->second);
                       }, m_now);
    }

    Level heard(const SceneStatus status = SceneStatus::running)
    {
      frame(status);
      return measure(m_engine);
    }

    std::size_t voices()
    {
      m_engine.collectFinished();
      return m_engine.voiceCount();
    }

    fixtures::Scene m_scene = fixtures::makeScene();
    std::unordered_map<uuids::uuid, AudioClipHandle> m_clips;
    std::optional<AudioSystem> m_system{ std::in_place, m_engine };
    std::chrono::steady_clock::time_point m_now{};
    AudioSceneId m_sceneId;
    uuids::uuid m_clip;
  };
}

TEST_F(AudioOneShotTest, PlaysOnceAtItsPositionWithTheDefaultDistances)
{
  play();
  const Level beside = heard();
  EXPECT_GT(beside.right, silence);
  EXPECT_GT(beside.right, beside.left * 2.0f);
  render(m_engine, 2 * sampleRate);
  frame();
  EXPECT_EQ(voices(), 0u);
  EXPECT_LT(heard().right, silence);

  play(1.0f, { (AudioSource::defaultMinDistance + AudioSource::defaultMaxDistance) / 2.0f, 0.0f, 0.0f });
  const Level halfway = heard();
  EXPECT_NEAR(halfway.right, beside.right * 0.5f, beside.right * 0.05f);

  frame(SceneStatus::stopped);
  play(1.0f, { AudioSource::defaultMaxDistance * 1.1f, 0.0f, 0.0f });
  EXPECT_LT(heard().right, silence);
  EXPECT_EQ(voices(), 1u);
}

TEST_F(AudioOneShotTest, ItsOwnDistancesReachTheVoice)
{
  play();
  const float beside = heard().right;
  ASSERT_GT(beside, silence);
  const glm::vec3 halfway{ AudioSource::defaultMinDistance * 3.0f, 0.0f, 0.0f };

  frame(SceneStatus::stopped);
  playShaped(halfway, { .minDistance = halfway.x, .maxDistance = halfway.x * 2.0f });
  EXPECT_NEAR(heard().right, beside, beside * 0.02f);

  frame(SceneStatus::stopped);
  playShaped(halfway, { .minDistance = nearby, .maxDistance = halfway.x * 2.0f - nearby });
  EXPECT_NEAR(heard().right, beside * 0.5f, beside * 0.05f);

  frame(SceneStatus::stopped);
  playShaped(halfway, { .minDistance = nearby, .maxDistance = halfway.x });
  EXPECT_LT(heard().right, silence);
}

TEST_F(AudioOneShotTest, ItsPitchReachesTheVoice)
{
  // Half a tone's length of frames ends it only when it plays at least twice as fast.
  const auto playingAfterHalf = [this](const float pitch) {
    frame(SceneStatus::stopped);
    playShaped({ nearby, 0.0f, 0.0f }, { .pitch = pitch });
    frame();
    render(m_engine, sampleRate * 3 / 4);
    frame();
    return voices();
  };

  EXPECT_EQ(playingAfterHalf(1.0f), 1u);
  EXPECT_EQ(playingAfterHalf(2.0f), 0u);
}

TEST_F(AudioOneShotTest, VolumeAndGroupVolumeApply)
{
  play();
  const float full = heard().right;
  ASSERT_GT(full, silence);

  frame(SceneStatus::stopped);
  play(0.5f);
  EXPECT_NEAR(heard().right, full * 0.5f, full * 0.02f);

  m_system->setGroupVolume(AudioGroup::effects, 0.5f);
  EXPECT_NEAR(heard().right, full * 0.25f, full * 0.02f);

  frame(SceneStatus::stopped);
  play(1.0f, { nearby, 0.0f, 0.0f }, AudioGroup::voice);
  EXPECT_NEAR(heard().right, full, full * 0.02f);
}

TEST_F(AudioOneShotTest, PausingHoldsItAndOneThatArrivesPausedStartsOnResume)
{
  play();
  frame();
  frame(SceneStatus::paused);
  play();
  render(m_engine, 2 * sampleRate);
  EXPECT_LT(heard(SceneStatus::paused).right, silence);
  EXPECT_EQ(voices(), 1u);

  EXPECT_GT(heard().right, silence);
  EXPECT_EQ(voices(), 2u);
}

TEST_F(AudioOneShotTest, AStoppedOrChangedSceneDropsIt)
{
  play();
  frame();
  ASSERT_EQ(voices(), 1u);
  frame(SceneStatus::stopped);
  EXPECT_EQ(voices(), 0u);

  play();
  frame();
  ASSERT_EQ(voices(), 1u);
  m_sceneId.scene = newUuid();
  frame();
  EXPECT_EQ(voices(), 0u);

  play();
  frame(SceneStatus::stopped);
  frame();
  EXPECT_EQ(voices(), 0u);
}

TEST_F(AudioOneShotTest, OneQueuedBeforeAFrameOfAnotherSceneSurvivesAndTheSeenOnesGo)
{
  const auto late = newUuid();
  m_clips[late] = {};
  play();
  m_system->play({ .clip = late, .position = { nearby, 0.0f, 0.0f } });
  frame();
  ASSERT_EQ(voices(), 1u);

  m_sceneId.scene = newUuid();
  play();
  m_clips[late] = m_tone;
  frame();
  EXPECT_EQ(voices(), 1u);
  frame();
  EXPECT_EQ(voices(), 1u);
}

TEST_F(AudioOneShotTest, DiscardingDropsOnlyWhatWasQueuedBefore)
{
  play();
  frame();
  play();
  m_system->discardOneShots();
  EXPECT_EQ(voices(), 0u);
  play();
  frame();
  EXPECT_EQ(voices(), 1u);

  // Discarding the waiting ones leaves the playing one alone.
  play();
  m_system->discardWaitingOneShots();
  frame();
  EXPECT_EQ(voices(), 1u);
}

TEST_F(AudioOneShotTest, AOneShotsClipIsAskedForBeforeASourcesClip)
{
  const auto jingle = newUuid();
  addLoops(1, 1.0f);
  m_system->play({ .clip = jingle });

  std::vector<uuids::uuid> asked;
  m_system->update(SceneStatus::running, m_sceneId, *m_scene.objectManager, AudioListenerPose{},
                   [&asked](const uuids::uuid& uuid) {
                     asked.push_back(uuid);
                     return std::optional(AudioClipHandle{});
                   }, m_now);

  EXPECT_EQ(asked, (std::vector<uuids::uuid>{ jingle, m_clip }));
}

TEST_F(AudioOneShotTest, OneArrivingWithTheFirstFrameOfARunningSceneIsKept)
{
  frame();
  frame(SceneStatus::stopped);
  m_sceneId.scene = newUuid();
  play();
  frame();
  EXPECT_EQ(voices(), 1u);
}

TEST_F(AudioOneShotTest, AClipThatArrivesInTimePlaysAndALateOneDoesNot)
{
  m_clips[m_clip] = {};
  play();
  frame(SceneStatus::running, 10s);
  frame(SceneStatus::running, AudioSystem::maxOneShotWait);
  EXPECT_EQ(voices(), 0u);
  m_clips[m_clip] = m_tone;
  frame();
  EXPECT_EQ(voices(), 1u);

  frame(SceneStatus::stopped);
  m_clips[m_clip] = {};
  play();
  frame();
  frame(SceneStatus::running, AudioSystem::maxOneShotWait + 1ms);
  m_clips[m_clip] = m_tone;
  frame();
  EXPECT_EQ(voices(), 0u);
}

TEST_F(AudioOneShotTest, TimeSpentPausedDoesNotCountAgainstTheWait)
{
  m_clips[m_clip] = {};
  play();
  frame();
  frame(SceneStatus::paused, 10s);
  m_clips[m_clip] = m_tone;
  frame();
  EXPECT_EQ(voices(), 1u);
}

TEST_F(AudioOneShotTest, ARemovedAssetDropsIt)
{
  m_clips[m_clip] = {};
  play();
  frame();
  m_clips.erase(m_clip);
  frame();
  m_clips[m_clip] = m_tone;
  frame();
  EXPECT_EQ(voices(), 0u);

  play();
  frame();
  ASSERT_EQ(voices(), 1u);
  m_clips.erase(m_clip);
  frame();
  EXPECT_EQ(voices(), 0u);
}

TEST_F(AudioOneShotTest, TheNumberWaitingIsBoundedAndTheOldestGoes)
{
  const auto oldest = newUuid();
  m_clips[oldest] = m_tone;
  m_system->play({ .clip = oldest, .position = { nearby, 0.0f, 0.0f } });
  m_clips[m_clip] = {};
  for (std::size_t i = 1; i < AudioSystem::maxWaitingOneShots; ++i)
  {
    play();
  }

  frame();
  ASSERT_EQ(voices(), 1u);

  // The one with a voice does not count as waiting.
  frame(SceneStatus::stopped);
  m_system->play({ .clip = oldest, .position = { nearby, 0.0f, 0.0f } });
  for (std::size_t i = 0; i < AudioSystem::maxWaitingOneShots; ++i)
  {
    play();
  }

  frame();
  EXPECT_EQ(voices(), 0u);
}

TEST_F(AudioOneShotTest, SharesTheVoiceLimitWithSourcesByAudibility)
{
  addLoops(AudioSystem::maxVoices, 0.5f);
  frame();
  ASSERT_EQ(voices(), AudioSystem::maxVoices);

  // Louder than a loop even with its playing bonus: it takes a place.
  play(1.0f);
  frame();
  EXPECT_EQ(voices(), AudioSystem::maxVoices);
  m_scene = fixtures::makeScene();
  frame();
  EXPECT_EQ(voices(), 1u);
  addLoops(AudioSystem::maxVoices, 0.5f);

  // Quieter than every loop: dropped, and not revived when there is room.
  frame(SceneStatus::stopped);
  play(0.25f);
  frame();
  EXPECT_EQ(voices(), AudioSystem::maxVoices);
  m_scene = fixtures::makeScene();
  frame();
  EXPECT_EQ(voices(), 0u);

  // The control: with room it does play.
  play(0.25f);
  frame();
  EXPECT_EQ(voices(), 1u);
}
