#include "AudioTestHelpers.h"

#include "ComponentRegistry.h"
#include "NewUuid.h"
#include "Replication.h"
#include "SoundPreload.h"
#include "TestScene.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/AudioSource.h"
#include "objects/components/PlayerController.h"
#include "objects/components/Transform.h"

#include <AudioPlayback.h>
#include <AudioVolumeApply.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <future>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>

using namespace audioFixtures;

namespace {
  constexpr float silence = 1.0e-5f;

  class AudioPlaybackTest : public AudioFileTest {
  protected:
    void SetUp() override
    {
      AudioFileTest::SetUp();
      writeTone(m_directory / "tone.wav", 1.0f);
      m_clip = newUuid();
      m_assets.registerAsset({ .uuid = m_clip, .type = AssetType::Audio, .path = "tone.wav" });

      const auto object = fixtures::addObject(m_scene, "Sound");
      auto source = std::dynamic_pointer_cast<AudioSource>(m_scene.componentRegistry->create("AudioSource"));
      source->setClip(m_clip);
      source->setSpatial(false);
      source->setLoop(true);
      object->addComponent(source);
      m_source = source;

      m_playback.setProjectRoot(m_directory);
      m_frame = { .status = SceneStatus::running, .scene = { newUuid(), newUuid() },
                  .objects = m_scene.objectManager.get() };
    }

    // Updates until the clip has arrived, then once more to start it.
    void play()
    {
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
      m_playback.update(m_frame);

      while (m_playback.isLoading() && std::chrono::steady_clock::now() < deadline)
      {
        std::this_thread::yield();
        m_playback.update(m_frame);
      }

      m_playback.update(m_frame);
    }

    float heard()
    {
      const Level level = measure(m_playback.engine());
      return std::max(level.left, level.right);
    }

    // Updates at one time until nothing is loading.
    void finishLoading(AudioPlayback& playback, const AudioFrame& frame,
                       const std::chrono::steady_clock::time_point now)
    {
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
      playback.update(frame, now);

      while (playback.isLoading() && std::chrono::steady_clock::now() < deadline)
      {
        std::this_thread::yield();
        playback.update(frame, now);
      }
    }

    // Whether the first playSound of a clip is heard when loading it takes longer than a one-shot waits.
    bool firstPlayIsHeard(const bool preload)
    {
      std::promise<void> gate;
      AudioPlayback playback{ m_assets, AudioEngineConfig{ AudioOutput::none, sampleRate, 2 },
        [opened = gate.get_future().share()](const std::filesystem::path& path) {
          opened.wait();
          return loadAudioClip(path);
        } };
      playback.setProjectRoot(m_directory);

      const auto empty = fixtures::makeScene();
      AudioFrame frame = m_frame;
      frame.objects = empty.objectManager.get();

      const std::chrono::steady_clock::time_point start{ std::chrono::hours(1) };
      const auto later = start + 2 * AudioSystem::maxOneShotWait;
      const auto latest = later + 2 * AudioSystem::maxOneShotWait;

      if (preload)
      {
        playback.receive(replication::buildPreloadSounds({ m_clip }));
      }

      playback.update(frame, start);
      playback.update(frame, later);

      if (preload)
      {
        gate.set_value();
        finishLoading(playback, frame, later);
      }

      playback.receive(replication::buildPlaySound({ .clip = m_clip }));
      playback.update(frame, later);
      playback.update(frame, latest);

      if (!preload)
      {
        gate.set_value();
      }

      finishLoading(playback, frame, latest);
      return playback.engine().voiceCount() == 1;
    }

    fixtures::Scene m_scene = fixtures::makeScene();
    AssetRegistry m_assets;
    AudioPlayback m_playback{ m_assets, AudioEngineConfig{ AudioOutput::none, sampleRate, 2 } };
    uuids::uuid m_clip;
    std::shared_ptr<AudioSource> m_source;
    AudioFrame m_frame;
  };
}

TEST_F(AudioPlaybackTest, ASoundOnDiskIsHeardOnceLoaded)
{
  EXPECT_LT(heard(), silence);
  play();
  EXPECT_GT(heard(), silence);
}

TEST_F(AudioPlaybackTest, APlaySoundMessageIsHeardAndOtherTypesAreIgnored)
{
  // The clip is loaded first, so that the sound does not depend on how long a load takes.
  play();
  m_source->setPlaying(false);
  m_playback.update(m_frame);
  ASSERT_LT(heard(), silence);

  const auto sound = replication::buildPlaySound({ .clip = m_clip });
  m_playback.receive(net::Message(net::MessageType::sceneStatus, sound.bytes()));
  m_playback.update(m_frame);
  EXPECT_LT(heard(), silence);

  m_playback.receive(sound);
  m_playback.update(m_frame);
  EXPECT_GT(heard(), silence);

  EXPECT_THROW(m_playback.receive(net::Message(net::MessageType::playSound, sound.bytes().first(4))),
               net::MessageError);
}

TEST_F(AudioPlaybackTest, AStoppedStatusDropsTheSoundsAheadOfItAndKeepsThoseBehind)
{
  play();
  m_source->setPlaying(false);
  m_playback.update(m_frame);
  const auto sound = replication::buildPlaySound({ .clip = m_clip });

  // Positive control: across another status both play.
  m_playback.receive(sound);
  m_playback.receive(replication::buildSceneStatus(SceneStatus::running));
  m_playback.receive(sound);
  m_playback.update(m_frame);
  EXPECT_EQ(m_playback.engine().voiceCount(), 2u);

  m_playback.receive(sound);
  m_playback.receive(replication::buildSceneStatus(SceneStatus::stopped));
  EXPECT_EQ(m_playback.engine().voiceCount(), 0u);
  m_playback.receive(replication::buildSceneStatus(SceneStatus::running));
  m_playback.receive(sound);
  m_playback.update(m_frame);
  EXPECT_EQ(m_playback.engine().voiceCount(), 1u);
}

TEST_F(AudioPlaybackTest, SoundsQueuedOverAMinimizeAreDroppedAndOthersAreNot)
{
  play();
  m_source->setPlaying(false);
  m_playback.update(m_frame);
  const auto sound = replication::buildPlaySound({ .clip = m_clip });
  auto now = std::chrono::steady_clock::now();
  m_playback.update(m_frame, now);

  // A long frame alone, as a snapshot load is.
  m_playback.receive(sound);
  now += std::chrono::seconds(10);
  m_playback.update(m_frame, now);
  EXPECT_EQ(m_playback.engine().voiceCount(), 1u);

  m_playback.windowStateChanged(true);
  m_playback.windowStateChanged(false);
  m_playback.receive(sound);
  now += std::chrono::seconds(10);
  m_playback.update(m_frame, now);
  // The one already playing is left alone.
  EXPECT_EQ(m_playback.engine().voiceCount(), 1u);

  m_playback.windowStateChanged(true);
  m_playback.receive(sound);
  m_playback.update(m_frame, now);
  m_playback.receive(sound);
  m_playback.windowStateChanged(false);
  m_playback.update(m_frame, now);
  EXPECT_EQ(m_playback.engine().voiceCount(), 1u);

  m_playback.receive(sound);
  m_playback.update(m_frame, now);
  EXPECT_EQ(m_playback.engine().voiceCount(), 2u);
}

TEST_F(AudioPlaybackTest, NoSceneOrAStoppedOneIsSilent)
{
  play();
  ASSERT_GT(heard(), silence);

  m_frame.objects = nullptr;
  m_playback.update(m_frame);
  EXPECT_LT(heard(), silence);

  m_frame.objects = m_scene.objectManager.get();
  play();
  ASSERT_GT(heard(), silence);

  m_frame.status = SceneStatus::stopped;
  m_playback.update(m_frame);
  EXPECT_LT(heard(), silence);
}

TEST_F(AudioPlaybackTest, AMinimizedWindowHoldsTheSoundUntilRestored)
{
  play();
  ASSERT_GT(heard(), silence);

  // No update: the frame loop can be held from here on.
  m_playback.windowStateChanged(true);
  EXPECT_LT(heard(), silence);

  m_playback.update(m_frame);
  EXPECT_LT(heard(), silence);

  m_playback.windowStateChanged(false);
  m_playback.update(m_frame);
  EXPECT_EQ(m_playback.engine().voiceCount(), 1u);
  EXPECT_GT(heard(), silence);
}

TEST_F(AudioPlaybackTest, ASoundStoppedWhileMinimizedIsSilentWhenRestored)
{
  play();
  m_playback.windowStateChanged(true);
  m_source->setPlaying(false);
  m_playback.windowStateChanged(false);
  m_playback.update(m_frame);
  EXPECT_EQ(m_playback.engine().voiceCount(), 0u);
  EXPECT_LT(heard(), silence);
}

TEST_F(AudioPlaybackTest, RestoringTheWindowDoesNotResumeAPausedScene)
{
  play();
  m_frame.status = SceneStatus::paused;
  m_playback.update(m_frame);
  m_playback.windowStateChanged(true);
  m_playback.windowStateChanged(false);
  m_playback.update(m_frame);
  EXPECT_LT(heard(), silence);
}

TEST_F(AudioPlaybackTest, AReplacedFileIsReadWhenTheSoundNextStarts)
{
  play();
  ASSERT_GT(heard(), silence);
  writeWav(m_directory / "tone.wav", 1, 1, sampleRate, std::string(sampleRate * 2, '\0'));
  ++m_frame.assetResetCount;
  m_playback.update(m_frame);
  EXPECT_GT(heard(), silence);

  m_frame.status = SceneStatus::stopped;
  m_playback.update(m_frame);
  m_frame.status = SceneStatus::running;
  play();
  EXPECT_EQ(m_playback.engine().voiceCount(), 1u);
  EXPECT_LT(heard(), silence);
}

TEST_F(AudioPlaybackTest, AnotherSceneReadsAFailedFileAgain)
{
  std::filesystem::remove(m_directory / "tone.wav");
  play();
  ASSERT_LT(heard(), silence);

  writeTone(m_directory / "tone.wav", 1.0f);
  play();
  ASSERT_LT(heard(), silence);

  m_frame.scene = { newUuid(), newUuid() };
  play();
  EXPECT_GT(heard(), silence);
}

TEST_F(AudioPlaybackTest, APlayersOwnListenerWinsOverTheFallback)
{
  const auto player = fixtures::addObject(m_scene, "Player");
  fixtures::transformOf(player)->setPosition({ -10.0f, 0.0f, 0.0f });
  player->addComponent(m_scene.componentRegistry->create("AudioListener"));
  auto controller = std::dynamic_pointer_cast<PlayerController>(
    m_scene.componentRegistry->create("PlayerController"));
  controller->setPlayerSlot(1);
  player->addComponent(controller);

  m_source->setSpatial(true);
  m_frame.fallbackListener = AudioListenerPose{ { 10, 0, 0 }, { 0, 0, -1 }, { 0, 1, 0 } };
  m_frame.playerSlot = 1;
  play();
  const Level own = measure(m_playback.engine());
  EXPECT_GT(own.right, own.left);

  m_frame.playerSlot = 2;
  m_playback.update(m_frame);
  const Level fallback = measure(m_playback.engine());
  EXPECT_GT(fallback.left, fallback.right);
}

TEST_F(AudioPlaybackTest, ASpatialSoundFollowsTheFallbackListener)
{
  m_source->setSpatial(true);
  m_frame.fallbackListener = AudioListenerPose{ { -10, 0, 0 }, { 0, 0, -1 }, { 0, 1, 0 } };
  play();
  const Level fromTheLeft = measure(m_playback.engine());
  EXPECT_GT(fromTheLeft.right, fromTheLeft.left);

  m_frame.fallbackListener->position.x = 10;
  m_playback.update(m_frame);
  const Level fromTheRight = measure(m_playback.engine());
  EXPECT_GT(fromTheRight.left, fromTheRight.right);
}

// An asset reset drops every clip, whichever file changed, so the playing sound's clip is loading again for a while.
TEST_F(AudioPlaybackTest, AnAssetResetDoesNotInterruptOrRestartAPlayingSound)
{
  m_source->setLoop(false);
  play();
  render(m_playback.engine(), sampleRate * 6 / 10);

  ++m_frame.assetResetCount;
  m_playback.update(m_frame);
  EXPECT_GT(heard(), silence);
  play();

  // Past the end of the one second tone, unless the reload started it again.
  render(m_playback.engine(), sampleRate / 2);
  EXPECT_LT(heard(), silence);
}

TEST_F(AudioPlaybackTest, ARemovedAssetStopsItsSoundAndAReturningOneStartsIt)
{
  play();
  ASSERT_GT(heard(), silence);

  m_assets.removeAsset(m_clip);
  m_playback.update(m_frame);
  EXPECT_LT(heard(), silence);

  m_assets.registerAsset({ .uuid = m_clip, .type = AssetType::Audio, .path = "tone.wav" });
  play();
  EXPECT_GT(heard(), silence);
}

TEST_F(AudioPlaybackTest, AMissingFileStaysSilent)
{
  std::filesystem::remove(m_directory / "tone.wav");
  play();
  EXPECT_FALSE(m_playback.isLoading());
  EXPECT_LT(heard(), silence);
}

TEST(AudioListenerFromView, IsWhereTheCameraIsAndFacesAsItDoes)
{
  const glm::vec3 position(3.0f, 2.0f, 1.0f);
  const AudioListenerPose pose =
    audioListenerFromView(glm::lookAtRH(position, position + glm::vec3(1, 0, 0), glm::vec3(0, 1, 0)));

  fixtures::expectNear("position", pose.position, position);
  fixtures::expectNear("forward", pose.forward, glm::vec3(1, 0, 0));
  fixtures::expectNear("up", pose.up, glm::vec3(0, 1, 0));
}

TEST_F(AudioPlaybackTest, EachGroupIsHeardAtTheMasterTimesItsOwnVolume)
{
  play();
  const float full = heard();
  ASSERT_GT(full, silence);

  const audioSettings::Volumes volumes{ .master = 0.5f, .music = 0.5f, .effects = 0.25f, .voice = 0.75f,
                                        .ambience = 0.125f };
  for (const auto& [group, own] : { std::pair{ AudioGroup::music, volumes.music },
                                    std::pair{ AudioGroup::effects, volumes.effects },
                                    std::pair{ AudioGroup::voice, volumes.voice },
                                    std::pair{ AudioGroup::ambience, volumes.ambience } })
  {
    m_source->setGroup(group);
    applyAudioVolumes(m_playback, volumes);
    m_playback.update(m_frame);
    EXPECT_NEAR(heard(), full * volumes.master * own, full * 0.02f) << audioGroupName(group);
  }
}

TEST_F(AudioPlaybackTest, AVolumeChangeIsHeardWithoutRestartingTheSound)
{
  m_source->setLoop(false);
  play();
  const float full = heard();
  render(m_playback.engine(), sampleRate / 2);

  applyAudioVolumes(m_playback, { .master = 0.0f });
  m_playback.update(m_frame);
  EXPECT_LT(heard(), silence);

  applyAudioVolumes(m_playback, { .master = 0.5f });
  m_playback.update(m_frame);
  EXPECT_NEAR(heard(), full * 0.5f, full * 0.02f);

  // Past the end of the one second tone, unless a change started it again.
  render(m_playback.engine(), sampleRate / 4);
  EXPECT_LT(heard(), silence);
}

TEST_F(AudioPlaybackTest, APreloadedClipsFirstPlayIsHeardHoweverLongItTookToLoad)
{
  EXPECT_FALSE(firstPlayIsHeard(false));
  EXPECT_TRUE(firstPlayIsHeard(true));
}

TEST_F(AudioPlaybackTest, APreloadOutlastsASceneChangeAndEndsWithAStop)
{
  std::atomic<int> loads = 0;
  AudioPlayback playback{ m_assets, AudioEngineConfig{ AudioOutput::none, sampleRate, 2 },
    [&loads](const std::filesystem::path& path) {
      ++loads;
      return loadAudioClip(path);
    } };
  playback.setProjectRoot(m_directory);

  const auto empty = fixtures::makeScene();
  AudioFrame frame = m_frame;
  frame.objects = empty.objectManager.get();
  const std::chrono::steady_clock::time_point now{ std::chrono::hours(1) };
  const auto changeScene = [&] {
    frame.scene.scene = newUuid();
    finishLoading(playback, frame, now);
  };

  // A joiner hears of the clips before its first update has seen the scene, whose change resets the clips.
  playback.receive(replication::buildPreloadSounds({ m_clip }));
  finishLoading(playback, frame, now);
  EXPECT_EQ(loads.load(), 1);

  changeScene();
  EXPECT_EQ(loads.load(), 2);

  playback.receive(replication::buildSceneStatus(SceneStatus::stopped));
  changeScene();
  EXPECT_EQ(loads.load(), 2);
}

TEST_F(AudioPlaybackTest, ARepeatedPreloadAddsNothingAndTheListStopsAtTheBound)
{
  constexpr std::size_t repeated = 40;
  constexpr std::size_t extra = 10;
  std::vector<uuids::uuid> first;
  std::vector<uuids::uuid> second;

  for (std::size_t i = 0; i < maxPreloadedSounds + extra; ++i)
  {
    const auto clip = newUuid();
    m_assets.registerAsset({ .uuid = clip, .type = AssetType::Audio, .path = uuids::to_string(clip) + ".wav" });
    (i < repeated ? first : second).push_back(clip);
  }

  std::atomic<std::size_t> loads = 0;
  AudioPlayback playback{ m_assets, AudioEngineConfig{ AudioOutput::none, sampleRate, 2 },
    [&loads](const std::filesystem::path&) {
      ++loads;
      return AudioClipHandle{};
    } };
  playback.setProjectRoot(m_directory);

  const auto empty = fixtures::makeScene();
  AudioFrame frame = m_frame;
  frame.objects = empty.objectManager.get();
  const std::chrono::steady_clock::time_point now{ std::chrono::hours(1) };

  playback.receive(replication::buildPreloadSounds(first));
  playback.receive(replication::buildPreloadSounds(first));
  finishLoading(playback, frame, now);
  EXPECT_EQ(loads.load(), repeated);

  // Had the repeat taken places in the list, some of these would not fit.
  playback.receive(replication::buildPreloadSounds(second));
  finishLoading(playback, frame, now);
  EXPECT_EQ(loads.load(), maxPreloadedSounds);

  // A scene change loads the list again, which shows what it holds.
  frame.scene.scene = newUuid();
  finishLoading(playback, frame, now);
  EXPECT_EQ(loads.load(), 2 * maxPreloadedSounds);
}
