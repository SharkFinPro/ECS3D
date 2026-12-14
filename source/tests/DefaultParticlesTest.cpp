#include <gtest/gtest.h>

#include "DefaultProject.h"
#include "DefaultProjectParts.h"
#include "DefaultWelcomeTestHelpers.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/ParticleEmitter.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneManager.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <particles/ParticleEffect.h>
#include <uuid.h>
#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace welcometest;

namespace {
  std::map<std::string, nlohmann::json> effectBodies(const nlohmann::json& project)
  {
    std::map<std::string, nlohmann::json> bodies;
    for (const auto& asset : project.at("assets").at("particleEffects"))
    {
      bodies[asset.at("name").get<std::string>()] = asset.at("body");
    }

    return bodies;
  }

  ParticleEffect loadClean(const nlohmann::json& body)
  {
    std::vector<std::string> warnings;
    const auto effect = ParticleEffect::loadFromJSON(body, &warnings);
    EXPECT_TRUE(warnings.empty()) << (warnings.empty() ? "" : warnings.front());
    EXPECT_TRUE(effect.has_value());

    return effect.value_or(ParticleEffect{});
  }

  void collectEmitterEffects(const nlohmann::json& objects, std::vector<std::string>& effects)
  {
    for (const auto& object : objects)
    {
      for (const auto& component : object.at("components"))
      {
        if (component.at("type") == "ParticleEmitter")
        {
          effects.push_back(component.at("effect").get<std::string>());
        }
      }

      collectEmitterEffects(object.at("children"), effects);
    }
  }

  void collectExplosionEffects(const nlohmann::json& objects, std::vector<std::string>& effects)
  {
    for (const auto& object : objects)
    {
      for (const auto& script : object.at("scripts"))
      {
        if (script.at("className") != "Explosion")
        {
          continue;
        }

        for (const auto& field : script.at("fields"))
        {
          if (field.at("name") == "m_effect" && !field.at("value").get<std::string>().empty())
          {
            effects.push_back(field.at("value").get<std::string>());
          }
        }
      }

      collectExplosionEffects(object.at("children"), effects);
    }
  }

  // The effect of every ParticleEmitter and every Explosion script in the objects and their children.
  void collectEffectUses(const nlohmann::json& objects, std::vector<std::string>& effects)
  {
    collectEmitterEffects(objects, effects);
    collectExplosionEffects(objects, effects);
  }

  std::map<std::string, std::string> effectUuidsByName(const nlohmann::json& project)
  {
    std::map<std::string, std::string> uuids;
    for (const auto& asset : project.at("assets").at("particleEffects"))
    {
      uuids[asset.at("name").get<std::string>()] = asset.at("uuid").get<std::string>();
    }

    return uuids;
  }

  std::set<std::string> registeredTextures(const nlohmann::json& project)
  {
    std::set<std::string> uuids;
    for (const auto& asset : project.at("assets").at("textures"))
    {
      uuids.insert(asset.at("uuid").get<std::string>());
    }

    return uuids;
  }

  const std::vector<std::string>& particleTextures()
  {
    static const std::vector<std::string> textures = {
      defaultproject::particleGlowTexture, defaultproject::particleSparkTexture, defaultproject::particleRingTexture,
      defaultproject::particleLeafTexture, defaultproject::particleSnowflakeTexture,
      defaultproject::particleBubbleTexture, defaultproject::particleSmoke4x4Texture,
      defaultproject::particleFlame4x4Texture, defaultproject::particleTwinkle2x2Texture
    };

    return textures;
  }

  std::vector<ParticleLayer> allLayers(const nlohmann::json& project)
  {
    std::vector<ParticleLayer> layers;
    for (const auto& [name, body] : effectBodies(project))
    {
      SCOPED_TRACE(name);
      const auto effect = loadClean(body);
      layers.insert(layers.end(), effect.layers.begin(), effect.layers.end());
    }

    return layers;
  }

  const nlohmann::json& sceneObjectNamed(const nlohmann::json& objects, const std::string& name)
  {
    for (const auto& object : objects)
    {
      if (object.at("name") == name)
      {
        return object;
      }
    }

    throw std::runtime_error("no object named " + name);
  }

  const nlohmann::json& scriptField(const nlohmann::json& script, const std::string& name)
  {
    for (const auto& field : script.at("fields"))
    {
      if (field.at("name") == name)
      {
        return field;
      }
    }

    throw std::runtime_error("no script field named " + name);
  }

  bool hasComponentOfType(const nlohmann::json& object, const std::string& type)
  {
    const auto& components = object.at("components");
    return std::any_of(components.begin(), components.end(),
                       [&type](const nlohmann::json& component) { return component.at("type") == type; });
  }

  glm::vec3 positionOf(const nlohmann::json& object)
  {
    for (const auto& component : object.at("components"))
    {
      if (component.at("type") == "Transform")
      {
        const auto& at = component.at("position");
        return { at.at(0).get<float>(), at.at(1).get<float>(), at.at(2).get<float>() };
      }
    }

    throw std::runtime_error(object.at("name").get<std::string>() + " has no Transform");
  }
}

TEST(DefaultParticles, TheProjectShipsEighteenEffectsWithStableUuids)
{
  const auto project = buildDefaultProject();
  const auto uuids = effectUuidsByName(project);

  std::set<std::string> distinct;
  for (const auto& [name, uuid] : uuids)
  {
    distinct.insert(uuid);
  }
  EXPECT_EQ(distinct.size(), 18u);

  const std::map<std::string, std::string> expected = {
    { "Fire", defaultproject::fireEffect },
    { "Smoke", defaultproject::smokeEffect },
    { "Sparks", defaultproject::sparksEffect },
    { "Debris", defaultproject::debrisEffect },
    { "Torch", defaultproject::torchEffect },
    { "Billowing Smoke", defaultproject::billowingSmokeEffect },
    { "Magic Twinkles", defaultproject::magicTwinklesEffect },
    { "Stardust", defaultproject::stardustEffect },
    { "Falling Leaves", defaultproject::fallingLeavesEffect },
    { "Snowfall", defaultproject::snowfallEffect },
    { "Bubbles", defaultproject::bubblesEffect },
    { "Blast", defaultproject::blastEffect },
    { "Fireflies", defaultproject::firefliesEffect },
    { "Fountain", defaultproject::fountainEffect },
    { "Rain", defaultproject::rainEffect },
    { "Confetti", defaultproject::confettiEffect },
    { "Portal Swirl", defaultproject::portalSwirlEffect },
    { "Dust Puffs", defaultproject::dustPuffsEffect }
  };

  EXPECT_EQ(project.at("assets").at("particleEffects").size(), 18u);
  EXPECT_EQ(uuids, expected);
}

TEST(DefaultParticles, EveryBodyLoadsWithoutWarningsAndIsCanonical)
{
  const auto bodies = effectBodies(buildDefaultProject());
  ASSERT_EQ(bodies.size(), 18u);

  for (const auto& [name, body] : bodies)
  {
    SCOPED_TRACE(name);
    const auto effect = loadClean(body);
    EXPECT_FALSE(effect.layers.empty());
    EXPECT_EQ(effect.serialize(), body);
  }
}

TEST(DefaultParticles, OnlyTheOneShotsFinishAndTheyDoSoInAFewSeconds)
{
  const auto bodies = effectBodies(buildDefaultProject());

  for (const auto& [name, body] : bodies)
  {
    SCOPED_TRACE(name);
    const auto duration = loadClean(body).finiteDuration();
    if (name == "Debris" || name == "Blast")
    {
      ASSERT_TRUE(duration.has_value());
      EXPECT_GT(*duration, 0.0f);
      EXPECT_LT(*duration, 5.0f);
    }
    else
    {
      EXPECT_FALSE(duration.has_value());
    }
  }
}

TEST(DefaultParticles, EveryTextureAnEffectNamesIsARegisteredTexture)
{
  const auto project = buildDefaultProject();
  const auto textures = registeredTextures(project);
  const auto layers = allLayers(project);

  size_t textured = 0;
  for (const auto& layer : layers)
  {
    if (layer.texture)
    {
      ++textured;
      EXPECT_TRUE(textures.contains(uuids::to_string(*layer.texture))) << uuids::to_string(*layer.texture);
    }
  }

  EXPECT_GT(textured, 10u);

  // Positive control: a texture the project does not hold is not found.
  EXPECT_FALSE(textures.contains("00000000-0000-4000-8000-000000000000"));
}

TEST(DefaultParticles, TheEffectsMixTexturedAndPlainLayersAndUseEveryParticleTexture)
{
  const auto layers = allLayers(buildDefaultProject());

  std::set<std::string> used;
  size_t plain = 0;
  for (const auto& layer : layers)
  {
    if (layer.texture)
    {
      used.insert(uuids::to_string(*layer.texture));
    }
    else
    {
      ++plain;
    }
  }

  EXPECT_GT(plain, 5u);
  EXPECT_EQ(used, std::set<std::string>(particleTextures().begin(), particleTextures().end()));
}

TEST(DefaultParticles, BothBlendsAndAllThreeFlipbooksAppear)
{
  const auto layers = allLayers(buildDefaultProject());

  std::set<ParticleBlend> blends;
  std::map<std::string, std::pair<uint32_t, uint32_t>> grids;
  for (const auto& layer : layers)
  {
    blends.insert(layer.blend);
    if (layer.texture && layer.flipbookColumns * layer.flipbookRows > 1)
    {
      grids[uuids::to_string(*layer.texture)] = { layer.flipbookColumns, layer.flipbookRows };
    }
  }

  EXPECT_EQ(blends, (std::set<ParticleBlend>{ ParticleBlend::alpha, ParticleBlend::additive }));

  const std::map<std::string, std::pair<uint32_t, uint32_t>> expected = {
    { defaultproject::particleFlame4x4Texture, { 4, 4 } },
    { defaultproject::particleSmoke4x4Texture, { 4, 4 } },
    { defaultproject::particleTwinkle2x2Texture, { 2, 2 } }
  };
  EXPECT_EQ(grids, expected);
}

TEST(DefaultParticles, TheParticlesSceneIsAGalleryOfEveryEffect)
{
  const auto project = buildDefaultProject();
  std::vector<std::string> effects;
  collectEffectUses(sceneNamed(project, "Particles").at("objects"), effects);

  std::set<std::string> known;
  for (const auto& [name, uuid] : effectUuidsByName(project))
  {
    known.insert(uuid);
  }

  EXPECT_EQ(std::set<std::string>(effects.begin(), effects.end()), known);
}

TEST(DefaultParticles, EveryBuiltInSceneEmitsAtLeastTwoRegisteredEffects)
{
  const auto project = buildDefaultProject();
  std::set<std::string> known;
  for (const auto& [name, uuid] : effectUuidsByName(project))
  {
    known.insert(uuid);
  }

  const auto& scenes = project.at("assets").at("scenes");
  ASSERT_EQ(scenes.size(), 8u);

  std::set<std::string> used;
  for (const auto& scene : scenes)
  {
    SCOPED_TRACE(scene.at("name").get<std::string>());
    std::vector<std::string> emitters;
    collectEmitterEffects(scene.at("objects"), emitters);

    EXPECT_GE(std::set<std::string>(emitters.begin(), emitters.end()).size(), 2u);
    for (const auto& effect : emitters)
    {
      EXPECT_TRUE(known.contains(effect)) << effect;
    }

    std::vector<std::string> uses;
    collectEffectUses(scene.at("objects"), uses);
    used.insert(uses.begin(), uses.end());
  }

  // The Welcome scene is what a user sees first, so it carries several.
  std::vector<std::string> welcome;
  collectEmitterEffects(sceneNamed(project, "Welcome").at("objects"), welcome);
  EXPECT_GE(welcome.size(), 5u);

  EXPECT_EQ(used, known);
}

TEST(DefaultParticles, EmittersAddNoPhysicsToTheScenes)
{
  const auto project = buildDefaultProject();

  size_t emitterObjects = 0;
  for (const auto& scene : project.at("assets").at("scenes"))
  {
    for (const auto& object : scene.at("objects"))
    {
      if (!hasComponentOfType(object, "ParticleEmitter"))
      {
        continue;
      }

      SCOPED_TRACE(object.at("name").get<std::string>());
      ++emitterObjects;
      EXPECT_EQ(object.at("components").size(), 2u);
      EXPECT_TRUE(hasComponentOfType(object, "Transform"));
      EXPECT_FALSE(hasComponentOfType(object, "RigidBody"));
      EXPECT_FALSE(hasComponentOfType(object, "Collider"));
    }
  }

  // Positive control: the walk reaches the emitters.
  EXPECT_GT(emitterObjects, 30u);
}

TEST(DefaultParticles, TheBlastPadFiresDebrisEveryThreeSeconds)
{
  const auto project = buildDefaultProject();
  const auto& pad = sceneObjectNamed(sceneNamed(project, "Particles").at("objects"), "Blast Pad");

  ASSERT_EQ(pad.at("scripts").size(), 1u);
  const auto& script = pad.at("scripts").at(0);
  EXPECT_EQ(script.at("className"), "Explosion");

  const auto& fireEvery = scriptField(script, "m_fireEvery");
  EXPECT_FLOAT_EQ(fireEvery.at("value").get<float>(), 3.0f);

  const auto& effect = scriptField(script, "m_effect");
  EXPECT_EQ(effect.at("type"), "string");
  EXPECT_EQ(effect.at("value"), defaultproject::debrisEffect);
}

TEST(DefaultParticles, FourBodiesRestOnTheBlastPad)
{
  const auto project = buildDefaultProject();
  const auto& objects = sceneNamed(project, "Particles").at("objects");
  const glm::vec3 padCenter = positionOf(sceneObjectNamed(objects, "Blast Pad"));

  size_t bodiesAroundThePad = 0;
  size_t bodiesInTheScene = 0;
  for (const auto& object : objects)
  {
    if (!hasComponentOfType(object, "RigidBody"))
    {
      continue;
    }

    ++bodiesInTheScene;
    if (glm::distance(positionOf(object), padCenter) < 4.0f)
    {
      ++bodiesAroundThePad;
    }
  }

  EXPECT_GT(bodiesInTheScene, 4u);
  EXPECT_EQ(bodiesAroundThePad, 4u);
}

TEST(DefaultParticles, TheLoadedProjectResolvesEveryEffectAndTheSceneInstantiatesEmitters)
{
  const auto project = buildDefaultProject();
  LoadedProject loaded;
  load(loaded, project);

  for (const auto& [name, effect] : effectUuidsByName(project))
  {
    SCOPED_TRACE(name);
    EXPECT_NE(loaded.assetRegistry.particleEffect(uuids::uuid::from_string(effect).value()), nullptr);
  }

  EXPECT_EQ(loaded.assetRegistry.particleEffect(uuids::uuid::from_string("00000000-0000-4000-8000-000000000000").value()),
            nullptr);

  std::shared_ptr<SceneAsset> particles;
  for (const auto& [uuid, scene] : loaded.sceneManager.getScenes())
  {
    if (scene->getName() == "Particles")
    {
      particles = scene;
    }
  }

  ASSERT_NE(particles, nullptr);
  loaded.sceneManager.loadScene(particles);

  size_t emitters = 0;
  for (const auto& object : particles->getObjectManager()->getAllObjects())
  {
    if (const auto emitter = object->getComponent<ParticleEmitter>(ComponentType::particleEmitter))
    {
      EXPECT_FALSE(emitter->getEffect().is_nil());
      EXPECT_NE(loaded.assetRegistry.particleEffect(emitter->getEffect()), nullptr);
      ++emitters;
    }
  }

  std::vector<std::string> expectedEmitters;
  collectEmitterEffects(sceneNamed(project, "Particles").at("objects"), expectedEmitters);

  EXPECT_GT(expectedEmitters.size(), 10u);
  EXPECT_EQ(emitters, expectedEmitters.size());
}
