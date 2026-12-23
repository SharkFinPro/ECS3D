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
