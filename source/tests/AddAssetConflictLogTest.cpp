#include <gtest/gtest.h>

#include "Log.h"
#include "ProjectPaths.h"
#include "RingBufferSink.h"
#include "TestScene.h"
#include "Replication.h"
#include "assets/AssetRegistry.h"
#include "scenes/SceneManager.h"

#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <uuid.h>

namespace {
  const auto sceneUUID = uuids::uuid::from_string("22222222-2222-2222-2222-222222222222").value();
  const auto prefabUUID = uuids::uuid::from_string("33333333-3333-3333-3333-333333333333").value();
  const auto modelUUID = uuids::uuid::from_string("44444444-4444-4444-4444-444444444444").value();
  const std::string prefabBody = R"({"name":"Block","components":[],"scripts":[]})";

  nlohmann::json modelAsset(const std::string& path, const uuids::uuid& uuid = modelUUID)
  {
    return { { "assetType", "model" }, { "uuid", uuids::to_string(uuid) }, { "path", path } };
  }

  class AddAssetConflictLogTest : public testing::Test {
  protected:
    void SetUp() override
    {
      Log::setMinimumLevel(LogLevel::trace);
      m_sink = std::make_shared<RingBufferSink>();
      Log::addSink(m_sink);
    }

    void TearDown() override
    {
      Log::removeSink(m_sink);
      Log::setMinimumLevel(LogLevel::info);
    }

    std::shared_ptr<RingBufferSink> m_sink;
  };
}

TEST_F(AddAssetConflictLogTest, WarnsWhenAPrefabIsAddedUnderASceneName)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  ASSERT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                         { { "assetType", "scene" }, { "uuid", uuids::to_string(sceneUUID) },
                                           { "name", "Main" } }));
  ASSERT_TRUE(m_sink->snapshot().empty());

  EXPECT_FALSE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                          { { "assetType", "prefab" }, { "uuid", uuids::to_string(prefabUUID) },
                                            { "name", "Main" }, { "body", prefabBody } }));

  const auto entries = m_sink->snapshot();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].level, LogLevel::warn);
  EXPECT_EQ(entries[0].category, LogCategory::assets);
  EXPECT_NE(entries[0].message.find("Main"), std::string::npos);
  EXPECT_NE(entries[0].message.find("prefab"), std::string::npos);
  EXPECT_NE(entries[0].message.find("scene"), std::string::npos);
}

TEST_F(AddAssetConflictLogTest, StaysQuietForAPrefabUnderAFreshName)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  EXPECT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                         { { "assetType", "prefab" }, { "uuid", uuids::to_string(prefabUUID) },
                                           { "name", "Fresh" }, { "body", prefabBody } }));
  EXPECT_TRUE(m_sink->snapshot().empty());
}

TEST_F(AddAssetConflictLogTest, RefusesUnusableRecordsAndRegistersValidOnes)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;
  const auto apply = [&](const nlohmann::json& asset) {
    return replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, asset);
  };

  const nlohmann::json prefab = { { "assetType", "prefab" }, { "uuid", uuids::to_string(prefabUUID) },
                                  { "name", "Block" }, { "body", prefabBody } };
  const nlohmann::json namedScene = { { "assetType", "scene" }, { "uuid", uuids::to_string(sceneUUID) },
                                      { "name", "Main" } };
  ASSERT_TRUE(apply(modelAsset("assets/models/cube.glb")));
  ASSERT_TRUE(apply(prefab));
  ASSERT_TRUE(apply(namedScene));
  const auto version = registry.getVersion();

  const auto otherUUID = uuids::uuid::from_string("55555555-5555-5555-5555-555555555555").value();
  nlohmann::json nilUUID = modelAsset("assets/models/a.glb", uuids::uuid{});
  nlohmann::json longScene = { { "assetType", "scene" }, { "uuid", uuids::to_string(otherUUID) },
                               { "name", std::string(5000, 's') } };
  nlohmann::json longDisplay = modelAsset("assets/models/b.glb", otherUUID);
  longDisplay["displayName"] = std::string(100000, 'd');
  nlohmann::json emptyBodyPrefab = { { "assetType", "prefab" }, { "uuid", uuids::to_string(otherUUID) },
                                     { "name", "Empty" }, { "body", "{}" } };

  EXPECT_FALSE(apply(modelAsset("..\\..\\etc\\x.glb", otherUUID)));
  EXPECT_FALSE(apply(modelAsset("assets/../../x.glb", otherUUID)));
  EXPECT_FALSE(apply(modelAsset("C:\\Windows\\win.ini", otherUUID)));
  EXPECT_FALSE(apply(modelAsset("/etc/passwd", otherUUID)));
  EXPECT_FALSE(apply(modelAsset("", otherUUID)));
  EXPECT_FALSE(apply(nilUUID));
  EXPECT_FALSE(apply(longDisplay));
  EXPECT_FALSE(apply(longScene));
  EXPECT_FALSE(apply(emptyBodyPrefab));

  EXPECT_EQ(registry.getVersion(), version);
  EXPECT_EQ(registry.getByUUID(otherUUID), nullptr);
  EXPECT_EQ(registry.getByUUID(uuids::uuid{}), nullptr);
  EXPECT_NE(registry.getByUUID(modelUUID), nullptr);
  EXPECT_NE(registry.getByUUID(prefabUUID), nullptr);
  EXPECT_NE(registry.getByUUID(sceneUUID), nullptr);
  EXPECT_FALSE(m_sink->snapshot().empty());
}

TEST_F(AddAssetConflictLogTest, AcceptsANameAtTheCapAndAScriptWithAClassAndNoPath)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;
  const auto apply = [&](const nlohmann::json& asset) {
    return replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, asset);
  };
  const auto otherUUID = uuids::uuid::from_string("66666666-6666-6666-6666-666666666666").value();

  nlohmann::json atCap = { { "assetType", "scene" }, { "uuid", uuids::to_string(sceneUUID) },
                           { "name", std::string(256, 's') } };
  nlohmann::json overCap = { { "assetType", "scene" }, { "uuid", uuids::to_string(otherUUID) },
                             { "name", std::string(257, 's') } };
  const nlohmann::json script = { { "assetType", "script" }, { "uuid", uuids::to_string(modelUUID) },
                                  { "path", "" }, { "className", "Mover" } };

  EXPECT_TRUE(apply(atCap));
  EXPECT_FALSE(apply(overCap));
  EXPECT_TRUE(apply(script));
  EXPECT_NE(registry.getByUUID(modelUUID), nullptr);
  EXPECT_EQ(registry.getByUUID(otherUUID), nullptr);
}

TEST(ProjectRelativeAssetPathTest, JudgesPathsTheSameOnEveryPlatform)
{
  EXPECT_TRUE(isProjectRelativeAssetPath("assets/models/cube.glb"));
  EXPECT_TRUE(isProjectRelativeAssetPath("assets\\models\\cube.glb"));
  EXPECT_TRUE(isProjectRelativeAssetPath("assets/../models/cube.glb"));
  EXPECT_TRUE(isProjectRelativeAssetPath("./cube.glb"));
  EXPECT_FALSE(isProjectRelativeAssetPath(""));
  EXPECT_FALSE(isProjectRelativeAssetPath("../cube.glb"));
  EXPECT_FALSE(isProjectRelativeAssetPath("a/../../cube.glb"));
  EXPECT_FALSE(isProjectRelativeAssetPath("..\\cube.glb"));
  EXPECT_FALSE(isProjectRelativeAssetPath("/cube.glb"));
  EXPECT_FALSE(isProjectRelativeAssetPath("\\\\server\\share\\cube.glb"));
  EXPECT_FALSE(isProjectRelativeAssetPath("C:cube.glb"));
  EXPECT_FALSE(isProjectRelativeAssetPath("d:\\cube.glb"));
}
