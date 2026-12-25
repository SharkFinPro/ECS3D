#include "AudioTestHelpers.h"

#include "ComponentRegistry.h"
#include "NewUuid.h"
#include "TestScene.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/AudioSource.h"

#include <AudioPlayback.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <thread>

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
  EXPECT_LT(heard(), silence);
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
    audioListenerFromView(glm::lookAt(position, position + glm::vec3(1, 0, 0), glm::vec3(0, 1, 0)));

  fixtures::expectNear("position", pose.position, position);
  fixtures::expectNear("forward", pose.forward, glm::vec3(1, 0, 0));
  fixtures::expectNear("up", pose.up, glm::vec3(0, 1, 0));
}
