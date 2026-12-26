#include "AudioTestHelpers.h"

#include "ComponentRegistry.h"
#include "NewUuid.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/AudioSource.h"

#include <AudioSystem.h>

#include <chrono>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace audioFixtures;

namespace {
  constexpr std::size_t objectCount = 1000;
  constexpr int rounds = 500;

  double microsPerRound(const std::chrono::steady_clock::time_point start)
  {
    const std::chrono::duration<double, std::micro> spent = std::chrono::steady_clock::now() - start;
    return spent.count() / rounds;
  }

  class AudioBenchmark : public AudioTest {};
}

TEST_F(AudioBenchmark, DISABLED_TimesSixtyFourSpatialSourcesAmongAThousandObjects)
{
  const fixtures::Scene scene = fixtures::makeScene();
  const uuids::uuid clip = newUuid();

  for (std::size_t i = 0; i < objectCount; ++i)
  {
    const auto object = fixtures::addObject(scene, "Object",
                                            glm::vec3(static_cast<float>(i % 40), 0.0f, static_cast<float>(i / 40)));
    if (i % (objectCount / AudioSystem::maxVoices) != 0 || i / (objectCount / AudioSystem::maxVoices) >= 64)
    {
      continue;
    }

    auto source = std::dynamic_pointer_cast<AudioSource>(scene.componentRegistry->create("AudioSource"));
    source->setClip(clip);
    source->setLoop(true);
    source->setMaxDistance(100.0f);
    object->addComponent(source);
  }

  AudioSystem system(m_engine);
  const AudioSceneId id{ newUuid(), newUuid() };
  const auto update = [&] {
    system.update(SceneStatus::running, id, *scene.objectManager, AudioListenerPose{},
                  [this](const uuids::uuid&) { return m_tone; });
  };

  update();
  ASSERT_EQ(m_engine.voiceCount(), AudioSystem::maxVoices);

  auto start = std::chrono::steady_clock::now();
  for (int i = 0; i < rounds; ++i)
  {
    update();
  }
  std::cout << "update: " << microsPerRound(start) << " us\n";

  std::vector<float> output(sampleRate / 100 * 2);
  start = std::chrono::steady_clock::now();
  for (int i = 0; i < rounds; ++i)
  {
    m_engine.renderFrames(output);
  }
  std::cout << "mixing 10 ms: " << microsPerRound(start) << " us\n";

  EXPECT_EQ(m_engine.voiceCount(), AudioSystem::maxVoices);
}
