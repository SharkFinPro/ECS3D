#include <gtest/gtest.h>

#include <AssetImport.h>
#include <ProjectPaths.h>
#include <assets/AssetRegistry.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <nlohmann/json.hpp>
#include <random>
#include <string>
#include <system_error>
#include <vector>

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

    fs::path gltf(const std::string& name, const std::vector<std::string>& uris) const
    {
      nlohmann::json buffers = nlohmann::json::array();
      for (const auto& uri : uris)
      {
        buffers.push_back({ { "uri", uri } });
      }
      return write("source/" + name, nlohmann::json{ { "asset", {} }, { "buffers", buffers } }.dump());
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

TEST_F(AssetImportTest, AGltfArrivesCompleteAndByteEqual)
{
  const std::string binary("\0\1\2\3", 4);
  write("source/data/scene.bin", binary);
  write("source/textures/\xE3\x82\xB2 1.png", "png");
  const auto model = gltf("rock.gltf", { "data/scene.bin", "textures/%E3%82%B2%201.png" });
  const std::string text = contents(model);

  const auto result = executeAssetImport(plan(model, "boulder"));
  fs::remove_all(m_dir / "source");

  ASSERT_EQ(result.error, "");
  EXPECT_EQ(result.path, "assets/models/boulder/boulder.gltf");
  const auto folder = m_root / "assets" / "models" / "boulder";
  EXPECT_EQ(contents(folder / "boulder.gltf"), text);
  EXPECT_EQ(contents(folder / "data" / "scene.bin"), binary);
  EXPECT_EQ(contents(folder / pathFromUtf8("textures/\xE3\x82\xB2 1.png")), "png");
  EXPECT_EQ(std::distance(fs::directory_iterator(m_root / "assets"), fs::directory_iterator()), 1);
}

TEST_F(AssetImportTest, AModelAloneAndATextureStaySingleFiles)
{
  const auto model = plan(gltf("rock.gltf", {}));
  EXPECT_EQ(executeAssetImport(model).path, "assets/models/rock.gltf");

  const auto texture = plan(write("source/wood.png", "png"), "..", ImportKind::texture);
  EXPECT_EQ(executeAssetImport(texture).path, "assets/textures/wood.png");
  EXPECT_EQ(contents(m_root / "assets" / "textures" / "wood.png"), "png");
}

TEST_F(AssetImportTest, ASoundIsCopiedToTheAudioFolderAndANameClashIsAskedAbout)
{
  const auto source = write("source/jump.wav", "one");
  EXPECT_EQ(executeAssetImport(plan(source, "", ImportKind::audio)).path, "assets/audio/jump.wav");
  EXPECT_EQ(contents(m_root / "assets" / "audio" / "jump.wav"), "one");

  write("source/jump.wav", "two");
  const auto again = plan(source, "", ImportKind::audio);
  EXPECT_TRUE(again.clash);
  EXPECT_TRUE(again.replaceable);
  EXPECT_NE(executeAssetImport(again).error, "");
  EXPECT_EQ(executeAssetImport(again, ImportClashChoice::keepBoth).path, "assets/audio/jump-1.wav");
  EXPECT_EQ(executeAssetImport(again, ImportClashChoice::replace).path, "assets/audio/jump.wav");
  EXPECT_EQ(contents(m_root / "assets" / "audio" / "jump.wav"), "two");
}

TEST_F(AssetImportTest, ARefusedReferenceWritesNothingAnywhere)
{
  write("outside.bin", "secret");
  write("source/ok.bin", "ok");
  for (const std::string uri : { "../outside.bin", "..\\outside.bin", "%2e%2e/outside.bin", "/abs", "C:\\x", "C:x",
                                 "\\\\srv\\share", "http://host/x", "file:///x", ".. /outside.bin", "a%00b" })
  {
    const auto model = gltf("rock.gltf", { "ok.bin", uri });
    const auto before = tree(m_dir);

    const auto planned = plan(model);
    const auto result = executeAssetImport(planned);

    EXPECT_NE(planned.error.find(uri), std::string::npos) << uri;
    EXPECT_NE(result.error, "") << uri;
    EXPECT_EQ(tree(m_dir), before) << uri;
  }

  // Positive control: the same model without the refused reference imports.
  EXPECT_EQ(executeAssetImport(plan(gltf("rock.gltf", { "ok.bin" }))).error, "");
}

TEST_F(AssetImportTest, MissingFilesAreNamedAndTheProjectIsUnchanged)
{
  write("source/folder.bin/inner", "x");
  const auto model = gltf("rock.gltf", { "folder.bin", "b", "c", "d", "e", "f", "g" });
  const auto before = tree(m_root);

  const auto result = executeAssetImport(plan(model));

  EXPECT_EQ(result.error, "Files the model names are missing: folder.bin, b, c, d, e and 2 more");
  EXPECT_EQ(tree(m_root), before);
}

TEST_F(AssetImportTest, AReferenceThatLandsOnTheRenamedModelIsRefused)
{
  write("source/other.gltf", "x");
  const auto model = gltf("rock.gltf", { "other.gltf" });

  EXPECT_NE(plan(model, "Other").error, "");
  EXPECT_EQ(plan(model).error, "");
}

TEST_F(AssetImportTest, TwoModelsSharingADependencyNameStaySeparate)
{
  write("source/scene.bin", "first");
  ASSERT_EQ(executeAssetImport(plan(gltf("a.gltf", { "scene.bin" }))).error, "");
  write("source/scene.bin", "second");
  ASSERT_EQ(executeAssetImport(plan(gltf("b.gltf", { "scene.bin" }))).error, "");

  EXPECT_EQ(contents(m_root / "assets/models/a/scene.bin"), "first");
  EXPECT_EQ(contents(m_root / "assets/models/b/scene.bin"), "second");
}

TEST_F(AssetImportTest, AClashNeedsAChoiceAndKeepBothSuffixes)
{
  write("project/assets/models/rock.gltf", "old");
  const auto planned = plan(gltf("rock.gltf", {}));
  const auto before = tree(m_root);

  EXPECT_TRUE(planned.clash);
  EXPECT_EQ(planned.target, "assets/models/rock.gltf");
  EXPECT_NE(executeAssetImport(planned).error, "");
  EXPECT_EQ(tree(m_root), before);

  EXPECT_EQ(executeAssetImport(planned, ImportClashChoice::keepBoth).path, "assets/models/rock-1.gltf");
  EXPECT_EQ(executeAssetImport(planned, ImportClashChoice::keepBoth).path, "assets/models/rock-2.gltf");
  EXPECT_EQ(contents(m_root / "assets/models/rock.gltf"), "old");
}

TEST_F(AssetImportTest, ReplaceSwapsAFileAndAFolder)
{
  write("project/assets/textures/wood.png", "old");
  const auto texture = plan(write("source/wood.png", "new"), "", ImportKind::texture);
  EXPECT_EQ(executeAssetImport(texture, ImportClashChoice::replace).path, "assets/textures/wood.png");
  EXPECT_EQ(contents(m_root / "assets/textures/wood.png"), "new");

  write("project/assets/models/rock/scene.bin", "old");
  write("project/assets/models/rock/rock.gltf", "old");
  write("source/scene.bin", "new");
  const auto model = plan(gltf("rock.gltf", { "scene.bin" }));
  EXPECT_TRUE(model.clash);
  EXPECT_TRUE(model.replaceable);
  EXPECT_EQ(executeAssetImport(model, ImportClashChoice::replace).path, "assets/models/rock/rock.gltf");
  EXPECT_EQ(contents(m_root / "assets/models/rock/scene.bin"), "new");
  EXPECT_EQ(std::distance(fs::directory_iterator(m_root / "assets"), fs::directory_iterator()), 2);
}

TEST_F(AssetImportTest, AFolderHoldingAnotherModelIsNotReplaced)
{
  write("project/assets/models/rock/rock.gltf", "old");
  write("source/scene.bin", "new");
  const auto other = write("source/rock.obj", "mtllib scene.bin\n");
  const auto planned = plan(other);
  const auto before = tree(m_root);

  EXPECT_TRUE(planned.clash);
  EXPECT_FALSE(planned.replaceable);
  EXPECT_NE(executeAssetImport(planned, ImportClashChoice::replace).error, "");
  EXPECT_EQ(tree(m_root), before);

  // Positive control: the same import goes in beside it.
  EXPECT_EQ(executeAssetImport(planned, ImportClashChoice::keepBoth).path, "assets/models/rock-1/rock-1.obj");
}

TEST_F(AssetImportTest, AFolderWithAFileTheImportDoesNotWriteIsNotReplaced)
{
  write("project/assets/models/rock/rock.gltf", "old");
  write("project/assets/models/rock/textures/mine.png", "kept");
  write("source/scene.bin", "new");
  const auto planned = plan(gltf("rock.gltf", { "scene.bin" }));
  const auto before = tree(m_root);

  EXPECT_TRUE(planned.clash);
  EXPECT_FALSE(planned.replaceable);
  EXPECT_NE(executeAssetImport(planned, ImportClashChoice::replace).error, "");
  EXPECT_EQ(tree(m_root), before);

  // Positive control: without that file the folder is replaced.
  fs::remove(m_root / "assets/models/rock/textures/mine.png");
  EXPECT_EQ(executeAssetImport(plan(gltf("rock.gltf", { "scene.bin" })), ImportClashChoice::replace).error, "");
}

TEST_F(AssetImportTest, AFolderAnotherRecordAlsoLiesInIsNotReplaced)
{
  AssetRegistry registry;
  registry.registerAsset({ .uuid = uuids::uuid::from_string("55555555-5555-5555-5555-555555555555").value(),
                           .type = AssetType::Model, .path = "assets/models/rock/rock.gltf" });
  registry.registerAsset({ .uuid = uuids::uuid::from_string("66666666-6666-6666-6666-666666666666").value(),
                           .type = AssetType::Texture, .path = "assets/models/rock/scene.bin" });
  write("project/assets/models/rock/rock.gltf", "old");
  write("project/assets/models/rock/scene.bin", "old");
  write("source/scene.bin", "new");

  const auto planned = planAssetImport(m_root, { gltf("rock.gltf", { "scene.bin" }), "", ImportKind::model },
                                       recordedAssetPaths(registry));

  EXPECT_TRUE(planned.clash);
  EXPECT_FALSE(planned.replaceable);
  EXPECT_NE(executeAssetImport(planned, ImportClashChoice::replace).error, "");
  EXPECT_EQ(contents(m_root / "assets/models/rock/scene.bin"), "old");
}

TEST_F(AssetImportTest, ReplaceKeepsARecordWhoseFolderAndFileDifferInCase)
{
  AssetRegistry registry;
  registry.registerAsset({ .uuid = uuids::uuid::from_string("77777777-7777-7777-7777-777777777777").value(),
                           .type = AssetType::Model, .path = "assets/models/Rock/rock.gltf" });
  write("source/scene.bin", "new");

  const auto planned = planAssetImport(m_root, { gltf("ROCK.gltf", { "scene.bin" }), "", ImportKind::model },
                                       recordedAssetPaths(registry));

  EXPECT_TRUE(planned.replaceable);
  EXPECT_EQ(planned.target, "assets/models/Rock");
  EXPECT_EQ(executeAssetImport(planned, ImportClashChoice::replace).path, "assets/models/Rock/rock.gltf");
  EXPECT_EQ(contents(m_root / "assets/models/Rock/scene.bin"), "new");
}

TEST_F(AssetImportTest, AReferenceTheFileSystemTakesForTheModelDoesNotOverwriteIt)
{
  write("source/\xC3\x84.gltf", "other");
  if (!fs::exists(m_dir / "source" / pathFromUtf8("\xC3\xA4.gltf")))
  {
    GTEST_SKIP() << "The file system is case-sensitive.";
  }

  const auto planned = plan(gltf("rock.gltf", { "\xC3\x84.gltf" }), "\xC3\xA4");
  const auto result = executeAssetImport(planned);

  EXPECT_NE(result.error.find("overwrite"), std::string::npos) << result.error;
  EXPECT_TRUE(fs::is_empty(m_root));
}

TEST_F(AssetImportTest, AFailedReplaceRestoresTheOldContent)
{
  write("project/assets/models/rock/rock.gltf", "old");
  write("source/scene.bin", "new");
  const auto model = plan(gltf("rock.gltf", { "scene.bin" }));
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

  EXPECT_NE(executeAssetImport(plan(gltf("rock.gltf", {})), std::nullopt, fail).error, "");
  EXPECT_TRUE(fs::is_empty(m_root));
}

TEST_F(AssetImportTest, NoProjectFolderWritesNothing)
{
  const auto model = gltf("rock.gltf", {});
  const auto before = tree(m_dir);

  const auto planned = planAssetImport({}, { model, "rock", ImportKind::model });

  EXPECT_NE(planned.error, "");
  EXPECT_NE(executeAssetImport(planned).error, "");
  EXPECT_EQ(tree(m_dir), before);
  EXPECT_FALSE(fs::exists("assets/models/rock.gltf"));
  EXPECT_EQ(plan(model).error, "");
}

TEST_F(AssetImportTest, ATypedNameCannotReachOutsideAssets)
{
  const auto model = gltf("rock.gltf", {});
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

TEST_F(AssetImportTest, ABundleTakesARecordsSpellingAndReplaceKeepsIt)
{
  AssetRegistry registry;
  const auto uuid = uuids::uuid::from_string("33333333-3333-3333-3333-333333333333").value();
  registry.registerAsset({ .uuid = uuid, .type = AssetType::Model, .path = "assets/models/Rock/Rock.gltf" });
  write("source/scene.bin", "new");

  const auto planned = planAssetImport(m_root, { gltf("rock.gltf", { "scene.bin" }), "", ImportKind::model },
                                       recordedAssetPaths(registry));

  EXPECT_TRUE(planned.clash);
  EXPECT_TRUE(planned.replaceable);
  EXPECT_EQ(planned.target, "assets/models/Rock");
  EXPECT_EQ(executeAssetImport(planned, ImportClashChoice::keepBoth).path, "assets/models/Rock-1/Rock-1.gltf");
  const auto replaced = executeAssetImport(planned, ImportClashChoice::replace);
  ASSERT_EQ(replaced.error, "");
  ASSERT_NE(registry.getByPath(replaced.path), nullptr);
  EXPECT_EQ(registry.getByPath(replaced.path)->uuid, uuid);
}

TEST_F(AssetImportTest, ABundleFolderARecordOfAnotherModelLiesInIsNotReplaced)
{
  AssetRegistry registry;
  registry.registerAsset({ .uuid = uuids::uuid::from_string("44444444-4444-4444-4444-444444444444").value(),
                           .type = AssetType::Model, .path = "assets/models/Rock/rock.obj" });
  write("source/scene.bin", "new");

  const auto planned = planAssetImport(m_root, { gltf("rock.gltf", { "scene.bin" }), "", ImportKind::model },
                                       recordedAssetPaths(registry));

  EXPECT_TRUE(planned.clash);
  EXPECT_FALSE(planned.replaceable);
  EXPECT_NE(executeAssetImport(planned, ImportClashChoice::replace).error, "");
  EXPECT_TRUE(fs::is_empty(m_root));
  EXPECT_EQ(executeAssetImport(planned, ImportClashChoice::keepBoth).path, "assets/models/rock-1/rock-1.gltf");
}

TEST_F(AssetImportTest, ARecordWithoutAFileIsTakenAndReplaceKeepsIt)
{
  AssetRegistry registry;
  const auto uuid = uuids::uuid::from_string("11111111-1111-1111-1111-111111111111").value();
  registry.registerAsset({ .uuid = uuid, .type = AssetType::Model, .path = "assets/models/Sphere.obj" });

  const auto planned = planAssetImport(m_root, { write("source/sphere.obj", "new"), "", ImportKind::model },
                                       recordedAssetPaths(registry));

  EXPECT_TRUE(planned.clash);
  EXPECT_EQ(planned.target, "assets/models/Sphere.obj");
  EXPECT_NE(executeAssetImport(planned).error, "");
  EXPECT_TRUE(fs::is_empty(m_root));
  EXPECT_EQ(executeAssetImport(planned, ImportClashChoice::keepBoth).path, "assets/models/Sphere-1.obj");

  const auto replaced = executeAssetImport(planned, ImportClashChoice::replace);
  ASSERT_EQ(replaced.error, "");
  ASSERT_NE(registry.getByPath(replaced.path), nullptr);
  EXPECT_EQ(registry.getByPath(replaced.path)->uuid, uuid);
  EXPECT_EQ(contents(m_root / "assets/models/Sphere.obj"), "new");
}

TEST_F(AssetImportTest, KeepBothSkipsARecordedName)
{
  AssetRegistry registry;
  registry.registerAsset({ .uuid = uuids::uuid::from_string("22222222-2222-2222-2222-222222222222").value(),
                           .type = AssetType::Model, .path = "assets/models/ROCK-1.obj" });
  write("project/assets/models/rock.obj", "old");

  const auto planned = planAssetImport(m_root, { write("source/rock.obj", "new"), "", ImportKind::model },
                                       recordedAssetPaths(registry));

  EXPECT_EQ(executeAssetImport(planned, ImportClashChoice::keepBoth).path, "assets/models/rock-2.obj");
}

TEST_F(AssetImportTest, AFailedReplaceOfARecordWithoutAFileLeavesNothing)
{
  const RecordedPath recorded = [](const std::string& path) { return std::vector{ path }; };
  const auto planned = planAssetImport(m_root, { write("source/rock.obj", "new"), "", ImportKind::model }, recorded);
  const ImportMove fail = [](const fs::path&, const fs::path&, std::error_code& error) {
    error = std::make_error_code(std::errc::permission_denied);
  };

  EXPECT_TRUE(planned.clash);
  EXPECT_NE(executeAssetImport(planned, ImportClashChoice::replace, fail).error, "");
  EXPECT_TRUE(fs::is_empty(m_root));
}

TEST_F(AssetImportTest, AFolderInTheWayIsNeverReplaced)
{
  const auto source = write("source/rock.obj", "new");
  const auto before = plan(source);
  write("project/assets/models/rock.obj/keep.txt", "kept");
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
  write("project/assets/models/Rock.obj", "old");
  if (!fs::exists(m_root / "assets/models/rock.obj"))
  {
    GTEST_SKIP() << "The file system is case-sensitive.";
  }

  const auto planned = plan(write("source/rock.obj", "new"));

  EXPECT_TRUE(planned.clash);
  EXPECT_EQ(planned.target, "assets/models/Rock.obj");
  EXPECT_EQ(executeAssetImport(planned, ImportClashChoice::replace).path, "assets/models/Rock.obj");
}

TEST_F(AssetImportTest, ImportingAFileOntoItselfKeepsItsContent)
{
  const auto source = write("project/assets/models/rock.obj", "same");
  const auto planned = plan(source);

  EXPECT_TRUE(planned.clash);
  EXPECT_EQ(executeAssetImport(planned, ImportClashChoice::replace).path, "assets/models/rock.obj");
  EXPECT_EQ(contents(source), "same");
  EXPECT_EQ(executeAssetImport(planned, ImportClashChoice::keepBoth).path, "assets/models/rock-1.obj");
  EXPECT_EQ(contents(m_root / "assets/models/rock-1.obj"), "same");
}
