#include <gtest/gtest.h>

#include "ContentHash.h"
#include "TextureThumbnail.h"
#include "ThumbnailStore.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

using namespace thumbnail;

namespace
{
  using Bytes = std::vector<std::uint8_t>;
  using Pixel = std::array<std::uint8_t, 4>;
  using Files = std::vector<std::filesystem::path>;

  constexpr Pixel red = {200, 30, 40, 255};
  constexpr Pixel blue = {20, 60, 220, 255};

  // An uncompressed 32-bit TGA header, top row first.
  Bytes tgaHeader(const std::uint32_t width, const std::uint32_t height)
  {
    Bytes file(18, 0);
    file[2] = 2;
    file[12] = static_cast<std::uint8_t>(width & 0xff);
    file[13] = static_cast<std::uint8_t>(width >> 8);
    file[14] = static_cast<std::uint8_t>(height & 0xff);
    file[15] = static_cast<std::uint8_t>(height >> 8);
    file[16] = 32;
    file[17] = 0x28;
    return file;
  }

  void appendPixel(Bytes& file, const Pixel& pixel)
  {
    file.insert(file.end(), {pixel[2], pixel[1], pixel[0], pixel[3]});
  }

  Bytes solidTga(const std::uint32_t width, const std::uint32_t height, const Pixel& color)
  {
    Bytes file = tgaHeader(width, height);
    for (std::size_t i = 0; i < static_cast<std::size_t>(width) * height; ++i)
    {
      appendPixel(file, color);
    }
    return file;
  }

  Pixel firstPixel(const RgbaImage& image)
  {
    return {image.pixels[0], image.pixels[1], image.pixels[2], image.pixels[3]};
  }

  void writeFile(const std::filesystem::path& path, const Bytes& bytes)
  {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  }

  Files filesIn(const std::filesystem::path& folder)
  {
    Files files;
    std::error_code error;
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
    {
      files.push_back(it->path());
    }
    return files;
  }

  class ThumbnailStoreTest : public testing::Test
  {
  protected:
    void SetUp() override
    {
      const auto* test = testing::UnitTest::GetInstance()->current_test_info();
      root = std::filesystem::temp_directory_path() /
             (std::string("ecs3d-thumbnails-") + test->name() + "-" + std::to_string(std::random_device{}()));
      std::filesystem::create_directories(root);
      cache = root / "cache";
    }

    void TearDown() override
    {
      std::error_code error;
      std::filesystem::remove_all(root, error);
    }

    std::filesystem::path source(const std::string& name, const Bytes& bytes) const
    {
      const auto path = root / name;
      writeFile(path, bytes);
      return path;
    }

    Files images() const
    {
      return filesIn(cache / "images");
    }

    std::filesystem::path root;
    std::filesystem::path cache;
  };
}

TEST(ContentHash, MatchesPublishedFnv1a128Values)
{
  const auto hashOf = [](const std::string_view text)
  {
    return contentHash({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()});
  };

  EXPECT_EQ(hashOf(""), "6c62272e07bb014262b821756295c58d");
  EXPECT_EQ(hashOf("a"), "d228cb696f1a8caf78912b704e4a8964");
  EXPECT_EQ(hashOf("foobar"), "343e1662793c64bf6f0d3597ba446f18");
}

TEST(TextureThumbnail, ShrinksKeepingAspectAndNeverEnlarges)
{
  const auto wide = decodeThumbnail(solidTga(512, 256, red));
  ASSERT_TRUE(wide);
  EXPECT_EQ(wide->width, 128u);
  EXPECT_EQ(wide->height, 64u);
  EXPECT_EQ(wide->pixels.size(), 128u * 64u * 4u);
  EXPECT_EQ(firstPixel(*wide), red);

  const auto tall = decodeThumbnail(solidTga(4, 1000, blue));
  ASSERT_TRUE(tall);
  EXPECT_EQ(tall->width, 1u);
  EXPECT_EQ(tall->height, 128u);

  const auto small = decodeThumbnail(solidTga(10, 20, blue));
  ASSERT_TRUE(small);
  EXPECT_EQ(small->width, 10u);
  EXPECT_EQ(small->height, 20u);
  EXPECT_EQ(firstPixel(*small), blue);
}

TEST(TextureThumbnail, TransparentTexelsDoNotDarkenTheAverage)
{
  Bytes file = tgaHeader(256, 256);
  for (std::size_t i = 0; i < 256u * 256u; ++i)
  {
    appendPixel(file, (i + i / 256) % 2 == 0 ? red : Pixel{0, 0, 0, 0});
  }

  const auto image = decodeThumbnail(file);

  ASSERT_TRUE(image);
  const Pixel pixel = firstPixel(*image);
  EXPECT_EQ(pixel[0], red[0]);
  EXPECT_EQ(pixel[1], red[1]);
  EXPECT_EQ(pixel[2], red[2]);
  EXPECT_NEAR(pixel[3], 128, 1);
}

TEST(TextureThumbnail, RefusesAbsurdSizesFromTheHeader)
{
  EXPECT_TRUE(isDecodableSize(4096, 4096, 4));
  EXPECT_TRUE(isDecodableSize(16384, 8192, 4));
  EXPECT_FALSE(isDecodableSize(16385, 1, 4));
  EXPECT_FALSE(isDecodableSize(1, 16385, 4));
  EXPECT_FALSE(isDecodableSize(16384, 8193, 4));
  EXPECT_FALSE(isDecodableSize(16384, 8192, 8));
  EXPECT_FALSE(isDecodableSize(0, 16, 4));

  EXPECT_TRUE(decodeThumbnail(solidTga(2, 2, red)));
  EXPECT_FALSE(decodeThumbnail(tgaHeader(20000, 20000)));
  EXPECT_FALSE(decodeThumbnail(Bytes{'n', 'o', 't', ' ', 'a', 'n', ' ', 'i', 'm', 'a', 'g', 'e'}));
}

TEST_F(ThumbnailStoreTest, AnUnchangedSourceIsNotReadAgain)
{
  const auto texture = source("texture.tga", solidTga(16, 16, red));
  const auto written = std::filesystem::last_write_time(texture);
  ASSERT_TRUE(ThumbnailStore(cache).load(texture));

  // Same size and time, other content: only reading the file could tell.
  writeFile(texture, solidTga(16, 16, blue));
  std::filesystem::last_write_time(texture, written);
  const auto reopened = ThumbnailStore(cache).load(texture);
  ASSERT_TRUE(reopened);
  EXPECT_EQ(firstPixel(*reopened), red);

  std::filesystem::last_write_time(texture, written + std::chrono::seconds(10));
  const auto changed = ThumbnailStore(cache).load(texture);
  ASSERT_TRUE(changed);
  EXPECT_EQ(firstPixel(*changed), blue);
}

TEST_F(ThumbnailStoreTest, EqualContentSharesOneImage)
{
  ThumbnailStore store(cache);
  ASSERT_TRUE(store.load(source("first.tga", solidTga(16, 16, red))));
  ASSERT_TRUE(store.load(source("second.tga", solidTga(16, 16, red))));
  EXPECT_EQ(images().size(), 1u);

  ASSERT_TRUE(store.load(source("third.tga", solidTga(16, 16, blue))));
  EXPECT_EQ(images().size(), 2u);
  EXPECT_EQ(filesIn(cache / "index").size(), 3u);
}

TEST_F(ThumbnailStoreTest, DamagedCacheFilesAreRebuilt)
{
  const auto texture = source("texture.tga", solidTga(16, 16, red));
  ASSERT_TRUE(ThumbnailStore(cache).load(texture));
  ASSERT_EQ(images().size(), 1u);
  const auto image = images().front();
  const auto index = filesIn(cache / "index").front();
  const auto imageSize = std::filesystem::file_size(image);

  const auto expectRebuilt = [&]
  {
    const auto rebuilt = ThumbnailStore(cache).load(texture);
    ASSERT_TRUE(rebuilt);
    EXPECT_EQ(firstPixel(*rebuilt), red);
    EXPECT_EQ(std::filesystem::file_size(image), imageSize);
  };

  std::filesystem::resize_file(image, imageSize / 2);
  expectRebuilt();

  // Right size and header, one pixel byte off.
  {
    std::fstream file(image, std::ios::binary | std::ios::in | std::ios::out);
    file.seekp(static_cast<std::streamoff>(imageSize) - 1);
    file.put(7);
  }
  expectRebuilt();

  writeFile(image, Bytes(imageSize, 0xab));
  expectRebuilt();

  writeFile(index, Bytes(64, 0xab));
  expectRebuilt();
  EXPECT_NE(std::filesystem::file_size(index), 64u);
}

TEST_F(ThumbnailStoreTest, AnUnwritableFolderStillMakesThumbnails)
{
  const auto texture = source("texture.tga", solidTga(16, 16, red));
  const auto blocked = source("blocked", Bytes{1});

  ThumbnailStore store(blocked);
  const auto image = store.load(texture);

  ASSERT_TRUE(image);
  EXPECT_EQ(firstPixel(*image), red);
  EXPECT_EQ(std::filesystem::file_size(blocked), 1u);
  ASSERT_TRUE(ThumbnailStore(cache).load(texture));
  EXPECT_EQ(images().size(), 1u);
}

TEST_F(ThumbnailStoreTest, AMissingOrUndecodableSourceMakesNothing)
{
  ThumbnailStore store(cache);
  EXPECT_FALSE(store.load(root / "missing.tga"));
  EXPECT_FALSE(store.load(source("broken.png", Bytes(32, 0x5a))));
  EXPECT_TRUE(images().empty());

  EXPECT_TRUE(store.load(source("good.tga", solidTga(16, 16, red))));
  EXPECT_EQ(images().size(), 1u);
}

TEST_F(ThumbnailStoreTest, TheLeastRecentlyUsedGoFirstPastTheBound)
{
  // Holds three 128x128 thumbnails and their index entries, not four.
  ThumbnailStore store(cache, 230000);
  std::filesystem::create_directories(cache / "images");
  const auto foreign = cache / "images" / "notes.txt";
  writeFile(foreign, Bytes(100, 1));

  std::vector<std::filesystem::path> textures;
  Files made;
  for (int i = 0; i < 3; ++i)
  {
    const auto color = static_cast<std::uint8_t>(i * 50);
    textures.push_back(source(std::to_string(i) + ".tga", solidTga(128, 128, {color, 0, 0, 255})));
    ASSERT_TRUE(store.load(textures.back()));
    for (const auto& image : images())
    {
      if (image != foreign && std::find(made.begin(), made.end(), image) == made.end())
      {
        made.push_back(image);
      }
    }
  }
  ASSERT_EQ(made.size(), 3u);

  const auto now = std::filesystem::file_time_type::clock::now();
  for (int i = 0; i < 3; ++i)
  {
    std::filesystem::last_write_time(made[i], now - std::chrono::hours(3 - i));
  }

  // Using the oldest makes the second one the least recently used.
  ASSERT_TRUE(store.load(textures[0]));
  ASSERT_TRUE(store.load(source("3.tga", solidTga(128, 128, blue))));

  EXPECT_TRUE(std::filesystem::exists(made[0]));
  EXPECT_FALSE(std::filesystem::exists(made[1]));
  EXPECT_TRUE(std::filesystem::exists(made[2]));
  EXPECT_TRUE(std::filesystem::exists(foreign));
}

TEST_F(ThumbnailStoreTest, ThreadsMayAskForTheSameSourcesAtOnce)
{
  const auto first = source("first.tga", solidTga(64, 64, red));
  const auto second = source("second.tga", solidTga(64, 64, blue));
  ThumbnailStore store(cache);

  std::array<bool, 4> correct{};
  std::vector<std::thread> threads;
  for (std::size_t i = 0; i < correct.size(); ++i)
  {
    threads.emplace_back([&, i]
    {
      const auto one = store.load(first);
      const auto two = store.load(second);
      correct[i] = one && two && firstPixel(*one) == red && firstPixel(*two) == blue;
    });
  }
  for (auto& thread : threads)
  {
    thread.join();
  }

  EXPECT_EQ(std::count(correct.begin(), correct.end(), true), 4);
  EXPECT_EQ(images().size(), 2u);
  for (const auto& file : images())
  {
    EXPECT_EQ(file.extension(), ".thumb");
  }
}

TEST_F(ThumbnailStoreTest, ADecoderMakesWhatIsNotCached)
{
  const auto path = source("a.bin", {1, 2, 3});
  Files sources;
  std::vector<Bytes> seen;
  const ThumbnailStore::Decoder decoder = [&](const std::filesystem::path& file,
                                              const std::span<const std::uint8_t> bytes) {
    sources.push_back(file);
    seen.emplace_back(bytes.begin(), bytes.end());
    return std::optional(RgbaImage{1, 1, {bytes.front(), 2, 3, 255}});
  };
  {
    ThumbnailStore store(cache, ThumbnailStore::defaultMaxBytes, decoder);
    const auto image = store.load(path);
    ASSERT_TRUE(image);
    EXPECT_EQ(image->pixels[0], 1);
  }
  ASSERT_EQ(sources.size(), 1u);
  EXPECT_EQ(sources[0], path);
  EXPECT_EQ(seen[0], (Bytes{1, 2, 3}));

  ThumbnailStore store(cache, ThumbnailStore::defaultMaxBytes, decoder);
  ASSERT_TRUE(store.load(path));
  EXPECT_EQ(sources.size(), 1u);

  writeFile(path, {9, 2, 3, 4});
  const auto changed = store.load(path);
  ASSERT_TRUE(changed);
  EXPECT_EQ(changed->pixels[0], 9);
  EXPECT_EQ(sources.size(), 2u);
}

TEST_F(ThumbnailStoreTest, AFailedDecodeIsNotCached)
{
  const auto path = source("a.bin", {1, 2, 3});
  int calls = 0;
  ThumbnailStore store(cache, ThumbnailStore::defaultMaxBytes,
                       [&calls](const std::filesystem::path&, const std::span<const std::uint8_t>)
                         -> std::optional<RgbaImage> {
                         if (++calls == 1)
                         {
                           throw std::runtime_error("broken");
                         }
                         if (calls == 2)
                         {
                           return std::nullopt;
                         }
                         return RgbaImage{1, 1, {7, 2, 3, 255}};
                       });

  EXPECT_THROW(static_cast<void>(store.load(path)), std::runtime_error);
  EXPECT_FALSE(store.load(path));
  EXPECT_TRUE(images().empty());
  EXPECT_TRUE(store.load(path));
  EXPECT_EQ(calls, 3);
}

TEST_F(ThumbnailStoreTest, ASourceRewrittenWhileDecodingIsNotCached)
{
  const auto path = source("a.bin", {1, 2, 3});
  int calls = 0;
  ThumbnailStore store(cache, ThumbnailStore::defaultMaxBytes,
                       [&calls](const std::filesystem::path& file, const std::span<const std::uint8_t>) {
                         if (++calls == 1)
                         {
                           writeFile(file, {4, 5, 6, 7});
                         }
                         return std::optional(RgbaImage{1, 1, {7, 2, 3, 255}});
                       });

  EXPECT_TRUE(store.load(path));
  EXPECT_TRUE(images().empty());

  // The control: an unchanged source is cached.
  EXPECT_TRUE(store.load(path));
  EXPECT_TRUE(store.load(path));
  EXPECT_EQ(calls, 2);
  EXPECT_EQ(images().size(), 1u);
}
