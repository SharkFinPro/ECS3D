#include <gtest/gtest.h>

#include "BadMessageLimiter.h"
#include "Log.h"
#include "RefusalLog.h"
#include "RingBufferSink.h"
#include "ScriptSystemTestFixtures.h"
#include "ServerPolicy.h"
#include "TerrainAssetUndoFixtures.h"
#include "ProjectSerializer.h"
#include "Replication.h"
#include "ScriptFieldEdit.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/components/Transform.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneManager.h"
#include "terrain/TerrainAddition.h"
#include "terrain/TerrainPalette.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <string>
#include <system_error>
#include <vector>
#include <uuid.h>

// The library calls an editor can repeat hand their reasons back, so that ServerApp can limit what reaches the log.
namespace {
  constexpr int repeats = 1000;

  const auto sceneId = uuids::uuid::from_string("22222222-2222-4222-8222-222222222222").value();
  const auto otherId = uuids::uuid::from_string("33333333-3333-4333-8333-333333333333").value();

  class CapturedLog {
  public:
    CapturedLog()
    {
      Log::addSink(m_sink);
    }

    ~CapturedLog()
    {
      Log::removeSink(m_sink);
    }

    CapturedLog(const CapturedLog&) = delete;
    CapturedLog& operator=(const CapturedLog&) = delete;

    [[nodiscard]] std::vector<LogEntry> entries() const
    {
      return m_sink->snapshot();
    }

  private:
    std::shared_ptr<RingBufferSink> m_sink = std::make_shared<RingBufferSink>();
  };

  // What ServerApp writes for one connection that sends the same refused message over and over.
  struct LimitedConnection {
    BadMessageLimiter limiter;
    std::vector<std::string> lines;

    void report(const std::string& reason)
    {
      const auto verdict = limiter.report(1, reason, BadMessageSeverity::refusal, BadMessageLimiter::TimePoint{});
      EXPECT_FALSE(verdict.disconnect);
      lines.insert(lines.end(), verdict.lines.begin(), verdict.lines.end());
    }

    void expectOnlyTheAllowance(const std::string& mentioned) const
    {
      ASSERT_EQ(lines.size(), static_cast<std::size_t>(BadMessageLimiter::fullLinesPerConnection));
      EXPECT_NE(lines.front().find(mentioned), std::string::npos) << lines.front();
    }
  };

  nlohmann::json prefabUnderTheSceneName()
  {
    return { { "assetType", "prefab" }, { "uuid", uuids::to_string(otherId) }, { "name", "Main" },
             { "body", R"({"name":"Block","components":[],"scripts":[]})" } };
  }

  nlohmann::json mainScene()
  {
    return { { "assetType", "scene" }, { "uuid", uuids::to_string(sceneId) }, { "name", "Main" } };
  }
}

TEST(RefusalLog, ARepeatedRefusedAddAssetReachesTheLogOnlyThroughTheLimiter)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;
  ASSERT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, mainScene()));

  const CapturedLog log;
  LimitedConnection connection;

  for (int i = 0; i < repeats; ++i)
  {
    RefusalLog refusals;
    EXPECT_FALSE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, prefabUnderTheSceneName(),
                                            &refusals));
    connection.report(addAssetRefusalReason("prefab", refusals));
  }

  EXPECT_TRUE(log.entries().empty());
  connection.expectOnlyTheAllowance("belongs to a scene");

  // A client applying the same bad message still logs it.
  EXPECT_FALSE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, prefabUnderTheSceneName()));
  ASSERT_EQ(log.entries().size(), 1u);
  EXPECT_EQ(log.entries()[0].level, LogLevel::warn);
}

TEST(RefusalLog, ARepeatedRefusedTerrainPaletteReplacementReachesTheLogOnlyThroughTheLimiter)
{
  terrainAssetUndoFixtures::World world;
  world.create();
  ASSERT_TRUE(world.serverHolds());

  auto& server = world.server;
  auto replaced = *server.store.description(terrainAssetUndoFixtures::terrainId);
  const auto staleHash = terrain::paletteHash(replaced.palette) + 1;
  replaced.palette.push_back({ "new", sceneId, otherId });
  const auto asset = terrain::paletteReplacementAssetJson(replaced, staleHash);

  const auto apply = [&](RefusalLog* refusals) {
    return replication::applyAddAssetWithTerrain(server.assets, server.scenes, server.components, server.store, asset,
                                                 true, nullptr, refusals);
  };

  const CapturedLog log;
  LimitedConnection connection;

  for (int i = 0; i < repeats; ++i)
  {
    RefusalLog refusals;
    EXPECT_FALSE(apply(&refusals));
    connection.report(addAssetRefusalReason("terrain", refusals));
  }

  EXPECT_TRUE(log.entries().empty());
  connection.expectOnlyTheAllowance("made from another palette");

  EXPECT_FALSE(apply(nullptr));
  EXPECT_EQ(log.entries().size(), 1u);
}

// The server reports a refused component edit from its result, so applying one must write nothing.
TEST(RefusalLog, ARepeatedRefusedComponentEditReachesTheLogOnlyThroughTheLimiter)
{
  const fixtures::Scene scene;
  const fixtures::Scene elsewhere;
  const auto object = fixtures::addObject(elsewhere, "Object");
  const auto edit = replication::buildComponentEdit(object->getUUID(), fixtures::transformOf(object));

  const CapturedLog log;
  LimitedConnection connection;
  auto result = replication::ComponentEditResult::applied;

  for (int i = 0; i < repeats; ++i)
  {
    result = replication::applyComponentEdit(*scene.objectManager, edit);
    connection.report(std::string(replication::describe(result)));
  }

  EXPECT_TRUE(log.entries().empty());
  connection.expectOnlyTheAllowance("no such object");

  // A view that skips a broken edit still says so.
  replication::logMissedComponentEdit(replication::ComponentEditResult::malformedPayload, edit, LogCategory::client);
  EXPECT_EQ(log.entries().size(), 1u);
}

namespace {
  using namespace scriptSystemFixtures;

  TEST_F(ScriptSystemTest, ARepeatedRefusedFieldEditReachesTheLogOnlyThroughTheLimiter)
  {
    state.exposedByClass["Mover"] = exposedFieldsJson;
    const auto attached = addScriptedObject("A", { "Mover" });
    scriptSystem.start(manager());

    const nlohmann::json edit = nlohmann::json::array({
      { { "name", "count" }, { "type", "string" }, { "value", "twelve" } },
      { { "name", "missing" }, { "type", "int" }, { "value", 1 } }
    });

    const CapturedLog log;
    LimitedConnection connection;

    for (int i = 0; i < repeats; ++i)
    {
      RefusalLog refusals;
      scriptSystem.applyScriptFieldEdit(attached->getUUID(), "Mover", edit, &refusals);
      ASSERT_FALSE(refusals.empty());
      connection.report(refusals.combined());
    }

    EXPECT_TRUE(log.entries().empty());
    connection.expectOnlyTheAllowance("2 refusals, the first: Refused a field edit");

    scriptSystem.applyScriptFieldEdit(attached->getUUID(), "Mover", edit);
    EXPECT_EQ(log.entries().size(), 2u);
  }
}

TEST(RefusalLog, ALongAssetTypeWithLineBreaksGivesOneShortLine)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  auto asset = prefabUnderTheSceneName();
  asset["uuid"] = uuids::to_string(uuids::uuid{});
  asset["assetType"] = "bad\r\ntype\n" + std::string(100000, 'x');

  const CapturedLog log;
  EXPECT_FALSE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, asset));

  RefusalLog refusals;
  EXPECT_FALSE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, asset, &refusals));

  ASSERT_EQ(log.entries().size(), 1u);
  for (const auto& line : { log.entries()[0].message, refusals.combined(),
                            addAssetRefusalReason(asset["assetType"], RefusalLog{}) })
  {
    EXPECT_LT(line.size(), RefusalLog::maxReasonLength) << line;
    EXPECT_EQ(line.find_first_of("\r\n"), std::string::npos) << line;
    EXPECT_NE(line.find("bad??type?"), std::string::npos) << line;
  }
}

TEST(RefusalLog, ASceneBodyWithManyProblemsGivesOneBoundedReason)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  auto scripts = nlohmann::json::array();
  for (int i = 0; i < repeats; ++i)
  {
    scripts.push_back(nlohmann::json::object());
  }

  auto asset = mainScene();
  asset["body"] = nlohmann::json{ { "objects", nlohmann::json::array() }, { "scripts", scripts } }.dump();

  const CapturedLog log;
  RefusalLog refusals;
  EXPECT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, asset, &refusals));

  EXPECT_TRUE(log.entries().empty());
  EXPECT_EQ(refusals.combined().find("1000 refusals, the first: scene 'Main': skipping"), 0u) << refusals.combined();
  EXPECT_LT(refusals.combined().size(), RefusalLog::maxReasonLength + 40);
}

TEST(RefusalLog, LoadingABadProjectFileStillLogsEachReason)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  const nlohmann::json effect = { { "uuid", uuids::to_string(otherId) }, { "name", "Broken" }, { "body", 4 } };
  const nlohmann::json saved = { { "uuid", uuids::to_string(sceneId) }, { "name", "Main" },
                                 { "objects", nlohmann::json::array() }, { "scripts", 4 } };
  const nlohmann::json project = {
    { "formatVersion", projectFormatVersion },
    { "assets", { { "particleEffects", { effect } }, { "scenes", { saved } } } }
  };

  const auto path = std::filesystem::temp_directory_path() /
    ("ecs3d_refusal_log_bad_project_" + std::to_string(std::random_device{}()) + ".json");
  std::ofstream(path) << project.dump();

  const CapturedLog log;
  const bool loaded = ProjectSerializer(&registry, &sceneManager, scene.componentRegistry).load(path.string());

  std::error_code error;
  std::filesystem::remove(path, error);

  ASSERT_TRUE(loaded);
  const auto logged = [&log](const std::string& text) {
    return std::ranges::any_of(log.entries(), [&text](const LogEntry& entry) {
      return entry.message.find(text) != std::string::npos;
    });
  };
  EXPECT_TRUE(logged("Refused particle effect 'Broken'"));
  EXPECT_TRUE(logged("'scripts' is not an array"));
}

TEST(RefusalLog, AFieldNameFromTheClientIsShortenedSoTheReasonSurvives)
{
  const nlohmann::json field = { { "name", "a\n" + std::string(10000, 'x') }, { "type", "int" }, { "value", 1 } };

  const auto reason = scripting::rejectFieldEdit(field, nullptr);

  EXPECT_LT(reason.size(), RefusalLog::maxReasonLength);
  EXPECT_EQ(reason.find('\n'), std::string::npos);
  EXPECT_NE(reason.find("is not exposed by the script"), std::string::npos) << reason;
}

TEST(PrintableText, CutsBeforeAUtf8SequenceItWouldSplit)
{
  // U+00E9 is two bytes and U+20AC three.
  const std::string text = "ab\xC3\xA9\xE2\x82\xAC";

  EXPECT_EQ(printableText(text, 3), "ab");
  EXPECT_EQ(printableText(text, 4), "ab\xC3\xA9");
  EXPECT_EQ(printableText(text, 6), "ab\xC3\xA9");
  EXPECT_EQ(printableText(text, 7), text);
  EXPECT_EQ(printableText("a\tb\x7F", 80), "a?b?");
}
