#include <gtest/gtest.h>

#include "FileSink.h"
#include "LogFileArchive.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace {
  std::string readFile(const std::filesystem::path& file)
  {
    std::ifstream in(file, std::ios::binary);

    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }

  void writeFile(const std::filesystem::path& file, const std::string& contents)
  {
    std::ofstream out(file, std::ios::trunc | std::ios::binary);
    out << contents;
  }

  LogEntry infoEntry(std::string message)
  {
    return LogEntry{ std::chrono::system_clock::now(), LogLevel::info, LogCategory::engine, std::move(message) };
  }

  const std::string oldLog = "2026-01-02T03:04:05.006Z [info][engine] old\nsecond line\n";

  class LogFileArchiveTest : public testing::Test {
  protected:
    void SetUp() override
    {
      std::random_device randomDevice;
      m_directory = std::filesystem::temp_directory_path() /
                    ("ecs3d-logarchive-" + std::to_string(randomDevice()));

      std::error_code error;
      std::filesystem::remove_all(m_directory, error);
      std::filesystem::create_directories(m_directory);

      m_file = m_directory / "editor.log";
    }

    void TearDown() override
    {
      std::error_code error;
      std::filesystem::remove_all(m_directory, error);
    }

    [[nodiscard]] std::vector<std::string> fileNames() const
    {
      std::vector<std::string> names;
      for (const auto& entry : std::filesystem::directory_iterator(m_directory))
      {
        names.push_back(entry.path().filename().string());
      }
      std::ranges::sort(names);

      return names;
    }

    std::filesystem::path m_directory;
    std::filesystem::path m_file;
  };
}

TEST_F(LogFileArchiveTest, TheLastRunsLogIsKeptUnderTheTimeOfItsFirstLine)
{
  writeFile(m_file, oldLog);

  FileSink sink(m_file);
  sink.write(infoEntry("fresh"));

  EXPECT_EQ(readFile(m_directory / "editor.2026-01-02T03-04-05Z.log"), oldLog);
}

TEST_F(LogFileArchiveTest, AFileWithoutATimestampIsDatedByItsLastWrite)
{
  writeFile(m_file, "not a log line\n");

  // Half way into a second, so the clock conversion cannot cross into a neighboring one.
  const std::chrono::sys_seconds written =
    std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()) - std::chrono::hours(24);
  const auto offset = written + std::chrono::milliseconds(500) - std::chrono::system_clock::now();
  std::filesystem::last_write_time(
    m_file, std::filesystem::file_time_type::clock::now() +
              std::chrono::duration_cast<std::filesystem::file_time_type::duration>(offset));

  auto expected = "editor." + formatLogTimestamp(written).substr(0, 19) + "Z.log";
  std::ranges::replace(expected, ':', '-');

  const auto archive = archiveLogFile(m_file);

  EXPECT_EQ(archive.filename().string(), expected);
  EXPECT_EQ(readFile(archive), "not a log line\n");
}

TEST_F(LogFileArchiveTest, ARunStartedInTheSameSecondGetsACounterAndOverwritesNothing)
{
  const auto first = m_directory / "editor.2026-01-02T03-04-05Z.log";
  writeFile(first, "the first archive\n");
  writeFile(m_file, oldLog);

  EXPECT_EQ(archiveLogFile(m_file), m_directory / "editor.2026-01-02T03-04-05Z-2.log");

  writeFile(m_file, oldLog);

  EXPECT_EQ(archiveLogFile(m_file), m_directory / "editor.2026-01-02T03-04-05Z-3.log");
  EXPECT_EQ(readFile(first), "the first archive\n");
}

TEST_F(LogFileArchiveTest, AnEmptyFileAMissingOneAndADirectoryAreNotArchived)
{
  EXPECT_TRUE(archiveLogFile(m_file).empty());

  writeFile(m_file, "");
  EXPECT_TRUE(archiveLogFile(m_file).empty());

  std::filesystem::create_directories(m_directory / "taken.log" / "inside");
  EXPECT_TRUE(archiveLogFile(m_directory / "taken.log").empty());

  // Positive control: the same call moves a file with something in it.
  writeFile(m_file, oldLog);
  EXPECT_FALSE(archiveLogFile(m_file).empty());
  EXPECT_FALSE(std::filesystem::exists(m_file));
}

TEST_F(LogFileArchiveTest, OnlyTheNewestRunsAreKeptAndOtherFilesAreLeftAlone)
{
  const std::vector<std::string> unrelated{
    "client.2000-01-01T00-00-00Z.log",     "editor-2.2000-01-01T00-00-00Z.log",
    "editor-2.log",                        "editor.2000-01-01.log",
    "editor.2000-01-01T00-00-00Z-1.log",   "editor.2000-01-01T00-00-00Z-old.log",
    "editor.2000-01-01T00-00-00Z.log.bak", "editor.2000-01-01T00-00-00Z.txt",
    "editor.log.lock",                     "editor.notes.log"
  };
  for (const auto& name : unrelated)
  {
    writeFile(m_directory / name, "keep me\n");
  }

  // Oldest first; "-10" is newer than "-2", and a part belongs to the run of the same time.
  const std::vector<std::string> runs{
    "editor.2001-01-01T00-00-00Z.log",    "editor.2001-01-01T00-00-00Z.part.log",
    "editor.2002-01-01T00-00-00Z.log",    "editor.2003-01-01T00-00-00Z-2.log",
    "editor.2003-01-01T00-00-00Z-10.log", "editor.2004-01-01T00-00-00Z.part.log",
    "editor.2004-01-01T00-00-00Z.log",    "editor.2005-01-01T00-00-00Z.log",
    "editor.2006-01-01T00-00-00Z.log"
  };
  for (const auto& name : runs)
  {
    writeFile(m_directory / name, "a run\n");
  }

  writeFile(m_file, oldLog);
  FileSink sink(m_file);

  auto expected = unrelated;
  expected.insert(expected.end(),
                  { "editor.2003-01-01T00-00-00Z-10.log", "editor.2004-01-01T00-00-00Z.part.log",
                    "editor.2004-01-01T00-00-00Z.log", "editor.2005-01-01T00-00-00Z.log",
                    "editor.2006-01-01T00-00-00Z.log", "editor.2026-01-02T03-04-05Z.log", "editor.log" });
  std::ranges::sort(expected);

  EXPECT_EQ(fileNames(), expected);
}

TEST_F(LogFileArchiveTest, ALogThatAnotherWriterHoldsOpenStillOpens)
{
  std::ofstream other(m_file, std::ios::trunc | std::ios::binary);
  other << oldLog << std::flush;

  FileSink sink(m_file);
  ASSERT_TRUE(sink.isOpen());
  sink.write(infoEntry("fresh"));
  sink.flush();

  EXPECT_NE(readFile(m_file).find("fresh"), std::string::npos);
  EXPECT_EQ(readFile(m_directory / "editor.2026-01-02T03-04-05Z.log"), oldLog);
}

TEST_F(LogFileArchiveTest, ALogThatCannotBeRenamedIsCopiedAndEmptied)
{
  writeFile(m_file, oldLog);
  std::ofstream other(m_file, std::ios::app | std::ios::binary);

  std::error_code error;
  std::filesystem::rename(m_file, m_directory / "probe", error);
  if (!error)
  {
    GTEST_SKIP() << "This platform renames a file that is held open";
  }

  FileSink sink(m_file);
  sink.write(infoEntry("fresh"));
  sink.flush();

  EXPECT_EQ(readFile(m_directory / "editor.2026-01-02T03-04-05Z.log"), oldLog);
  EXPECT_EQ(readFile(m_file).find("old"), std::string::npos);
  EXPECT_NE(readFile(m_file).find("fresh"), std::string::npos);
}
