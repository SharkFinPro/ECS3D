#include <gtest/gtest.h>

#include "DefaultProject.h"
#include "DefaultProjectParts.h"
#include "DefaultWelcomeTestHelpers.h"
#include "objects/components/Transform.h"
#include "scenes/SceneAsset.h"

#include <AudioAttenuation.h>
#include <AudioClip.h>
#include <WorldUnits.h>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <set>
#include <stdexcept>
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

  // Every sounding object of the Welcome scene. A position is the object's local one, which for a root is also
  // its world position.
  std::vector<Sound> welcomeSounds(const nlohmann::json& project)
  {
    std::vector<Sound> sounds;
    for (const auto& object : sceneNamed(project, "Welcome").at("objects"))
    {
      collectSounds(object, sounds);
    }

    return sounds;
  }

  Sound soundNamed(const std::vector<Sound>& sounds, const std::string& name)
  {
    for (const auto& sound : sounds)
    {
      if (sound.object == name)
      {
        return sound;
      }
    }

    throw std::runtime_error("no sound on " + name);
  }

  std::size_t scriptIndex(const Sound& sound, const std::string& className)
  {
    for (std::size_t index = 0; index < sound.scripts.size(); ++index)
    {
      if (sound.scripts.at(index).at("className") == className)
      {
        return index;
      }
    }

    return sound.scripts.size();
  }

  bool hasScript(const Sound& sound, const std::string& className)
  {
    return scriptIndex(sound, className) < sound.scripts.size();
  }

  nlohmann::json fieldValue(const Sound& sound, const std::string& className, const std::string& field)
  {
    for (const auto& script : sound.scripts)
    {
      if (script.at("className") != className)
      {
        continue;
      }

      for (const auto& entry : script.at("fields"))
      {
        if (entry.at("name") == field)
        {
          return entry.at("value");
        }
      }
    }

    throw std::runtime_error(sound.object + " has no " + className + " field " + field);
  }

  std::multiset<std::string> objectsRunning(const std::vector<Sound>& sounds, const std::string& className)
  {
    std::multiset<std::string> objects;
    for (const auto& sound : sounds)
    {
      if (hasScript(sound, className))
      {
        objects.insert(sound.object);
      }
    }

    return objects;
  }

  const std::vector<std::string> landmarks = {
    "Earth", "Moon", "Spinner Ring X", "Spinner Ring Y", "Spinner Ring Z", "Ring Portal Swirl", "Watcher"
  };

  float gainAt(const Sound& sound, const glm::vec3& listener)
  {
    return audioAttenuation(glm::distance(listener, sound.position), sound.source.at("minDistance").get<float>(),
                            sound.source.at("maxDistance").get<float>());
  }

  // A one-shot starts from silence and has rung out by its end, so it does not click.
  void expectSilentEnds(const AudioClip& clip)
  {
    ASSERT_GT(clip.frameCount(), 1u);
    const std::size_t channels = clip.channelCount();
    const float* samples = clip.samples();

    for (std::size_t channel = 0; channel < channels; ++channel)
    {
      EXPECT_LT(std::abs(samples[channel]), 0.01f) << "channel " << channel;
      EXPECT_LT(std::abs(samples[(clip.frameCount() - 1) * channels + channel]), 0.01f) << "channel " << channel;
    }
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

TEST(WelcomeSounds, EveryRegisteredSoundDecodesAndStartsAndRepeatsWithoutAClick)
{
  const auto project = buildDefaultProject();
  const auto defaultAssets =
    std::filesystem::path(ECS3D_SOURCE_DIR) / "source" / "apps" / "server" / "defaultAssets";

  const auto& assets = project.at("assets").at("audio");
  ASSERT_EQ(assets.size(), 13u);

  std::set<std::string> looped;
  for (const auto& sound : welcomeSounds(project))
  {
    if (sound.source.at("loop").get<bool>())
    {
      looped.insert(sound.source.at("clip").get<std::string>());
    }
  }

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

    if (looped.contains(asset.at("uuid").get<std::string>()))
    {
      expectSeamlessLoop(*clip);
    }
    else
    {
      expectSilentEnds(*clip);
    }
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
  for (const auto& sound : welcomeSounds(project))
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

  std::multiset<std::string> names;
  for (const auto& sound : sounds)
  {
    names.insert(sound.object);
  }

  std::multiset<std::string> expected(landmarks.begin(), landmarks.end());
  expected.insert({ "Music", "Lift", "Ferry", "Chassis", "Buddy", "Bounce Pad", "Birds East", "Birds West",
                    "Crickets", "Crickets Far" });
  for (int block = 0; block < 24; ++block)
  {
    expected.insert("Tower Block");
  }

  ASSERT_EQ(names, expected);

  const auto music = soundNamed(sounds, "Music").source;
  EXPECT_EQ(music.at("clip"), defaultproject::welcomeThemeSound);
  EXPECT_EQ(music.at("group"), "music");
  EXPECT_FALSE(music.at("spatial").get<bool>());
  EXPECT_TRUE(music.at("loop").get<bool>());
  EXPECT_TRUE(music.at("playOnStart").get<bool>());

  for (const auto& sound : sounds)
  {
    if (sound.object == "Music")
    {
      continue;
    }

    SCOPED_TRACE(sound.object);
    // Wildlife has its own slider, so it can be turned down without the rest of the scene.
    const bool wildlife = sound.object.starts_with("Birds") || sound.object.starts_with("Crickets");
    EXPECT_EQ(sound.source.at("group"), wildlife ? "ambience" : "effects");
    EXPECT_TRUE(sound.source.at("spatial").get<bool>());
    EXPECT_GT(sound.source.at("maxDistance").get<float>(), sound.source.at("minDistance").get<float>());
  }

  for (const auto& name : landmarks)
  {
    SCOPED_TRACE(name);
    const auto source = soundNamed(sounds, name).source;
    EXPECT_TRUE(source.at("loop").get<bool>());
    EXPECT_TRUE(source.at("playOnStart").get<bool>());
  }
}

TEST(WelcomeSounds, EachSoundScriptHasTheKindOfSourceItDrives)
{
  const auto sounds = welcomeSounds(buildDefaultProject());

  EXPECT_EQ(objectsRunning(sounds, "MotionSound"),
            (std::multiset<std::string>{ "Lift", "Ferry", "Chassis", "Buddy" }));
  EXPECT_EQ(objectsRunning(sounds, "DayNightSound"),
            (std::multiset<std::string>{ "Birds East", "Birds West", "Crickets", "Crickets Far" }));

  const auto struck = objectsRunning(sounds, "ImpactSound");
  EXPECT_EQ(struck.size(), 25u);
  EXPECT_EQ(struck.count("Tower Block"), 24u);
  EXPECT_EQ(struck.count("Bounce Pad"), 1u);

  for (const auto& sound : sounds)
  {
    SCOPED_TRACE(sound.object);
    if (hasScript(sound, "MotionSound") || hasScript(sound, "DayNightSound"))
    {
      EXPECT_TRUE(sound.source.at("loop").get<bool>());
      EXPECT_TRUE(sound.source.at("playOnStart").get<bool>());
    }

    if (hasScript(sound, "ImpactSound"))
    {
      EXPECT_FALSE(sound.source.at("loop").get<bool>());
      EXPECT_FALSE(sound.source.at("playOnStart").get<bool>());
    }
  }

  const auto pad = soundNamed(sounds, "Bounce Pad");
  ASSERT_TRUE(hasScript(pad, "BouncePad"));
  EXPECT_GT(scriptIndex(pad, "ImpactSound"), scriptIndex(pad, "BouncePad"));

  for (const char* name : { "Lift", "Ferry" })
  {
    SCOPED_TRACE(name);
    const auto mover = soundNamed(sounds, name);
    const float speed = fieldValue(mover, "PingPongMover", "m_speed").get<float>();
    EXPECT_FLOAT_EQ(fieldValue(mover, "MotionSound", "m_fullSpeed").get<float>(), speed / worldUnitsPerMeter);
    EXPECT_FLOAT_EQ(fieldValue(mover, "MotionSound", "m_maxPitch").get<float>(), 1.0f);
  }
}

TEST(WelcomeSounds, EachScriptedObjectPlaysItsOwnClip)
{
  const std::map<std::string, std::string> clips{
    { "Lift", defaultproject::liftMotorSound },
    { "Ferry", defaultproject::liftMotorSound },
    { "Chassis", defaultproject::cartRollSound },
    { "Buddy", defaultproject::ballRollSound },
    { "Bounce Pad", defaultproject::padBounceSound },
    { "Tower Block", defaultproject::blockKnockSound },
    { "Birds East", defaultproject::birdsongSound },
    { "Birds West", defaultproject::birdsongSound },
    { "Crickets", defaultproject::nightCricketsSound },
    { "Crickets Far", defaultproject::nightCricketsSound }
  };

  const auto sounds = welcomeSounds(buildDefaultProject());
  for (const auto& [name, clip] : clips)
  {
    EXPECT_EQ(soundNamed(sounds, name).source.at("clip"), clip) << name;
  }
}

TEST(WelcomeSounds, AStrikeRingsOutBeforeItsSourceIsStopped)
{
  const auto audio = std::filesystem::path(ECS3D_SOURCE_DIR) / "source" / "apps" / "server" / "defaultAssets" / "audio";
  const auto sounds = welcomeSounds(buildDefaultProject());

  const auto pad = soundNamed(sounds, "Bounce Pad");
  ASSERT_EQ(fieldValue(pad, "ImpactSound", "m_semitones").get<std::string>(), "0,7,-5");
  const auto bounce = loadAudioClip(audio / "pad_bounce.flac");
  ASSERT_NE(bounce, nullptr);
  EXPECT_GE(fieldValue(pad, "ImpactSound", "m_ringSeconds").get<float>(),
            bounce->durationSeconds() / std::pow(2.0f, -5.0f / 12.0f));

  const auto block = soundNamed(sounds, "Tower Block");
  const auto knock = loadAudioClip(audio / "block_knock.flac");
  ASSERT_NE(knock, nullptr);
  EXPECT_GE(fieldValue(block, "ImpactSound", "m_ringSeconds").get<float>(),
            knock->durationSeconds() / (1.0f - fieldValue(block, "ImpactSound", "m_pitchVariation").get<float>()));
}

TEST(WelcomeSounds, TheDayAndNightSoundsFollowTheOneDirectionalSun)
{
  const auto project = buildDefaultProject();
  const auto sounds = welcomeSounds(project);

  for (const char* name : { "Birds East", "Birds West", "Crickets", "Crickets Far" })
  {
    SCOPED_TRACE(name);
    const auto sound = soundNamed(sounds, name);
    EXPECT_EQ(fieldValue(sound, "DayNightSound", "m_atNight").get<bool>(),
              std::string(name).starts_with("Crickets"));

    const auto light = fieldValue(sound, "DayNightSound", "m_light").get<std::string>();
    std::size_t named = 0;
    for (const auto& object : sceneNamed(project, "Welcome").at("objects"))
    {
      if (object.at("name") != light)
      {
        continue;
      }

      ++named;
      const auto* renderer = componentIn(object, "LightRenderer");
      ASSERT_NE(renderer, nullptr);
      EXPECT_EQ(renderer->at("lightType"), "directional");
    }

    EXPECT_EQ(named, 1u);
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

  EXPECT_GT(gainAt(soundNamed(sounds, "Earth"), spawn), 0.2f);

  for (const char* name : { "Spinner Ring X", "Spinner Ring Y", "Spinner Ring Z", "Ring Portal Swirl", "Watcher" })
  {
    SCOPED_TRACE(name);
    const auto sound = soundNamed(sounds, name);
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
    const auto ring = soundNamed(sounds, name);

    const float degreesPerSecond = fieldValue(ring, "Spinner", "m_degreesPerSecond").get<float>();

    ASSERT_GT(degreesPerSecond, 0.0f);
    EXPECT_FLOAT_EQ(ring.source.at("pitch").get<float>(), degreesPerSecond / 60.0f);
    pitches.insert(ring.source.at("pitch").get<float>());
  }

  EXPECT_EQ(pitches.size(), 3u);
}
