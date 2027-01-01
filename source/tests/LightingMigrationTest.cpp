#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "LightingMigration.h"
#include "ProjectPacker.h"
#include "ProjectSerializer.h"
#include "TestScene.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Environment.h"
#include "objects/components/LightRenderer.h"
#include "objects/components/PostProcessing.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneManager.h"

#include <Protocol.h>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <limits>
#include <memory>
#include <string>

namespace {
  using lightingMigration::LightLevels;

  constexpr float tolerance = 1e-4f;

  const uuids::uuid sunnyUUID = uuids::uuid::from_string("11111111-1111-4111-8111-111111111111").value();
  const uuids::uuid darkUUID = uuids::uuid::from_string("33333333-3333-4333-8333-333333333333").value();
  const uuids::uuid prefabUUID = uuids::uuid::from_string("22222222-2222-4222-8222-222222222222").value();

  // The sun, then a ranged light of diffuse 8 and specular 4 with and without that sun, as converted.
  constexpr LightLevels oldSun{ 0.25f, 0.8f, 0.5f };
  constexpr LightLevels newSun{ 0.050876f, 0.980256f, 0.5f };
  constexpr LightLevels oldLamp{ 0.0f, 8.0f, 4.0f };
  constexpr LightLevels newLampUnderSun{ 0.0f, 10.472703f, 4.0f };
  constexpr LightLevels newLampAlone{ 0.0f, 3.424658f, 1.712329f };

  void expectLevels(const LightLevels& actual, const LightLevels& expected)
  {
    EXPECT_NEAR(actual.ambient, expected.ambient, tolerance);
    EXPECT_NEAR(actual.diffuse, expected.diffuse, tolerance);
    EXPECT_NEAR(actual.specular, expected.specular, tolerance);
  }

  struct Project {
    std::shared_ptr<ComponentRegistry> componentRegistry = std::make_shared<ComponentRegistry>();
    AssetRegistry assets;
    SceneManager scenes;
    ProjectSerializer serializer{ &assets, &scenes, componentRegistry };

    Project()
    {
      registerDataComponents(*componentRegistry);
    }
  };

  std::shared_ptr<Object> addObject(ObjectManager& manager, const std::string& name,
                                    const std::shared_ptr<Component>& component)
  {
    auto object = std::make_shared<Object>(name);
    manager.addObject(object);
    object->addComponent(component);

    return object;
  }

  std::shared_ptr<LightRenderer> light(const LightType type, const LightLevels& levels, const float range)
  {
    auto renderer = std::make_shared<LightRenderer>(glm::vec3(1.0f), levels.ambient, levels.diffuse, levels.specular);
    renderer->setLightType(type);
    renderer->setRange(range);

    return renderer;
  }

  void addSurroundings(ObjectManager& manager)
  {
    const auto environment = std::make_shared<Environment>();
    FogSettings fog;
    fog.density = 0.02f;
    environment->setFog(fog);
    addObject(manager, "Sky", environment);

    const auto postProcessing = std::make_shared<PostProcessing>();
    PostEffects effects;
    effects.exposureEv = 1.5f;
    effects.bloomThreshold = 0.5f;
    postProcessing->setEffects(effects);
    addObject(manager, "Look", postProcessing);
  }

  void addPrefab(Project& project)
  {
    ObjectManager scratch(project.componentRegistry);
    const auto root = addObject(scratch, "Lamp", light(LightType::point, oldLamp, 20.0f));
    project.assets.registerAsset({ .uuid = prefabUUID, .type = AssetType::Prefab, .path = "Lamp",
                                   .body = root->serialize().dump() });
  }

  // A scene with a sun and one without, and a lamp prefab, as a version-1 file holds them.
  nlohmann::json savedAsVersionOne()
  {
    Project source;
    const auto sunny = std::make_shared<SceneAsset>(sunnyUUID, "Sunny", source.componentRegistry);
    ObjectManager& objects = *sunny->getObjectManager();
    addObject(objects, "Sun", light(LightType::directional, oldSun, 0.0f));
    addObject(objects, "Lamp", light(LightType::spot, oldLamp, 20.0f));
    addSurroundings(objects);

    const auto box = std::make_shared<BoxCollider>();
    box->setPosition({ 1.0f, 2.0f, 3.0f });
    fixtures::transformOf(addObject(objects, "Box", box))->setScale({ 2.0f, 2.0f, 2.0f });
    source.scenes.addScene(sunny);

    const auto dark = std::make_shared<SceneAsset>(darkUUID, "Dark", source.componentRegistry);
    addObject(*dark->getObjectManager(), "Lamp", light(LightType::point, oldLamp, 20.0f));
    source.scenes.addScene(dark);

    addPrefab(source);

    auto json = source.serializer.serialize();
    json["formatVersion"] = 1;

    return json;
  }

  std::shared_ptr<Object> objectIn(const Project& project, const uuids::uuid& scene, const std::string& name)
  {
    for (const auto& object : project.scenes.getScene(scene)->getObjectManager()->getAllObjects())
    {
      if (object->getName() == name)
      {
        return object;
      }
    }

    ADD_FAILURE() << "no object named " << name;

    return nullptr;
  }

  LightLevels levelsOf(const std::shared_ptr<Object>& object)
  {
    const auto renderer = object->getComponent<LightRenderer>(ComponentType::lightRenderer);

    return { renderer->getAmbient(), renderer->getDiffuse(), renderer->getSpecular() };
  }

  LightLevels prefabLevels(const Project& project)
  {
    ObjectManager scratch(project.componentRegistry);

    return levelsOf(scratch.restoreSubtree(project.assets.getPrefabBody(prefabUUID), nullptr, 0));
  }

  void expectConverted(const Project& project)
  {
    expectLevels(levelsOf(objectIn(project, sunnyUUID, "Sun")), newSun);
    expectLevels(levelsOf(objectIn(project, sunnyUUID, "Lamp")), newLampUnderSun);
    expectLevels(levelsOf(objectIn(project, darkUUID, "Lamp")), newLampAlone);
    expectLevels(prefabLevels(project), newLampUnderSun);

    const auto sky = objectIn(project, sunnyUUID, "Sky");
    EXPECT_NEAR(sky->getComponent<Environment>(ComponentType::environment)->getFog().density, 0.013f, tolerance);
    const auto look = objectIn(project, sunnyUUID, "Look");
    const auto effects = look->getComponent<PostProcessing>(ComponentType::postProcessing)->getEffects();
    EXPECT_NEAR(effects.exposureEv, 3.3f, tolerance);
    EXPECT_NEAR(effects.bloomThreshold, 0.214041f, tolerance);
  }

  void expectAsAuthored(const Project& project)
  {
    expectLevels(levelsOf(objectIn(project, sunnyUUID, "Sun")), oldSun);
    expectLevels(levelsOf(objectIn(project, sunnyUUID, "Lamp")), oldLamp);
    expectLevels(levelsOf(objectIn(project, darkUUID, "Lamp")), oldLamp);
    expectLevels(prefabLevels(project), oldLamp);

    const auto sky = objectIn(project, sunnyUUID, "Sky");
    EXPECT_NEAR(sky->getComponent<Environment>(ComponentType::environment)->getFog().density, 0.02f, tolerance);
  }

  glm::vec3 boxOffset(const Project& project)
  {
    const auto box = objectIn(project, sunnyUUID, "Box");

    return box->getComponent<BoxCollider>(ComponentType::collider)->getLocalPosition();
  }
}

TEST(LightingMigration, ALevelDecodesFromSrgbAboveOneToo)
{
  EXPECT_NEAR(lightingMigration::toLinear(0.02f), 0.02f / 12.92f, 1e-6f);
  EXPECT_NEAR(lightingMigration::toLinear(0.5f), 0.214041f, tolerance);
  EXPECT_NEAR(lightingMigration::toLinear(1.0f), 1.0f, tolerance);
  EXPECT_GT(lightingMigration::toLinear(2.0f), 4.0f);
}

TEST(LightingMigration, AnUnboundedLightMatchesASurfaceItLights)
{
  expectLevels(lightingMigration::convertUnboundedLight(oldSun), newSun);
}

TEST(LightingMigration, ARangedLightsDiffuseDependsOnTheSunUnderIt)
{
  expectLevels(lightingMigration::convertRangedLight(oldLamp, 0.25f), newLampUnderSun);
  expectLevels(lightingMigration::convertRangedLight(oldLamp, 0.0f), newLampAlone);
  expectLevels(lightingMigration::convertRangedLight({ 0.2f, 0.4f, 0.5f }, 0.0f), { 0.030034f, 0.232991f, 0.291238f });
}

TEST(LightingMigration, ALightThatGivesNothingOrHoldsABadValueIsLeftAlone)
{
  constexpr float nan = std::numeric_limits<float>::quiet_NaN();
  constexpr float huge = std::numeric_limits<float>::max();

  expectLevels(lightingMigration::convertRangedLight({ 0.0f, 0.0f, 0.75f }, 0.25f), { 0.0f, 0.0f, 0.75f });
  expectLevels(lightingMigration::convertUnboundedLight({ 0.0f, 0.0f, 0.75f }), { 0.0f, 0.0f, 0.75f });

  for (const auto& convert : { lightingMigration::convertUnboundedLight,
                               +[](const LightLevels& levels) {
                                 return lightingMigration::convertRangedLight(levels, 0.25f);
                               } })
  {
    expectLevels(convert({ -0.5f, 0.8f, 0.5f }), { -0.5f, 0.8f, 0.5f });
    expectLevels(convert({ 0.2f, -1.0f, 0.5f }), { 0.2f, -1.0f, 0.5f });
    EXPECT_EQ(convert({ 0.2f, nan, 0.5f }).ambient, 0.2f);

    const auto large = convert({ 0.0f, huge, 0.5f });
    EXPECT_TRUE(std::isfinite(large.ambient) && std::isfinite(large.diffuse) && std::isfinite(large.specular));
  }

  // A bad sun counts as none.
  expectLevels(lightingMigration::convertRangedLight(oldLamp, nan), newLampAlone);
}

TEST(LightingMigration, FogExposureAndBloomConvertWithinTheirRanges)
{
  constexpr float infinity = std::numeric_limits<float>::infinity();

  EXPECT_NEAR(lightingMigration::convertFogDensity(0.02f), 0.013f, 1e-6f);
  EXPECT_EQ(lightingMigration::convertFogDensity(0.0f), 0.0f);
  EXPECT_EQ(lightingMigration::convertFogDensity(-1.0f), -1.0f);

  EXPECT_NEAR(lightingMigration::convertExposureEv(1.0f), 2.2f, 1e-6f);
  EXPECT_NEAR(lightingMigration::convertExposureEv(-2.0f), -4.4f, 1e-6f);
  EXPECT_EQ(lightingMigration::convertExposureEv(8.0f), postProcessing::maxExposureEv);
  EXPECT_EQ(lightingMigration::convertExposureEv(-8.0f), postProcessing::minExposureEv);
  EXPECT_EQ(lightingMigration::convertExposureEv(infinity), infinity);

  EXPECT_NEAR(lightingMigration::convertBloomThreshold(0.5f), 0.214041f, tolerance);
  EXPECT_EQ(lightingMigration::convertBloomThreshold(1.0f), 1.0f);
  EXPECT_EQ(lightingMigration::convertBloomThreshold(3.0f), 3.0f);
  EXPECT_EQ(lightingMigration::convertBloomThreshold(-1.0f), -1.0f);
}

TEST(LightingMigration, AVersionOneProjectConvertsItsScenesAndPrefabsOnLoad)
{
  Project loaded;
  loaded.serializer.deserialize(savedAsVersionOne());

  expectConverted(loaded);
  EXPECT_EQ(boxOffset(loaded), glm::vec3(1.0f, 2.0f, 3.0f));
}

TEST(LightingMigration, AProjectWithoutAVersionGetsBothConversions)
{
  auto json = savedAsVersionOne();
  json.erase("formatVersion");

  Project loaded;
  loaded.serializer.deserialize(json);

  expectConverted(loaded);
  EXPECT_NE(boxOffset(loaded), glm::vec3(1.0f, 2.0f, 3.0f));
}

TEST(LightingMigration, SavingAndLoadingAgainConvertsOnlyOnce)
{
  Project first;
  first.serializer.deserialize(savedAsVersionOne());
  const auto resaved = first.serializer.serialize();
  ASSERT_EQ(resaved.at("formatVersion"), 2);

  Project second;
  second.serializer.deserialize(resaved);

  expectConverted(second);
}

TEST(LightingMigration, ACurrentProjectIsLeftAlone)
{
  auto json = savedAsVersionOne();
  json["formatVersion"] = projectFormatVersion;

  Project loaded;
  loaded.serializer.deserialize(json);

  expectAsAuthored(loaded);
}

TEST(LightingMigration, ASnapshotIsNeverConverted)
{
  auto json = savedAsVersionOne();
  json["formatVersion"] = projectFormatVersion;
  Project source;
  source.serializer.deserialize(json);

  net::Message message(net::MessageType::undefined);
  ProjectPacker(&source.assets, &source.scenes, source.componentRegistry, nullptr).pack(message);
  Project view;
  ProjectPacker(&view.assets, &view.scenes, view.componentRegistry, nullptr).unpack(message);

  expectAsAuthored(view);
}
