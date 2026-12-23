#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "ProjectSerializer.h"
#include "assets/AssetRegistry.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneManager.h"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <system_error>

namespace {
  class ProjectSaveTest : public testing::Test {
  protected:
    void SetUp() override
    {
      const auto* info = testing::UnitTest::GetInstance()->current_test_info();

      m_directory = std::filesystem::temp_directory_path() /
                    ("ecs3d-" + std::string(info->test_suite_name()) + "-" + std::string(info->name()));

      std::error_code error;
      std::filesystem::remove_all(m_directory, error);
      std::filesystem::create_directories(m_directory);

      m_file = m_directory / "project.ecs3d";
      m_temporary = m_directory / "project.ecs3d.tmp";

      m_componentRegistry = std::make_shared<ComponentRegistry>();
      registerDataComponents(*m_componentRegistry);

      m_serializer = std::make_unique<ProjectSerializer>(&m_assetRegistry, &m_sceneManager, m_componentRegistry);
    }

    void TearDown() override
    {
      std::error_code error;
      std::filesystem::remove_all(m_directory, error);
    }

    void addScene(const std::string& uuid, const std::string& name)
    {
      m_sceneManager.addScene(std::make_shared<SceneAsset>(
        uuids::uuid::from_string(uuid).value(), name, m_componentRegistry));
    }

    // Adds enough scenes to make the saved text larger than any stream buffer.
    void addManyScenes()
    {
      for (int i = 100; i < 400; ++i)
      {
        addScene("00000000-0000-0000-0000-000000000" + std::to_string(i),
                 "Scene " + std::to_string(i) + std::string(300, 'x'));
      }
    }

    [[nodiscard]] std::string savedBytes() const
    {
      std::ifstream in(m_file, std::ios::binary);
      return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
    }

    [[nodiscard]] std::size_t fileCount() const
    {
      std::size_t files = 0;

      for (const auto& entry : std::filesystem::directory_iterator(m_directory))
      {
        files += entry.exists() ? 1 : 0;
      }

      return files;
    }

#ifdef __linux__
    void expectAFullDiskToKeepThePreviousProject()
    {
      ASSERT_TRUE(m_serializer->save(m_file));
      const std::string previous = savedBytes();

      // Positive control: the changed project saves while the disk takes it.
      addScene(secondScene, "Second");
      ASSERT_TRUE(m_serializer->save(m_file));
      ASSERT_NE(savedBytes(), previous);

      const std::string kept = savedBytes();
      addScene(thirdScene, "Third");
      std::filesystem::create_symlink("/dev/full", m_temporary);

      EXPECT_FALSE(m_serializer->save(m_file));

      EXPECT_EQ(savedBytes(), kept);
      EXPECT_EQ(fileCount(), 1u);
      EXPECT_TRUE(m_serializer->load(m_file.string()));
      EXPECT_EQ(savedBytes(), kept);
    }
#endif

    static constexpr const char* firstScene = "11111111-1111-1111-1111-111111111111";
    static constexpr const char* secondScene = "22222222-2222-2222-2222-222222222222";
    static constexpr const char* thirdScene = "33333333-3333-3333-3333-333333333333";

    std::filesystem::path m_directory;
    std::filesystem::path m_file;
    std::filesystem::path m_temporary;
    AssetRegistry m_assetRegistry;
    SceneManager m_sceneManager;
    std::shared_ptr<ComponentRegistry> m_componentRegistry;
    std::unique_ptr<ProjectSerializer> m_serializer;
  };
}

TEST_F(ProjectSaveTest, ASavedProjectLoadsAgain)
{
  addScene(firstScene, "First");
  const auto saved = m_serializer->serialize();
  ASSERT_TRUE(m_serializer->save(m_file));

  m_sceneManager.clear();

  ASSERT_TRUE(m_serializer->load(m_file.string()));
  EXPECT_EQ(m_serializer->serialize(), saved);
}

TEST_F(ProjectSaveTest, SavingOverAProjectLeavesOnlyTheProjectFile)
{
  ASSERT_TRUE(m_serializer->save(m_file));
  addScene(firstScene, "First");

  ASSERT_TRUE(m_serializer->save(m_file));

  EXPECT_EQ(fileCount(), 1u);
  EXPECT_NE(savedBytes().find("First"), std::string::npos);
}

TEST_F(ProjectSaveTest, AFailedSaveKeepsThePreviousProject)
{
  ASSERT_TRUE(m_serializer->save(m_file));
  const std::string previous = savedBytes();
  addScene(firstScene, "First");

  // A directory in the temporary file's place cannot be opened for writing.
  std::filesystem::create_directories(m_temporary / "inside");

  EXPECT_FALSE(m_serializer->save(m_file));
  EXPECT_EQ(savedBytes(), previous);
}

TEST_F(ProjectSaveTest, ANameThatIsNotUtf8FailsTheSaveAndKeepsThePreviousProject)
{
  addScene(firstScene, "First");
  ASSERT_TRUE(m_serializer->save(m_file));
  const std::string previous = savedBytes();

  addScene(secondScene, "Bad \xff name");

  EXPECT_FALSE(m_serializer->save(m_file));
  EXPECT_EQ(savedBytes(), previous);
  EXPECT_EQ(fileCount(), 1u);
}

#ifdef __linux__
TEST_F(ProjectSaveTest, AFullDiskKeepsASmallPreviousProject)
{
  addScene(firstScene, "First");

  expectAFullDiskToKeepThePreviousProject();
}

TEST_F(ProjectSaveTest, AFullDiskKeepsALargePreviousProject)
{
  addManyScenes();
  ASSERT_GT(m_serializer->serialize().dump(2).size(), 100u * 1024u);

  expectAFullDiskToKeepThePreviousProject();
}
#endif
