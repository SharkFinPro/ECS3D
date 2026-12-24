#include <gtest/gtest.h>

#include "FileSink.h"
#include "Log.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace {
  std::vector<std::string> readLines(const std::filesystem::path& file)
  {
    std::vector<std::string> lines;

    std::ifstream in(file);
    std::string line;
    while (std::getline(in, line))
    {
      lines.push_back(line);
    }

    return lines;
  }

  // 2026-01-02T03:04:05Z, so archive names are known.
  const std::chrono::system_clock::time_point runStart{ std::chrono::seconds{ 1767323045 } };

  LogEntry entry(const LogLevel level, std::string message)
  {
    return LogEntry{ runStart, level, LogCategory::engine, std::move(message) };
  }

  // Long enough that the worker writes nothing while a test runs.
  FileSinkOptions held()
  {
    FileSinkOptions options;
    options.flushInterval = std::chrono::hours(1);

    return options;
  }

  FileSinkOptions smallFiles()
  {
    FileSinkOptions options;
    options.maxFileBytes = 300;

    return options;
  }

  // Each line is flushed on its own, so every one can rotate the file.
  void writeNumbered(FileSink& sink, const int count)
  {
    for (int i = 0; i < count; ++i)
    {
      auto line = entry(LogLevel::info, "line " + std::to_string(i));
      line.time += std::chrono::seconds(i);
      sink.write(line);
      sink.flush();
    }
  }

  class FileSinkTest : public testing::Test {
  protected:
    void SetUp() override
    {
      std::random_device randomDevice;
      m_directory = std::filesystem::temp_directory_path() /
                    ("ecs3d-filesink-" + std::to_string(randomDevice()));

      std::error_code error;
      std::filesystem::remove_all(m_directory, error);
      std::filesystem::create_directories(m_directory);

      m_file = m_directory / "engine.log";
    }

    void TearDown() override
    {
      if (m_addedSink)
      {
        Log::removeSink(m_addedSink);
        Log::setMinimumLevel(LogLevel::info);
        // Closes the file before the directory goes.
        m_addedSink.reset();
      }

      std::error_code error;
      std::filesystem::remove_all(m_directory, error);
    }

    std::filesystem::path m_directory;
    std::filesystem::path m_file;
    std::shared_ptr<LogSink> m_addedSink;
  };
}

TEST_F(FileSinkTest, WritesOneLinePerEntryInOrder)
{
  FileSink sink(m_file);

  sink.write(LogEntry{ std::chrono::system_clock::now(), LogLevel::info, LogCategory::physics, "first" });
  sink.write(LogEntry{ std::chrono::system_clock::now(), LogLevel::error, LogCategory::net, "second" });

  sink.flush();
  const auto lines = readLines(m_file);

  ASSERT_EQ(lines.size(), 2u);
  EXPECT_NE(lines[0].find("[info][physics] first"), std::string::npos);
  EXPECT_NE(lines[1].find("[error][net] second"), std::string::npos);
}

TEST_F(FileSinkTest, FormatsTheTimestampDeterministically)
{
  FileSink sink(m_file);

  const std::chrono::system_clock::time_point time{ std::chrono::seconds{ 1767323045 } +
                                                      std::chrono::milliseconds{ 6 } };

  sink.write(LogEntry{ time, LogLevel::info, LogCategory::engine, "message" });
  sink.flush();

  const auto lines = readLines(m_file);

  ASSERT_EQ(lines.size(), 1u);
  EXPECT_TRUE(lines[0].starts_with("2026-01-02T03:04:05.006Z ["));
}

TEST_F(FileSinkTest, CreatesMissingParentDirectories)
{
  const auto file = m_directory / "a" / "b" / "engine.log";

  FileSink sink(file);

  EXPECT_TRUE(sink.isOpen());

  sink.write(LogEntry{ std::chrono::system_clock::now(), LogLevel::info, LogCategory::engine, "nested" });
  sink.flush();

  const auto lines = readLines(file);
  ASSERT_EQ(lines.size(), 1u);
  EXPECT_NE(lines[0].find("nested"), std::string::npos);
}

TEST_F(FileSinkTest, StartsAFreshFileOverAnExistingOne)
{
  {
    std::ofstream stale(m_file, std::ios::trunc);
    stale << "stale line\n";
  }

  FileSink sink(m_file);
  sink.write(LogEntry{ std::chrono::system_clock::now(), LogLevel::info, LogCategory::engine, "fresh" });
  sink.flush();

  const auto lines = readLines(m_file);

  for (const auto& line : lines)
  {
    EXPECT_EQ(line.find("stale line"), std::string::npos);
  }

  // Positive control: the new entry actually landed, so the absence above is a fresh file rather than
  // write() silently failing.
  bool foundFresh = false;
  for (const auto& line : lines)
  {
    if (line.find("fresh") != std::string::npos)
    {
      foundFresh = true;
    }
  }
  EXPECT_TRUE(foundFresh);
}

TEST_F(FileSinkTest, AnUnopenablePathLeavesTheSinkClosedWithoutThrowing)
{
  // The fixture directory itself exists as a directory, so opening it as a file must fail.
  FileSink sink(m_directory);

  EXPECT_FALSE(sink.isOpen());
  EXPECT_NO_THROW(
    sink.write(LogEntry{ std::chrono::system_clock::now(), LogLevel::info, LogCategory::engine, "nowhere" }));

  // Positive control: a valid path in the same directory opens fine, so the failure above is about the
  // path being a directory rather than something wrong with the fixture directory in general.
  FileSink validSink(m_file);
  EXPECT_TRUE(validSink.isOpen());
}

TEST_F(FileSinkTest, WorksThroughTheLogFacade)
{
  auto sink = std::make_shared<FileSink>(m_file);
  m_addedSink = sink;
  Log::addSink(sink);

  Log::warn(LogCategory::assets, "via log");
  sink->flush();

  const auto lines = readLines(m_file);

  ASSERT_EQ(lines.size(), 1u);
  EXPECT_NE(lines[0].find("[warn][assets] via log"), std::string::npos);
}

TEST_F(FileSinkTest, InfoLinesWaitForTheWorkerAndAnErrorPutsThemAllOnDisk)
{
  FileSink sink(m_file, held());

  for (int i = 0; i < 1000; ++i)
  {
    sink.write(entry(LogLevel::info, "line " + std::to_string(i)));
  }
  EXPECT_TRUE(readLines(m_file).empty());

  sink.write(entry(LogLevel::error, "boom"));

  const auto lines = readLines(m_file);
  ASSERT_EQ(lines.size(), 1001u);
  for (int i = 0; i < 1000; ++i)
  {
    EXPECT_TRUE(lines[i].ends_with("line " + std::to_string(i))) << lines[i];
  }
  EXPECT_TRUE(lines.back().ends_with("boom"));
}

TEST_F(FileSinkTest, FlushAndFinishWriteWhatIsQueued)
{
  FileSink sink(m_file, held());

  sink.write(entry(LogLevel::info, "flushed"));
  sink.flush();
  EXPECT_EQ(readLines(m_file).size(), 1u);

  sink.write(entry(LogLevel::info, "finished"));
  sink.finish();
  sink.finish();
  EXPECT_EQ(readLines(m_file).size(), 2u);

  // With the worker gone, a line is written by the caller.
  sink.write(entry(LogLevel::info, "after"));
  const auto lines = readLines(m_file);
  ASSERT_EQ(lines.size(), 3u);
  EXPECT_TRUE(lines[2].ends_with("after"));
}

TEST_F(FileSinkTest, DestroyingTheSinkWritesWhatIsQueued)
{
  {
    FileSink sink(m_file, held());
    sink.write(entry(LogLevel::info, "queued"));
  }

  EXPECT_EQ(readLines(m_file).size(), 1u);
}

TEST_F(FileSinkTest, TheWorkerWritesWithoutBeingAsked)
{
  FileSink sink(m_file);
  sink.write(entry(LogLevel::info, "queued"));

  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (readLines(m_file).empty() && std::chrono::steady_clock::now() < deadline)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }

  EXPECT_EQ(readLines(m_file).size(), 1u);
}

TEST_F(FileSinkTest, AQueuePastItsLimitIsWrittenByTheCaller)
{
  auto options = held();
  options.maxQueuedBytes = 1;
  FileSink sink(m_file, options);

  sink.write(entry(LogLevel::info, "too much"));

  EXPECT_EQ(readLines(m_file).size(), 1u);
}

TEST_F(FileSinkTest, EachThreadsLinesStayInOrder)
{
  static constexpr int threadCount = 4;
  static constexpr int perThread = 500;

  FileSink sink(m_file);

  std::vector<std::thread> threads;
  for (int t = 0; t < threadCount; ++t)
  {
    threads.emplace_back([&sink, t]
    {
      for (int i = 0; i < perThread; ++i)
      {
        const auto level = i % 100 == 99 ? LogLevel::error : LogLevel::info;
        sink.write(entry(level, "thread " + std::to_string(t) + " line " + std::to_string(i)));
      }
    });
  }
  for (auto& thread : threads)
  {
    thread.join();
  }
  sink.flush();

  const auto lines = readLines(m_file);
  ASSERT_EQ(lines.size(), static_cast<std::size_t>(threadCount * perThread));

  std::vector<int> next(threadCount, 0);
  for (const auto& line : lines)
  {
    const int t = std::stoi(line.substr(line.find("thread ") + 7));
    const int i = std::stoi(line.substr(line.find(" line ") + 6));
    ASSERT_EQ(i, next[t]++) << line;
  }
}

TEST_F(FileSinkTest, ARunPastTheSizeLimitKeepsTheCurrentFileAndOnePart)
{
  const auto part = m_directory / "engine.2026-01-02T03-04-05Z.part.log";

  FileSink sink(m_file, smallFiles());
  writeNumbered(sink, 100);

  EXPECT_EQ(std::distance(std::filesystem::directory_iterator(m_directory), {}), 2);
  ASSERT_TRUE(std::filesystem::exists(part));

  // Over by at most the last line.
  EXPECT_LT(std::filesystem::file_size(part), 400u);
  EXPECT_LT(std::filesystem::file_size(m_file), 400u);

  const auto current = readLines(m_file);
  ASSERT_GE(current.size(), 2u);
  EXPECT_TRUE(current[0].starts_with("2026-01-02T03:04:05.000Z "));
  EXPECT_NE(current[0].find(part.filename().string()), std::string::npos) << current[0];
  EXPECT_TRUE(current.back().ends_with("line 99"));

  // The part ends where the current file picks up.
  const auto earlier = readLines(part);
  const int lastOfPart = std::stoi(earlier.back().substr(earlier.back().find("] line ") + 7));
  EXPECT_TRUE(current[1].ends_with("line " + std::to_string(lastOfPart + 1))) << current[1];
}

TEST_F(FileSinkTest, TheNextRunArchivesASplitRunUnderOneTime)
{
  {
    FileSink sink(m_file, smallFiles());
    writeNumbered(sink, 20);
  }

  FileSink next(m_file, smallFiles());

  EXPECT_TRUE(std::filesystem::exists(m_directory / "engine.2026-01-02T03-04-05Z.part.log"));
  EXPECT_TRUE(std::filesystem::exists(m_directory / "engine.2026-01-02T03-04-05Z.log"));
}

TEST_F(FileSinkTest, ARunsPartDoesNotPushOutEarlierRuns)
{
  std::vector<std::filesystem::path> earlier;
  for (int year = 2001; year <= 2005; ++year)
  {
    earlier.push_back(m_directory / ("engine." + std::to_string(year) + "-01-01T00-00-00Z.log"));
    std::ofstream(earlier.back()) << "a run\n";
  }

  FileSink sink(m_file, smallFiles());
  writeNumbered(sink, 100);

  ASSERT_TRUE(std::filesystem::exists(m_directory / "engine.2026-01-02T03-04-05Z.part.log"));
  for (const auto& run : earlier)
  {
    EXPECT_TRUE(std::filesystem::exists(run)) << run;
  }
}

TEST_F(FileSinkTest, AFileThatCannotBeMovedAsideIsTruncated)
{
  const auto part = m_directory / "engine.2026-01-02T03-04-05Z.part.log";

  FileSink sink(m_file, smallFiles());
  writeNumbered(sink, 10);
  ASSERT_TRUE(std::filesystem::is_regular_file(part));

  // Nothing can be renamed over a directory with something in it.
  std::filesystem::remove(part);
  std::filesystem::create_directories(part / "inside");

  writeNumbered(sink, 100);

  EXPECT_LT(std::filesystem::file_size(m_file), 400u);
  const auto lines = readLines(m_file);
  ASSERT_FALSE(lines.empty());
  EXPECT_NE(lines[0].find("discarded"), std::string::npos) << lines[0];
  EXPECT_TRUE(lines.back().ends_with("line 99"));
}

TEST_F(FileSinkTest, ASinkThatDoesNotOwnTheFileAppendsAndMovesNothing)
{
  const std::string old = "2026-01-02T03:04:05.006Z [info][engine] old";
  std::ofstream(m_file) << old << "\n";
  for (int year = 2001; year <= 2006; ++year)
  {
    std::ofstream(m_directory / ("engine." + std::to_string(year) + "-01-01T00-00-00Z.log")) << "a run\n";
  }

  {
    auto options = smallFiles();
    options.owner = false;
    FileSink sink(m_file, options);
    writeNumbered(sink, 100);
  }

  const auto lines = readLines(m_file);
  ASSERT_EQ(lines.size(), 101u);
  EXPECT_EQ(lines.front(), old);
  EXPECT_TRUE(lines.back().ends_with("line 99"));
  EXPECT_EQ(std::distance(std::filesystem::directory_iterator(m_directory), {}), 7);

  // Positive control: an owner in the same place archives and prunes.
  FileSink owner(m_file, smallFiles());
  EXPECT_TRUE(std::filesystem::exists(m_directory / "engine.2026-01-02T03-04-05Z.log"));
  EXPECT_FALSE(std::filesystem::exists(m_directory / "engine.2001-01-01T00-00-00Z.log"));
}

TEST_F(FileSinkTest, TheOwnerDoesNotWriteOverAnotherSinksLines)
{
  FileSink owner(m_file);
  FileSinkOptions options;
  options.owner = false;
  FileSink other(m_file, options);

  owner.write(entry(LogLevel::error, "first"));
  other.write(entry(LogLevel::error, "second"));
  owner.write(entry(LogLevel::error, "third"));

  const auto lines = readLines(m_file);
  ASSERT_EQ(lines.size(), 3u);
  EXPECT_TRUE(lines[0].ends_with("first"));
  EXPECT_TRUE(lines[1].ends_with("second"));
  EXPECT_TRUE(lines[2].ends_with("third"));
}

TEST_F(FileSinkTest, APartThatCannotBeRenamedIsCopied)
{
  const auto part = m_directory / "engine.2026-01-02T03-04-05Z.part.log";

  FileSink sink(m_file, smallFiles());
  std::ofstream other(m_file, std::ios::app | std::ios::binary);

  std::error_code error;
  std::filesystem::rename(m_file, m_directory / "probe", error);
  if (!error)
  {
    GTEST_SKIP() << "This platform renames a file that is held open";
  }

  writeNumbered(sink, 10);

  ASSERT_TRUE(std::filesystem::is_regular_file(part));
  EXPECT_TRUE(readLines(part).front().ends_with("line 0"));
  EXPECT_LT(std::filesystem::file_size(m_file), 400u);
}
