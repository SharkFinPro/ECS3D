#include <gtest/gtest.h>

#include "Log.h"
#include "LogSetup.h"
#include "LogSlot.h"
#include "RingBufferSink.h"
#include "SettingsStore.h"
#include "UserDataDirectory.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <system_error>
#include <vector>

namespace {
  std::string readFile(const std::filesystem::path& file)
  {
    std::ifstream in(file);

    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }

  class LogFilePathTest : public testing::Test {
  protected:
    void SetUp() override
    {
      std::random_device randomDevice;
      m_directory = std::filesystem::temp_directory_path() /
                    ("ecs3d-logsetup-" + std::to_string(randomDevice()));

      std::error_code error;
      std::filesystem::remove_all(m_directory, error);
      std::filesystem::create_directories(m_directory);

      m_file = m_directory / "app.log";
    }

    // Cleanup lives here rather than at the end of each test so an early ASSERT_* cannot leave a sink
    // registered for every later suite to write through.
    void TearDown() override
    {
      removeSink();
      releaseCurrentLogSlot();

      std::error_code error;
      std::filesystem::remove_all(m_directory, error);
    }

    // addFileSinkFromArguments takes a C-style argv, so the strings have to outlive the call.
    std::shared_ptr<FileSink> addSink(const std::vector<std::string>& arguments,
                                      const LogCategory category = LogCategory::engine)
    {
      removeSink();

      std::vector<std::string> storage{ "app" };
      storage.insert(storage.end(), arguments.begin(), arguments.end());

      std::vector<char*> argv;
      argv.reserve(storage.size());
      for (auto& argument : storage)
      {
        argv.push_back(argument.data());
      }

      m_addedSink = addFileSinkFromArguments(static_cast<int>(argv.size()), argv.data(), "testapp",
                                             category);

      return m_addedSink;
    }

    std::shared_ptr<FileSink> addSinkInDirectory(const std::vector<std::string>& arguments)
    {
      removeSink();

      std::vector<std::string> storage{ "app" };
      storage.insert(storage.end(), arguments.begin(), arguments.end());

      std::vector<char*> argv;
      for (auto& argument : storage)
      {
        argv.push_back(argument.data());
      }

      m_addedSink = addFileSinkFromArguments(static_cast<int>(argv.size()), argv.data(), "testapp",
                                             LogCategory::engine, m_directory);

      return m_addedSink;
    }

    void removeSink()
    {
      if (m_addedSink)
      {
        Log::removeSink(m_addedSink);
        m_addedSink.reset();
      }
    }

    std::filesystem::path m_directory;
    std::filesystem::path m_file;
    std::shared_ptr<FileSink> m_addedSink;
  };
}

TEST_F(LogFilePathTest, DefaultLogFileSitsInALogsDirectoryUnderTheUserDataDirectory)
{
  const auto file = defaultLogFile("editor");

  EXPECT_EQ(file.filename(), "editor.log");
  EXPECT_EQ(file.parent_path().filename(), "logs");
  EXPECT_EQ(file.parent_path().parent_path(), userDataDirectory());
}

TEST_F(LogFilePathTest, TheUserDataDirectoryIsNamedECS3D)
{
  EXPECT_EQ(userDataDirectory().filename(), "ECS3D");
}

TEST_F(LogFilePathTest, SettingsAndLogsShareTheUserDataDirectory)
{
  EXPECT_EQ(SettingsStore::defaultFile().parent_path(), userDataDirectory());
}

TEST_F(LogFilePathTest, ALogFileArgumentQuotesAnAbsolutePathForAChildCommandLine)
{
  const auto file = std::filesystem::absolute(std::filesystem::path("data") / "my logs" / "editor.log");

  EXPECT_EQ(logFileArgumentForPath(file), "--log-file \"" + file.string() + "\"");
}

TEST_F(LogFilePathTest, ALogFileArgumentIsDroppedWhenThePathContainsAQuote)
{
  // No escape exists for a quote inside the path, so the flag is dropped rather than truncated.
  EXPECT_TRUE(logFileArgumentForPath(std::filesystem::path("data") / "my\"logs" / "editor.log").empty());
}

TEST_F(LogFilePathTest, LogFileArgumentOverridesTheDefaultAndReceivesEntries)
{
  const auto ring = std::make_shared<RingBufferSink>();
  Log::addSink(ring);

  const auto sink = addSink({ "--log-file", m_file.string() }, LogCategory::net);

  Log::removeSink(ring);

  ASSERT_NE(sink, nullptr);
  EXPECT_TRUE(sink->isOpen());
  ASSERT_TRUE(std::filesystem::exists(m_file));

  const auto announced = ring->snapshot();
  ASSERT_EQ(announced.size(), 1u);
  EXPECT_EQ(announced[0].level, LogLevel::info);
  EXPECT_EQ(announced[0].category, LogCategory::net);
  EXPECT_EQ(announced[0].message, "Logging to " + m_file.string());

  Log::info(LogCategory::engine, "through the registered sink");

  removeSink();
  sink->flush();

  const auto contents = readFile(m_file);
  EXPECT_NE(contents.find("through the registered sink"), std::string::npos);

  // Negative control: an entry written after the sink was removed must not land, so the line above
  // reaching the file is registration rather than the sink writing regardless.
  Log::info(LogCategory::engine, "after removal");
  sink->flush();
  EXPECT_EQ(readFile(m_file).find("after removal"), std::string::npos);
}

TEST_F(LogFilePathTest, ATrailingLogFileArgumentWithNoValueIsIgnored)
{
  const auto sink = addSink({ "--log-file", m_file.string(), "--log-file" });

  ASSERT_NE(sink, nullptr);
  EXPECT_TRUE(sink->isOpen());
  EXPECT_TRUE(std::filesystem::exists(m_file));
}

TEST_F(LogFilePathTest, NoLogFileArgumentRegistersNothing)
{
  EXPECT_EQ(addSink({ "--no-log-file" }), nullptr);

  EXPECT_EQ(addSink({ "--no-log-file", "--log-file", m_file.string() }), nullptr);
  EXPECT_FALSE(std::filesystem::exists(m_file));

  // Positive control: the same override without --no-log-file does create the file, so the absence
  // above is the flag winning rather than the override never working.
  const auto sink = addSink({ "--log-file", m_file.string() });
  ASSERT_NE(sink, nullptr);
  EXPECT_TRUE(std::filesystem::exists(m_file));
}

TEST_F(LogFilePathTest, ALogFileThatCannotBeOpenedWarnsAndRegistersNothing)
{
  // A directory where the file should go, so opening it for writing fails.
  const auto directoryPath = m_directory / "taken";
  std::filesystem::create_directories(directoryPath);

  const auto ring = std::make_shared<RingBufferSink>();
  Log::addSink(ring);

  const auto sink = addSink({ "--log-file", directoryPath.string() }, LogCategory::net);

  Log::removeSink(ring);

  EXPECT_EQ(sink, nullptr);

  const auto entries = ring->snapshot();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].level, LogLevel::warn);
  EXPECT_EQ(entries[0].category, LogCategory::net);
  EXPECT_EQ(entries[0].message, "Could not open log file " + directoryPath.string());

  // Positive control: a usable path through the same call registers a sink.
  EXPECT_NE(addSink({ "--log-file", m_file.string() }), nullptr);
}

TEST_F(LogFilePathTest, ALogFileArgumentNamesEveryAppsDefaultFile)
{
  for (const char* appName : { "editor", "client", "server", "editor-server", "client-server" })
  {
    const auto argument = logFileArgument(appName);

    // A quote in the real user data path yields no flag; the quoting itself is pinned above.
    if (argument.empty())
    {
      continue;
    }

    EXPECT_EQ(argument.rfind("--log-file \"", 0), 0u) << appName;
    EXPECT_TRUE(argument.ends_with(std::string(appName) + ".log\"")) << appName;
    EXPECT_TRUE(std::filesystem::path(argument.substr(12, argument.size() - 13)).is_absolute()) << appName;
  }
}

namespace {
  std::filesystem::path resolveWith(const std::map<std::string, std::string>& environment)
  {
    return userDataDirectory([&environment](const char* name) -> const char*
    {
      const auto it = environment.find(name);

      return it == environment.end() ? nullptr : it->second.c_str();
    });
  }
}

TEST(UserDataDirectory, UsesThePlatformsPreferredVariable)
{
#ifdef _WIN32
  EXPECT_EQ(resolveWith({ { "APPDATA", "/data/roaming" } }), std::filesystem::path("/data/roaming") / "ECS3D");
#elif defined(__APPLE__)
  EXPECT_EQ(resolveWith({ { "HOME", "/Users/me" } }),
            std::filesystem::path("/Users/me") / "Library" / "Application Support" / "ECS3D");
#else
  EXPECT_EQ(resolveWith({ { "XDG_CONFIG_HOME", "/cfg" }, { "HOME", "/home/me" } }),
            std::filesystem::path("/cfg") / "ECS3D");
#endif
}

TEST(UserDataDirectory, FallsBackToHomeWhereThePlatformHasASecondChoice)
{
#if !defined(_WIN32) && !defined(__APPLE__)
  EXPECT_EQ(resolveWith({ { "HOME", "/home/me" } }), std::filesystem::path("/home/me") / ".config" / "ECS3D");
  EXPECT_EQ(resolveWith({ { "XDG_CONFIG_HOME", "" }, { "HOME", "/home/me" } }),
            std::filesystem::path("/home/me") / ".config" / "ECS3D");
#else
  GTEST_SKIP() << "This platform resolves from a single variable";
#endif
}

TEST(UserDataDirectory, TreatsAnEmptyValueAsUnset)
{
#ifdef _WIN32
  const char* variable = "APPDATA";
#else
  const char* variable = "HOME";
#endif

  EXPECT_EQ(resolveWith({ { variable, "" } }), std::filesystem::path("ECS3D"));
}

TEST(UserDataDirectory, IsTheRelativeDirectoryWhenNothingIsSet)
{
  const auto directory = resolveWith({});

  EXPECT_EQ(directory, std::filesystem::path("ECS3D"));
  EXPECT_TRUE(directory.is_relative());
}

TEST_F(LogFilePathTest, TheFirstLogSlotKeepsThePlainName)
{
  const auto first = acquireLogSlot(m_directory, "editor");

  EXPECT_EQ(first.slot(), 1);
  EXPECT_TRUE(first.holdsLock());
  EXPECT_EQ(first.file(), m_directory / "editor.log");
}

TEST_F(LogFilePathTest, ALogSlotThatIsHeldPushesTheNextAcquisitionToTheNextSlot)
{
  const auto first = acquireLogSlot(m_directory, "editor");
  const auto second = acquireLogSlot(m_directory, "editor");

  EXPECT_EQ(first.slot(), 1);
  EXPECT_EQ(second.slot(), 2);
  EXPECT_EQ(second.file(), m_directory / "editor-2.log");
  EXPECT_TRUE(second.holdsLock());

  // A different app has its own slots.
  EXPECT_EQ(acquireLogSlot(m_directory, "client").slot(), 1);
}

TEST_F(LogFilePathTest, AReleasedLogSlotIsTakenAgainAndHeldOnesAreSkipped)
{
  auto first = std::make_unique<LogSlot>(acquireLogSlot(m_directory, "editor"));
  const auto second = acquireLogSlot(m_directory, "editor");
  ASSERT_EQ(second.slot(), 2);

  first.reset();
  const auto again = acquireLogSlot(m_directory, "editor");
  EXPECT_EQ(again.slot(), 1);

  EXPECT_EQ(acquireLogSlot(m_directory, "editor").slot(), 3);
}

TEST_F(LogFilePathTest, ALeftoverLogFileDoesNotTakeASlot)
{
  {
    std::ofstream(m_directory / "editor.log") << "from an earlier run";
    std::ofstream(m_directory / "editor.log.lock") << "";
  }

  const auto slot = acquireLogSlot(m_directory, "editor");

  EXPECT_EQ(slot.slot(), 1);
  EXPECT_TRUE(slot.holdsLock());

  // Positive control: the same files do push a second acquisition on once the lock is really held.
  EXPECT_EQ(acquireLogSlot(m_directory, "editor").slot(), 2);
}

TEST_F(LogFilePathTest, WhenEverySlotIsHeldTheFirstSlotsNameIsSharedWithoutALock)
{
  std::vector<LogSlot> held;
  for (int i = 0; i < LogSlot::maxSlots; ++i)
  {
    held.push_back(acquireLogSlot(m_directory, "editor"));
    ASSERT_TRUE(held.back().holdsLock());
    ASSERT_EQ(held.back().slot(), i + 1);
  }

  const auto overflow = acquireLogSlot(m_directory, "editor");

  EXPECT_FALSE(overflow.holdsLock());
  EXPECT_EQ(overflow.slot(), 1);
  EXPECT_EQ(overflow.file(), m_directory / "editor.log");
}

TEST_F(LogFilePathTest, LogSlotNamesAppendTheSlotFromTheSecondOn)
{
  EXPECT_EQ(logSlotName("editor-server", 1), "editor-server");
  EXPECT_EQ(logSlotName("editor-server", 3), "editor-server-3");
}

TEST_F(LogFilePathTest, ASpawnedServersLogFileFollowsTheSlotOfTheDefaultLog)
{
  releaseCurrentLogSlot();
  ASSERT_EQ(currentLogSlot(), 1);
  EXPECT_EQ(spawnedServerLogFile("editor-server"), defaultLogFile("editor-server"));
  EXPECT_EQ(spawnedServerLogFileArgument("editor-server"),
            logFileArgumentForPath(std::filesystem::absolute(defaultLogFile("editor-server"))));

  const auto other = acquireLogSlot(m_directory, "testapp");
  ASSERT_EQ(other.slot(), 1);

  ASSERT_NE(addSinkInDirectory({}), nullptr);
  ASSERT_EQ(currentLogSlot(), 2);

  EXPECT_EQ(spawnedServerLogFile("editor-server").filename(), "editor-server-2.log");
  EXPECT_EQ(spawnedServerLogFileArgument("editor-server"),
            logFileArgumentForPath(std::filesystem::absolute(defaultLogFile("editor-server-2"))));
  EXPECT_EQ(spawnedServerLogFile("editor-server", 5).filename(), "editor-server-5.log");

  releaseCurrentLogSlot();
  EXPECT_EQ(currentLogSlot(), 1);
}

TEST_F(LogFilePathTest, TheDefaultLogTakesASlotAndAnExplicitLogFileDoesNot)
{
  releaseCurrentLogSlot();

  ASSERT_NE(addSinkInDirectory({}), nullptr);
  EXPECT_EQ(currentLogSlot(), 1);
  EXPECT_TRUE(std::filesystem::exists(m_directory / "testapp.log"));
  // The default path holds slot 1, so the next acquisition is pushed to slot 2.
  EXPECT_EQ(acquireLogSlot(m_directory, "testapp").slot(), 2);

  releaseCurrentLogSlot();
  ASSERT_NE(addSinkInDirectory({ "--log-file", m_file.string() }), nullptr);

  // Negative: with --log-file nothing is held, so slot 1 is free again.
  EXPECT_EQ(acquireLogSlot(m_directory, "testapp").slot(), 1);
  EXPECT_EQ(currentLogSlot(), 1);
  EXPECT_TRUE(std::filesystem::exists(m_file));
}

TEST_F(LogFilePathTest, NoLogFileTakesNoSlot)
{
  releaseCurrentLogSlot();

  EXPECT_EQ(addSinkInDirectory({ "--no-log-file" }), nullptr);
  EXPECT_EQ(acquireLogSlot(m_directory, "testapp").slot(), 1);
}

TEST_F(LogFilePathTest, ADefaultLogThatCannotBeOpenedKeepsNoSlot)
{
  releaseCurrentLogSlot();
  std::filesystem::create_directories(m_directory / "testapp.log");

  EXPECT_EQ(addSinkInDirectory({}), nullptr);
  EXPECT_EQ(acquireLogSlot(m_directory, "testapp").slot(), 1);
}

namespace {
  // Read by an exit handler, which takes no argument.
  std::filesystem::path g_fileCheckedAtExit;
  std::shared_ptr<FileSink> g_sinkCheckedAtExit;

  void exitWithWhetherTheLastLineLanded()
  {
    const bool landed = readFile(g_fileCheckedAtExit).find("last line") != std::string::npos;

    // The child never reaches TearDown, and the file has to be closed before its directory can go.
    Log::removeSink(g_sinkCheckedAtExit);
    g_sinkCheckedAtExit.reset();
    std::error_code error;
    std::filesystem::remove_all(g_fileCheckedAtExit.parent_path(), error);

    std::_Exit(landed ? 42 : 1);
  }
}

TEST_F(LogFilePathTest, TheLastLinesAreWrittenWhenTheProcessExits)
{
  GTEST_FLAG_SET(death_test_style, "threadsafe");

  EXPECT_EXIT(
    {
      g_fileCheckedAtExit = m_file;
      // Registered before the sink's own handler, so it runs after it.
      std::atexit(exitWithWhetherTheLastLineLanded);
      g_sinkCheckedAtExit = addSink({ "--log-file", m_file.string() });
      m_addedSink.reset();
      Log::info(LogCategory::engine, "last line");
      std::exit(0);
    },
    testing::ExitedWithCode(42), "");
}

TEST_F(LogFilePathTest, ALogFileAnotherProcessHoldsIsOnlyAppendedTo)
{
  std::ofstream(m_file) << "theirs\n";

  bool heldElsewhere = false;
  auto theirs = lockLogFile(m_file, heldElsewhere);
  ASSERT_NE(theirs, nullptr);

  const auto sink = addSink({ "--log-file", m_file.string() });
  ASSERT_NE(sink, nullptr);
  sink->flush();

  EXPECT_EQ(readFile(m_file).find("theirs"), 0u);
  EXPECT_NE(readFile(m_file).find("Logging to"), std::string::npos);

  // Positive control: once the lock is free, the same call moves the file aside.
  removeSink();
  theirs.reset();
  ASSERT_NE(addSink({ "--log-file", m_file.string() }), nullptr);
  m_addedSink->flush();
  EXPECT_EQ(readFile(m_file).find("theirs"), std::string::npos);
}

TEST_F(LogFilePathTest, ThisProcessStillOwnsALogItLockedBefore)
{
  ASSERT_NE(addSink({ "--log-file", m_file.string() }), nullptr);
  Log::info(LogCategory::engine, "from the first sink");
  removeSink();

  ASSERT_NE(addSink({ "--log-file", m_file.string() }), nullptr);
  m_addedSink->flush();

  EXPECT_EQ(readFile(m_file).find("from the first sink"), std::string::npos);
}

TEST_F(LogFilePathTest, WithEverySlotHeldTheSharedLogIsOnlyAppendedTo)
{
  std::vector<LogSlot> held;
  for (int i = 0; i < LogSlot::maxSlots; ++i)
  {
    held.push_back(acquireLogSlot(m_directory, "testapp"));
  }
  std::ofstream(m_directory / "testapp.log") << "theirs\n";

  ASSERT_NE(addSinkInDirectory({}), nullptr);
  m_addedSink->flush();

  EXPECT_EQ(readFile(m_directory / "testapp.log").find("theirs"), 0u);
  EXPECT_NE(readFile(m_directory / "testapp.log").find("Logging to"), std::string::npos);
}

TEST_F(LogFilePathTest, ALogWhoseLockCannotBeMadeIsStillOwned)
{
  std::ofstream(m_file) << "old\n";
  std::filesystem::create_directories(m_directory / "app.log.lock");

  ASSERT_NE(addSink({ "--log-file", m_file.string() }), nullptr);
  m_addedSink->flush();

  EXPECT_EQ(readFile(m_file).find("old\n"), std::string::npos);
}
