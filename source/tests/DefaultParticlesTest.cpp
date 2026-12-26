#include <gtest/gtest.h>

#include "DefaultProject.h"
#include "DefaultProjectParts.h"
#include "DefaultTerrain.h"
#include "DefaultTerrainTiles.h"
#include "DefaultWelcomeTestHelpers.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/ParticleEmitter.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneManager.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <particles/ParticleEffect.h>
#include <uuid.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <optional>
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

  void collectScriptEffects(const nlohmann::json& objects, std::vector<std::string>& effects)
  {
    for (const auto& object : objects)
    {
      for (const auto& script : object.at("scripts"))
      {
        for (const auto& field : script.at("fields"))
        {
          if (field.at("name") == "m_effect" && !field.at("value").get<std::string>().empty())
          {
            effects.push_back(field.at("value").get<std::string>());
          }
        }
      }

      collectScriptEffects(object.at("children"), effects);
    }
  }

  // The effect of every ParticleEmitter and every script with an m_effect field in the objects and their children.
  void collectEffectUses(const nlohmann::json& objects, std::vector<std::string>& effects)
  {
    collectEmitterEffects(objects, effects);
    collectScriptEffects(objects, effects);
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

  glm::vec3 transformVec3(const nlohmann::json& object, const std::string& key)
  {
    for (const auto& component : object.at("components"))
    {
      if (component.at("type") == "Transform")
      {
        const auto& at = component.at(key);
        return { at.at(0).get<float>(), at.at(1).get<float>(), at.at(2).get<float>() };
      }
    }

    throw std::runtime_error(object.at("name").get<std::string>() + " has no Transform");
  }

  std::set<std::string> effectNamesUsedBy(const nlohmann::json& project, const std::string& sceneName)
  {
    std::map<std::string, std::string> namesByUuid;
    for (const auto& [name, uuid] : effectUuidsByName(project))
    {
      namesByUuid[uuid] = name;
    }

    std::vector<std::string> uses;
    collectEffectUses(sceneNamed(project, sceneName).at("objects"), uses);

    std::set<std::string> names;
    for (const auto& use : uses)
    {
      const auto found = namesByUuid.find(use);
      names.insert(found == namesByUuid.end() ? "unregistered " + use : found->second);
    }

    return names;
  }

  std::vector<std::string> sceneNames(const nlohmann::json& project)
  {
    std::vector<std::string> names;
    for (const auto& scene : project.at("assets").at("scenes"))
    {
      names.push_back(scene.at("name").get<std::string>());
    }

    return names;
  }

  float distanceToNearestNamed(const nlohmann::json& objects, const glm::vec3& from, const std::string& name)
  {
    float nearest = 1.0e9f;
    for (const auto& object : objects)
    {
      if (object.at("name") == name)
      {
        nearest = std::min(nearest, glm::distance(positionOf(object), from));
      }
    }

    return nearest;
  }

  // The color of the point light that sits exactly at the position, or nothing when no light does.
  std::optional<glm::vec3> pointLightColorAt(const nlohmann::json& objects, const glm::vec3& at)
  {
    for (const auto& object : objects)
    {
      for (const auto& component : object.at("components"))
      {
        if (component.at("type") == "LightRenderer" && component.at("lightType") == "point" &&
            glm::distance(positionOf(object), at) <= 0.01f)
        {
          const auto& color = component.at("color");
          return glm::vec3(color.at(0).get<float>(), color.at(1).get<float>(), color.at(2).get<float>());
        }
      }
    }

    return std::nullopt;
  }

  // The one object with this name has a collider, no body and exactly one ContactEffect script playing Kicked Dust.
  void expectContactHost(const nlohmann::json& objects, const std::string& name)
  {
    size_t named = 0;
    for (const auto& object : objects)
    {
      if (object.at("name") != name)
      {
        continue;
      }

      ++named;
      EXPECT_TRUE(hasComponentOfType(object, "Collider"));
      EXPECT_FALSE(hasComponentOfType(object, "RigidBody"));

      ASSERT_EQ(object.at("scripts").size(), 1u);
      const auto& script = object.at("scripts").at(0);
      EXPECT_EQ(script.at("className"), "ContactEffect");
      EXPECT_EQ(scriptField(script, "m_effect").at("value"), defaultproject::kickedDustEffect);
    }

    EXPECT_EQ(named, 1u);
  }

  // The scene and object name of every object carrying a ContactEffect script, one entry per script.
  std::vector<std::pair<std::string, std::string>> contactEffectHosts(const nlohmann::json& project)
  {
    std::vector<std::pair<std::string, std::string>> found;
    for (const auto& scene : sceneNames(project))
    {
      for (const auto& object : sceneNamed(project, scene).at("objects"))
      {
        for (const auto& script : object.at("scripts"))
        {
          if (script.at("className") == "ContactEffect")
          {
            found.emplace_back(scene, object.at("name").get<std::string>());
          }
        }
      }
    }

    return found;
  }

  // One emitter outside the gallery and the check that it sits at what motivates it.
  struct Motivation
  {
    std::string scene;
    std::string emitter;
    std::function<void(const nlohmann::json& objects, const glm::vec3& at)> check;
  };

  Motivation within(const std::string& scene, const std::string& emitter, const std::string& motivator,
                    const float maxDistance)
  {
    return { scene, emitter, [motivator, maxDistance](const nlohmann::json& objects, const glm::vec3& at)
    {
      EXPECT_LE(distanceToNearestNamed(objects, at, motivator), maxDistance) << motivator;
    } };
  }

  Motivation onPointLight(const std::string& scene, const std::string& emitter, const glm::vec3& expectedColor)
  {
    return { scene, emitter, [expectedColor](const nlohmann::json& objects, const glm::vec3& at)
    {
      const auto color = pointLightColorAt(objects, at);
      ASSERT_TRUE(color.has_value());
      EXPECT_EQ(*color, expectedColor);
    } };
  }

  // Inside the carved tunnel: x within its radius, z between its mouths and y between the floor and the roof.
  void expectInsideTheShowcaseTunnel(const nlohmann::json&, const glm::vec3& at)
  {
    const glm::vec3 origin = showcase::terrainOrigin();
    const float radius = static_cast<float>(showcase::tunnelRadius) * showcase::voxelSize;
    const float startZ = origin.z + static_cast<float>(showcase::tunnelStartZ) * showcase::voxelSize;
    const float endZ = origin.z + static_cast<float>(showcase::tunnelEndZ) * showcase::voxelSize;
    const float centerX = origin.x + static_cast<float>(showcase::tunnelX) * showcase::voxelSize;

    EXPECT_LT(std::abs(at.x - centerX), radius / 2.0f);
    EXPECT_GT(at.z, startZ);
    EXPECT_LT(at.z, endZ);
    EXPECT_GT(at.y, 0.0f);
    EXPECT_LT(at.y, radius);
  }

  void expectAboveTheShowcaseIsland(const nlohmann::json&, const glm::vec3& at)
  {
    const glm::vec3 island = showcase::islandCenter();

    EXPECT_NEAR(at.x, island.x, 5.0f);
    EXPECT_NEAR(at.z, island.z, 5.0f);
    EXPECT_GT(at.y - island.y, 21.0f);
    EXPECT_LT(at.y - island.y, 35.0f);
  }

  // On the cave trench floor, between the arena and the chamber, and at the logs the fire burns on.
  Motivation atTheCaveCamp(const std::string& emitter)
  {
    return { "Terrain Basin", emitter, [](const nlohmann::json& objects, const glm::vec3& at)
    {
      EXPECT_LE(distanceToNearestNamed(objects, at, "Cave Camp Log"), 3.0f);
      EXPECT_LT(std::abs(at.x), 13.5f);
      EXPECT_GT(at.z, basin::caveCampScanStartZ - 10.0f);
      EXPECT_LT(at.z, basin::caveCampScanEndZ);
    } };
  }
}

TEST(DefaultParticles, TheProjectShipsNineteenEffectsWithStableUuids)
{
  const auto project = buildDefaultProject();
  const auto uuids = effectUuidsByName(project);

  std::set<std::string> distinct;
  for (const auto& [name, uuid] : uuids)
  {
    distinct.insert(uuid);
  }
  EXPECT_EQ(distinct.size(), 19u);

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
    { "Dust Puffs", defaultproject::dustPuffsEffect },
    { "Kicked Dust", defaultproject::kickedDustEffect }
  };

  EXPECT_EQ(project.at("assets").at("particleEffects").size(), 19u);
  EXPECT_EQ(uuids, expected);
}

TEST(DefaultParticles, EveryBodyLoadsWithoutWarningsAndIsCanonical)
{
  const auto bodies = effectBodies(buildDefaultProject());
  ASSERT_EQ(bodies.size(), 19u);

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
    if (name == "Debris" || name == "Blast" || name == "Kicked Dust")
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

TEST(DefaultParticles, EveryEffectReferenceInEveryScenePointsAtARegisteredEffect)
{
  const auto project = buildDefaultProject();
  std::set<std::string> known;
  for (const auto& [name, uuid] : effectUuidsByName(project))
  {
    known.insert(uuid);
  }

  const auto& scenes = project.at("assets").at("scenes");
  ASSERT_EQ(scenes.size(), 8u);

  size_t references = 0;
  for (const auto& scene : scenes)
  {
    SCOPED_TRACE(scene.at("name").get<std::string>());
    std::vector<std::string> uses;
    collectEffectUses(scene.at("objects"), uses);
    references += uses.size();

    for (const auto& use : uses)
    {
      EXPECT_TRUE(known.contains(use)) << use;
    }
  }

  EXPECT_GT(references, 20u);
}

// The design record: each scene plays only the effects its own objects call for, and a comment names that object.
TEST(DefaultParticles, EachSceneUsesOnlyItsMotivatedEffects)
{
  const std::map<std::string, std::set<std::string>> allowed = {
    // Earth: the spinning planet is wrapped in stardust. Spinner Ring Y: the middle purple ring carries a portal swirl.
    { "Welcome", { "Stardust", "Portal Swirl" } },
    // The cyan and red point lights are bare floating orbs that glitter.
    { "Lights and Players", { "Magic Twinkles" } },
    // Bodies land and slide on the floors and ramps, and kick up dust where they do.
    { "Ramps", { "Kicked Dust" } },
    { "Tower Collapse", { "Kicked Dust" } },
    { "Falling Balls", { "Kicked Dust" } },
    // The torches flank the tunnel mouth, fireflies hang in the tunnel and stardust glitters over the floating island.
    { "Terrain Showcase", { "Torch", "Fireflies", "Stardust" } },
    // The camp at the north cave's mouth burns on its logs and its smoke leaves the open trench. The tower lands on the
    // arena tile and kicks up dust.
    { "Terrain Basin", { "Fire", "Billowing Smoke", "Kicked Dust" } }
  };

  const auto project = buildDefaultProject();
  for (const auto& [scene, effects] : allowed)
  {
    SCOPED_TRACE(scene);
    EXPECT_EQ(effectNamesUsedBy(project, scene), effects);
  }

  for (const auto& scene : sceneNames(project))
  {
    EXPECT_TRUE(scene == "Particles" || allowed.contains(scene)) << scene;
  }
}

TEST(DefaultParticles, GalleryOnlyEffectsStayInTheGallery)
{
  const std::set<std::string> galleryOnly = {
    "Falling Leaves", "Snowfall", "Rain", "Bubbles", "Fountain", "Confetti", "Blast", "Smoke", "Debris", "Sparks",
    "Dust Puffs"
  };

  const auto project = buildDefaultProject();

  // Positive control: the gallery plays every one of them.
  const auto gallery = effectNamesUsedBy(project, "Particles");
  for (const auto& effect : galleryOnly)
  {
    EXPECT_TRUE(gallery.contains(effect)) << effect;
  }

  for (const auto& scene : sceneNames(project))
  {
    if (scene == "Particles")
    {
      continue;
    }

    SCOPED_TRACE(scene);
    for (const auto& effect : effectNamesUsedBy(project, scene))
    {
      EXPECT_FALSE(galleryOnly.contains(effect)) << effect;
    }
  }
}

TEST(DefaultParticles, TheContactEffectHostsAreStaticSurfacesWhereBodiesLandAndSlide)
{
  const std::vector<std::pair<std::string, std::string>> hosts = {
    { "Ramps", "Floor" }, { "Ramps", "Left Ramp" }, { "Ramps", "Right Ramp" },
    { "Tower Collapse", "Floor" },
    { "Falling Balls", "Floor" },
    { "Terrain Basin", "Terrain Tile 1 1" },
    { "Particles", "Ground" }, { "Particles", "Dust Slide" }
  };

  const auto project = buildDefaultProject();

  // Kicked Dust finishes by itself, so the script has nothing to destroy early.
  EXPECT_TRUE(loadClean(effectBodies(project).at("Kicked Dust")).finiteDuration().has_value());

  for (const auto& [scene, name] : hosts)
  {
    SCOPED_TRACE(scene + " / " + name);
    expectContactHost(sceneNamed(project, scene).at("objects"), name);
  }

  const auto found = contactEffectHosts(project);
  for (const auto& host : found)
  {
    EXPECT_NE(std::find(hosts.begin(), hosts.end(), host), hosts.end())
      << host.first << " has an unlisted ContactEffect host: " << host.second;
  }

  // Positive control: the walk reaches every host.
  EXPECT_EQ(found.size(), hosts.size());
}

TEST(DefaultParticles, TheRampsKeepOnePlayerOneSphereAndOneBlock)
{
  const auto project = buildDefaultProject();
  const auto& objects = sceneNamed(project, "Ramps").at("objects");

  std::vector<std::string> bodies;
  std::vector<std::string> statics;
  for (const auto& object : objects)
  {
    if (!hasComponentOfType(object, "Collider"))
    {
      continue;
    }

    const bool body = hasComponentOfType(object, "RigidBody");
    const bool isPlayer = hasComponentOfType(object, "PlayerController");
    std::string subType;
    for (const auto& component : object.at("components"))
    {
      if (component.at("type") == "Collider")
      {
        subType = component.at("subType").get<std::string>();
      }
    }

    if (!body)
    {
      statics.push_back(object.at("name").get<std::string>());
      continue;
    }

    const glm::vec3 at = positionOf(object);
    const std::string kind = isPlayer ? "player" : subType == "Sphere" ? "sphere" : subType == "Box" ? "block" : "?";
    bodies.push_back(kind + " " + std::to_string(static_cast<int>(at.x)) + " " +
                     std::to_string(static_cast<int>(at.y)) + " " + std::to_string(static_cast<int>(at.z)));
  }

  std::sort(bodies.begin(), bodies.end());
  std::sort(statics.begin(), statics.end());
  EXPECT_EQ(bodies, (std::vector<std::string>{ "block -22 10 -3", "player 5 0 5", "sphere 2 0 3" }));
  EXPECT_EQ(statics, (std::vector<std::string>{ "Floor", "Left Ramp", "Right Ramp" }));
}
TEST(DefaultParticles, TheDustSlideSpawnerDropsBlocksOntoTheHighEndOfTheSlide)
{
  const auto project = buildDefaultProject();
  const auto& objects = sceneNamed(project, "Particles").at("objects");
  const auto& slide = sceneObjectNamed(objects, "Dust Slide");
  const auto& spawner = sceneObjectNamed(objects, "Dust Slide Spawner");

  ASSERT_EQ(spawner.at("scripts").size(), 1u);
  const auto& script = spawner.at("scripts").at(0);
  EXPECT_EQ(script.at("className"), "Spawner");
  EXPECT_EQ(scriptField(script, "m_prefab").at("value"), defaultproject::blockPrefab);
  EXPECT_GT(scriptField(script, "m_interval").at("value").get<float>(), 0.0f);

  // The slide is tilted about z, so its -x end is the high one: the spawner stands over that half, inside the slide's
  // footprint and above its top, and the low end rests on the ground.
  const glm::vec3 slideAt = positionOf(slide);
  const glm::vec3 spawnerAt = positionOf(spawner);
  const glm::vec3 halfExtents = transformVec3(slide, "scale");
  const float tiltDegrees = -transformVec3(slide, "rotation").z;
  const float tilt = glm::radians(tiltDegrees);

  // A block slides only on a slope whose tangent exceeds its friction.
  EXPECT_GT(std::tan(tilt), defaultproject::propFriction);
  EXPECT_LT(spawnerAt.x, slideAt.x);
  EXPECT_GT(spawnerAt.x, slideAt.x - halfExtents.x);
  EXPECT_NEAR(spawnerAt.z, slideAt.z, halfExtents.z);
  const float surfaceAtSpawner =
    slideAt.y + (slideAt.x - spawnerAt.x) * std::tan(tilt) + halfExtents.y / std::cos(tilt);
  EXPECT_GT(spawnerAt.y - surfaceAtSpawner, 1.5f);
  EXPECT_LT(spawnerAt.y - surfaceAtSpawner, 3.0f);

  const float lowEndY = slideAt.y - halfExtents.x * std::sin(tilt) - halfExtents.y * std::cos(tilt);
  const float highEndY = slideAt.y + halfExtents.x * std::sin(tilt) - halfExtents.y * std::cos(tilt);
  EXPECT_NEAR(lowEndY, 0.0f, 0.05f);
  EXPECT_GT(highEndY, lowEndY + 2.0f);
  // The slide is a static object and carries no emitter of its own.
  EXPECT_FALSE(hasComponentOfType(slide, "RigidBody"));
  EXPECT_FALSE(hasComponentOfType(slide, "ParticleEmitter"));
}

TEST(DefaultParticles, EveryNonGalleryEmitterSitsAtItsMotivation)
{
  const std::vector<Motivation> motivations = {
    within("Welcome", "Earth Stardust", "Earth", 0.01f),
    within("Welcome", "Ring Portal Swirl", "Spinner Ring Y", 0.01f),
    onPointLight("Lights and Players", "Cyan Light Twinkles", { 0.0f, 1.0f, 1.0f }),
    onPointLight("Lights and Players", "Red Light Twinkles", { 1.0f, 0.0f, 0.0f }),
    within("Terrain Showcase", "Mouth Torch", "Mouth Torch Post", 2.5f),
    within("Terrain Showcase", "Mouth Torch", "Mouth Torch Light", 3.0f),
    { "Terrain Showcase", "Tunnel Fireflies", expectInsideTheShowcaseTunnel },
    { "Terrain Showcase", "Island Stardust", expectAboveTheShowcaseIsland },
    atTheCaveCamp("Cave Campfire"),
    atTheCaveCamp("Cave Campfire Smoke"),
    within("Terrain Basin", "Cave Campfire Smoke", "Cave Campfire", 2.0f),
    within("Terrain Basin", "Cave Campfire", "Cave Campfire Light", 2.0f)
  };

  const auto project = buildDefaultProject();
  std::set<std::pair<std::string, std::string>> covered;
  for (const auto& motivation : motivations)
  {
    SCOPED_TRACE(motivation.scene + " / " + motivation.emitter);
    const auto& objects = sceneNamed(project, motivation.scene).at("objects");

    size_t found = 0;
    for (const auto& object : objects)
    {
      if (object.at("name") == motivation.emitter && hasComponentOfType(object, "ParticleEmitter"))
      {
        ++found;
        motivation.check(objects, positionOf(object));
      }
    }

    EXPECT_GT(found, 0u);
    covered.insert({ motivation.scene, motivation.emitter });
  }

  for (const auto& scene : sceneNames(project))
  {
    if (scene == "Particles")
    {
      continue;
    }

    for (const auto& object : sceneNamed(project, scene).at("objects"))
    {
      if (hasComponentOfType(object, "ParticleEmitter"))
      {
        EXPECT_TRUE(covered.contains({ scene, object.at("name").get<std::string>() }))
          << scene << " has an emitter without a stated motivation: " << object.at("name");
      }
    }
  }
}

TEST(DefaultParticles, TheCaveCampStandsOnTheTrenchFloorBeforeTheFirstRiser)
{
  const auto campZ = basin::caveCampZ();

  ASSERT_TRUE(campZ.has_value());
  EXPECT_GT(*campZ, basin::caveCampScanStartZ - 10.0f);
  EXPECT_LT(*campZ, basin::caveCampScanEndZ);

  // The trench floor is the arena floor, and the riser is the terrace the camp stands six units short of.
  EXPECT_NEAR(basin::worldGroundY(basin::caveCampX, *campZ), 0.0f, 0.5f);
  EXPECT_GT(std::max(basin::worldGroundY(16.0f, *campZ + 6.0f), basin::worldGroundY(-16.0f, *campZ + 6.0f)), 8.0f);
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
      EXPECT_EQ(object.at("components").size(), hasComponentOfType(object, "AudioSource") ? 3u : 2u);
      EXPECT_TRUE(hasComponentOfType(object, "Transform"));
      EXPECT_FALSE(hasComponentOfType(object, "RigidBody"));
      EXPECT_FALSE(hasComponentOfType(object, "Collider"));
    }
  }

  // Positive control: the walk reaches the emitters.
  EXPECT_GT(emitterObjects, 20u);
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

  const auto missing = uuids::uuid::from_string("00000000-0000-4000-8000-000000000000").value();
  EXPECT_EQ(loaded.assetRegistry.particleEffect(missing), nullptr);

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
