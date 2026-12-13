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
#include <map>
#include <memory>
#include <set>
#include <string>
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
}

TEST(DefaultParticles, TheProjectShipsFourEffectsWithStableUuids)
{
  const auto project = buildDefaultProject();
  const auto& assets = project.at("assets").at("particleEffects");

  std::map<std::string, std::string> uuids;
  for (const auto& asset : assets)
  {
    uuids[asset.at("name").get<std::string>()] = asset.at("uuid").get<std::string>();
  }

  const std::map<std::string, std::string> expected = {
    { "Fire", defaultproject::fireEffect },
    { "Smoke", defaultproject::smokeEffect },
    { "Sparks", defaultproject::sparksEffect },
    { "Debris", defaultproject::debrisEffect }
  };

  EXPECT_EQ(assets.size(), 4u);
  EXPECT_EQ(uuids, expected);
}

TEST(DefaultParticles, EveryBodyLoadsWithoutWarningsAndIsCanonical)
{
  const auto bodies = effectBodies(buildDefaultProject());
  ASSERT_EQ(bodies.size(), 4u);

  for (const auto& [name, body] : bodies)
  {
    SCOPED_TRACE(name);
    const auto effect = loadClean(body);
    EXPECT_FALSE(effect.layers.empty());
    EXPECT_EQ(effect.serialize(), body);
  }
}

TEST(DefaultParticles, TheLoopingEffectsLoopAndDebrisFinishesInAFewSeconds)
{
  const auto bodies = effectBodies(buildDefaultProject());

  for (const char* name : { "Fire", "Smoke", "Sparks" })
  {
    SCOPED_TRACE(name);
    EXPECT_FALSE(loadClean(bodies.at(name)).finiteDuration().has_value());
  }

  const auto debris = loadClean(bodies.at("Debris")).finiteDuration();
  ASSERT_TRUE(debris.has_value());
  EXPECT_GT(*debris, 0.0f);
  EXPECT_LT(*debris, 5.0f);
}

TEST(DefaultParticles, TheParticlesSceneEmitsTheLoopingSamplesAndBlastsDebris)
{
  const auto project = buildDefaultProject();
  const std::set<std::string> known = {
    defaultproject::fireEffect, defaultproject::smokeEffect, defaultproject::sparksEffect, defaultproject::debrisEffect
  };

  std::vector<std::string> effects;
  collectEmitterEffects(sceneNamed(project, "Particles").at("objects"), effects);

  EXPECT_GT(effects.size(), 0u);
  for (const auto& effect : effects)
  {
    EXPECT_TRUE(known.contains(effect)) << effect;
  }

  EXPECT_EQ(std::set<std::string>(effects.begin(), effects.end()),
            (std::set<std::string>{ defaultproject::fireEffect, defaultproject::smokeEffect,
                                    defaultproject::sparksEffect }));

  size_t blasts = 0;
  size_t bodiesAroundThePad = 0;
  glm::vec3 padCenter(0.0f);
  for (const auto& object : sceneNamed(project, "Particles").at("objects"))
  {
    if (object.at("name") != "Blast Pad")
    {
      continue;
    }

    const auto& position = object.at("components").at(0).at("position");
    padCenter = { position.at(0).get<float>(), position.at(1).get<float>(), position.at(2).get<float>() };

    for (const auto& script : object.at("scripts"))
    {
      EXPECT_EQ(script.at("className"), "Explosion");
      for (const auto& field : script.at("fields"))
      {
        if (field.at("name") == "m_fireEvery")
        {
          EXPECT_FLOAT_EQ(field.at("value").get<float>(), 3.0f);
        }

        if (field.at("name") == "m_effect")
        {
          EXPECT_EQ(field.at("type"), "string");
          EXPECT_EQ(field.at("value"), defaultproject::debrisEffect);
          ++blasts;
        }
      }
    }
  }

  EXPECT_EQ(blasts, 1u);

  for (const auto& object : sceneNamed(project, "Particles").at("objects"))
  {
    bool dynamic = false;
    glm::vec3 position(0.0f);
    for (const auto& component : object.at("components"))
    {
      dynamic = dynamic || component.at("type") == "RigidBody";
      if (component.at("type") == "Transform")
      {
        const auto& at = component.at("position");
        position = { at.at(0).get<float>(), at.at(1).get<float>(), at.at(2).get<float>() };
      }
    }

    if (dynamic && glm::distance(position, padCenter) < 4.0f)
    {
      ++bodiesAroundThePad;
    }
  }

  EXPECT_EQ(bodiesAroundThePad, 4u);
}

TEST(DefaultParticles, TheLoadedProjectResolvesEveryEffectAndTheSceneInstantiatesEmitters)
{
  LoadedProject loaded;
  load(loaded, buildDefaultProject());

  for (const auto& effect : { defaultproject::fireEffect, defaultproject::smokeEffect, defaultproject::sparksEffect,
                              defaultproject::debrisEffect })
  {
    SCOPED_TRACE(effect);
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

  EXPECT_EQ(emitters, 3u);
}
