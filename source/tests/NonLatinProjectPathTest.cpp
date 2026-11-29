#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "ProjectPaths.h"
#include "ProjectSerializer.h"
#include "assets/AssetRegistry.h"
#include "scenes/SceneManager.h"

#include <filesystem>
#include <memory>
#include <random>
#include <string>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace
{
  namespace fs = std::filesystem;

  const fs::path emptyTemplate = fs::path(ECS3D_SOURCE_DIR) / "source" / "templates" / "empty-3d";

  // Loads the way ServerApp does for --project: the argument is a narrow string, as argv delivers it.
  bool loadLikeServer(const std::string& argument)
  {
    auto componentRegistry = std::make_shared<ComponentRegistry>();
    registerDataComponents(*componentRegistry);
    AssetRegistry assetRegistry;
    SceneManager sceneManager;
    const ProjectSerializer serializer(&assetRegistry, &sceneManager, componentRegistry);

    const auto location = locateProject(absoluteProjectArgument(argument));
    return !location.root.empty() && serializer.load(location.projectFile.string())
           && sceneManager.getCurrentScene() != nullptr;
  }

  class NonLatinProjectPath : public ::testing::Test
  {
  protected:
    void SetUp() override
    {
      m_base = fs::temp_directory_path() / ("ecs3d-utf8-path-" + std::to_string(std::random_device{}()));
      fs::create_directories(m_base);
    }

    void TearDown() override
    {
      std::error_code error;
      fs::remove_all(m_base, error);
    }

    [[nodiscard]] std::string copyTemplateTo(const char8_t* folderName) const
    {
      const auto destination = m_base / pathFromUtf8(reinterpret_cast<const char*>(folderName));
      std::error_code error;
      fs::copy(emptyTemplate, destination, fs::copy_options::recursive, error);
      EXPECT_FALSE(error) << error.message();

      return pathToUtf8(destination);
    }

    fs::path m_base;
  };
}

#ifdef _WIN32
TEST(Utf8CodePage, ProcessUsesUtf8AsItsAnsiCodePage)
{
  EXPECT_EQ(GetACP(), 65001u);
}
#endif

TEST_F(NonLatinProjectPath, AsciiFolderLoads)
{
  EXPECT_TRUE(loadLikeServer(copyTemplateTo(u8"project")));
}

TEST_F(NonLatinProjectPath, CyrillicFolderLoads)
{
  EXPECT_TRUE(loadLikeServer(copyTemplateTo(u8"\u043f\u0440\u043e\u0435\u043a\u0442")));
}

TEST_F(NonLatinProjectPath, CjkFolderLoads)
{
  EXPECT_TRUE(loadLikeServer(copyTemplateTo(u8"\u9879\u76ee\u6587\u4ef6\u5939")));
}
