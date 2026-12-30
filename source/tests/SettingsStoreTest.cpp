#include <gtest/gtest.h>

#include "EditorCameraSettings.h"
#include "EditorGizmoSettings.h"
#include "EditorScriptSettings.h"
#include "Log.h"
#include "LogSink.h"
#include "RingBufferSink.h"
#include "SettingsStore.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace {
  class SettingsStoreTest : public testing::Test {
  protected:
    void SetUp() override
    {
      const auto* info = testing::UnitTest::GetInstance()->current_test_info();

      m_directory = std::filesystem::temp_directory_path() /
                    ("ecs3d-" + std::string(info->test_suite_name()) + "-" + std::string(info->name()));

      std::error_code error;
      std::filesystem::remove_all(m_directory, error);

      m_file = m_directory / "settings.json";
    }

    void TearDown() override
    {
      std::error_code error;
      std::filesystem::remove_all(m_directory, error);

      for (const auto& sink : m_addedSinks)
      {
        Log::removeSink(sink);
      }

      Log::setMinimumLevel(LogLevel::info);
    }

    void writeFile(const std::string& contents) const
    {
      std::filesystem::create_directories(m_directory);
      std::ofstream out(m_file, std::ios::trunc);
      out << contents;
    }

    [[nodiscard]] nlohmann::json readFile() const
    {
      std::ifstream in(m_file);
      nlohmann::json parsed;
      in >> parsed;

      return parsed;
    }

    std::shared_ptr<RingBufferSink> addRingBuffer()
    {
      auto sink = std::make_shared<RingBufferSink>();
      Log::addSink(sink);
      m_addedSinks.push_back(sink);

      return sink;
    }

    [[nodiscard]] int countTemporaryFiles() const
    {
      int count = 0;
      for (const auto& entry : std::filesystem::directory_iterator(m_directory))
      {
        count += entry.path().extension() == ".tmp" ? 1 : 0;
      }

      return count;
    }

    [[nodiscard]] static bool logged(const RingBufferSink& sink, const LogLevel level, const std::string& text)
    {
      const auto entries = sink.snapshot();

      return std::ranges::any_of(entries, [&](const LogEntry& entry)
      {
        return entry.level == level && entry.category == LogCategory::editor &&
               entry.message.find(text) != std::string::npos;
      });
    }

    std::filesystem::path m_directory;
    std::filesystem::path m_file;
    std::vector<std::shared_ptr<LogSink>> m_addedSinks;
  };

  // A manually advanced steady clock for the debounce.
  struct FakeClock {
    std::chrono::steady_clock::time_point now = std::chrono::steady_clock::time_point{} + std::chrono::hours(1);

    void advance(const std::chrono::milliseconds amount)
    {
      now += amount;
    }

    [[nodiscard]] SettingsStore::NowFunction function()
    {
      return [this] { return now; };
    }
  };

  // Walks every decision in get<T> and set<T> for one value type: absent key, wrong json type, right type,
  // and a new, an unchanged and a changed value on the write side.
  template <typename T>
  void expectTypedDecisions(const std::filesystem::path& file, const T& first, const T& second,
                            const T& fallback, const nlohmann::json& wrongTyped)
  {
    ASSERT_NE(first, second);
    ASSERT_NE(first, fallback);

    SettingsStore store(file, std::chrono::milliseconds(0));

    EXPECT_EQ(store.get<T>("typed", fallback), fallback);

    store.set<T>("typed", first);
    EXPECT_TRUE(store.hasPendingWrite());
    EXPECT_EQ(store.get<T>("typed", fallback), first);

    store.flush();
    ASSERT_FALSE(store.hasPendingWrite());

    store.set<T>("typed", first);
    EXPECT_FALSE(store.hasPendingWrite());

    store.set<T>("typed", second);
    EXPECT_TRUE(store.hasPendingWrite());
    EXPECT_EQ(store.get<T>("typed", fallback), second);

    store.flush();
    store.clear("typed");
    store.flush();

    {
      std::ofstream out(file, std::ios::trunc);
      out << nlohmann::json{ { "typed", wrongTyped }, { "control", first } }.dump();
    }

    const SettingsStore reloaded(file);
    EXPECT_EQ(reloaded.get<T>("typed", fallback), fallback);
    EXPECT_EQ(reloaded.get<T>("control", fallback), first);
  }

  bool hasAHomeDirectory()
  {
    for (const char* name : { "APPDATA", "XDG_CONFIG_HOME", "HOME" })
    {
      if (const char* value = std::getenv(name); value && *value)
      {
        return true;
      }
    }

    return false;
  }
}

TEST_F(SettingsStoreTest, UsesTheFallbackWhenThereIsNoFile)
{
  const SettingsStore store(m_file);

  EXPECT_EQ(store.get<bool>("missing", true), true);
  EXPECT_EQ(store.get<int>("missing", 7), 7);
  EXPECT_EQ(store.get<std::string>("missing", "fallback"), "fallback");
}

TEST_F(SettingsStoreTest, RoundTripsValuesThroughTheFile)
{
  {
    SettingsStore store(m_file);

    store.set("enabled", true);
    store.set("count", 7);
    store.set<std::string>("name", "editor");
    store.flush();
  }

  const SettingsStore reloaded(m_file);

  EXPECT_EQ(reloaded.get<bool>("enabled", false), true);
  EXPECT_EQ(reloaded.get<int>("count", 0), 7);
  EXPECT_EQ(reloaded.get<std::string>("name", ""), "editor");
}

TEST_F(SettingsStoreTest, CarriesThroughKeysItDoesNotKnow)
{
  writeFile(R"({"version": 1, "fromANewerBuild": {"nested": [1, 2, 3]}})");

  SettingsStore store(m_file);
  store.set("mine", 1);
  store.flush();

  const auto contents = readFile();

  ASSERT_TRUE(contents.contains("fromANewerBuild"));
  EXPECT_EQ(contents.at("fromANewerBuild").at("nested").size(), 3u);
  EXPECT_EQ(contents.at("mine"), 1);
}

TEST_F(SettingsStoreTest, WritesAVersion)
{
  SettingsStore store(m_file);
  store.set("anything", 1);
  store.flush();

  EXPECT_EQ(readFile().at("version"), 1);
}

TEST_F(SettingsStoreTest, RaisesAStoredVersionBelowThisBuildsOrOfTheWrongType)
{
  writeFile(R"({"version": 0})");
  {
    SettingsStore store(m_file);
    store.set("anything", 1);
  }
  EXPECT_EQ(readFile().at("version"), 1);

  writeFile(R"({"version": "x"})");
  {
    SettingsStore store(m_file);
    store.set("anything", 1);
  }
  EXPECT_EQ(readFile().at("version"), 1);
}

TEST_F(SettingsStoreTest, LeavesANewerVersionStampAlone)
{
  writeFile(R"({"version": 99})");

  SettingsStore store(m_file);
  store.set("anything", 1);
  store.flush();

  // Rewriting it to this build's version would destroy the anchor a future migration reads.
  EXPECT_EQ(readFile().at("version"), 99);
}

TEST_F(SettingsStoreTest, MovesAnUnparseableFileAsideRatherThanOverwritingIt)
{
  writeFile("{ this is not json");

  const SettingsStore store(m_file);

  auto spoiled = m_file;
  spoiled += ".bad";

  EXPECT_FALSE(std::filesystem::exists(m_file));
  ASSERT_TRUE(std::filesystem::exists(spoiled));

  std::ifstream in(spoiled);
  std::string contents;
  std::getline(in, contents);
  EXPECT_EQ(contents, "{ this is not json");

  EXPECT_EQ(store.get<int>("anything", 5), 5);
}

TEST_F(SettingsStoreTest, LoadingInvalidJsonLogsAWarningAndFallsBackToDefaults)
{
  writeFile("{ this is not json");

  const auto sink = addRingBuffer();

  const SettingsStore store(m_file);

  // The set-aside notice is also a warning in this category, so the text is what tells the two apart.
  EXPECT_TRUE(logged(*sink, LogLevel::warn, "is not valid JSON"));
  EXPECT_TRUE(logged(*sink, LogLevel::warn, "Moved the unreadable settings file"));

  // Positive control: the defaults were actually used, so the warning above reflects the fallback path
  // rather than some unrelated warning happening to be logged.
  EXPECT_EQ(store.get<int>("anything", 5), 5);
}

TEST_F(SettingsStoreTest, LoadingANonObjectLogsAWarningNamingTheProblem)
{
  writeFile("[1, 2, 3]");

  const auto sink = addRingBuffer();

  const SettingsStore store(m_file);

  EXPECT_TRUE(logged(*sink, LogLevel::warn, "is not a JSON object"));
  EXPECT_FALSE(logged(*sink, LogLevel::warn, "is not valid JSON"));
}

TEST_F(SettingsStoreTest, MovesAsideAFileThatParsesButIsNotAnObject)
{
  writeFile("[1, 2, 3]");

  const SettingsStore store(m_file);

  auto spoiled = m_file;
  spoiled += ".bad";

  EXPECT_FALSE(std::filesystem::exists(m_file));
  EXPECT_TRUE(std::filesystem::exists(spoiled));
  EXPECT_EQ(store.get<int>("anything", 5), 5);
}

TEST_F(SettingsStoreTest, TreatsAKeyOfTheWrongTypeAsAbsent)
{
  writeFile(R"({"count": "not a number"})");

  const SettingsStore store(m_file);

  EXPECT_EQ(store.get<int>("count", 42), 42);
}

TEST_F(SettingsStoreTest, DefersTheWriteUntilTheDebounceElapses)
{
  FakeClock clock;
  SettingsStore store(m_file, std::chrono::milliseconds(1000), clock.function());

  store.set("count", 1);
  store.set("count", 2);

  clock.advance(std::chrono::milliseconds(999));
  store.update();

  EXPECT_TRUE(store.hasPendingWrite());
  EXPECT_FALSE(std::filesystem::exists(m_file));

  clock.advance(std::chrono::milliseconds(1));
  store.update();

  EXPECT_FALSE(store.hasPendingWrite());
  EXPECT_EQ(readFile().at("count"), 2);
}

TEST_F(SettingsStoreTest, ALaterEditPushesTheDueTimeOut)
{
  FakeClock clock;
  SettingsStore store(m_file, std::chrono::milliseconds(1000), clock.function());

  store.set("count", 1);

  clock.advance(std::chrono::milliseconds(500));
  store.set("count", 2);

  // Past the first edit's due time, but not the second's.
  clock.advance(std::chrono::milliseconds(600));
  store.update();
  EXPECT_TRUE(store.hasPendingWrite());
  EXPECT_FALSE(std::filesystem::exists(m_file));

  clock.advance(std::chrono::milliseconds(400));
  store.update();
  EXPECT_FALSE(store.hasPendingWrite());
  EXPECT_EQ(readFile().at("count"), 2);
}

TEST_F(SettingsStoreTest, ForcesTheWriteOnceItHasWaitedTheMaximumDelayDespiteContinuousEdits)
{
  FakeClock clock;
  SettingsStore store(m_file, std::chrono::milliseconds(1000), clock.function());

  store.set("count", 0);

  // An edit every 900 ms keeps resetting the debounce, so nothing is written yet.
  for (int i = 1; i <= 5; ++i)
  {
    clock.advance(std::chrono::milliseconds(900));
    store.set("count", i);
    store.update();

    EXPECT_TRUE(store.hasPendingWrite());
  }
  EXPECT_FALSE(std::filesystem::exists(m_file));

  // 5400 ms after the first request, past the 5000 ms maximum, with the debounce freshly reset again.
  clock.advance(std::chrono::milliseconds(900));
  store.set("count", 6);
  store.update();

  EXPECT_FALSE(store.hasPendingWrite());
  EXPECT_EQ(readFile().at("count"), 6);
}

TEST_F(SettingsStoreTest, UpdateWritesOnceTheDebounceHasElapsed)
{
  SettingsStore store(m_file, std::chrono::milliseconds(0));

  store.set("count", 1);
  ASSERT_TRUE(store.hasPendingWrite());

  store.update();

  EXPECT_FALSE(store.hasPendingWrite());
  ASSERT_TRUE(std::filesystem::exists(m_file));
  EXPECT_EQ(readFile().at("count"), 1);
}

TEST_F(SettingsStoreTest, DoesNotScheduleAWriteForAnUnchangedValue)
{
  SettingsStore store(m_file);

  store.set("count", 1);
  store.flush();

  store.set("count", 1);

  EXPECT_FALSE(store.hasPendingWrite());
}

TEST_F(SettingsStoreTest, ClearingAKeyReturnsItToTheFallback)
{
  {
    SettingsStore store(m_file);
    store.set("count", 41);
    store.clear("count");

    EXPECT_EQ(store.get<int>("count", 7), 7);
  }

  // The point of clearing rather than writing the default back: the key has to be gone from the file,
  // so a later build shipping a different default is the one that applies.
  EXPECT_FALSE(readFile().contains("count"));

  const SettingsStore reloaded(m_file);
  EXPECT_EQ(reloaded.get<int>("count", 7), 7);
}

TEST_F(SettingsStoreTest, DoesNotScheduleAWriteForClearingAnAbsentKey)
{
  SettingsStore store(m_file);

  store.set("count", 1);
  store.flush();

  store.clear("missing");

  EXPECT_FALSE(store.hasPendingWrite());

  // The control: clearing a key that is there does schedule one, so the assertion above is about the
  // key being absent rather than about clear() never scheduling anything.
  store.clear("count");

  EXPECT_TRUE(store.hasPendingWrite());
}

TEST_F(SettingsStoreTest, KeepsTheWritePendingWhenItFails)
{
  // A file where the settings directory needs to be, so creating the directory cannot succeed.
  std::filesystem::create_directories(m_directory);
  std::ofstream blocker(m_directory / "blocked");
  blocker << "not a directory";
  blocker.close();

  SettingsStore store(m_directory / "blocked" / "settings.json");
  store.set("count", 1);
  store.flush();

  // Forgetting the write would lose the setting for good: set() short-circuits on the unchanged value,
  // so nothing would ever ask for it again.
  EXPECT_TRUE(store.hasPendingWrite());
}

TEST_F(SettingsStoreTest, AFailedWriteLogsAnError)
{
  // A file where the settings directory needs to be, so creating the directory cannot succeed.
  std::filesystem::create_directories(m_directory);
  std::ofstream blocker(m_directory / "blocked");
  blocker << "not a directory";
  blocker.close();

  const auto sink = addRingBuffer();

  SettingsStore store(m_directory / "blocked" / "settings.json");
  store.set("count", 1);
  store.flush();

  bool foundError = false;
  for (const auto& entry : sink->snapshot())
  {
    if (entry.level == LogLevel::error && entry.category == LogCategory::editor)
    {
      foundError = true;
      break;
    }
  }

  EXPECT_TRUE(foundError);

  // Positive control: the write really did fail (still pending), so the error above reflects that
  // failure rather than some unrelated error being logged.
  EXPECT_TRUE(store.hasPendingWrite());
}

TEST_F(SettingsStoreTest, SavesAStringThatIsNotValidUtf8)
{
  {
    SettingsStore store(m_file);
    store.set<std::string>("path", "bad\xFF" "byte");
    store.set("other", 3);
    store.flush();

    EXPECT_FALSE(store.hasPendingWrite());
  }

  ASSERT_TRUE(std::filesystem::exists(m_file));
  EXPECT_EQ(readFile().at("other"), 3);
  EXPECT_TRUE(readFile().contains("path"));
}

TEST_F(SettingsStoreTest, AFixedNameTemporaryPathDoesNotBlockTheWrite)
{
  auto fixed = m_file;
  fixed += ".tmp";
  std::filesystem::create_directories(fixed);

  SettingsStore store(m_file);
  store.set("count", 1);
  store.flush();

  EXPECT_FALSE(store.hasPendingWrite());
  EXPECT_EQ(readFile().at("count"), 1);
}

TEST_F(SettingsStoreTest, LeavesNoTemporaryFileBehind)
{
  SettingsStore store(m_file);
  store.set("count", 1);
  store.flush();
  store.set("count", 2);
  store.flush();

  EXPECT_EQ(readFile().at("count"), 2);
  EXPECT_EQ(countTemporaryFiles(), 0);
}

TEST_F(SettingsStoreTest, TwoStoresOnOneFileKeepEachOthersKeys)
{
  SettingsStore first(m_file);
  SettingsStore second(m_file);

  first.set("fromFirst", 1);
  second.set("fromSecond", 2);

  first.flush();
  second.flush();

  const auto contents = readFile();
  EXPECT_EQ(contents.value("fromFirst", 0), 1);
  EXPECT_EQ(contents.value("fromSecond", 0), 2);

  const SettingsStore third(m_file);
  EXPECT_EQ(third.get<int>("fromFirst", 0), 1);
  EXPECT_EQ(third.get<int>("fromSecond", 0), 2);

  EXPECT_EQ(second.get<int>("fromFirst", 0), 1);
  EXPECT_EQ(countTemporaryFiles(), 0);
}

TEST_F(SettingsStoreTest, TheLaterWriterWinsAKeyBothChanged)
{
  SettingsStore first(m_file);
  SettingsStore second(m_file);

  first.set("shared", 1);
  second.set("shared", 2);
  first.set("onlyFirst", 5);

  first.flush();
  EXPECT_EQ(readFile().at("shared"), 1);

  second.flush();

  const auto contents = readFile();
  EXPECT_EQ(contents.at("shared"), 2);
  EXPECT_EQ(contents.at("onlyFirst"), 5);
}

TEST_F(SettingsStoreTest, AClearedKeyStaysClearedAcrossAMergeAndKeepsOtherKeys)
{
  writeFile(R"({"version": 1, "doomed": 1, "kept": 2})");

  SettingsStore first(m_file);
  SettingsStore second(m_file);

  second.set("added", 3);
  second.flush();
  ASSERT_EQ(readFile().at("added"), 3);

  first.clear("doomed");
  first.flush();

  const auto contents = readFile();
  EXPECT_FALSE(contents.contains("doomed"));
  EXPECT_EQ(contents.at("kept"), 2);
  EXPECT_EQ(contents.at("added"), 3);
  EXPECT_EQ(first.get<int>("doomed", -1), -1);
}

TEST_F(SettingsStoreTest, AKeyIsWrittenOnlyOnceAfterItsWriteSucceeds)
{
  SettingsStore first(m_file);
  SettingsStore second(m_file);

  first.set("count", 1);
  first.flush();

  second.set("other", 1);
  second.flush();

  // The first store no longer owns "count", so another process's later change to it is not overwritten.
  second.set("count", 9);
  second.flush();

  first.set("unrelated", 1);
  first.flush();

  EXPECT_EQ(readFile().at("count"), 9);
}

TEST_F(SettingsStoreTest, AnUnparseableFileAtWriteTimeIsMovedAsideAndReplaced)
{
  SettingsStore store(m_file);
  store.set("count", 4);

  writeFile("{ torn");

  const auto sink = addRingBuffer();

  store.flush();

  EXPECT_EQ(readFile().at("count"), 4);

  auto spoiled = m_file;
  spoiled += ".bad";
  ASSERT_TRUE(std::filesystem::exists(spoiled));

  std::ifstream in(spoiled);
  std::string contents;
  std::getline(in, contents);
  EXPECT_EQ(contents, "{ torn");

  EXPECT_TRUE(logged(*sink, LogLevel::warn, "is not valid JSON"));
}

TEST_F(SettingsStoreTest, FlushesOnDestruction)
{
  {
    SettingsStore store(m_file);
    store.set("count", 1);
  }

  ASSERT_TRUE(std::filesystem::exists(m_file));
  EXPECT_EQ(readFile().at("count"), 1);
}

TEST_F(SettingsStoreTest, DefaultFileSitsUnderAnECS3DDirectory)
{
  const auto file = SettingsStore::defaultFile();

  EXPECT_EQ(file.filename(), "settings.json");
  EXPECT_EQ(file.parent_path().filename(), "ECS3D");
}

TEST_F(SettingsStoreTest, DefaultFileIsAbsoluteWhenTheresAHomeToResolveAgainst)
{
  if (!hasAHomeDirectory())
  {
    GTEST_SKIP() << "No per-user directory in the environment; the relative fallback is expected.";
  }

  // Only meaningful when the environment actually names one: the fallback is deliberately relative, so
  // asserting absoluteness unconditionally would fail a container that sets none of these.
  EXPECT_TRUE(SettingsStore::defaultFile().is_absolute());
}

TEST_F(SettingsStoreTest, EditorCameraSpeedFallsBackToTheEngineDefault)
{
  const SettingsStore store(m_file);

  EXPECT_FLOAT_EQ(editorCameraSettings::readSpeed(store), editorCameraSettings::defaultSpeed);
}

TEST_F(SettingsStoreTest, EditorCameraSpeedRoundTripsThroughTheFile)
{
  {
    SettingsStore store(m_file);
    editorCameraSettings::writeSpeed(store, 4.5f);
    store.flush();
  }

  const SettingsStore reloaded(m_file);
  EXPECT_FLOAT_EQ(editorCameraSettings::readSpeed(reloaded), 4.5f);
}

TEST_F(SettingsStoreTest, EditorCameraSpeedClampsAnOutOfRangeStoredValue)
{
  writeFile(R"({"editor.viewport.cameraSpeed": 999.0})");

  const SettingsStore store(m_file);

  EXPECT_FLOAT_EQ(editorCameraSettings::readSpeed(store), editorCameraSettings::maxSpeed);

  // Positive control: a value already inside the range comes back unchanged, so the clamp above is
  // actually clamping rather than always snapping to the max.
  writeFile(R"({"editor.viewport.cameraSpeed": 2.0})");
  const SettingsStore inRange(m_file);
  EXPECT_FLOAT_EQ(editorCameraSettings::readSpeed(inRange), 2.0f);
}

TEST_F(SettingsStoreTest, EditorCameraSpeedClampsBelowTheMinimumOnWrite)
{
  SettingsStore store(m_file);

  editorCameraSettings::writeSpeed(store, -3.0f);

  EXPECT_FLOAT_EQ(editorCameraSettings::readSpeed(store), editorCameraSettings::minSpeed);
  // The read clamps again, so check what the write itself stored.
  EXPECT_FLOAT_EQ(store.get<float>(editorCameraSettings::key, -1.0f), editorCameraSettings::minSpeed);
}

TEST_F(SettingsStoreTest, EditorCameraSpeedRejectsANonFiniteValue)
{
  SettingsStore store(m_file);

  editorCameraSettings::writeSpeed(store, std::numeric_limits<float>::infinity());

  EXPECT_FLOAT_EQ(editorCameraSettings::readSpeed(store), editorCameraSettings::defaultSpeed);
  EXPECT_FLOAT_EQ(store.get<float>(editorCameraSettings::key, -1.0f), editorCameraSettings::defaultSpeed);
}

TEST_F(SettingsStoreTest, EditorViewDistanceFallsBackToTheDefault)
{
  const SettingsStore store(m_file);

  EXPECT_FLOAT_EQ(editorCameraSettings::readViewDistance(store), editorCameraSettings::defaultViewDistance);
}

TEST_F(SettingsStoreTest, EditorViewDistanceRoundTripsThroughTheFile)
{
  {
    SettingsStore store(m_file);
    editorCameraSettings::writeSpeed(store, 4.5f);
    editorCameraSettings::writeViewDistance(store, 5000.0f);
    store.flush();
  }

  const SettingsStore reloaded(m_file);
  EXPECT_FLOAT_EQ(editorCameraSettings::readViewDistance(reloaded), 5000.0f);
  EXPECT_FLOAT_EQ(editorCameraSettings::readSpeed(reloaded), 4.5f);
}

TEST_F(SettingsStoreTest, EditorViewDistanceClampsAnOutOfRangeStoredValue)
{
  writeFile(R"({"editor.viewport.viewDistance": 9000000.0})");

  const SettingsStore store(m_file);

  EXPECT_FLOAT_EQ(editorCameraSettings::readViewDistance(store), editorCameraSettings::maxViewDistance);

  writeFile(R"({"editor.viewport.viewDistance": 1.0})");
  const SettingsStore below(m_file);
  EXPECT_FLOAT_EQ(editorCameraSettings::readViewDistance(below), editorCameraSettings::minViewDistance);

  // Positive control: an in-range value comes back unchanged.
  writeFile(R"({"editor.viewport.viewDistance": 2500.0})");
  const SettingsStore inRange(m_file);
  EXPECT_FLOAT_EQ(editorCameraSettings::readViewDistance(inRange), 2500.0f);
}

TEST_F(SettingsStoreTest, EditorViewDistanceClampsOnWrite)
{
  SettingsStore store(m_file);

  editorCameraSettings::writeViewDistance(store, -3.0f);

  // The read clamps again, so check what the write itself stored.
  EXPECT_FLOAT_EQ(store.get<float>(editorCameraSettings::viewDistanceKey, -1.0f),
                  editorCameraSettings::minViewDistance);

  editorCameraSettings::writeViewDistance(store, 9000000.0f);

  EXPECT_FLOAT_EQ(store.get<float>(editorCameraSettings::viewDistanceKey, -1.0f),
                  editorCameraSettings::maxViewDistance);
}

TEST_F(SettingsStoreTest, EditorViewDistanceRejectsANonFiniteValue)
{
  SettingsStore store(m_file);

  editorCameraSettings::writeViewDistance(store, std::numeric_limits<float>::infinity());

  EXPECT_FLOAT_EQ(store.get<float>(editorCameraSettings::viewDistanceKey, -1.0f),
                  editorCameraSettings::defaultViewDistance);
}

TEST_F(SettingsStoreTest, DebugScriptsIsOffUntilTheUserTurnsItOnAndSurvivesAReload)
{
  {
    SettingsStore store(m_file);
    EXPECT_FALSE(editorScriptSettings::readDebug(store));

    editorScriptSettings::writeDebug(store, true);
    EXPECT_TRUE(editorScriptSettings::readDebug(store));
  }

  const SettingsStore reloaded(m_file);
  EXPECT_TRUE(editorScriptSettings::readDebug(reloaded));
}

TEST_F(SettingsStoreTest, GizmoSettingsFallBackToTheCompiledInDefaults)
{
  const SettingsStore store(m_file);

  EXPECT_EQ(editorGizmoSettings::readSnapEnabled(store), editorGizmoSettings::defaultSnapEnabled);
  EXPECT_FLOAT_EQ(editorGizmoSettings::readTranslateStep(store), editorGizmoSettings::defaultTranslateStep);
  EXPECT_FLOAT_EQ(editorGizmoSettings::readRotateStepDegrees(store), editorGizmoSettings::defaultRotateStepDegrees);
  EXPECT_FLOAT_EQ(editorGizmoSettings::readScaleStep(store), editorGizmoSettings::defaultScaleStep);
}

TEST_F(SettingsStoreTest, SnapIsOffUntilTheUserTurnsItOn)
{
  SettingsStore store(m_file);

  EXPECT_FALSE(editorGizmoSettings::readSnapEnabled(store));

  editorGizmoSettings::writeSnapEnabled(store, true);

  EXPECT_TRUE(editorGizmoSettings::readSnapEnabled(store));
}

TEST_F(SettingsStoreTest, GizmoSettingsRoundTripThroughTheFile)
{
  {
    SettingsStore store(m_file);
    editorGizmoSettings::writeSnapEnabled(store, false);
    editorGizmoSettings::writeTranslateStep(store, 2.0f);
    editorGizmoSettings::writeRotateStepDegrees(store, 45.0f);
    editorGizmoSettings::writeScaleStep(store, 0.25f);
    store.flush();
  }

  const SettingsStore reloaded(m_file);

  EXPECT_EQ(editorGizmoSettings::readSnapEnabled(reloaded), false);
  EXPECT_FLOAT_EQ(editorGizmoSettings::readTranslateStep(reloaded), 2.0f);
  EXPECT_FLOAT_EQ(editorGizmoSettings::readRotateStepDegrees(reloaded), 45.0f);
  EXPECT_FLOAT_EQ(editorGizmoSettings::readScaleStep(reloaded), 0.25f);
}

TEST_F(SettingsStoreTest, GizmoStepsClampAnOutOfRangeStoredValue)
{
  writeFile(R"({
    "editor.gizmo.translateStep": 9999.0,
    "editor.gizmo.rotateStep": 9999.0,
    "editor.gizmo.scaleStep": 9999.0
  })");

  const SettingsStore store(m_file);

  EXPECT_FLOAT_EQ(editorGizmoSettings::readTranslateStep(store), editorGizmoSettings::maxTranslateStep);
  EXPECT_FLOAT_EQ(editorGizmoSettings::readRotateStepDegrees(store), editorGizmoSettings::maxRotateStepDegrees);
  EXPECT_FLOAT_EQ(editorGizmoSettings::readScaleStep(store), editorGizmoSettings::maxScaleStep);

  // Positive control: values already inside range come back unchanged, so the clamp above is actually
  // clamping rather than always snapping to the max.
  writeFile(R"({
    "editor.gizmo.translateStep": 1.0,
    "editor.gizmo.rotateStep": 30.0,
    "editor.gizmo.scaleStep": 0.2
  })");
  const SettingsStore inRange(m_file);
  EXPECT_FLOAT_EQ(editorGizmoSettings::readTranslateStep(inRange), 1.0f);
  EXPECT_FLOAT_EQ(editorGizmoSettings::readRotateStepDegrees(inRange), 30.0f);
  EXPECT_FLOAT_EQ(editorGizmoSettings::readScaleStep(inRange), 0.2f);
}

TEST_F(SettingsStoreTest, GizmoStepsClampBelowTheMinimumOnWrite)
{
  SettingsStore store(m_file);

  editorGizmoSettings::writeTranslateStep(store, -1.0f);
  editorGizmoSettings::writeRotateStepDegrees(store, -1.0f);
  editorGizmoSettings::writeScaleStep(store, -1.0f);

  EXPECT_FLOAT_EQ(editorGizmoSettings::readTranslateStep(store), editorGizmoSettings::minTranslateStep);
  EXPECT_FLOAT_EQ(editorGizmoSettings::readRotateStepDegrees(store), editorGizmoSettings::minRotateStepDegrees);
  EXPECT_FLOAT_EQ(editorGizmoSettings::readScaleStep(store), editorGizmoSettings::minScaleStep);

  EXPECT_FLOAT_EQ(store.get<float>(editorGizmoSettings::translateStepKey, -1.0f), editorGizmoSettings::minTranslateStep);
  EXPECT_FLOAT_EQ(store.get<float>(editorGizmoSettings::rotateStepKey, -1.0f),
                  editorGizmoSettings::minRotateStepDegrees);
  EXPECT_FLOAT_EQ(store.get<float>(editorGizmoSettings::scaleStepKey, -1.0f), editorGizmoSettings::minScaleStep);
}

TEST_F(SettingsStoreTest, GizmoStepsRejectANonFiniteValue)
{
  SettingsStore store(m_file);

  const float inf = std::numeric_limits<float>::infinity();
  editorGizmoSettings::writeTranslateStep(store, inf);
  editorGizmoSettings::writeRotateStepDegrees(store, inf);
  editorGizmoSettings::writeScaleStep(store, inf);

  EXPECT_FLOAT_EQ(editorGizmoSettings::readTranslateStep(store), editorGizmoSettings::defaultTranslateStep);
  EXPECT_FLOAT_EQ(editorGizmoSettings::readRotateStepDegrees(store), editorGizmoSettings::defaultRotateStepDegrees);
  EXPECT_FLOAT_EQ(editorGizmoSettings::readScaleStep(store), editorGizmoSettings::defaultScaleStep);

  EXPECT_FLOAT_EQ(store.get<float>(editorGizmoSettings::translateStepKey, -1.0f),
                  editorGizmoSettings::defaultTranslateStep);
  EXPECT_FLOAT_EQ(store.get<float>(editorGizmoSettings::rotateStepKey, -1.0f),
                  editorGizmoSettings::defaultRotateStepDegrees);
  EXPECT_FLOAT_EQ(store.get<float>(editorGizmoSettings::scaleStepKey, -1.0f), editorGizmoSettings::defaultScaleStep);
}

namespace {
  [[nodiscard]] bool hasLogged(const std::shared_ptr<RingBufferSink>& sink, const LogLevel level)
  {
    const auto entries = sink->snapshot();
    return std::any_of(entries.begin(), entries.end(), [level](const LogEntry& logged)
    {
      return logged.level == level && logged.category == LogCategory::editor;
    });
  }
}

TEST_F(SettingsStoreTest, FileReturnsThePathItWasConstructedWith)
{
  const SettingsStore store(m_file);

  EXPECT_EQ(store.file(), m_file);
}

TEST_F(SettingsStoreTest, UpdateWithNothingPendingWritesNothing)
{
  SettingsStore store(m_file, std::chrono::milliseconds(0));

  store.update();

  EXPECT_FALSE(store.hasPendingWrite());
  EXPECT_FALSE(std::filesystem::exists(m_file));

  // Positive control: with a change pending and a zero delay, the same call does write.
  store.set("count", 1);
  store.update();

  EXPECT_TRUE(std::filesystem::exists(m_file));
}

TEST_F(SettingsStoreTest, SettingAsideOverwritesAnEarlierSpoiledFile)
{
  // rename replaces an existing file, so this takes the plain path, not the clear-and-retry fallback.
  writeFile("{ this is not json");

  auto spoiled = m_file;
  spoiled += ".bad";
  {
    std::ofstream out(spoiled, std::ios::trunc);
    out << "older spoiled contents";
  }

  const SettingsStore store(m_file);

  EXPECT_FALSE(std::filesystem::exists(m_file));
  ASSERT_TRUE(std::filesystem::exists(spoiled));

  std::ifstream in(spoiled);
  std::string contents;
  std::getline(in, contents);
  EXPECT_EQ(contents, "{ this is not json");
}

TEST_F(SettingsStoreTest, ASpoiledFileThatCannotBeSetAsideStaysPutAndLogsAnError)
{
  writeFile("{ this is not json");

  // A non-empty directory where the .bad file would go: neither the rename nor the clear-and-retry
  // behind it can replace it.
  auto spoiled = m_file;
  spoiled += ".bad";
  std::filesystem::create_directories(spoiled);
  {
    std::ofstream out(spoiled / "keep");
    out << "x";
  }

  const auto sink = addRingBuffer();

  const SettingsStore store(m_file);

  EXPECT_TRUE(std::filesystem::is_regular_file(m_file));
  EXPECT_TRUE(std::filesystem::is_directory(spoiled));
  EXPECT_TRUE(hasLogged(sink, LogLevel::error));
  EXPECT_EQ(store.get<int>("anything", 5), 5);
}

TEST_F(SettingsStoreTest, AWriteThatCannotMoveIntoPlaceLogsAnErrorAndStaysPending)
{
  // A non-empty directory at the settings path: the finished temporary file cannot replace it.
  std::filesystem::create_directories(m_file);
  {
    std::ofstream out(m_file / "keep");
    out << "x";
  }

  const auto sink = addRingBuffer();

  SettingsStore store(m_file);
  store.set("count", 1);
  store.flush();

  EXPECT_TRUE(hasLogged(sink, LogLevel::error));
  EXPECT_TRUE(store.hasPendingWrite());
  EXPECT_TRUE(std::filesystem::is_directory(m_file));

  EXPECT_EQ(countTemporaryFiles(), 0);
}

TEST_F(SettingsStoreTest, ASettingsPathThatIsADirectoryNeverThrowsOutOfAWrite)
{
  std::filesystem::create_directories(m_file / "inner");

  const auto sink = addRingBuffer();
  {
    SettingsStore store(m_file);
    store.set("count", 1);

    EXPECT_NO_THROW(store.flush());
    EXPECT_TRUE(store.hasPendingWrite());
    EXPECT_FALSE(std::filesystem::exists(m_file.string() + ".bad"));
    EXPECT_FALSE(logged(*sink, LogLevel::warn, "Could not read settings file"));
  }

  // Positive control: the failure was the move onto the directory, which is reported as an error.
  EXPECT_TRUE(logged(*sink, LogLevel::error, "into place"));
  EXPECT_TRUE(std::filesystem::is_directory(m_file));
}

TEST_F(SettingsStoreTest, ASettingsPathThatIsADirectoryLoadsAsDefaults)
{
  std::filesystem::create_directories(m_file);

  const SettingsStore store(m_file);

  EXPECT_EQ(store.get<int>("anything", 5), 5);
  EXPECT_FALSE(store.hasPendingWrite());
}

TEST_F(SettingsStoreTest, BoolGetAndSetTakeEveryDecisionSide)
{
  expectTypedDecisions<bool>(m_file, true, false, false, "text");
}

TEST_F(SettingsStoreTest, IntGetAndSetTakeEveryDecisionSide)
{
  expectTypedDecisions<int>(m_file, 3, 4, 9, "text");
}

TEST_F(SettingsStoreTest, FloatGetAndSetTakeEveryDecisionSide)
{
  expectTypedDecisions<float>(m_file, 0.5f, 1.5f, 2.5f, "text");
}

TEST_F(SettingsStoreTest, StringGetAndSetTakeEveryDecisionSide)
{
  expectTypedDecisions<std::string>(m_file, "one", "two", "fallback", 7);
}

TEST_F(SettingsStoreTest, FloatVectorGetAndSetTakeEveryDecisionSide)
{
  expectTypedDecisions<std::vector<float>>(m_file, { 1.0f, 2.0f }, { 3.0f }, { 9.0f }, "text");
}
