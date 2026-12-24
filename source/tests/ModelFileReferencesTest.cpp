#include <gtest/gtest.h>

#include <ModelFileReferences.h>
#include <ProjectPaths.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <random>
#include <string>
#include <system_error>
#include <vector>

namespace {
  namespace fs = std::filesystem;

  using Files = std::vector<std::string>;

  class ModelFileReferencesTest : public testing::Test {
  protected:
    void SetUp() override
    {
      const auto* info = testing::UnitTest::GetInstance()->current_test_info();
      std::random_device device;
      m_dir = fs::temp_directory_path() / ("ecs3d_model_refs_" + std::string(info->name()) + "_"
        + std::to_string(device()));
      fs::create_directories(m_dir);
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

    fs::path m_dir;
  };

  std::string littleEndian(const std::uint32_t value)
  {
    std::string bytes;
    for (int shift = 0; shift < 32; shift += 8)
    {
      bytes += static_cast<char>((value >> shift) & 0xFF);
    }
    return bytes;
  }
}

TEST_F(ModelFileReferencesTest, GltfNamesItsBuffersAndImagesDecodedAndSkipsDataUris)
{
  const auto model = write("m.gltf",
    R"({"asset":{},"buffers":[{"uri":"a%20b.bin"},{"uri":"data:application/octet-stream;base64,AA=="}],)"
    R"("images":[{"uri":"textures/%E3%82%B2.png"},{"uri":"./textures\\x.png"},{"bufferView":0}]})");

  const auto references = findModelFileReferences(model);

  EXPECT_EQ(references.error, "");
  EXPECT_EQ(references.files, (Files{ "a b.bin", "textures/\xE3\x82\xB2.png", "textures/x.png" }));
}

TEST_F(ModelFileReferencesTest, BadTypesInTheJsonNeitherThrowNorNameAnything)
{
  const auto odd = write("odd.gltf", R"({"buffers":5,"images":[1,"x",{"uri":7},{"uri":"ok.png"}]})");
  EXPECT_EQ(findModelFileReferences(odd).files, (Files{ "ok.png" }));

  EXPECT_NE(findModelFileReferences(write("array.gltf", "[1]")).error, "");
  EXPECT_NE(findModelFileReferences(write("broken.gltf", "{\"buffers\":")).error, "");
  EXPECT_NE(findModelFileReferences(write("short.glb", "glTF")).error, "");
}

TEST_F(ModelFileReferencesTest, AnInvalidPercentEscapeIsRefused)
{
  for (const std::string uri : { "a%zz.bin", "a%4", "%" })
  {
    const auto model = write("m.gltf", nlohmann::json{ { "buffers", { { { "uri", uri } } } } }.dump());
    EXPECT_NE(findModelFileReferences(model).error.find(uri), std::string::npos) << uri;
  }
}

TEST_F(ModelFileReferencesTest, GlbNamesTheExternalUrisOfItsJsonChunk)
{
  const std::string json = R"({"asset":{},"images":[{"uri":"skin.png"}]}  )";
  const auto size = static_cast<std::uint32_t>(json.size());
  const auto model = write("m.glb", "glTF" + littleEndian(2) + littleEndian(20 + size) + littleEndian(size) +
    "JSON" + json);

  const auto references = findModelFileReferences(model);

  EXPECT_EQ(references.error, "");
  EXPECT_EQ(references.files, (Files{ "skin.png" }));
}

TEST_F(ModelFileReferencesTest, ObjNamesItsLibrariesAndTheirMapsPastEveryOption)
{
  const auto model = write("m.obj", "\xEF\xBB\xBFMTLLIB materials/my stone.mtl\r\nv 0 0 0\r\n");
  write("materials/my stone.mtl",
    "newmtl a\r\n"
    "map_Kd -s 1 1 1 -o 0.5 -t 2 3 the color.png\r\n"
    "MAP_KS -mm 0 1 -blendu on -blendv off -clamp on -cc off spec.png\r\n"
    "bump -bm 0.5 -imfchan l -texres 512 -boost 2 ../bump.png\r\n"
    "refl -type sphere env.png\r\n"
    "map_Ns shine.png\r\n"
    "map_Kd -s 2 7\r\n"
    "Kd 1 1 1\r\n");

  const auto references = findModelFileReferences(model);

  EXPECT_EQ(references.error, "");
  EXPECT_EQ(references.files, (Files{ "materials/my stone.mtl", "materials/the color.png", "materials/spec.png",
                                      "bump.png", "materials/env.png", "materials/shine.png", "materials/7" }));
}

TEST_F(ModelFileReferencesTest, AnMtllibLineIsSplitWhenTheWholeLineIsNotAFile)
{
  const auto model = write("m.obj", "mtllib a.mtl b.mtl\n");

  EXPECT_EQ(findModelFileReferences(model).files, (Files{ "a.mtl", "b.mtl" }));
}

TEST_F(ModelFileReferencesTest, AMapThatLeavesTheModelFolderIsRefused)
{
  const auto model = write("m.obj", "mtllib sub/m.mtl\n");
  for (const std::string map : { "../../up.png", "/abs.png", "C:\\abs.png" })
  {
    write("sub/m.mtl", "map_Kd " + map + "\n");
    EXPECT_NE(findModelFileReferences(model).error.find(map), std::string::npos) << map;
  }
}

TEST_F(ModelFileReferencesTest, OtherFormatsNameNothing)
{
  EXPECT_TRUE(findModelFileReferences(write("m.fbx", "mtllib a.mtl\n")).files.empty());
  EXPECT_EQ(findModelFileReferences(write("m.OBJ", "mtllib a.mtl\n")).files, (Files{ "a.mtl" }));
}

TEST_F(ModelFileReferencesTest, EveryMapTheLoaderReadsIsNamed)
{
  const auto model = write("m.obj", "mtllib m.mtl\n");
  write("m.mtl", "map_Kn n.png\nmap_disp d.png\nmap_emissive e.png\n");

  EXPECT_EQ(findModelFileReferences(model).files, (Files{ "m.mtl", "n.png", "d.png", "e.png" }));
}

TEST_F(ModelFileReferencesTest, ABackslashJoinsLinesInAnObjButNotInAnMtl)
{
  const auto model = write("m.obj", "mtllib m.mtl\n# see \\\nmtllib commented.mtl\n");
  write("m.mtl", "# from C:\\art\\\nmap_Kd a.png\nnewmtl b \\\nmap_Ks b.png\nmap_Ka \\\n  c.png\n");

  const auto references = findModelFileReferences(model);

  EXPECT_EQ(references.error, "");
  EXPECT_EQ(references.files, (Files{ "m.mtl", "a.png", "b.png" }));
}

TEST_F(ModelFileReferencesTest, ANameThatIsNotUtf8IsRefusedWithoutEchoingIt)
{
  write("maps.mtl", "map_Kd caf\xE9.png\n");
  const std::vector<fs::path> models{
    write("library.obj", "mtllib caf\xE9.mtl\n"),
    write("map.obj", "mtllib maps.mtl\n"),
    write("uri.gltf", R"({"buffers":[{"uri":"%FF.bin"}]})")
  };

  for (const auto& model : models)
  {
    const auto references = findModelFileReferences(model);
    EXPECT_NE(references.error.find("not UTF-8"), std::string::npos) << model.filename().string();
    EXPECT_EQ(references.error.find_first_of("\xE9\xFF"), std::string::npos) << model.filename().string();
  }
}

TEST_F(ModelFileReferencesTest, AUriThatLeavesTheModelFolderIsRefused)
{
  for (const std::string uri : { "%2e%2e%2fup.bin", "..\\up.bin", "file:up.bin", "file:///up.bin", ".. /up.bin",
                                 "sub/%2E%2E%20/up.bin" })
  {
    const auto model = write("m.gltf", nlohmann::json{ { "buffers", { { { "uri", uri } } } } }.dump());
    const auto references = findModelFileReferences(model);
    EXPECT_NE(references.error.find("inside its own folder"), std::string::npos) << uri;
    EXPECT_TRUE(references.files.empty()) << uri;
  }
}

TEST_F(ModelFileReferencesTest, AnMtllibThatClimbsOutIsRefused)
{
  const auto model = write("model/m.obj", "mtllib ../out.mtl\n");
  write("out.mtl", "map_Kd a.png\n");

  EXPECT_NE(findModelFileReferences(model).error.find("../out.mtl"), std::string::npos);
}

TEST_F(ModelFileReferencesTest, ALinkThatLeadsOutOfTheModelFolderIsRefused)
{
  write("outside/secret.png", "secret");
  const auto model = write("model/m.gltf", R"({"images":[{"uri":"linked/secret.png"}]})");
  std::error_code error;
  fs::create_directory_symlink(m_dir / "outside", m_dir / "model" / "linked", error);
  if (error)
  {
    GTEST_SKIP() << "Symbolic links cannot be created here: " << error.message();
  }

  const auto references = findModelFileReferences(model);

  EXPECT_NE(references.error, "");
  EXPECT_TRUE(references.files.empty());
}
