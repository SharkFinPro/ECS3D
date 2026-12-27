#include <gtest/gtest.h>

#include "DefaultProject.h"
#include "DefaultProjectParts.h"
#include "DefaultWelcomeTestHelpers.h"
#include "SceneLightingCheck.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Environment.h"
#include "objects/components/HingeJoint.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/Collider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneManager.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <regex>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace welcometest;

namespace {
  // Class name -> exposed field name -> C# type name.
  using ClassFields = std::map<std::string, std::map<std::string, std::string>>;

  std::string fileText(const std::filesystem::path& path)
  {
    std::ifstream stream(path);

    return std::string((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
  }

  // Adds the classes of one file and the [ExposeToEditor] fields declared after each. Further attribute
  // lists between [ExposeToEditor] and the field, such as [PrefabReference], are skipped.
  void parseScriptFile(const std::string& text, ClassFields& classes)
  {
    const std::regex classPattern(R"(\bclass\s+(\w+))");
    const std::regex fieldPattern(
      R"(\[ExposeToEditor[^\]]*\](?:\s*\[[^\]]*\])*\s*(?:public|private|protected|internal)?\s*([\w<>]+)\s+(\w+))");

    std::vector<std::pair<size_t, std::string>> declared;
    for (std::sregex_iterator it(text.begin(), text.end(), classPattern), end; it != end; ++it)
    {
      declared.emplace_back(static_cast<size_t>(it->position()), (*it)[1].str());
      classes[(*it)[1].str()];
    }

    for (std::sregex_iterator it(text.begin(), text.end(), fieldPattern), end; it != end; ++it)
    {
      const auto position = static_cast<size_t>(it->position());
      const std::string* owner = nullptr;
      for (const auto& [at, name] : declared)
      {
        if (at < position)
        {
          owner = &name;
        }
      }

      if (owner)
      {
        classes[*owner][(*it)[2].str()] = (*it)[1].str();
      }
    }
  }

  ClassFields shippedScriptClasses()
  {
    const auto root = std::filesystem::path(ECS3D_SOURCE_DIR) / "source" / "libs" / "scripting" / "UserScripts";

    ClassFields classes;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root))
    {
      if (entry.path().extension() == ".cs")
      {
        parseScriptFile(fileText(entry.path()), classes);
      }
    }

    return classes;
  }

  // The wire type tag a C# field type is exposed as.
  std::string tagOf(const std::string& csType)
  {
    return csType == "Vector3" ? "vector3" : csType;
  }

  void collectScripts(const nlohmann::json& object, std::vector<nlohmann::json>& scripts)
  {
    if (object.contains("scripts"))
    {
      for (const auto& script : object.at("scripts"))
      {
        scripts.push_back(script);
      }
    }

    if (object.contains("children"))
    {
      for (const auto& child : object.at("children"))
      {
        collectScripts(child, scripts);
      }
    }
  }

  void collectAssetReferences(const nlohmann::json& object, std::vector<std::string>& uuids)
  {
    for (const auto& component : object.at("components"))
    {
      for (const char* key : { "modelUUID", "textureUUID", "specularMapUUID", "sourceModel", "clip" })
      {
        if (component.contains(key) && !component.at(key).get<std::string>().empty())
        {
          uuids.push_back(component.at(key).get<std::string>());
        }
      }
    }

    for (const auto& child : object.at("children"))
    {
      collectAssetReferences(child, uuids);
    }
  }

  std::set<std::string> assetUuids(const nlohmann::json& project)
  {
    std::set<std::string> uuids;
    for (const char* list : { "models", "textures", "audio", "prefabs", "scripts", "particleEffects" })
    {
      for (const auto& asset : project.at("assets").at(list))
      {
        uuids.insert(asset.at("uuid").get<std::string>());
      }
    }

    return uuids;
  }

  size_t countNamed(const nlohmann::json& objects, const std::string& name)
  {
    size_t count = 0;
    for (const auto& object : objects)
    {
      count += object.at("name") == name ? 1 : 0;
      count += countNamed(object.at("children"), name);
    }

    return count;
  }

  std::vector<nlohmann::json> scriptsOf(const nlohmann::json& project)
  {
    std::vector<nlohmann::json> scripts;
    const auto& welcome = sceneNamed(project, "Welcome");
    for (const auto& object : welcome.at("objects"))
    {
      collectScripts(object, scripts);
    }

    for (const auto& script : welcome.at("scripts"))
    {
      scripts.push_back(script);
    }

    for (const auto& object : sceneNamed(project, "Particles").at("objects"))
    {
      collectScripts(object, scripts);
    }

    for (const auto& prefab : project.at("assets").at("prefabs"))
    {
      collectScripts(prefab.at("body"), scripts);
    }

    return scripts;
  }

  void expectFieldMatches(const nlohmann::json& field, const std::map<std::string, std::string>& declared,
                          const std::set<std::string>& known)
  {
    const std::regex uuidPattern(R"([0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12})");
    const auto name = field.at("name").get<std::string>();
    SCOPED_TRACE(name);

    ASSERT_TRUE(declared.contains(name));
    EXPECT_EQ(field.at("type"), tagOf(declared.at(name)));

    if (field.at("value").is_string() && std::regex_match(field.at("value").get<std::string>(), uuidPattern))
    {
      EXPECT_TRUE(known.contains(field.at("value").get<std::string>())) << "not an asset or prefab uuid";
    }
  }
}

TEST(DefaultWelcome, IsTheFirstAndCurrentSceneAndTheOthersAreRenamed)
{
  const auto project = buildDefaultProject();
  const auto& scenes = project.at("assets").at("scenes");

  ASSERT_EQ(scenes.size(), 8u);
  EXPECT_EQ(scenes.at(0).at("name"), "Welcome");
  EXPECT_EQ(project.at("currentSceneUUID"), scenes.at(0).at("uuid"));

  std::vector<std::string> names;
  for (const auto& scene : scenes)
  {
    names.push_back(scene.at("name").get<std::string>());
  }

  for (const char* name : { "Lights and Players", "Ramps", "Tower Collapse", "Falling Balls", "Terrain Showcase",
                            "Terrain Basin", "Particles" })
  {
    EXPECT_NE(std::find(names.begin(), names.end(), name), names.end()) << name;
  }

  for (const char* gone : { "Scene 1", "Scene 2", "Scene 3" })
  {
    EXPECT_EQ(std::find(names.begin(), names.end(), gone), names.end()) << gone;
  }

  LoadedProject loaded;
  load(loaded, project);
  ASSERT_NE(loaded.sceneManager.getCurrentScene(), nullptr);
  EXPECT_EQ(loaded.sceneManager.getCurrentScene()->getName(), "Welcome");
}

TEST(DefaultWelcome, EveryScriptClassAndFieldItNamesIsShipped)
{
  const auto classes = shippedScriptClasses();
  ASSERT_TRUE(classes.contains("Spinner"));
  ASSERT_TRUE(classes.at("Spinner").contains("m_degreesPerSecond"));
  ASSERT_FALSE(classes.at("Spinner").contains("m_noSuchField"));
  EXPECT_EQ(classes.at("Spinner").at("m_axis"), "Vector3");

  const auto project = buildDefaultProject();
  const auto known = assetUuids(project);
  const auto scripts = scriptsOf(project);

  // Positive control: the Welcome scene really uses scripts.
  EXPECT_GT(scripts.size(), 15u);

  for (const auto& script : scripts)
  {
    const auto className = script.at("className").get<std::string>();
    SCOPED_TRACE(className);
    ASSERT_TRUE(classes.contains(className));

    for (const auto& field : script.at("fields"))
    {
      expectFieldMatches(field, classes.at(className), known);
    }
  }
}

TEST(DefaultWelcome, ObjectsScriptsLookUpByNameExistOnce)
{
  const auto project = buildDefaultProject();
  const auto& objects = sceneNamed(project, "Welcome").at("objects");

  for (const char* name : { "Earth", "LaserMarker", "Sun" })
  {
    EXPECT_EQ(countNamed(objects, name), 1u) << name;
  }

  // Positive control for the counter: the tower has many blocks of one name.
  EXPECT_EQ(countNamed(objects, "Tower Block"), 24u);
}

namespace {
  const nlohmann::json& lightOf(const nlohmann::json& object)
  {
    for (const auto& component : object.at("components"))
    {
      if (component.at("type") == "LightRenderer")
      {
        return component;
      }
    }

    throw std::runtime_error(object.at("name").get<std::string>() + " has no LightRenderer");
  }

  const nlohmann::json& objectNamedIn(const nlohmann::json& objects, const std::string& name)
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

  glm::vec3 vec3At(const nlohmann::json& value)
  {
    return { value.at(0).get<float>(), value.at(1).get<float>(), value.at(2).get<float>() };
  }

  // The renderer's falloff for a ranged light.
  float attenuation(const float distance, const float range)
  {
    const float ratio = distance / range;
    const float window = std::clamp(1.0f - ratio * ratio * ratio * ratio, 0.0f, 1.0f);

    return window * window / (distance * distance + 1.0f);
  }
}

TEST(DefaultWelcome, LightingIsADirectionalSunPlusRangedAccents)
{
  const auto project = buildDefaultProject();
  const auto& objects = sceneNamed(project, "Welcome").at("objects");

  const auto tally = lightingcheck::expectSunRig(objects);
  EXPECT_EQ(tally.point, 3);
  EXPECT_EQ(tally.spot, 0);
}

TEST(DefaultWelcome, TheSunStartsOnItsArcAimedAtTheArcCenter)
{
  const auto project = buildDefaultProject();
  const auto& sun = objectNamedIn(sceneNamed(project, "Welcome").at("objects"), "Sun");

  const auto position = vec3At(sun.at("components").at(0).at("position"));
  const auto direction = vec3At(lightOf(sun).at("direction"));

  EXPECT_NEAR(glm::length(position), 40.0f, 1e-3f);
  EXPECT_NEAR(glm::length(direction), 1.0f, 1e-4f);
  EXPECT_NEAR(glm::distance(direction, glm::normalize(-position)), 0.0f, 1e-4f);
  EXPECT_EQ(lightOf(sun).at("lightType").get<std::string>(), "directional");
  EXPECT_GT(lightOf(sun).at("shadowDistance").get<float>(), 1.0f);
}

// DayNightCycle only changes the sky of an Environment on the light it moves.
TEST(DefaultWelcome, OnlyTheSunCarriesTheEnvironmentTheDayNightCycleDrives)
{
  const auto project = buildDefaultProject();
  const auto& objects = sceneNamed(project, "Welcome").at("objects");

  std::vector<std::string> owners;
  for (const auto& object : objects)
  {
    for (const auto& component : object.at("components"))
    {
      if (component.at("type") == "Environment")
      {
        owners.push_back(object.at("name").get<std::string>());
      }
    }
  }

  EXPECT_EQ(owners, std::vector<std::string>{ "Sun" });
}

// DayNightCycle's fog multipliers have nothing to scale without a density.
TEST(DefaultWelcome, TheSunsEnvironmentLoadsWithALightHaze)
{
  const auto project = buildDefaultProject();
  const auto& sun = objectNamedIn(sceneNamed(project, "Welcome").at("objects"), "Sun");

  Environment environment;
  for (const auto& component : sun.at("components"))
  {
    if (component.at("type") == "Environment")
    {
      environment.loadFromJSON(component);
    }
  }

  EXPECT_GT(environment.getFog().density, 0.0f);
}

// The sun adds no diffuse light below the horizon, so ambient times color is all that shows away from the accents.
TEST(DefaultWelcome, NightKeepsAFaintAmbientFill)
{
  const auto project = buildDefaultProject();

  std::map<std::string, nlohmann::json> fields;
  for (const auto& script : sceneNamed(project, "Welcome").at("scripts"))
  {
    if (script.at("className") == "DayNightCycle")
    {
      for (const auto& field : script.at("fields"))
      {
        fields.emplace(field.at("name").get<std::string>(), field.at("value"));
      }
    }
  }

  ASSERT_TRUE(fields.contains("m_nightAmbient"));
  ASSERT_TRUE(fields.contains("m_nightColor"));

  const float ambient = fields.at("m_nightAmbient").get<float>();
  const auto fill = ambient * vec3At(fields.at("m_nightColor"));
  for (int channel = 0; channel < 3; ++channel)
  {
    EXPECT_GE(fill[channel], 0.08f) << "channel " << channel;
    EXPECT_LE(fill[channel], 0.25f) << "channel " << channel;
  }

  // Below the starter's day ambient, so the ground still darkens as the sun sets.
  EXPECT_LT(ambient, 0.3f);
}

TEST(DefaultWelcome, EachAccentLightsTheGroundAtAboutHalfToFullBrightness)
{
  const auto project = buildDefaultProject();
  const auto& objects = sceneNamed(project, "Welcome").at("objects");

  for (const char* name : { "Light Red", "Light Green", "Light Blue" })
  {
    SCOPED_TRACE(name);
    const auto& accent = objectNamedIn(objects, name);
    const auto& light = lightOf(accent);
    const float height = vec3At(accent.at("components").at(0).at("position")).y;

    EXPECT_EQ(light.at("lightType").get<std::string>(), "point");
    EXPECT_LE(light.at("diffuse").get<float>(), 100.0f);

    const float lit = light.at("diffuse").get<float>() * attenuation(height, light.at("range").get<float>());
    EXPECT_GT(lit, 0.6f);
    EXPECT_LT(lit, 1.0f);
  }

  // Positive control for the falloff: it is steep and zero at the range.
  EXPECT_NEAR(attenuation(5.0f, 1000.0f), 1.0f / 26.0f, 1e-3f);
  EXPECT_FLOAT_EQ(attenuation(30.0f, 30.0f), 0.0f);
}

TEST(DefaultWelcome, EveryAssetItReferencesIsRegistered)
{
  const auto project = buildDefaultProject();
  const auto known = assetUuids(project);

  std::vector<std::string> references;
  for (const auto& object : sceneNamed(project, "Welcome").at("objects"))
  {
    collectAssetReferences(object, references);
  }

  EXPECT_GT(references.size(), 100u);
  for (const auto& reference : references)
  {
    EXPECT_TRUE(known.contains(reference)) << reference;
  }

  // Positive control for the lookup.
  EXPECT_FALSE(known.contains("00000000-0000-4000-8000-000000000000"));
}

TEST(DefaultWelcome, TheGroundIsSixteenTilesCoveringTheFloor)
{
  LoadedProject loaded;
  load(loaded, buildDefaultProject());
  const auto ground = objectNamed(*loaded.sceneManager.getCurrentScene()->getObjectManager(), "Ground");
  ASSERT_NE(ground, nullptr);
  ASSERT_EQ(ground->getChildren().size(), 16u);

  std::set<std::pair<float, float>> centers;
  float low = 1000.0f;
  float high = -1000.0f;
  for (const auto& tile : ground->getChildren())
  {
    const auto transform = fixtures::transformOf(tile);
    fixtures::expectNear("tile scale", transform->getScale(), glm::vec3(10.0f, 1.0f, 10.0f), 1e-4f);

    const auto position = transform->getPosition();
    EXPECT_NEAR(position.y, 0.0f, 1e-4f);
    centers.insert({ std::round(position.x), std::round(position.z) });
    low = std::min({ low, position.x - 10.0f, position.z - 10.0f });
    high = std::max({ high, position.x + 10.0f, position.z + 10.0f });
  }

  EXPECT_EQ(centers.size(), 16u);
  EXPECT_NEAR(low, -40.0f, 1e-3f);
  EXPECT_NEAR(high, 40.0f, 1e-3f);
}

namespace {
  // The tire cylinder's own y axis is the hinge axis, so the tire spins about the axle it is drawn on.
  void expectOneTireOnItsHingeAxis(const Object& wheel, const HingeJoint& joint)
  {
    const auto hingeAxis =
      wheel.getComponent<Transform>(ComponentType::transform)->getOrientation() * joint.getAxis();
    size_t visuals = 0;
    for (const auto& child : wheel.getChildren())
    {
      if (child->getName() == "Wheel Visual")
      {
        const auto cylinderAxis =
          child->getComponent<Transform>(ComponentType::transform)->getOrientation() * glm::vec3(0.0f, 1.0f, 0.0f);
        EXPECT_GT(std::abs(glm::dot(glm::normalize(hingeAxis), glm::normalize(cylinderAxis))),
                  std::cos(glm::radians(1.0f)));
        ++visuals;
      }
    }

    EXPECT_EQ(visuals, 1u);
  }
}

TEST(DefaultWelcome, TheCartHoldsItsChassisAndFourHingedWheelsUnderABodylessRoot)
{
  LoadedProject loaded;
  load(loaded, buildDefaultProject());
  const auto& objectManager = *loaded.sceneManager.getCurrentScene()->getObjectManager();

  const auto cart = objectNamed(objectManager, "Cart");
  ASSERT_NE(cart, nullptr);
  EXPECT_NE(cart->getComponent<Transform>(ComponentType::transform), nullptr);
  EXPECT_EQ(cart->getComponent<RigidBody>(ComponentType::rigidBody), nullptr);
  EXPECT_EQ(cart->getComponent<Collider>(ComponentType::collider), nullptr);

  const auto chassis = objectNamed(objectManager, "Chassis");
  ASSERT_NE(chassis, nullptr);
  EXPECT_EQ(chassis->getParent(), cart);
  EXPECT_NE(chassis->getComponent<RigidBody>(ComponentType::rigidBody), nullptr);
  EXPECT_NE(chassis->getComponent<Collider>(ComponentType::collider), nullptr);

  std::set<std::string> wheelNames;
  for (const auto& wheel : cart->getChildren())
  {
    if (wheel == chassis)
    {
      continue;
    }

    SCOPED_TRACE(wheel->getName());
    wheelNames.insert(wheel->getName());
    EXPECT_NE(wheel->getComponent<RigidBody>(ComponentType::rigidBody), nullptr);

    const auto joint = wheel->getComponent<HingeJoint>(ComponentType::hingeJoint);
    ASSERT_NE(joint, nullptr);

    const auto tire =
      std::dynamic_pointer_cast<CylinderCollider>(wheel->getComponent<Collider>(ComponentType::collider));
    ASSERT_NE(tire, nullptr);
    EXPECT_NEAR(tire->getRadius(), 0.5f, 1e-4f);
    EXPECT_NEAR(tire->getHalfHeight(), 0.15f, 1e-4f);
    const auto hingeAxis =
      wheel->getComponent<Transform>(ComponentType::transform)->getOrientation() * joint->getAxis();
    EXPECT_NEAR(std::abs(glm::dot(glm::normalize(tire->getAxis()), glm::normalize(hingeAxis))), 1.0f, 1e-4f);
    EXPECT_EQ(joint->getConnectedObject(), chassis->getUUID());
    EXPECT_GT(joint->getBearingDamping(), 0.0f);
    EXPECT_NEAR(glm::length(joint->getAnchor()), 0.0f, 1e-6f);
    EXPECT_NEAR(glm::length(joint->getAxis()), 1.0f, 1e-5f);

    expectOneTireOnItsHingeAxis(*wheel, *joint);
  }

  EXPECT_EQ(wheelNames, (std::set<std::string>{ "Wheel Front Left", "Wheel Front Right", "Wheel Rear Left",
                                                "Wheel Rear Right" }));
  EXPECT_EQ(cart->getChildren().size(), 5u);
}

TEST(DefaultWelcome, TheCartsVisualPartsAreOnlyModelsAndTheTiresShowACheckerTexture)
{
  const auto project = buildDefaultProject();
  const auto known = assetUuids(project);
  const auto& cart = objectNamedIn(sceneNamed(project, "Welcome").at("objects"), "Cart");

  size_t axles = 0;
  size_t tires = 0;
  for (const auto& part : cart.at("children"))
  {
    for (const auto& visual : part.at("children"))
    {
      const auto name = visual.at("name").get<std::string>();
      SCOPED_TRACE(name);
      axles += name == "Axle" ? 1 : 0;
      tires += name == "Wheel Visual" ? 1 : 0;
      EXPECT_TRUE(visual.at("children").empty());

      std::set<std::string> types;
      for (const auto& component : visual.at("components"))
      {
        types.insert(component.at("type").get<std::string>());
      }

      EXPECT_EQ(types, (std::set<std::string>{ "Transform", "ModelRenderer" }));

      if (name == "Wheel Visual")
      {
        EXPECT_EQ(visual.at("components").at(1).at("textureUUID"), defaultproject::checkerOrangeTexture);
      }
    }
  }

  EXPECT_EQ(axles, 2u);
  EXPECT_EQ(tires, 4u);

  std::vector<std::string> references;
  collectAssetReferences(cart, references);
  EXPECT_GT(references.size(), 12u);
  for (const auto& reference : references)
  {
    EXPECT_TRUE(known.contains(reference)) << reference;
  }
}
