#include <gtest/gtest.h>

#include "ThumbnailDecoder.h"
#include "ThumbnailTestHelpers.h"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using thumbnail::makeThumbnailDecoder;
using thumbnail::maxModelFileBytes;

namespace
{
  constexpr std::size_t mebibyte = 1024 * 1024;

  using Bytes = std::vector<std::uint8_t>;

  class ThumbnailDecoderTest : public thumbnailTest::TempFolderTest
  {
  protected:
    std::filesystem::path write(const std::string& name, const std::string& text) const
    {
      const auto file = root / name;
      std::ofstream(file, std::ios::binary) << text;
      return file;
    }

    // Whether a file of this many bytes reaches the importer.
    bool imports(const std::filesystem::path& file, const std::size_t bytes)
    {
      const int before = calls;
      static_cast<void>(decoder(file, Bytes(bytes)));
      return calls > before;
    }

    int calls = 0;
    ThumbnailStore::Decoder decoder = makeThumbnailDecoder([this](const std::filesystem::path&) {
      ++calls;
      return std::optional(thumbnailTest::solidCell(9));
    });
  };

  // A 1x1 uncompressed 32-bit TGA.
  const Bytes texel{ 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 32, 0x28, 30, 20, 10, 255 };
}

TEST(ThumbnailDecoderLimit, IsByExtensionInAnyCase)
{
  EXPECT_EQ(maxModelFileBytes("a.glb"), 64 * mebibyte);
  EXPECT_EQ(maxModelFileBytes("a.GLTF"), 64 * mebibyte);
  EXPECT_EQ(maxModelFileBytes("dir.png/a.Obj"), 32 * mebibyte);
  EXPECT_EQ(maxModelFileBytes("a.fbx"), 32 * mebibyte);
  for (const auto* name : { "a.png", "a.tga", "glb", "a.glb.png" })
  {
    EXPECT_FALSE(maxModelFileBytes(name)) << name;
  }
}

TEST_F(ThumbnailDecoderTest, AModelGoesToTheImporterAndATextureDoesNot)
{
  EXPECT_TRUE(imports(root / "a.obj", 3));
  EXPECT_TRUE(imports(root / "a.FBX", 3));

  const auto image = decoder(root / "a.tga", texel);

  ASSERT_TRUE(image);
  EXPECT_EQ(image->pixels[0], 10);
  EXPECT_EQ(calls, 2);
}

TEST_F(ThumbnailDecoderTest, AModelOverItsLimitIsNotImported)
{
  EXPECT_TRUE(imports(root / "a.obj", 32 * mebibyte));
  EXPECT_FALSE(imports(root / "a.obj", 32 * mebibyte + 1));
  EXPECT_FALSE(imports(root / "a.fbx", 32 * mebibyte + 1));
  const auto gltf = write("a.gltf", "{}");
  EXPECT_TRUE(imports(gltf, 64 * mebibyte));
  EXPECT_FALSE(imports(gltf, 64 * mebibyte + 1));
}

TEST_F(ThumbnailDecoderTest, AGltfCountsTheFilesItNames)
{
  const auto gltf = write("a.gltf", R"({"buffers":[{"uri":"a%20b.bin"}],"images":[{"uri":"gone.png"}]})");
  EXPECT_TRUE(imports(gltf, 100)) << "a missing file counts nothing";

  const auto buffer = write("a b.bin", "");
  std::filesystem::resize_file(buffer, 64 * mebibyte - 100);
  EXPECT_TRUE(imports(gltf, 100));
  EXPECT_FALSE(imports(gltf, 101));

  EXPECT_FALSE(imports(write("out.gltf", R"({"buffers":[{"uri":"../a.bin"}]})"), 100));
}

TEST_F(ThumbnailDecoderTest, AThrowingImporterIsNotCached)
{
  int attempts = 0;
  ThumbnailStore store(root / "cache", ThumbnailStore::defaultMaxBytes,
                       makeThumbnailDecoder([&attempts](const std::filesystem::path&)
                                              -> std::optional<thumbnail::RgbaImage> {
                         ++attempts;
                         throw std::runtime_error("no model");
                       }));
  const auto model = write("a.obj", "v 0 0 0");

  EXPECT_THROW(static_cast<void>(store.load(model)), std::runtime_error);
  EXPECT_THROW(static_cast<void>(store.load(model)), std::runtime_error);
  EXPECT_EQ(attempts, 2);
  EXPECT_FALSE(std::filesystem::exists(root / "cache" / "images"));
}
