#include <gtest/gtest.h>

#include <AssetCreateFlow.h>
#include <ModelImportCheck.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace {
  using modelImportCheck::refusalReason;

  class ModelImportCheckTest : public testing::Test
  {
  protected:
    void SetUp() override
    {
      const auto* info = testing::UnitTest::GetInstance()->current_test_info();
      m_dir = std::filesystem::temp_directory_path() / (std::string("ecs3d_model_import_check_") + info->name());
      std::error_code ec;
      std::filesystem::remove_all(m_dir, ec);
      std::filesystem::create_directories(m_dir);
    }

    void TearDown() override
    {
      std::error_code ec;
      std::filesystem::remove_all(m_dir, ec);
    }

    [[nodiscard]] std::filesystem::path write(const std::string& name, const std::string& contents) const
    {
      const auto path = m_dir / name;
      std::ofstream(path, std::ios::binary) << contents;
      return path;
    }

    std::filesystem::path m_dir;
  };

  std::string glbHeader()
  {
    return std::string("glTF\x02\0\0\0\x0c\0\0\0", 12);
  }
}

TEST_F(ModelImportCheckTest, TheTrackersTextFileNamedGlbIsRefused)
{
  const auto bad = write("bad.glb", "not a glb file");
  ASSERT_EQ(std::filesystem::file_size(bad), 14u);

  EXPECT_TRUE(refusalReason(bad).has_value());
  EXPECT_FALSE(refusalReason(write("ok.glb", glbHeader())).has_value());
}

TEST_F(ModelImportCheckTest, AGlbNeedsTheMagicAndAFullHeader)
{
  EXPECT_FALSE(refusalReason(".glb", glbHeader(), 12).has_value());
  EXPECT_TRUE(refusalReason(".glb", "glTF", 4).has_value());
  EXPECT_TRUE(refusalReason(".glb", "", 0).has_value());
  EXPECT_TRUE(refusalReason(".glb", "GLTF\x02\0\0\0\x0c\0\0\0", 12).has_value());
}

TEST_F(ModelImportCheckTest, TheExtensionIsMatchedIgnoringCase)
{
  EXPECT_TRUE(refusalReason(write("bad.GLB", "not a glb file")).has_value());
  EXPECT_FALSE(refusalReason(write("ok.GLB", glbHeader())).has_value());
}

TEST_F(ModelImportCheckTest, AGltfMustBeAJsonObjectWithAnAssetMember)
{
  EXPECT_TRUE(refusalReason(write("bad.gltf", "this is not json")).has_value());
  EXPECT_TRUE(refusalReason(write("noasset.gltf", "{\"scenes\":[]}")).has_value());
  EXPECT_TRUE(refusalReason(write("array.gltf", "[1,2]")).has_value());
  EXPECT_FALSE(refusalReason(write("ok.gltf", "{\"asset\":{\"version\":\"2.0\"}}")).has_value());
}

TEST_F(ModelImportCheckTest, ALargeGltfIsJudgedByItsHeadOnly)
{
  const std::string padding(modelImportCheck::headBytes * 2, ' ');
  const auto big = write("big.gltf", "\xEF\xBB\xBF \n{\"asset\":{\"version\":\"2.0\"}}" + padding + "not json at all");
  ASSERT_GT(std::filesystem::file_size(big), modelImportCheck::headBytes);

  // Accepted although the whole file is not valid JSON, so it was not parsed whole.
  EXPECT_FALSE(refusalReason(big).has_value());
  EXPECT_FALSE(refusalReason(write("late.gltf", "{\"scenes\":[]}" + padding + "{\"asset\":{}}")).has_value());

  EXPECT_TRUE(refusalReason(write("text.gltf", "this is not json" + padding)).has_value());
  EXPECT_TRUE(refusalReason(write("blank.gltf", padding + padding)).has_value());
}

TEST_F(ModelImportCheckTest, AnObjMustBeNonEmptyTextWithoutNulBytes)
{
  EXPECT_TRUE(refusalReason(write("empty.obj", "")).has_value());
  EXPECT_TRUE(refusalReason(write("binary.obj", std::string("v 0 0 0\n\0\1\2", 12))).has_value());
  EXPECT_FALSE(refusalReason(write("ok.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n")).has_value());
}

TEST_F(ModelImportCheckTest, AnFbxIsBinaryWithItsMagicOrNonEmptyText)
{
  const std::string binary = std::string(modelImportCheck::fbxBinaryMagic) + std::string("\0\x1a\0", 3) + "rest";

  EXPECT_FALSE(refusalReason(write("bin.fbx", binary)).has_value());
  EXPECT_FALSE(refusalReason(write("text.fbx", "; FBX 7.3.0 project file\n")).has_value());
  EXPECT_TRUE(refusalReason(write("empty.fbx", "")).has_value());
  EXPECT_TRUE(refusalReason(write("junk.fbx", std::string("\0\1\2\3", 4))).has_value());
}

TEST_F(ModelImportCheckTest, AMissingFileIsRefused)
{
  EXPECT_TRUE(refusalReason(m_dir / "absent.glb").has_value());
}

TEST_F(ModelImportCheckTest, EveryShippedDefaultModelPasses)
{
  const auto models = std::filesystem::path(ECS3D_SOURCE_DIR) / "source" / "apps" / "server" / "defaultAssets" /
                      "models";

  int checked = 0;
  for (const auto& entry : std::filesystem::directory_iterator(models))
  {
    EXPECT_FALSE(refusalReason(entry.path()).has_value()) << entry.path();
    ++checked;
  }

  EXPECT_GT(checked, 0);
}

TEST_F(ModelImportCheckTest, TheCreateFlowRefusesAnUnreadableModelAndKeepsTheFormOpen)
{
  AssetCreateFlow flow;

  flow.begin(AssetCreateFlow::Type::Model, write("bad.glb", "not a glb file").string(), "bad");
  EXPECT_FALSE(flow.validateSource());
  EXPECT_FALSE(flow.error().empty());
  EXPECT_EQ(flow.pending().type, AssetCreateFlow::Type::Model);

  flow.begin(AssetCreateFlow::Type::Model, write("ok.glb", glbHeader()).string(), "ok");
  EXPECT_TRUE(flow.validateSource());
  EXPECT_TRUE(flow.error().empty());

  flow.begin(AssetCreateFlow::Type::Texture, (m_dir / "absent.png").string(), "tex");
  EXPECT_TRUE(flow.validateSource());
}
