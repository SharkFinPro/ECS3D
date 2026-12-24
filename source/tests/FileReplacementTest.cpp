#include <gtest/gtest.h>

#include "FileReplacement.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <ostream>
#include <stdexcept>
#include <string>
#include <system_error>

namespace {
  class FileReplacementTest : public testing::Test {
  protected:
    void SetUp() override
    {
      const auto* info = testing::UnitTest::GetInstance()->current_test_info();

      m_directory = std::filesystem::temp_directory_path() /
                    ("ecs3d-" + std::string(info->test_suite_name()) + "-" + std::string(info->name()));

      std::error_code error;
      std::filesystem::remove_all(m_directory, error);
      std::filesystem::create_directories(m_directory);

      m_file = m_directory / "data.bin";
      m_temporary = m_directory / "data.bin.tmp";
    }

    void TearDown() override
    {
      std::error_code error;
      std::filesystem::permissions(m_file, std::filesystem::perms::owner_write, std::filesystem::perm_options::add,
                                   error);
      std::filesystem::remove_all(m_directory, error);
    }

    static void put(const std::filesystem::path& file, const std::string& content)
    {
      std::ofstream out(file, std::ios::binary);
      out << content;
    }

    [[nodiscard]] static std::string contentsOf(const std::filesystem::path& file)
    {
      std::ifstream in(file, std::ios::binary);
      return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
    }

    [[nodiscard]] bool replaceWith(const std::filesystem::path& file, const std::string& content)
    {
      return replaceFile(file, [&content](std::ostream& out) { out << content; }, m_error);
    }

    std::filesystem::path m_directory;
    std::filesystem::path m_file;
    std::filesystem::path m_temporary;
    std::string m_error;
  };
}

TEST_F(FileReplacementTest, ReplacesTheContentsAndLeavesNoTemporaryFile)
{
  put(m_file, "old contents, longer than the new ones");

  EXPECT_TRUE(replaceWith(m_file, "new\n")) << m_error;

  EXPECT_EQ(contentsOf(m_file), "new\n");
  EXPECT_FALSE(std::filesystem::exists(m_temporary));
}

TEST_F(FileReplacementTest, AWriteThatFailsPartWayLeavesTheOldFile)
{
  put(m_file, "old");

  EXPECT_FALSE(replaceFile(m_file, [](std::ostream& out) {
    out << "half";
    out.setstate(std::ios::badbit);
  }, m_error));

  EXPECT_EQ(contentsOf(m_file), "old");
  EXPECT_FALSE(std::filesystem::exists(m_temporary));
  EXPECT_NE(m_error.find("data.bin"), std::string::npos) << m_error;
}

TEST_F(FileReplacementTest, AWriteThatThrowsLeavesTheOldFile)
{
  put(m_file, "old");

  EXPECT_FALSE(replaceFile(m_file, [](std::ostream& out) {
    out << "half";
    throw std::runtime_error("no more data");
  }, m_error));

  EXPECT_EQ(contentsOf(m_file), "old");
  EXPECT_FALSE(std::filesystem::exists(m_temporary));
  EXPECT_NE(m_error.find("data.bin"), std::string::npos) << m_error;
  EXPECT_NE(m_error.find("no more data"), std::string::npos) << m_error;
}

TEST_F(FileReplacementTest, ADestinationThatCannotBeReplacedLeavesNoTemporaryFile)
{
  std::filesystem::create_directories(m_file);
  put(m_file / "inside", "kept");

  EXPECT_FALSE(replaceWith(m_file, "new"));

  EXPECT_EQ(contentsOf(m_file / "inside"), "kept");
  EXPECT_FALSE(std::filesystem::exists(m_temporary));
  EXPECT_NE(m_error.find("data.bin"), std::string::npos) << m_error;
}

TEST_F(FileReplacementTest, ALeftoverTemporaryFileIsOverwritten)
{
  put(m_temporary, "left behind by a crash, and longer than the new contents");

  EXPECT_TRUE(replaceWith(m_file, "new")) << m_error;

  EXPECT_EQ(contentsOf(m_file), "new");
  EXPECT_FALSE(std::filesystem::exists(m_temporary));
}

TEST_F(FileReplacementTest, AReadOnlyFileIsRefusedAndKept)
{
  using std::filesystem::perms;

  put(m_file, "old");
  const auto writeBits = perms::owner_write | perms::group_write | perms::others_write;
  std::filesystem::permissions(m_file, writeBits, std::filesystem::perm_options::remove);

  EXPECT_FALSE(replaceWith(m_file, "new"));

  EXPECT_EQ(contentsOf(m_file), "old");
  EXPECT_FALSE(std::filesystem::exists(m_temporary));
  EXPECT_NE(m_error.find("data.bin"), std::string::npos) << m_error;
  EXPECT_NE(m_error.find("read-only"), std::string::npos) << m_error;

  // Positive control: the same replacement succeeds once the file is writable.
  std::filesystem::permissions(m_file, perms::owner_write, std::filesystem::perm_options::add);
  EXPECT_TRUE(replaceWith(m_file, "new")) << m_error;
  EXPECT_EQ(contentsOf(m_file), "new");
}

#ifndef _WIN32
TEST_F(FileReplacementTest, TheNewFileKeepsTheModeFromBeforeItsContentsAreWritten)
{
  using std::filesystem::perms;

  const auto privateMode = perms::owner_read | perms::owner_write;
  const auto sharedMode = privateMode | perms::group_read | perms::group_write | perms::others_read;

  for (const auto mode : { privateMode, sharedMode })
  {
    put(m_file, "old");
    std::filesystem::permissions(m_file, mode);
    auto whileWritten = perms::unknown;

    EXPECT_TRUE(replaceFile(m_file, [&](std::ostream& out) {
      whileWritten = std::filesystem::status(m_temporary).permissions();
      out << "new";
    }, m_error)) << m_error;

    EXPECT_EQ(whileWritten, mode);
    EXPECT_EQ(std::filesystem::status(m_file).permissions(), mode);
  }
}
#endif

TEST_F(FileReplacementTest, ALinkInTheTemporaryFilesPlaceIsRefused)
{
  put(m_file, "old");
  put(m_directory / "other.bin", "other");

  std::error_code linkError;
  std::filesystem::create_symlink("other.bin", m_temporary, linkError);

  if (linkError)
  {
    GTEST_SKIP() << "cannot create a symbolic link: " << linkError.message();
  }

  EXPECT_FALSE(replaceWith(m_file, "new"));

  EXPECT_FALSE(std::filesystem::is_symlink(m_file));
  EXPECT_EQ(contentsOf(m_file), "old");
  EXPECT_FALSE(std::filesystem::exists(std::filesystem::symlink_status(m_temporary)));
  EXPECT_NE(m_error.find("symbolic link"), std::string::npos) << m_error;
}

TEST_F(FileReplacementTest, ASymbolicLinkStaysALinkAndItsTargetIsReplaced)
{
  const auto folder = m_directory / "elsewhere";
  std::filesystem::create_directories(folder);
  put(folder / "target.bin", "old");

  std::error_code linkError;
  std::filesystem::create_symlink(std::filesystem::path("elsewhere") / "target.bin", m_file, linkError);

  if (linkError)
  {
    GTEST_SKIP() << "cannot create a symbolic link: " << linkError.message();
  }

  EXPECT_TRUE(replaceWith(m_file, "new")) << m_error;

  EXPECT_TRUE(std::filesystem::is_symlink(m_file));
  EXPECT_EQ(contentsOf(folder / "target.bin"), "new");
  EXPECT_FALSE(std::filesystem::exists(folder / "target.bin.tmp"));
}

TEST_F(FileReplacementTest, ASymbolicLinkToItselfIsRefused)
{
  std::error_code linkError;
  std::filesystem::create_symlink("data.bin", m_file, linkError);

  if (linkError)
  {
    GTEST_SKIP() << "cannot create a symbolic link: " << linkError.message();
  }

  EXPECT_FALSE(replaceWith(m_file, "new"));

  EXPECT_TRUE(std::filesystem::is_symlink(m_file));
  EXPECT_FALSE(std::filesystem::exists(m_temporary));
  EXPECT_NE(m_error.find("data.bin"), std::string::npos) << m_error;
}
