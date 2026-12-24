#include <gtest/gtest.h>

#include "PortFile.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

namespace {
  using namespace std::chrono_literals;

  class PortFileTest : public ::testing::Test {
  protected:
    void SetUp() override
    {
      m_file = net::uniquePortFilePath();
    }

    void TearDown() override
    {
      std::error_code error;
      std::filesystem::remove(m_file, error);
      std::filesystem::remove(m_file.string() + ".tmp", error);
    }

    void writeRaw(const std::string& text) const
    {
      std::ofstream out(m_file, std::ios::binary | std::ios::trunc);
      out << text;
    }

    std::filesystem::path m_file;
  };
}

TEST_F(PortFileTest, UniquePathsDiffer)
{
  EXPECT_NE(net::uniquePortFilePath(), net::uniquePortFilePath());
}

TEST_F(PortFileTest, WrittenPortReadsBack)
{
  ASSERT_TRUE(net::writePortFile(m_file, 54321));

  EXPECT_EQ(net::readPortFile(m_file), std::optional<int>(54321));
  EXPECT_FALSE(std::filesystem::exists(m_file.string() + ".tmp"));
}

TEST_F(PortFileTest, RewritingReplacesThePort)
{
  ASSERT_TRUE(net::writePortFile(m_file, 1111));
  ASSERT_TRUE(net::writePortFile(m_file, 2222));

  EXPECT_EQ(net::readPortFile(m_file), std::optional<int>(2222));
}

TEST_F(PortFileTest, MissingFileIsNotAPort)
{
  EXPECT_FALSE(net::readPortFile(m_file).has_value());
}

TEST_F(PortFileTest, GarbageAndPartialContentsAreNotAccepted)
{
  writeRaw("");
  EXPECT_FALSE(net::readPortFile(m_file).has_value());

  writeRaw("abc\n");
  EXPECT_FALSE(net::readPortFile(m_file).has_value());

  writeRaw("123abc\n");
  EXPECT_FALSE(net::readPortFile(m_file).has_value());

  writeRaw("-5\n");
  EXPECT_FALSE(net::readPortFile(m_file).has_value());

  writeRaw("70000\n");
  EXPECT_FALSE(net::readPortFile(m_file).has_value());

  writeRaw("0\n");
  EXPECT_FALSE(net::readPortFile(m_file).has_value());

  writeRaw("4000\r\n");
  EXPECT_EQ(net::readPortFile(m_file), std::optional<int>(4000));
}

TEST_F(PortFileTest, WaitReturnsAnExistingPortAtOnce)
{
  ASSERT_TRUE(net::writePortFile(m_file, 3456));

  const auto result = net::waitForPortFile(m_file, 5s, [] { return false; });

  EXPECT_EQ(result.status, net::PortFileWait::found);
  EXPECT_EQ(result.port, 3456);
}

TEST_F(PortFileTest, WaitTimesOutWhenTheFileNeverAppears)
{
  const auto result = net::waitForPortFile(m_file, 150ms, [] { return false; }, 10ms);

  EXPECT_EQ(result.status, net::PortFileWait::timedOut);
  EXPECT_EQ(result.port, 0);
}

TEST_F(PortFileTest, WaitSeesAFileWrittenWhileWaiting)
{
  std::thread writer([this] {
    std::this_thread::sleep_for(100ms);
    static_cast<void>(net::writePortFile(m_file, 4567));
  });

  const auto result = net::waitForPortFile(m_file, 10s, [] { return false; }, 10ms);
  writer.join();

  EXPECT_EQ(result.status, net::PortFileWait::found);
  EXPECT_EQ(result.port, 4567);
}

TEST_F(PortFileTest, WaitIgnoresAnEmptyFileUntilItIsComplete)
{
  writeRaw("");
  std::thread writer([this] {
    std::this_thread::sleep_for(100ms);
    static_cast<void>(net::writePortFile(m_file, 4567));
  });

  const auto result = net::waitForPortFile(m_file, 10s, [] { return false; }, 10ms);
  writer.join();

  EXPECT_EQ(result.status, net::PortFileWait::found);
  EXPECT_EQ(result.port, 4567);
}

TEST_F(PortFileTest, WaitStopsWhenTheChildExitedWithoutWriting)
{
  std::atomic<int> polls = 0;

  const auto start = std::chrono::steady_clock::now();
  const auto result = net::waitForPortFile(m_file, 30s, [&polls] { return ++polls >= 3; }, 10ms);

  EXPECT_EQ(result.status, net::PortFileWait::childExited);
  EXPECT_LT(std::chrono::steady_clock::now() - start, 10s);
}

TEST_F(PortFileTest, WaitStillReturnsAPortWrittenJustBeforeTheChildExited)
{
  ASSERT_TRUE(net::writePortFile(m_file, 6789));

  const auto result = net::waitForPortFile(m_file, 5s, [] { return true; });

  EXPECT_EQ(result.status, net::PortFileWait::found);
  EXPECT_EQ(result.port, 6789);
}

TEST_F(PortFileTest, WaitStopsWhenThePauseSaysSo)
{
  int pauses = 0;

  const auto result = net::waitForPortFile(m_file, 30s, [] { return false; }, 10ms,
                                           [&pauses](const std::chrono::milliseconds) { return ++pauses == 2; });

  EXPECT_EQ(result.status, net::PortFileWait::stopped);
  EXPECT_EQ(pauses, 2);
}

TEST_F(PortFileTest, RemoveDeletesTheFileAndItsTemporarySibling)
{
  ASSERT_TRUE(net::writePortFile(m_file, 1234));
  {
    std::ofstream leftover(m_file.string() + ".tmp");
    leftover << "9";
  }
  ASSERT_TRUE(std::filesystem::exists(m_file.string() + ".tmp"));

  net::removePortFile(m_file);

  EXPECT_FALSE(std::filesystem::exists(m_file));
  EXPECT_FALSE(std::filesystem::exists(m_file.string() + ".tmp"));
}
