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

TEST(DefaultParticles, TheParticlesSceneEmitsTheLoopingSamples)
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
