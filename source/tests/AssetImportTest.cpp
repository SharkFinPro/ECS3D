#include <gtest/gtest.h>

#include <AssetImport.h>
#include <ProjectPaths.h>
#include <assets/AssetRegistry.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <string>
#include <system_error>

namespace {
  namespace fs = std::filesystem;

  class AssetImportTest : public testing::Test {
  protected:
    void SetUp() override
    {
      const auto* info = testing::UnitTest::GetInstance()->current_test_info();
      std::random_device device;
      m_dir = fs::temp_directory_path() / ("ecs3d_asset_import_" + std::string(info->name()) + "_"
        + std::to_string(device()));
      m_root = m_dir / "project";
      fs::create_directories(m_root);
      fs::create_directories(m_dir / "source");
    }

    void TearDown() override
    {
      std::error_code error;
      fs::remove_all(m_dir, error);
    }

    fs::path write(const std::string& name, const std::string& content) const
    {
      const auto path = m_dir / pathFromUtf8(name.c_str());
      fs::create_directories(path.parent_path());
      std::ofstream(path, std::ios::binary) << content;
      return path;
    }

    [[nodiscard]] static std::string contents(const fs::path& path)
    {
      std::ifstream in(path, std::ios::binary);
      return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
    }

    // Every folder and file below folder, with the files' bytes.
    [[nodiscard]] static std::map<std::string, std::string> tree(const fs::path& folder)
    {
      std::map<std::string, std::string> entries;
      for (const auto& entry : fs::recursive_directory_iterator(folder))
      {
        entries[pathToUtf8(entry.path().lexically_relative(folder))] =
          entry.is_directory() ? "<folder>" : contents(entry.path());
      }
      return entries;
    }

    [[nodiscard]] AssetImportPlan plan(const fs::path& source, const std::string& name = "",
                                       const ImportKind kind = ImportKind::model) const
    {
      return planAssetImport(m_root, { source, name, kind });
    }

    fs::path m_dir;
    fs::path m_root;
  };
}

TEST_F(AssetImportTest, AModelAndATextureArriveByteEqual)
{
  const std::string binary("\0\1\2\3", 4);
  const auto model = plan(write("source/rock.glb", binary), "boulder");
  const auto texture = plan(write("source/wood.png", "png"), "..", ImportKind::texture);

  EXPECT_EQ(executeAssetImport(model).path, "assets/models/boulder.glb");
  EXPECT_EQ(executeAssetImport(texture).path, "assets/textures/wood.png");

  EXPECT_EQ(contents(m_root / "assets" / "models" / "boulder.glb"), binary);
  EXPECT_EQ(contents(m_root / "assets" / "textures" / "wood.png"), "png");
  EXPECT_EQ(std::distance(fs::directory_iterator(m_root / "assets"), fs::directory_iterator()), 2);
}

TEST_F(AssetImportTest, AMissingSourceWritesNothing)
{
  const auto planned = plan(m_dir / "source" / "rock.glb");

  EXPECT_NE(planned.error, "");
  EXPECT_NE(executeAssetImport(planned).error, "");
  EXPECT_TRUE(fs::is_empty(m_root));

  // Positive control: the same path imports once the file is there.
  EXPECT_EQ(executeAssetImport(plan(write("source/rock.glb", "x"))).error, "");
}

TEST_F(AssetImportTest, AClashNeedsAChoiceAndKeepBothSuffixes)
{
  write("project/assets/models/rock.glb", "old");
  const auto planned = plan(write("source/rock.glb", "new"));
  const auto before = tree(m_root);

  EXPECT_TRUE(planned.clash);
  EXPECT_EQ(planned.target, "assets/models/rock.glb");
  EXPECT_NE(executeAssetImport(planned).error, "");
  EXPECT_EQ(tree(m_root), before);

  EXPECT_EQ(executeAssetImport(planned, ImportClashChoice::keepBoth).path, "assets/models/rock-1.glb");
  EXPECT_EQ(executeAssetImport(planned, ImportClashChoice::keepBoth).path, "assets/models/rock-2.glb");
  EXPECT_EQ(contents(m_root / "assets/models/rock.glb"), "old");
}

TEST_F(AssetImportTest, ReplaceSwapsTheFile)
{
  write("project/assets/textures/wood.png", "old");
  const auto texture = plan(write("source/wood.png", "new"), "", ImportKind::texture);

  EXPECT_TRUE(texture.clash);
  EXPECT_EQ(executeAssetImport(texture, ImportClashChoice::replace).path, "assets/textures/wood.png");
  EXPECT_EQ(contents(m_root / "assets/textures/wood.png"), "new");
  EXPECT_EQ(std::distance(fs::directory_iterator(m_root / "assets"), fs::directory_iterator()), 1);
}

TEST_F(AssetImportTest, AFailedReplaceRestoresTheOldContent)
{
  write("project/assets/models/rock.glb", "old");
  const auto model = plan(write("source/rock.glb", "new"));
  const auto before = tree(m_root);
  const ImportMove failNew = [](const fs::path& from, const fs::path& to, std::error_code& error) {
    if (from.filename() == "new")
    {
      error = std::make_error_code(std::errc::permission_denied);
      return;
    }
    fs::rename(from, to, error);
  };

  const auto result = executeAssetImport(model, ImportClashChoice::replace, failNew);

  EXPECT_NE(result.error, "");
  EXPECT_EQ(result.path, "");
  EXPECT_EQ(tree(m_root), before);
}

TEST_F(AssetImportTest, AFailedMoveLeavesNoFoldersBehind)
{
  const ImportMove fail = [](const fs::path&, const fs::path&, std::error_code& error) {
    error = std::make_error_code(std::errc::permission_denied);
  };

  EXPECT_NE(executeAssetImport(plan(write("source/rock.glb", "new")), std::nullopt, fail).error, "");
  EXPECT_TRUE(fs::is_empty(m_root));
}

TEST_F(AssetImportTest, NoProjectFolderWritesNothing)
{
  const auto model = write("source/rock.glb", "new");
  const auto before = tree(m_dir);

  const auto planned = planAssetImport({}, { model, "rock", ImportKind::model });

  EXPECT_NE(planned.error, "");
  EXPECT_NE(executeAssetImport(planned).error, "");
  EXPECT_EQ(tree(m_dir), before);
  EXPECT_FALSE(fs::exists("assets/models/rock.glb"));
  EXPECT_EQ(plan(model).error, "");
}

TEST_F(AssetImportTest, ATypedNameCannotReachOutsideAssets)
{
  const auto model = write("source/rock.glb", "new");
  for (const std::string name : { "..\\x", "/abs/evil", "../../up", ".." })
  {
    const auto planned = plan(model, name);
    ASSERT_EQ(planned.error, "") << name;
    const auto result = executeAssetImport(planned, ImportClashChoice::replace);
    ASSERT_EQ(result.error, "") << name;
    EXPECT_EQ((m_root / pathFromUtf8(result.path.c_str())).parent_path().lexically_normal(),
              (m_root / "assets" / "models").lexically_normal()) << name;
  }
}

TEST_F(AssetImportTest, ARecordWithoutAFileIsTakenAndReplaceKeepsIt)
{
  AssetRegistry registry;
  const auto uuid = uuids::uuid::from_string("11111111-1111-1111-1111-111111111111").value();
  registry.registerAsset({ .uuid = uuid, .type = AssetType::Model, .path = "assets/models/Sphere.glb" });

  const auto planned = planAssetImport(m_root, { write("source/sphere.glb", "new"), "", ImportKind::model },
                                       recordedAssetPaths(registry));

  EXPECT_TRUE(planned.clash);
  EXPECT_EQ(planned.target, "assets/models/Sphere.glb");
  EXPECT_NE(executeAssetImport(planned).error, "");
  EXPECT_TRUE(fs::is_empty(m_root));
  EXPECT_EQ(executeAssetImport(planned, ImportClashChoice::keepBoth).path, "assets/models/Sphere-1.glb");

  const auto replaced = executeAssetImport(planned, ImportClashChoice::replace);
  ASSERT_EQ(replaced.error, "");
  ASSERT_NE(registry.getByPath(replaced.path), nullptr);
  EXPECT_EQ(registry.getByPath(replaced.path)->uuid, uuid);
  EXPECT_EQ(contents(m_root / "assets/models/Sphere.glb"), "new");
}

TEST_F(AssetImportTest, KeepBothSkipsARecordedName)
{
  AssetRegistry registry;
  registry.registerAsset({ .uuid = uuids::uuid::from_string("22222222-2222-2222-2222-222222222222").value(),
                           .type = AssetType::Model, .path = "assets/models/ROCK-1.glb" });
  write("project/assets/models/rock.glb", "old");

  const auto planned = planAssetImport(m_root, { write("source/rock.glb", "new"), "", ImportKind::model },
                                       recordedAssetPaths(registry));

  EXPECT_EQ(executeAssetImport(planned, ImportClashChoice::keepBoth).path, "assets/models/rock-2.glb");
}

TEST_F(AssetImportTest, AFailedReplaceOfARecordWithoutAFileLeavesNothing)
{
  const RecordedPath recorded = [](const std::string& path) { return std::optional(path); };
  const auto planned = planAssetImport(m_root, { write("source/rock.glb", "new"), "", ImportKind::model }, recorded);
  const ImportMove fail = [](const fs::path&, const fs::path&, std::error_code& error) {
    error = std::make_error_code(std::errc::permission_denied);
  };

  EXPECT_TRUE(planned.clash);
  EXPECT_NE(executeAssetImport(planned, ImportClashChoice::replace, fail).error, "");
  EXPECT_TRUE(fs::is_empty(m_root));
}

TEST_F(AssetImportTest, AFolderInTheWayIsNeverReplaced)
{
  const auto source = write("source/rock.glb", "new");
  const auto before = plan(source);
  write("project/assets/models/rock.glb/keep.txt", "kept");
  const auto entries = tree(m_root);

  const auto planned = plan(source);

  EXPECT_NE(planned.error, "");
  EXPECT_NE(executeAssetImport(planned, ImportClashChoice::replace).error, "");
  // The folder can also appear after the plan was made.
  EXPECT_NE(executeAssetImport(before, ImportClashChoice::replace).error, "");
  EXPECT_EQ(tree(m_root), entries);
}

TEST_F(AssetImportTest, AClashTakesTheNameAlreadyOnDisk)
{
  write("project/assets/models/Rock.glb", "old");
  if (!fs::exists(m_root / "assets/models/rock.glb"))
  {
    GTEST_SKIP() << "The file system is case-sensitive.";
  }

  const auto planned = plan(write("source/rock.glb", "new"));

  EXPECT_TRUE(planned.clash);
  EXPECT_EQ(planned.target, "assets/models/Rock.glb");
  EXPECT_EQ(executeAssetImport(planned, ImportClashChoice::replace).path, "assets/models/Rock.glb");
}

TEST_F(AssetImportTest, ImportingAFileOntoItselfKeepsItsContent)
{
  const auto source = write("project/assets/models/rock.glb", "same");
  const auto planned = plan(source);

  EXPECT_TRUE(planned.clash);
  EXPECT_EQ(executeAssetImport(planned, ImportClashChoice::replace).path, "assets/models/rock.glb");
  EXPECT_EQ(contents(source), "same");
  EXPECT_EQ(executeAssetImport(planned, ImportClashChoice::keepBoth).path, "assets/models/rock-1.glb");
  EXPECT_EQ(contents(m_root / "assets/models/rock-1.glb"), "same");
}
