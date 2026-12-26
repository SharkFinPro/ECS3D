#include <gtest/gtest.h>

#include "DefaultProject.h"
#include "DefaultProjectParts.h"
#include "DefaultWelcomeTestHelpers.h"
#include "objects/components/Transform.h"
#include "scenes/SceneAsset.h"

#include <AudioAttenuation.h>
#include <AudioClip.h>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <uuid.h>

using namespace welcometest;

namespace {
  struct Sound
  {
    std::string object;
    glm::vec3 position;
    nlohmann::json source;
    nlohmann::json scripts;
  };

  const nlohmann::json* componentIn(const nlohmann::json& object, const std::string& type)
  {
    for (const auto& component : object.at("components"))
    {
      if (component.at("type") == type)
      {
        return &component;
      }
    }

    return nullptr;
  }

  glm::vec3 positionIn(const nlohmann::json& object)
  {
    const auto& position = componentIn(object, "Transform")->at("position");

    return { position.at(0).get<float>(), position.at(1).get<float>(), position.at(2).get<float>() };
  }

  void collectSounds(const nlohmann::json& object, std::vector<Sound>& sounds)
  {
    if (const auto* source = componentIn(object, "AudioSource"))
    {
      sounds.push_back({ object.at("name").get<std::string>(), positionIn(object), *source, object.at("scripts") });
    }

    for (const auto& child : object.at("children"))
    {
      collectSounds(child, sounds);
    }
  }

  // Every sounding object of the Welcome scene. All of them are roots, so their positions are world positions.
  std::map<std::string, Sound> welcomeSounds(const nlohmann::json& project)
  {
    std::vector<Sound> sounds;
    for (const auto& object : sceneNamed(project, "Welcome").at("objects"))
    {
      collectSounds(object, sounds);
    }

    std::map<std::string, Sound> byName;
    for (const auto& sound : sounds)
    {
      byName.emplace(sound.object, sound);
    }

    return byName;
  }

  const std::vector<std::string> landmarks = {
    "Earth", "Moon", "Spinner Ring X", "Spinner Ring Y", "Spinner Ring Z", "Ring Portal Swirl", "Watcher"
  };

  float gainAt(const Sound& sound, const glm::vec3& listener)
  {
    return audioAttenuation(glm::distance(listener, sound.position), sound.source.at("minDistance").get<float>(),
                            sound.source.at("maxDistance").get<float>());
  }

  // A loop jumps from the last frame to the first, which must be no bigger a step than the clip takes near its ends.
  void expectSeamlessLoop(const AudioClip& clip)
  {
    constexpr std::size_t nearby = 640;
    ASSERT_GT(clip.frameCount(), 2 * nearby);
    const std::size_t channels = clip.channelCount();

    for (std::size_t channel = 0; channel < channels; ++channel)
    {
      const auto stepInto = [&](const std::size_t frame)
      {
        const std::size_t previous = (frame + clip.frameCount() - 1) % clip.frameCount();
        return std::abs(clip.samples()[frame * channels + channel] - clip.samples()[previous * channels + channel]);
      };

      float largestStep = 0.0f;
      for (std::size_t offset = 1; offset < nearby; ++offset)
      {
        largestStep = std::max({ largestStep, stepInto(offset), stepInto(clip.frameCount() - offset) });
      }

      EXPECT_GT(largestStep, 0.0f) << "channel " << channel;
      EXPECT_LE(stepInto(0), 1.25f * largestStep) << "channel " << channel;
    }
  }
}

TEST(WelcomeSounds, EveryRegisteredSoundDecodesAndLoopsWithoutASeam)
{
  const auto project = buildDefaultProject();
  const auto defaultAssets =
    std::filesystem::path(ECS3D_SOURCE_DIR) / "source" / "apps" / "server" / "defaultAssets";

  const auto& assets = project.at("assets").at("audio");
  ASSERT_EQ(assets.size(), 6u);

  for (const auto& asset : assets)
  {
    const auto filePath = asset.at("filePath").get<std::string>();
    SCOPED_TRACE(filePath);
    ASSERT_TRUE(filePath.starts_with("assets/audio/"));

    const auto clip = loadAudioClip(defaultAssets / filePath.substr(7));
    ASSERT_NE(clip, nullptr);

    // Only a mono sound can be placed in the world; the music is the one stereo clip.
    if (asset.at("uuid") == defaultproject::welcomeThemeSound)
    {
      EXPECT_EQ(clip->channelCount(), 2u);
      EXPECT_GE(clip->durationSeconds(), 60.0f);
    }
    else
    {
      EXPECT_EQ(clip->channelCount(), 1u);
    }

    expectSeamlessLoop(*clip);
  }
}

TEST(WelcomeSounds, TheSceneUsesExactlyTheRegisteredSounds)
{
  const auto project = buildDefaultProject();

  std::set<std::string> registered;
  for (const auto& asset : project.at("assets").at("audio"))
  {
    registered.insert(asset.at("uuid").get<std::string>());
  }

  std::set<std::string> used;
  for (const auto& [name, sound] : welcomeSounds(project))
  {
    used.insert(sound.source.at("clip").get<std::string>());
  }

  EXPECT_EQ(used, registered);

  LoadedProject loaded;
  load(loaded, project);
  for (const auto& uuid : registered)
  {
    const auto parsed = uuids::uuid::from_string(uuid);
    ASSERT_TRUE(parsed.has_value());
    EXPECT_NE(loaded.assetRegistry.getByUUIDOfType(parsed.value(), AssetType::Audio), nullptr) << uuid;
  }
}

TEST(WelcomeSounds, TheMusicIsNonSpatialAndTheLandmarksArePlacedEffects)
{
  const auto sounds = welcomeSounds(buildDefaultProject());

  std::set<std::string> names;
  for (const auto& [name, sound] : sounds)
  {
    names.insert(name);
  }

  std::set<std::string> expected(landmarks.begin(), landmarks.end());
  expected.insert("Music");
  ASSERT_EQ(names, expected);

  const auto& music = sounds.at("Music").source;
  EXPECT_EQ(music.at("clip"), defaultproject::welcomeThemeSound);
  EXPECT_EQ(music.at("group"), "music");
  EXPECT_FALSE(music.at("spatial").get<bool>());
  EXPECT_TRUE(music.at("loop").get<bool>());
  EXPECT_TRUE(music.at("playOnStart").get<bool>());

  for (const auto& name : landmarks)
  {
    SCOPED_TRACE(name);
    const auto& source = sounds.at(name).source;
    EXPECT_EQ(source.at("group"), "effects");
    EXPECT_TRUE(source.at("spatial").get<bool>());
    EXPECT_TRUE(source.at("loop").get<bool>());
    EXPECT_TRUE(source.at("playOnStart").get<bool>());
    EXPECT_GT(source.at("maxDistance").get<float>(), source.at("minDistance").get<float>());
  }
}

TEST(WelcomeSounds, ThePlayerSpawnHearsTheEarthAndHasToWalkToTheRingsAndTheWatcher)
{
  const auto project = buildDefaultProject();
  const auto sounds = welcomeSounds(project);

  LoadedProject loaded;
  load(loaded, project);
  const auto spawnPoint = objectNamed(*loaded.sceneManager.getCurrentScene()->getObjectManager(), "SpawnPoint1");
  ASSERT_NE(spawnPoint, nullptr);
  const glm::vec3 spawn =
    spawnPoint->getComponent<Transform>(ComponentType::transform)->getPosition();

  EXPECT_GT(gainAt(sounds.at("Earth"), spawn), 0.2f);

  for (const char* name : { "Spinner Ring X", "Spinner Ring Y", "Spinner Ring Z", "Ring Portal Swirl", "Watcher" })
  {
    SCOPED_TRACE(name);
    const auto& sound = sounds.at(name);
    EXPECT_FLOAT_EQ(gainAt(sound, spawn), 0.0f);
    EXPECT_GT(gainAt(sound, sound.position + glm::vec3(0.0f, 0.0f, 3.0f)), 0.8f);
  }
}

TEST(WelcomeSounds, EachRingsPitchFollowsItsSpin)
{
  const auto sounds = welcomeSounds(buildDefaultProject());

  std::set<float> pitches;
  for (const char* name : { "Spinner Ring X", "Spinner Ring Y", "Spinner Ring Z" })
  {
    SCOPED_TRACE(name);
    const auto& ring = sounds.at(name);

    float degreesPerSecond = 0.0f;
    for (const auto& script : ring.scripts)
    {
      for (const auto& field : script.at("fields"))
      {
        if (field.at("name") == "m_degreesPerSecond")
        {
          degreesPerSecond = field.at("value").get<float>();
        }
      }
    }

    ASSERT_GT(degreesPerSecond, 0.0f);
    EXPECT_FLOAT_EQ(ring.source.at("pitch").get<float>(), degreesPerSecond / 60.0f);
    pitches.insert(ring.source.at("pitch").get<float>());
  }

  EXPECT_EQ(pitches.size(), 3u);
}
