#include <gtest/gtest.h>

#include "AssetDisplay.h"
#include "AssetRemovalNote.h"
#include "ProjectCheckerFixtures.h"
#include "ProjectPacker.h"
#include "ProjectSerializer.h"
#include "RecordEditsFixtures.h"
#include "Replication.h"
#include "animation/BlendSpaceCodec.h"
#include "assets/AnimationAssets.h"
#include "edits/EditHistory.h"
#include "edits/RecordEdits.h"
#include "scenes/SceneManager.h"

#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <functional>
#include <limits>
#include <map>
#include <string>
#include <vector>

namespace {
  using json = nlohmann::json;
  using namespace recordEditsFixtures;

  const std::string walkName = "walk to run by speed, for the knight's long patrol";
  const auto knight = uuids::uuid::from_string("6f9619ff-8b86-4d01-b42d-00cf4fc964ff").value();
  const auto squire = uuids::uuid::from_string("22222222-2222-4222-8222-222222222222").value();

  AssetRecord skeletonRecord(const uuids::uuid& model = knight)
  {
    return makeSkeletonRecord(model, Skeleton::create({ Bone{ .name = "hip" } }).value());
  }

  AssetRecord clipRecord(const std::string& name, const uuids::uuid& model = knight)
  {
    return makeClipRecord(model, { .name = name, .duration = 1.0f, .tracks = { { "hip", {}, { glm::vec3(1.0f) }, {} } } });
  }

  BlendSpace walkRun(const float runAt = 6.0f)
  {
    return { skeletonRecord().uuid, { { clipRecord("walk").uuid, 1.5f }, { clipRecord("run").uuid, runAt } } };
  }

  AssetRecord walkRecord(const BlendSpace& space = walkRun(), const uuids::uuid& uuid = anotherUUID())
  {
    return makeBlendSpaceRecord(uuid, walkName, space);
  }

  void addRig(AssetRegistry& registry)
  {
    for (const auto& record : { skeletonRecord(), clipRecord("walk"), clipRecord("run"), walkRecord() })
    {
      registry.registerAsset(record);
    }
  }

  std::map<std::string, std::string> contents(const AssetRegistry& registry)
  {
    std::map<std::string, std::string> held;
    for (const auto& [uuid, record] : registry.getAssets())
    {
      held[uuidString(uuid)] = record.path + "|" + record.body;
    }

    return held;
  }

  json addBlob(const AssetRecord& record)
  {
    return { { "assetType", "blendSpace" }, { "uuid", uuidString(record.uuid) }, { "name", record.path },
             { "body", record.body } };
  }

  json savedProject(AssetRegistry& registry)
  {
    const fixtures::Scene scene;
    SceneManager scenes;

    return ProjectSerializer(&registry, &scenes, scene.componentRegistry).serialize();
  }

  // Loads the document, then expects saving it and packing it to give the same records again.
  std::map<std::string, std::string> loadedAndKept(const json& document)
  {
    const fixtures::Scene scene;
    SceneManager scenes;
    SceneManager viewScenes;
    AssetRegistry loaded;
    AssetRegistry again;
    AssetRegistry view;
    ProjectSerializer(&loaded, &scenes, scene.componentRegistry).deserialize(document);
    ProjectSerializer(&again, &scenes, scene.componentRegistry).deserialize(savedProject(loaded));
    net::Message snapshot(net::MessageType::snapshot);
    ProjectPacker(&loaded, &scenes, scene.componentRegistry, nullptr).pack(snapshot);
    ProjectPacker(&view, &viewScenes, scene.componentRegistry, nullptr).unpack(snapshot);

    EXPECT_EQ(contents(again), contents(loaded));
    EXPECT_EQ(contents(view), contents(loaded));

    return contents(loaded);
  }
}

TEST(BlendSpace, SamplingPicksTheEntriesAroundTheParameter)
{
  const BlendSpace space{ knight, { { knight, 1.0f }, { knight, 2.0f }, { knight, 10.0f } } };
  constexpr float nan = std::numeric_limits<float>::quiet_NaN();
  constexpr float infinity = std::numeric_limits<float>::infinity();
  const std::vector<std::pair<float, BlendSpaceSample>> cases = {
    { 0.0f, { 0, 0, 0.0f } }, { 1.0f, { 0, 0, 0.0f } }, { 1.25f, { 0, 1, 0.25f } }, { 2.0f, { 1, 1, 0.0f } },
    { 4.0f, { 1, 2, 0.25f } }, { 10.0f, { 2, 2, 0.0f } }, { 50.0f, { 2, 2, 0.0f } }, { nan, { 0, 0, 0.0f } },
    { infinity, { 0, 0, 0.0f } }, { -infinity, { 0, 0, 0.0f } }
  };

  for (const auto& [parameter, expected] : cases)
  {
    SCOPED_TRACE(parameter);
    const auto sample = sampleBlendSpace(space, parameter);
    EXPECT_EQ(sample.from, expected.from);
    EXPECT_EQ(sample.to, expected.to);
    EXPECT_FLOAT_EQ(sample.weight, expected.weight);
  }

  constexpr float most = std::numeric_limits<float>::max();
  EXPECT_FLOAT_EQ(sampleBlendSpace({ knight, { { knight, -most }, { knight, most } } }, 0.0f).weight, 0.5f);
  EXPECT_EQ(sampleBlendSpace({}, 1.0f).to, 0u);
}

TEST(BlendSpace, TheCodecRoundTripsAndSaysWhyItRefuses)
{
  EXPECT_EQ(blendSpaceFromJSON(blendSpaceToJSON(walkRun())), walkRun());

  const std::vector<std::pair<const char*, std::function<void(json&)>>> cases = {
    { "not a version 1 blend space", [](json& b) { b["version"] = 2; } },
    { "not a version 1 blend space", [](json& b) { b["entries"] = 3; } },
    { "names no skeleton", [](json& b) { b.erase("skeleton"); } },
    { "its skeleton is nil", [](json& b) { b["skeleton"] = uuidString({}); } },
    { "needs 2 to 16 entries", [](json& b) { b["entries"].erase(1); } },
    { "needs 2 to 16 entries", [](json& b) { b["entries"] = std::vector<json>(17, b["entries"][0]); } },
    { "entry 1 has a missing or unusable value", [](json& b) { b["entries"][1]["clip"] = "run"; } },
    { "entry 1 has a missing or unusable value", [](json& b) { b["entries"][1]["value"] = 1e39; } },
    { "entry 1 has no clip", [](json& b) { b["entries"][1]["clip"] = uuidString({}); } },
    { "entry 1 does not have a higher value", [](json& b) { b["entries"][1]["value"] = 1.5; } }
  };

  for (const auto& [reason, breakIt] : cases)
  {
    SCOPED_TRACE(reason);
    json body = blendSpaceToJSON(walkRun());
    breakIt(body);
    std::string problem;
    EXPECT_FALSE(blendSpaceFromJSON(body, &problem).has_value());
    EXPECT_NE(problem.find(reason), std::string::npos) << problem;
  }

  EXPECT_NE(blendSpaceProblem(walkRun(std::numeric_limits<float>::infinity())).value_or("").find("not finite"),
            std::string::npos);
}

TEST(BlendSpace, ProjectsAndSnapshotsKeepItAlsoWithoutItsClips)
{
  AssetRegistry registry;
  addRig(registry);
  ASSERT_NE(registry.blendSpace(anotherUUID()), nullptr);
  EXPECT_EQ(*registry.blendSpace(anotherUUID()), walkRun());

  json document = savedProject(registry);
  EXPECT_EQ(loadedAndKept(document), contents(registry));

  document["assets"]["animationClips"] = json::array();
  EXPECT_EQ(loadedAndKept(document).count(uuidString(anotherUUID())), 1u);

  document["assets"]["blendSpaces"][0]["body"]["entries"] = json::array();
  EXPECT_EQ(loadedAndKept(document).count(uuidString(anotherUUID())), 0u);

  auto bad = walkRecord();
  bad.path.clear();
  EXPECT_EQ(animationRecordProblem(registry, bad), "it has no name");
  bad.path = std::string(257, 'a');
  EXPECT_EQ(animationRecordProblem(registry, bad), "its name is longer than 256 bytes");
  EXPECT_EQ(animationRecordProblem(registry, walkRecord(walkRun(), {})), "its uuid is nil");
}

TEST(BlendSpace, ItIsUpdatedByNameAndComesBackWithItsSkeleton)
{
  AssetScene scene;
  SceneManager scenes;
  auto& registry = scene.assetRegistry;
  for (const auto& record : { skeletonRecord(), clipRecord("walk"), clipRecord("run") })
  {
    registry.registerAsset(record);
  }

  const auto add = edits::commandForAddAsset(addBlob(walkRecord()), registry);
  ASSERT_TRUE(add.has_value());
  EXPECT_EQ(add->describeForMenu(*scene.objectManager, &registry), "Add Asset " + walkName);
  EXPECT_TRUE(replication::applyAddAsset(registry, scenes, scene.componentRegistry, addBlob(walkRecord())));
  const auto update = walkRecord(walkRun(8.0f), someOtherUUID());
  EXPECT_TRUE(replication::applyAddAsset(registry, scenes, scene.componentRegistry, addBlob(update)));
  ASSERT_NE(registry.blendSpace(anotherUUID()), nullptr);
  EXPECT_EQ(*registry.blendSpace(anotherUUID()), walkRun(8.0f));
  EXPECT_EQ(registry.getByUUID(someOtherUUID()), nullptr);

  registry.registerAsset(makeBlendSpaceRecord(someOtherUUID(), "amble", walkRun()));
  EXPECT_EQ(blendSpacesForSkeleton(registry, skeletonRecord().uuid),
            (std::vector<uuids::uuid>{ someOtherUUID(), anotherUUID() }));
  EXPECT_EQ(blendSpaceNamed(registry, skeletonRecord().uuid, walkName), anotherUUID());
  EXPECT_FALSE(blendSpaceNamed(registry, skeletonRecord(squire).uuid, walkName).has_value());
  EXPECT_EQ(assetDisplay::name(*registry.getByUUID(anotherUUID())), walkName);

  EXPECT_EQ(assetRemovalNote(registry, skeletonRecord().uuid),
            "Its 2 animation clips and 2 blend spaces are deleted with it.");
  const auto before = contents(registry);
  edits::EditHistory history;
  auto removal = edits::assetRemoval(skeletonRecord().uuid, registry, scenes);
  for (const auto& op : removal.ops)
  {
    ASSERT_TRUE(replication::applyRemoveAsset(registry, scenes, op));
  }
  history.recordBatch(std::move(removal.commands));
  EXPECT_TRUE(registry.getAssets().empty());

  const auto outcome = history.undo(*scene.objectManager, &registry);
  ASSERT_EQ(outcome.result, edits::HistoryResult::applied);
  for (const auto& message : outcome.messagePayloads)
  {
    EXPECT_TRUE(replication::applyAddAsset(registry, scenes, scene.componentRegistry,
                                           replication::unpackAddAsset(message)));
  }
  EXPECT_EQ(contents(registry), before);
}

TEST(BlendSpace, TheProjectCheckerWarnsOfReferencesThatLeadNowhere)
{
  AssetRegistry registry;
  addRig(registry);
  registry.registerAsset(skeletonRecord(squire));
  registry.registerAsset(clipRecord("walk", squire));
  const json sound = savedProject(registry);
  const auto check = [](const json& document) {
    std::vector<std::string> found;
    for (const auto& problem : projectCheckerFixtures::check(document))
    {
      if (problem.path.starts_with("assets.blendSpaces"))
      {
        EXPECT_TRUE(problem.warning) << problem.message;
        found.push_back(problem.path + ": " + problem.message);
      }
    }

    return found;
  };
  const auto broken = [&](const std::function<void(json&)>& change) {
    json document = sound;
    change(document["assets"]["blendSpaces"][0]["body"]);

    return check(document);
  };
  const std::string body = "assets.blendSpaces[0].body.";

  EXPECT_EQ(check(sound), std::vector<std::string>{});
  EXPECT_EQ(broken([](json& b) { b["entries"][1]["clip"] = uuidString(someOtherUUID()); }),
            std::vector<std::string>{ body + "entries[1].clip: no animation clip has this uuid" });
  EXPECT_EQ(broken([](json& b) { b["entries"][1]["clip"] = uuidString(clipRecord("walk", squire).uuid); }),
            std::vector<std::string>{ body + "entries[1].clip: this clip belongs to another skeleton" });
  EXPECT_EQ(broken([](json& b) { b["skeleton"] = uuidString(someOtherUUID()); }),
            (std::vector<std::string>{ body + "skeleton: no skeleton has this uuid",
                                       body + "entries[0].clip: this clip belongs to another skeleton",
                                       body + "entries[1].clip: this clip belongs to another skeleton" }));

  json refused = sound;
  refused["assets"]["blendSpaces"][0]["body"]["entries"] = json::array();
  const auto problems = projectCheckerFixtures::check(refused);
  ASSERT_EQ(problems.size(), 1u);
  EXPECT_FALSE(problems[0].warning);
  EXPECT_EQ(problems[0].path, "assets.blendSpaces[0]");
  EXPECT_EQ(problems[0].message, "it needs 2 to 16 entries");
}
