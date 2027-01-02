#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "DefaultProject.h"
#include "NewUuid.h"
#include "ProjectCheckCommand.h"
#include "ProjectChecker.h"
#include "ProjectCheckerFixtures.h"
#include "ProjectSchema.h"
#include "ProjectSerializer.h"
#include "assets/AssetRegistry.h"
#include "objects/components/Component.h"
#include "objects/components/collisions/StaticMeshCollider.h"
#include "scenes/SceneManager.h"

#include <nlohmann/json.hpp>
#include <uuid.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <random>
#include <regex>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>

namespace
{
  using namespace projectCheckerFixtures;

  constexpr const char* sceneUuid = "11111111-1111-4111-8111-111111111111";
  constexpr const char* objectUuid = "22222222-2222-4222-8222-222222222222";

  json component(const std::string& name)
  {
    return registry()->create(name)->serialize();
  }

  json projectWith(const json& components)
  {
    const json object = { { "uuid", objectUuid }, { "name", "Thing" }, { "components", components },
                          { "scripts", json::array() } };
    const json scene = { { "uuid", sceneUuid }, { "name", "Main" }, { "objects", json::array({ object }) } };

    return { { "formatVersion", 1 }, { "currentSceneUUID", sceneUuid },
             { "assets", { { "scenes", json::array({ scene }) } } } };
  }

  // True when one problem at a path ending in `path` says `message`.
  bool reports(const ProjectProblems& problems, const std::string& path, const std::string& message,
               const bool warning = false)
  {
    return std::ranges::any_of(problems, [&](const ProjectProblem& problem) {
      return problem.path.ends_with(path) && problem.message.find(message) != std::string::npos
             && problem.warning == warning;
    });
  }

  std::string freshId()
  {
    return uuids::to_string(newUuid());
  }

  json fileRecord(const std::string& path, const std::string& uuid = freshId())
  {
    return { { "uuid", uuid }, { "filePath", path } };
  }

  // A project whose scene has one script with one string field.
  json projectWithField(const std::string& value)
  {
    json document = projectWith(json::array());
    const json field = { { "name", "m_x" }, { "type", "string" }, { "value", value } };
    document["assets"]["scenes"][0]["scripts"] = json::array(
      { { { "className", "A" }, { "fields", json::array({ field }) } } });
    return document;
  }

  json projectWithPrefab(const json& body)
  {
    json document = projectWith(json::array());
    document["assets"]["prefabs"] = { { { "uuid", freshId() }, { "name", "P" }, { "body", body } } };
    return document;
  }

  json prefabBody(const json& components)
  {
    return { { "uuid", freshId() }, { "name", "P" }, { "components", components }, { "scripts", json::array() } };
  }

  std::string sourceName(const std::string& component)
  {
    const bool collider = component == "Box" || component == "Sphere" || component == "Capsule"
                          || component == "Cylinder" || component == "ConvexMesh";
    if (collider)
    {
      return "collisions/" + component + "Collider.cpp";
    }

    if (component == "StaticMesh")
    {
      return "collisions/StaticMeshCollider.cpp";
    }

    return component == "Terrain" ? "collisions/Terrain.cpp" : component + ".cpp";
  }
}

TEST(ProjectChecker, EveryRegisteredComponentAsSerializedChecksClean)
{
  for (const auto& name : registry()->registeredNames())
  {
    const auto problems = check(json::parse(projectWith(json::array({ component(name) })).dump()));

    // A new ConvexMesh or script has no class name or asset to point at.
    if (name != "Script")
    {
      EXPECT_TRUE(problems.empty()) << name << "\n" << describe(problems);
    }
  }
}

TEST(ProjectChecker, KnowsEveryKeyAComponentLoaderReads)
{
  const std::regex keyRead(R"re((?:componentData|data)(?:\.(?:at|contains|find|value)\(|, )"(\w+)")re");
  int found = 0;

  for (const auto& name : registry()->registeredNames())
  {
    const auto file = sourceDir / "libs" / "data" / "objects" / "components" / sourceName(name);
    const std::string source = readText(file);
    ASSERT_FALSE(source.empty()) << file.string();

    for (std::sregex_iterator match(source.begin(), source.end(), keyRead), end; match != end; ++match)
    {
      json data = component(name);
      const std::string key = (*match)[1].str();
      if (!data.contains(key))
      {
        data[key] = true;
        const auto problems = check(projectWith(json::array({ data })));
        EXPECT_FALSE(reports(problems, "." + key, "unknown key")) << name << " reads " << key;
      }

      ++found;
    }
  }

  EXPECT_GE(found, 60);
}

TEST(ProjectChecker, SuggestsTheKeyAMisspellingMeans)
{
  json camera = component("Camera");
  camera["fieldOfView"] = 60.0;
  json sphere = component("Sphere");
  sphere["radiuss"] = 2.0;

  const auto problems = check(projectWith(json::array({ camera, sphere })));

  EXPECT_TRUE(reports(problems, "components[0].fieldOfView", "did you mean 'fov'?")) << describe(problems);
  EXPECT_TRUE(reports(problems, "components[1].radiuss", "did you mean 'radius'?")) << describe(problems);
  EXPECT_EQ(projectSchema::suggestKey("banana", { "mass", "fov" }), "");
}

TEST(ProjectChecker, ReportsWrongTypesAndMissingKeys)
{
  json body = component("RigidBody");
  body["mass"] = "heavy";
  body.erase("friction");
  json transform = component("Transform");
  transform["position"] = { 1, 2 };
  json light = component("LightRenderer");
  light["lightType"] = "laser";

  const auto problems = check(projectWith(json::array({ body, transform, light })));

  EXPECT_TRUE(reports(problems, "components[0].mass", "expected a number")) << describe(problems);
  EXPECT_TRUE(reports(problems, "components[0].friction", "missing required key")) << describe(problems);
  EXPECT_TRUE(reports(problems, "components[1].position", "expected 3 numbers")) << describe(problems);
  EXPECT_TRUE(reports(problems, "components[2]", "unknown lightType")) << describe(problems);
}

TEST(ProjectChecker, ReportsUnknownAndRepeatedComponents)
{
  json unknown = component("Box");
  unknown["subType"] = "Boxx";

  const auto problems = check(projectWith(json::array(
    { { { "type", "Transfrom" } }, unknown, component("Sphere"), component("Capsule") })));

  EXPECT_TRUE(reports(problems, "components[0].type", "did you mean 'Transform'?")) << describe(problems);
  EXPECT_TRUE(reports(problems, "components[1].subType", "unknown component type")) << describe(problems);
  EXPECT_TRUE(reports(problems, "components[3]", "already has one")) << describe(problems);
}

TEST(ProjectChecker, ReportsBadIdsAndANewerFormat)
{
  json document = projectWith(json::array());
  json& objects = document["assets"]["scenes"][0]["objects"];
  objects.push_back(objects[0]);
  objects.push_back(objects[0]);
  objects[2]["uuid"] = "not-a-uuid";
  document["formatVersion"] = 99;

  const auto problems = check(document);

  EXPECT_TRUE(reports(problems, "objects[1].uuid", "duplicate uuid")) << describe(problems);
  EXPECT_TRUE(reports(problems, "objects[2].uuid", "not a uuid")) << describe(problems);
  EXPECT_TRUE(reports(problems, "formatVersion", "newer build", true)) << describe(problems);
}

TEST(ProjectChecker, ReportsBadScriptsOfAScene)
{
  json document = projectWith(json::array());
  const json field = { { "name", "m_x" }, { "type", "int" }, { "value", 1.5 } };
  const json script = { { "className", "A" }, { "fields", json::array({ field }) } };
  document["assets"]["scenes"][0]["scripts"] = { script, script };

  const auto problems = check(document);

  EXPECT_TRUE(reports(problems, "scripts[0].fields[0].value", "expected a whole number")) << describe(problems);
  EXPECT_TRUE(reports(problems, "scripts[1].className", "twice")) << describe(problems);
}

TEST(ProjectChecker, AcceptsTheKeysThatDescribeAScriptField)
{
  json document = projectWith(json::array());
  json field = { { "name", "m_x" }, { "type", "float" }, { "value", 1.5 }, { "min", 0 }, { "max", 2 },
                 { "tooltip", "t" }, { "header", "h" }, { "hidden", true } };
  document["assets"]["scenes"][0]["scripts"] = json::array(
    { { { "className", "A" }, { "fields", json::array({ field }) } } });

  EXPECT_FALSE(reports(check(document), "", "unknown key"));

  field["formerNames"] = json::array({ "m_y" });
  document["assets"]["scenes"][0]["scripts"][0]["fields"] = json::array({ field });
  const auto problems = check(document);
  EXPECT_TRUE(reports(problems, "fields[0].formerNames", "unknown key")) << describe(problems);
}

TEST(ProjectChecker, AcceptsVectorTwoAndEnumScriptFields)
{
  json document = projectWith(json::array());
  const json cell = { { "name", "m_cell" }, { "type", "vector2" }, { "value", json::array({ 1, 2 }) } };
  const json mode = { { "name", "m_mode" }, { "type", "enum" }, { "value", "Idle" },
                      { "options", json::array({ "Idle" }) } };
  document["assets"]["scenes"][0]["scripts"] = json::array(
    { { { "className", "A" }, { "fields", json::array({ cell, mode }) } } });

  const auto accepted = check(document);
  EXPECT_TRUE(std::ranges::none_of(accepted, [](const ProjectProblem& problem) {
    return problem.path.find("scripts[0].fields") != std::string::npos;
  })) << describe(accepted);

  for (const auto& wrong : { json::array(), json::array({ 1 }), json::array({ 1, 2, 3 }) })
  {
    document["assets"]["scenes"][0]["scripts"][0]["fields"][0]["value"] = wrong;
    const auto misshapen = check(document);
    EXPECT_TRUE(reports(misshapen, "fields[0].value", "expected 2 numbers")) << wrong.dump() << describe(misshapen);
  }

  document["assets"]["scenes"][0]["scripts"][0]["fields"][1]["value"] = 1;
  const auto problems = check(document);
  EXPECT_TRUE(reports(problems, "fields[1].value", "")) << describe(problems);
}

TEST(ProjectChecker, HoldsAnObjectReferenceFieldToTheObjectsOfItsScene)
{
  json document = projectWith(json::array());
  const std::string inScene = document["assets"]["scenes"][0]["objects"][0]["uuid"];
  const std::string asset = document["assets"]["scenes"][0]["uuid"];
  json field = { { "name", "m_button" }, { "type", "string" }, { "object", true }, { "value", inScene } };
  const auto withValue = [&document, &field](const std::string& value) {
    field["value"] = value;
    document["assets"]["scenes"][0]["scripts"] = json::array(
      { { { "className", "A" }, { "fields", json::array({ field }) } } });

    return check(document);
  };

  for (const auto& value : { inScene, std::string(), uuids::to_string(uuids::uuid{}) })
  {
    const auto accepted = withValue(value);
    EXPECT_FALSE(reports(accepted, "fields[0].value", "", true)) << describe(accepted);
  }

  for (const auto& value : { asset, std::string("door"), inScene.substr(0, 20) })
  {
    const auto refused = withValue(value);
    EXPECT_TRUE(reports(refused, "fields[0].value", "no object here has this uuid", true)) << value << "\n"
                                                                                          << describe(refused);
  }
}

TEST(ProjectChecker, ChecksListAndStructScriptFieldsElementByElement)
{
  json document = projectWith(json::array());
  const std::string inScene = document["assets"]["scenes"][0]["objects"][0]["uuid"];
  const json members = { { { "name", "count" }, { "type", "int" } },
                         { { "name", "target" }, { "type", "string" }, { "object", true } } };
  json waves = { { "name", "m_waves" }, { "type", "list" },
                 { "element", { { "type", "struct" }, { "fields", members } } },
                 { "value", { { { "count", 1 }, { "target", inScene } } } } };
  const auto checked = [&document, &waves] {
    document["assets"]["scenes"][0]["scripts"] = json::array(
      { { { "className", "A" }, { "fields", json::array({ waves }) } } });

    return check(document);
  };

  const auto accepted = checked();
  EXPECT_FALSE(reports(accepted, "fields", "")) << describe(accepted);

  waves["value"][0] = { { "count", "two" }, { "target", freshId() } };
  const auto refused = checked();
  EXPECT_TRUE(reports(refused, "fields[0].value[0].count", "expected")) << describe(refused);
  EXPECT_TRUE(reports(refused, "fields[0].value[0].target", "no object here has this uuid", true))
    << describe(refused);

  waves["element"] = { { "type", "list" }, { "element", { { "type", "int" } } } };
  waves["value"] = json::array();
  const auto nested = checked();
  EXPECT_TRUE(reports(nested, "fields[0].element.type", "expected float")) << describe(nested);

  waves["element"] = { { "type", "int" } };
  waves["value"] = json(std::vector<int>(1025, 0));
  const auto overlong = checked();
  EXPECT_TRUE(reports(overlong, "fields[0].value", "at most 1024")) << describe(overlong);
}

TEST(ProjectChecker, ChecksStructScriptFieldsMemberByMember)
{
  json document = projectWith(json::array());
  const std::string inScene = document["assets"]["scenes"][0]["objects"][0]["uuid"];
  const json members = { { { "name", "count" }, { "type", "int" } },
                         { { "name", "target" }, { "type", "string" }, { "object", true } } };
  json spawn = { { "name", "m_spawn" }, { "type", "struct" }, { "fields", members },
                 { "value", { { "count", 1 }, { "target", inScene } } } };
  const auto checked = [&document, &spawn] {
    document["assets"]["scenes"][0]["scripts"] = json::array(
      { { { "className", "A" }, { "fields", json::array({ spawn }) } } });

    return check(document);
  };

  const auto accepted = checked();
  EXPECT_FALSE(reports(accepted, "fields", "")) << describe(accepted);

  spawn["value"] = { { "count", "two" }, { "target", freshId() } };
  const auto refused = checked();
  EXPECT_TRUE(reports(refused, "fields[0].value.count", "expected")) << describe(refused);
  EXPECT_TRUE(reports(refused, "fields[0].value.target", "no object here has this uuid", true)) << describe(refused);

  spawn["fields"][0]["type"] = "float";
  spawn["value"] = { { "count", nullptr } };
  const auto nonFinite = checked();
  EXPECT_FALSE(reports(nonFinite, "fields[0].value.count", "expected")) << describe(nonFinite);

  spawn["fields"][0]["type"] = "vector2";
  spawn["value"] = { { "count", { nullptr, 1 } } };
  const auto vector = checked();
  EXPECT_FALSE(reports(vector, "fields[0].value.count", "expected")) << describe(vector);

  spawn["value"] = { { "target", "the door" } };
  const auto text = checked();
  EXPECT_TRUE(reports(text, "fields[0].value.target", "no object here has this uuid", true)) << describe(text);

  spawn["fields"] = { { { "type", "int" } }, { { "name", 5 }, { "type", "int" } },
                      { { "name", "count" }, { "type", "int" } } };
  spawn["value"] = { { "count", "two" } };
  const auto unnamed = checked();
  EXPECT_TRUE(reports(unnamed, "fields[0].fields[0].name", "missing required key")) << describe(unnamed);
  EXPECT_TRUE(reports(unnamed, "fields[0].fields[1].name", "expected a string")) << describe(unnamed);
  EXPECT_TRUE(reports(unnamed, "fields[0].value.count", "expected")) << describe(unnamed);

  spawn["fields"] = { { { "name", "inner" }, { "type", "struct" }, { "fields", members } } };
  spawn["value"] = json::object();
  const auto nested = checked();
  EXPECT_TRUE(reports(nested, "fields[0].fields[0].type", "expected float")) << describe(nested);
}

TEST(ProjectChecker, ReportsTextThatIsNoUuidInEveryUuidField)
{
  json model = component("ModelRenderer");
  model["modelUUID"] = model["textureUUID"] = model["specularMapUUID"] = "cube";
  json hull = component("ConvexMesh");
  hull["sourceModel"] = "cube";

  const auto problems = check(projectWith(json::array({ model, hull })));

  for (const auto* key : { "modelUUID", "textureUUID", "specularMapUUID", "sourceModel" })
  {
    EXPECT_TRUE(reports(problems, key, "not a uuid")) << key << "\n" << describe(problems);
  }
}

TEST(ProjectChecker, TakesAStaticMeshsDataForNoUuid)
{
  StaticMeshCollider collider;
  ASSERT_TRUE(collider.setMesh({ { 0, 0, 0 }, { 0, 0, 1 }, { 1, 0, 0 } }, { 0, 1, 2 }));
  const json mesh = collider.serialize();
  ASSERT_FALSE(mesh.at("mesh").get<std::string>().empty());

  const auto scene = check(projectWith(json::array({ mesh })));
  EXPECT_TRUE(scene.empty()) << describe(scene);

  const auto prefab = check(projectWithPrefab(prefabBody(json::array({ mesh }))));
  EXPECT_TRUE(prefab.empty()) << describe(prefab);
}

TEST(ProjectChecker, WarnsAboutAComponentNamedInTheWrongSlot)
{
  json box = component("Box");
  box["type"] = "Box";
  box.erase("subType");
  json transform = component("Transform");
  transform["type"] = "Collider";
  transform["subType"] = "Transform";

  const auto problems = check(projectWith(json::array({ box, transform })));

  EXPECT_TRUE(reports(problems, "components[0].type", R"("subType": "Box")", true)) << describe(problems);
  EXPECT_TRUE(reports(problems, "components[1].subType", R"("type": "Transform")", true)) << describe(problems);
  EXPECT_EQ(problems.size(), 2u) << describe(problems);
}

TEST(ProjectChecker, ReportsValuesTheRunningEngineCannotHold)
{
  json body = component("RigidBody");
  body["mass"] = 1e39;
  const json wide = { { "name", "m_x" }, { "type", "int" }, { "value", 3000000000u } };
  const json unnamed = { { "name", 4 }, { "type", "bool" }, { "value", true } };
  json document = projectWith(json::array({ body }));
  document["assets"]["scenes"][0]["scripts"] = json::array(
    { { { "className", "A" }, { "fields", json::array({ wide, unnamed }) } } });

  const auto problems = check(document);

  EXPECT_TRUE(reports(problems, "components[0].mass", "range of a float")) << describe(problems);
  EXPECT_TRUE(reports(problems, "fields[0].value", "range of an int")) << describe(problems);
  EXPECT_TRUE(reports(problems, "fields[1].name", "type string")) << describe(problems);
}

TEST(ProjectChecker, NamesTheKindOfAWrongContainerAndCutsLongText)
{
  json body = component("RigidBody");
  body["mass"] = json::array({ 1, 2 });
  body["friction"] = std::string(500, 'a');

  const auto problems = check(projectWith(json::array({ body })));

  EXPECT_TRUE(reports(problems, "mass", "got an array")) << describe(problems);
  EXPECT_TRUE(reports(problems, "friction", "got \"" + std::string(40, 'a') + "\"...")) << describe(problems);
}

TEST(ProjectChecker, AcceptsNullListsAndWholeFloatsWhereTheLoaderDoes)
{
  json box = component("Box");
  box["layer"] = 1.0;
  json player = component("PlayerController");
  player["playerSlot"] = 1.0;
  json document = projectWith(json::array({ box, player }));
  json& scene = document["assets"]["scenes"][0];
  scene["scripts"] = nullptr;
  scene["objects"][0]["scripts"] = nullptr;
  scene["objects"][0]["children"] = nullptr;

  const auto accepted = check(document);
  EXPECT_TRUE(accepted.empty()) << describe(accepted);

  json terrain = component("Terrain");
  terrain["openSides"] = 1.0;
  player["playerSlot"] = 1.5;
  const auto refused = check(projectWith(json::array({ terrain, player })));

  EXPECT_TRUE(reports(refused, "components[0]", "openSides")) << describe(refused);
  EXPECT_TRUE(reports(refused, "playerSlot", "whole number")) << describe(refused);
}

TEST(ProjectChecker, ChecksAssetRecordsAndTheirBodies)
{
  json document = projectWith(json::array());
  const json texture = { { "uuid", uuids::to_string(newUuid()) }, { "filePath", "assets/a.png" } };
  json repeated = texture;
  repeated["uuid"] = sceneUuid;
  repeated["colour"] = 1;
  const json body = { { "uuid", objectUuid }, { "name", "P" }, { "scripts", json::array() },
                      { "components", json::array({ { { "type", "Transform" } } }) } };
  const json layer = { { "rate", "fast" }, { "lifetim", 1 } };

  document["assets"]["textures"] = { texture, repeated };
  document["assets"]["prefabs"] = { { { "uuid", uuids::to_string(newUuid()) }, { "name", "P" }, { "body", body } } };
  document["assets"]["particleEffects"] = { { { "uuid", uuids::to_string(newUuid()) }, { "name", "E" },
                                              { "body", { { "layers", json::array({ layer }) } } } } };

  const auto problems = check(document);

  EXPECT_TRUE(reports(problems, "textures[1].colour", "unknown key")) << describe(problems);
  EXPECT_TRUE(reports(problems, "textures[1].uuid", "duplicate uuid")) << describe(problems);
  EXPECT_TRUE(reports(problems, "textures[1].filePath", "already used")) << describe(problems);
  EXPECT_TRUE(reports(problems, "body.components[0].position", "missing required key")) << describe(problems);
  EXPECT_TRUE(reports(problems, "layers[0].lifetim", "did you mean 'lifetime'?")) << describe(problems);
  EXPECT_TRUE(reports(problems, "particleEffects[0].body", "not a number")) << describe(problems);
}

TEST(ProjectChecker, KnowsEveryAssetListASavedProjectHolds)
{
  AssetRegistry assets;
  SceneManager scenes;
  const auto saved = [&] { return ProjectSerializer(&assets, &scenes, registry()).serialize(); };
  EXPECT_EQ(describe(check(saved())), "");

  assets.registerAsset({ .uuid = uuids::uuid::from_string(objectUuid).value(), .type = AssetType::PhysicsMaterial,
                         .path = "Ice", .body = R"({"friction":0.02,"bounciness":0.0})" });
  ASSERT_FALSE(assets.getAssets().empty());
  EXPECT_EQ(describe(check(saved())), "");
}

TEST(ProjectChecker, ReportsRecordsMissingAKeyAndListsThatAreNotArrays)
{
  const auto record = [] { return json{ { "uuid", uuids::to_string(newUuid()) } }; };
  json document = projectWith(json::array());
  document["assets"]["models"] = json::array({ record() });
  document["assets"]["prefabs"] = json::array({ record() });
  document["assets"]["scripts"] = json::array({ record() });
  document["assets"]["textures"] = "a.png";
  document["assets"]["audio"] = nullptr;

  const auto problems = check(document);

  EXPECT_TRUE(reports(problems, "models[0].filePath", "missing required key")) << describe(problems);
  EXPECT_TRUE(reports(problems, "prefabs[0].name", "missing required key")) << describe(problems);
  EXPECT_TRUE(reports(problems, "scripts[0].className", "missing required key")) << describe(problems);
  EXPECT_TRUE(reports(problems, "assets.textures", "expected an array")) << describe(problems);
  EXPECT_FALSE(reports(problems, "assets.audio", "expected an array")) << describe(problems);
}

TEST(ProjectChecker, WarnsAboutEveryReferenceFieldThatNamesNothing)
{
  int references = 0;
  for (const auto& name : registry()->registeredNames())
  {
    const json sample = component(name);
    for (const auto& [key, value] : sample.items())
    {
      // A static mesh's mesh is base64 data, not a reference.
      if (value != "" || key == "className" || key == "mesh")
      {
        continue;
      }

      json data = sample;
      data[key] = uuids::to_string(newUuid());
      const auto problems = check(projectWith(json::array({ data })));
      EXPECT_TRUE(reports(problems, "." + key, "has this uuid", true)) << name << "\n" << describe(problems);
      ++references;
    }
  }

  EXPECT_GE(references, 9);
}

TEST(ProjectChecker, WarnsAboutDanglingScriptFieldsTexturesAndTheCurrentScene)
{
  const std::string nothing = uuids::to_string(newUuid());
  json document = projectWith(json::array());
  const json field = { { "name", "m_sound" }, { "type", "string" }, { "value", nothing } };
  document["assets"]["scenes"][0]["scripts"] = json::array(
    { { { "className", "A" }, { "fields", json::array({ field }) } } });
  document["assets"]["particleEffects"] = { { { "uuid", uuids::to_string(newUuid()) }, { "name", "E" },
                                              { "body", { { "layers", { { { "texture", nothing } } } } } } } };
  document["currentSceneUUID"] = nothing;

  const auto problems = check(document);

  EXPECT_TRUE(reports(problems, "fields[0].value", "no asset or object", true)) << describe(problems);
  EXPECT_TRUE(reports(problems, "layers[0].texture", "no texture", true)) << describe(problems);
  EXPECT_TRUE(reports(problems, "currentSceneUUID", "names no scene", true)) << describe(problems);
}

TEST(ProjectChecker, TellsAnAbsoluteAssetPathFromOneThatLeavesTheProject)
{
  json document = projectWith(json::array());
  document["assets"]["textures"] = { fileRecord("assets/ok.png"), fileRecord("C:/a.png"), fileRecord("/b.png"),
                                     fileRecord("\\c.png"), fileRecord("../d.png") };

  const auto problems = check(document);

  for (const auto* at : { "textures[1].filePath", "textures[2].filePath", "textures[3].filePath" })
  {
    EXPECT_TRUE(reports(problems, at, "not portable", true)) << at << "\n" << describe(problems);
  }

  EXPECT_TRUE(reports(problems, "textures[4].filePath", "relative path inside")) << describe(problems);
  EXPECT_EQ(problems.size(), 4u) << describe(problems);
}

TEST(ProjectChecker, ReportsATerrainRecordTheLoaderDrops)
{
  const std::string nil = uuids::to_string(uuids::uuid{});
  const std::string kept = freshId();
  json document = projectWith(json::array());
  document["assets"]["terrains"] = { fileRecord("terrain/" + kept, kept), fileRecord("terrain/" + nil, nil),
                                     fileRecord("terrain/elsewhere") };

  const auto problems = check(document);

  EXPECT_TRUE(reports(problems, "terrains[1].uuid", "nil uuid")) << describe(problems);
  EXPECT_TRUE(reports(problems, "terrains[2].filePath", "a terrain's path is")) << describe(problems);
  EXPECT_EQ(problems.size(), 2u) << describe(problems);
}

TEST(ProjectChecker, DoesNotCountAScriptRecordOfARepeatedClass)
{
  const std::string kept = freshId();
  const std::string dropped = freshId();
  json first = fileRecord("scripts/A.cs", kept);
  json second = fileRecord("scripts/B.cs", dropped);
  first["className"] = second["className"] = "A";

  json document = projectWithField(dropped);
  document["assets"]["scripts"] = { first, second };
  const auto problems = check(document);
  EXPECT_TRUE(reports(problems, "scripts[1].className", "dropped")) << describe(problems);
  EXPECT_TRUE(reports(problems, "fields[0].value", "no asset or object", true)) << describe(problems);

  document["assets"]["scenes"][0]["scripts"][0]["fields"][0]["value"] = kept;
  const auto control = check(document);
  EXPECT_EQ(control.size(), 1u) << describe(control);
}

TEST(ProjectChecker, TakesASceneForAnAsset)
{
  const auto quiet = check(projectWithField(sceneUuid));
  EXPECT_TRUE(quiet.empty()) << describe(quiet);

  const auto control = check(projectWithField(freshId()));
  EXPECT_TRUE(reports(control, "fields[0].value", "no asset or object", true)) << describe(control);
}

TEST(ProjectChecker, WarnsAboutASceneNameTheLoaderChanges)
{
  json document = projectWith(json::array());
  json& scenes = document["assets"]["scenes"];
  scenes.push_back({ { "uuid", freshId() }, { "name", "Main" }, { "objects", json::array() } });
  scenes.push_back({ { "uuid", freshId() }, { "name", "Box" }, { "objects", json::array() } });
  document["assets"]["prefabs"] = { { { "uuid", freshId() }, { "name", "Box" },
                                      { "body", prefabBody(json::array()) } } };

  const auto problems = check(document);

  EXPECT_TRUE(reports(problems, "scenes[1].name", "loads as Main (2)", true)) << describe(problems);
  EXPECT_TRUE(reports(problems, "scenes[2].name", "loads as Box (2)", true)) << describe(problems);
  EXPECT_EQ(problems.size(), 2u) << describe(problems);
}

TEST(ProjectChecker, TakesTheNilUuidForNoReference)
{
  const std::string nil = uuids::to_string(uuids::uuid{});
  json model = component("ModelRenderer");
  model["modelUUID"] = nil;
  json joint = component("HingeJoint");
  joint["connectedObject"] = nil;

  const auto quiet = check(projectWith(json::array({ model, joint })));
  EXPECT_TRUE(quiet.empty()) << describe(quiet);

  model["modelUUID"] = freshId();
  const auto control = check(projectWith(json::array({ model, joint })));
  EXPECT_TRUE(reports(control, "modelUUID", "no model", true)) << describe(control);
}

TEST(ProjectChecker, StaysQuietAboutEveryReferenceThatNamesItsKind)
{
  const std::string model = freshId();
  const std::string texture = freshId();
  const std::string terrain = freshId();
  const std::string audio = freshId();
  const std::string effect = freshId();
  const std::string animation = freshId();
  const json ids = { { "modelUUID", model }, { "sourceModel", model }, { "textureUUID", texture },
                     { "specularMapUUID", texture }, { "terrainUUID", terrain }, { "clip", audio },
                     { "effect", effect }, { "connectedObject", objectUuid } };
  const json records = {
    { "models", json::array({ fileRecord("assets/a.obj", model) }) },
    { "textures", json::array({ fileRecord("assets/a.png", texture) }) },
    { "terrains", json::array({ fileRecord("terrain/" + terrain, terrain) }) },
    { "audio", json::array({ fileRecord("assets/a.wav", audio) }) },
    { "animationClips", json::array({ json{ { "uuid", animation } } }) },
    { "particleEffects", { { { "uuid", effect }, { "name", "E" },
                             { "body", { { "layers", json::array({ json::object() }) } } } } } } };
  int references = 0;

  for (const auto& name : registry()->registeredNames())
  {
    json data = component(name);
    for (const auto& [key, id] : ids.items())
    {
      if (data.contains(key))
      {
        data[key] = name == "Animator" && key == "clip" ? json(animation) : id;
        ++references;
      }
    }

    json document = projectWith(json::array({ data }));
    document["assets"].update(records);
    auto problems = check(document);

    // The clip's record is only an id, which is reported on its own.
    std::erase_if(problems, [](const ProjectProblem& problem) {
      return problem.path.starts_with("assets.animationClips");
    });
    if (name != "Script")
    {
      EXPECT_TRUE(problems.empty()) << name << "\n" << describe(problems);
    }
  }

  EXPECT_GE(references, 9);
}

TEST(ProjectChecker, TakesAnAnimatorsClipForAnAnimationAndASourcesForASound)
{
  const std::string audio = freshId();
  const std::string animation = freshId();

  for (const auto& [name, id, warning] : { std::tuple("Animator", animation, ""),
                                           std::tuple("Animator", audio, "no animation clip has this uuid"),
                                           std::tuple("AudioSource", audio, ""),
                                           std::tuple("AudioSource", animation, "no sound has this uuid") })
  {
    json data = component(name);
    data["clip"] = id;
    json document = projectWith(json::array({ data }));
    document["assets"]["audio"] = json::array({ fileRecord("assets/a.wav", audio) });
    document["assets"]["animationClips"] = json::array({ json{ { "uuid", animation } } });

    const auto problems = check(document);

    const bool quiet = std::string(warning).empty();
    EXPECT_EQ(reports(problems, ".clip", "has this uuid", true), !quiet) << name << "\n" << describe(problems);
    EXPECT_TRUE(quiet || reports(problems, ".clip", warning, true)) << name << "\n" << describe(problems);
  }
}

TEST(ProjectChecker, LetsAPrefabBodyJoinASceneObject)
{
  json joint = component("HingeJoint");
  joint["connectedObject"] = objectUuid;
  const auto quiet = check(projectWithPrefab(prefabBody(json::array({ joint }))));
  EXPECT_TRUE(quiet.empty()) << describe(quiet);

  joint["connectedObject"] = freshId();
  const auto control = check(projectWithPrefab(prefabBody(json::array({ joint }))));
  EXPECT_TRUE(reports(control, "body.components[0].connectedObject", "no object", true)) << describe(control);
}

TEST(ProjectChecker, WarnsAboutAPrefabUuidOnlyWhereTheLoaderDoesNotReadIt)
{
  const json good = prefabBody(json::array());
  json missing = good;
  missing.erase("uuid");
  json invalid = good;
  invalid["uuid"] = "x";

  const auto quiet = check(projectWithPrefab(good));
  EXPECT_TRUE(quiet.empty()) << describe(quiet);

  for (const auto& [body, message] : { std::pair(missing, "missing"), std::pair(invalid, "not a uuid") })
  {
    json document = projectWithPrefab(body);
    const auto versioned = check(document);
    EXPECT_TRUE(reports(versioned, "body.uuid", message, true)) << describe(versioned);
    EXPECT_EQ(versioned.size(), 1u) << describe(versioned);

    document.erase("formatVersion");
    const auto unversioned = check(document);
    EXPECT_TRUE(reports(unversioned, "body.uuid", message)) << describe(unversioned);
  }
}

TEST(ProjectChecker, WarnsAboutAParticleEffectFromANewerBuild)
{
  json document = projectWith(json::array());
  const json body = { { "version", 1 }, { "layers", json::array({ json::object() }) } };
  document["assets"]["particleEffects"] = { { { "uuid", freshId() }, { "name", "E" }, { "body", body } } };
  const auto quiet = check(document);
  EXPECT_TRUE(quiet.empty()) << describe(quiet);

  document["assets"]["particleEffects"][0]["body"]["version"] = 99;
  const auto problems = check(document);
  EXPECT_TRUE(reports(problems, "body.version", "newer build", true)) << describe(problems);
  EXPECT_EQ(problems.size(), 1u) << describe(problems);
}

TEST(ProjectChecker, ReportsWhatOnlyTheLoaderRefuses)
{
  json document = projectWith(json::array());
  document["assets"]["scenes"][0]["objects"][0]["scripts"] = json::array({ { { "className", "A" } } });
  const auto control = check(document);
  EXPECT_TRUE(control.empty()) << describe(control);

  // No check looks up the script component an object's scripts are loaded into.
  const auto problems = ProjectChecker(std::make_shared<ComponentRegistry>()).check(document);
  EXPECT_TRUE(reports(problems, "project", "does not load")) << describe(problems);
}

TEST(ProjectChecker, CommandExitCodesTellCleanFromProblemsFromUnreadable)
{
  const auto folder = std::filesystem::temp_directory_path()
                      / ("ecs3d-check-" + std::to_string(std::random_device{}()));
  std::filesystem::create_directories(folder);
  const auto file = folder / "project.ecs3d";
  const auto run = [&](const std::string& text) {
    std::ofstream(file) << text;
    std::ostringstream out;
    const int code = runProjectCheck(folder.string(), out);
    return std::pair(code, out.str());
  };

  const auto clean = run(projectWith(json::array()).dump());
  json broken = projectWith(json::array());
  broken["extra"] = 1;
  const auto problems = run(broken.dump());
  const auto unreadable = run("{ not json");
  std::filesystem::remove_all(folder);
  std::ostringstream missingOut;
  const int missing = runProjectCheck(folder.string(), missingOut);

  EXPECT_EQ(clean.first, projectCheckClean) << clean.second;
  EXPECT_NE(clean.second.find("no problems"), std::string::npos) << clean.second;
  EXPECT_EQ(problems.first, projectCheckFoundProblems);
  EXPECT_EQ(problems.second, "extra: unknown key\n");
  EXPECT_EQ(unreadable.first, projectCheckUnreadable);
  EXPECT_EQ(missing, projectCheckUnreadable);
}
