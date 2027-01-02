#include <gtest/gtest.h>

#include "TextureThumbnails.h"
#include "ThumbnailTestHelpers.h"
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace thumbnailTest;

namespace
{
  // Keeps each loaded page file's bytes under a made-up texture id.
  struct FakeLoader
  {
    std::map<std::uint64_t, std::vector<std::uint8_t>> pages;
    std::set<std::uint64_t> live;
    std::vector<std::filesystem::path> files;
    std::uint64_t next = 0;
    int failures = 0;  // how many loads still fail
    int attempts = 0;
    bool throws = false;
    std::uint64_t swaps = 0;  // added to every drawn id, as if the engine had swapped the images
    bool drawable = true;

    TextureThumbnails::PageLoader loader()
    {
      return {
        [this](const std::filesystem::path& file) -> std::uint64_t {
          ++attempts;
          if (failures > 0)
          {
            --failures;
            if (throws)
            {
              throw std::runtime_error("no texture");
            }
            return 0;
          }

          std::ifstream in(file, std::ios::binary);
          pages[++next] = { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
          files.push_back(file);
          live.insert(next);
          return next;
        },
        [this](const std::uint64_t id) { live.erase(id); },
        [this](const std::uint64_t id) { return drawable ? id + swaps : 0; }
      };
    }

    // The red at the tile's first texel (TGA stores blue first).
    int red(const TextureThumbnails::Tile& tile) const
    {
      const auto x = static_cast<std::size_t>(tile.uv.u0 * thumbnail::pageSide);
      const auto y = static_cast<std::size_t>(tile.uv.v0 * thumbnail::pageSide);
      return pages.at(tile.texture)[18 + (y * thumbnail::pageSide + x) * 4 + 2];
    }
  };

  // A solid uncompressed 32-bit TGA.
  void writeTexture(const std::filesystem::path& file, const std::uint8_t red, const std::uint8_t width = 4,
                    const std::uint8_t height = 4)
  {
    std::filesystem::create_directories(file.parent_path());
    std::vector<char> bytes(18, 0);
    bytes[2] = 2;
    bytes[12] = static_cast<char>(width);
    bytes[14] = static_cast<char>(height);
    bytes[16] = 32;
    bytes[17] = 0x28;
    for (int i = 0; i < width * height; ++i)
    {
      bytes.insert(bytes.end(), { 0, 0, static_cast<char>(red), static_cast<char>(255) });
    }

    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  }

  std::optional<TextureThumbnails::Tile> frame(TextureThumbnails& thumbnails, const std::string& id)
  {
    thumbnails.beginFrame();
    const auto tile = thumbnails.tile(id, id);
    thumbnails.endFrame();
    return tile;
  }

  // Request, then place, then load.
  std::optional<TextureThumbnails::Tile> settle(TextureThumbnails& thumbnails, const std::string& id)
  {
    for (int i = 0; i < 2; ++i)
    {
      static_cast<void>(frame(thumbnails, id));
      thumbnails.waitUntilIdle();
    }

    return frame(thumbnails, id);
  }

  class TextureThumbnailsTest : public TempFolderTest
  {
  protected:
    std::filesystem::path cache() const
    {
      return root / "cache";
    }

    std::filesystem::path project() const
    {
      return root / "project";
    }

    TextureThumbnails::PageLoader loader()
    {
      return fake.loader();
    }

    FakeLoader fake;
    static constexpr std::chrono::milliseconds noWait{ 0 };
  };
}

TEST_F(TextureThumbnailsTest, ATileHasNoPictureUntilItsPageIsLoaded)
{
  writeTexture(project() / "a.tga", 10, 32, 16);
  {
    TextureThumbnails thumbnails(cache(), loader(), noWait);
    thumbnails.sync(project(), 0);

    EXPECT_FALSE(frame(thumbnails, "a.tga"));
    thumbnails.waitUntilIdle();
    EXPECT_FALSE(frame(thumbnails, "a.tga"));
    thumbnails.waitUntilIdle();

    const auto tile = frame(thumbnails, "a.tga");
    ASSERT_TRUE(tile);
    EXPECT_FLOAT_EQ(tile->aspect, 2.0f);
    EXPECT_EQ(fake.red(*tile), 10);

    thumbnails.waitUntilIdle();
    EXPECT_FALSE(std::filesystem::exists(fake.files.at(0)));
    EXPECT_EQ(fake.live.size(), 1u);
  }

  EXPECT_TRUE(fake.live.empty());
  EXPECT_TRUE(std::filesystem::is_empty(cache() / "sessions"));
}

TEST_F(TextureThumbnailsTest, ATileIsDrawnByTheIdItsPageHasThatFrame)
{
  writeTexture(project() / "a.tga", 10);
  TextureThumbnails thumbnails(cache(), loader(), noWait);
  thumbnails.sync(project(), 0);
  const auto before = settle(thumbnails, "a.tga");
  ASSERT_TRUE(before);

  fake.swaps = 100;
  const auto after = frame(thumbnails, "a.tga");

  ASSERT_TRUE(after);
  EXPECT_EQ(after->texture, before->texture + 100);
  EXPECT_EQ(fake.attempts, 1);
}

TEST_F(TextureThumbnailsTest, APageThatCannotBeDrawnForAWhileIsNotLoadedAgain)
{
  writeTexture(project() / "a.tga", 10);
  TextureThumbnails thumbnails(cache(), loader(), noWait);
  thumbnails.sync(project(), 0);
  ASSERT_TRUE(settle(thumbnails, "a.tga"));

  fake.drawable = false;
  EXPECT_FALSE(settle(thumbnails, "a.tga"));

  fake.drawable = true;
  EXPECT_TRUE(frame(thumbnails, "a.tga"));
  EXPECT_EQ(fake.attempts, 1);
}

TEST_F(TextureThumbnailsTest, LoadsAtMostOnePageAFrame)
{
  std::vector<std::string> ids;
  for (std::uint32_t i = 0; i <= thumbnail::cellsPerPage; ++i)
  {
    ids.push_back(std::to_string(i) + ".tga");
    writeTexture(project() / ids.back(), static_cast<std::uint8_t>(i));
  }

  TextureThumbnails thumbnails(cache(), loader(), noWait);
  thumbnails.sync(project(), 0);
  const auto drawAll = [&]
  {
    thumbnails.beginFrame();
    for (const auto& id : ids)
    {
      static_cast<void>(thumbnails.tile(id, id));
    }
    thumbnails.endFrame();
  };

  drawAll();
  thumbnails.waitUntilIdle();
  drawAll();
  thumbnails.waitUntilIdle();
  ASSERT_TRUE(fake.files.empty());

  drawAll();
  EXPECT_EQ(fake.files.size(), 1u);
  drawAll();
  EXPECT_EQ(fake.files.size(), 2u);
}

TEST_F(TextureThumbnailsTest, AReusedCellIsNotShownFromTheOldPage)
{
  writeTexture(project() / "a.tga", 10);
  writeTexture(project() / "b.tga", 20);
  TextureThumbnails thumbnails(cache(), loader(), noWait);
  thumbnails.sync(project(), 0);
  ASSERT_TRUE(settle(thumbnails, "a.tga"));

  thumbnails.retain([](const std::string&, const std::string&) { return false; });
  EXPECT_FALSE(frame(thumbnails, "b.tga"));
  thumbnails.waitUntilIdle();

  // b has the cell a had, and the loaded page still shows a there.
  EXPECT_FALSE(frame(thumbnails, "b.tga"));
  thumbnails.waitUntilIdle();
  const auto tile = frame(thumbnails, "b.tga");
  ASSERT_TRUE(tile);
  EXPECT_EQ(fake.red(*tile), 20);
  EXPECT_EQ(fake.live.size(), 1u);
}

TEST_F(TextureThumbnailsTest, AResetOrAnotherProjectShowsTheFileThatIsThereNow)
{
  writeTexture(project() / "a.tga", 10);
  writeTexture(root / "other" / "a.tga", 30);
  TextureThumbnails thumbnails(cache(), loader(), noWait);
  thumbnails.sync(project(), 0);
  ASSERT_TRUE(settle(thumbnails, "a.tga"));

  // Replaced, with a different size so the cache cannot mistake it for the old file.
  writeTexture(project() / "a.tga", 20, 8, 8);
  thumbnails.sync(project(), 1);
  EXPECT_TRUE(fake.live.empty());
  const auto replaced = settle(thumbnails, "a.tga");
  ASSERT_TRUE(replaced);
  EXPECT_EQ(fake.red(*replaced), 20);

  thumbnails.sync(root / "other", 1);
  const auto other = settle(thumbnails, "a.tga");
  ASSERT_TRUE(other);
  EXPECT_EQ(fake.red(*other), 30);
}

TEST_F(TextureThumbnailsTest, APageThatFailedToLoadIsWrittenAndLoadedAgain)
{
  writeTexture(project() / "a.tga", 10);
  TextureThumbnails thumbnails(cache(), loader(), noWait);
  thumbnails.sync(project(), 0);
  fake.failures = 1;

  EXPECT_FALSE(settle(thumbnails, "a.tga"));
  thumbnails.waitUntilIdle();
  static_cast<void>(settle(thumbnails, "a.tga"));

  const auto tile = frame(thumbnails, "a.tga");
  ASSERT_TRUE(tile);
  EXPECT_EQ(fake.red(*tile), 10);
  EXPECT_EQ(fake.attempts, 2);
}

TEST_F(TextureThumbnailsTest, ALoaderThatAlwaysFailsIsNotRetriedForever)
{
  writeTexture(project() / "a.tga", 10);
  TextureThumbnails thumbnails(cache(), loader(), noWait);
  thumbnails.sync(project(), 0);
  fake.failures = 1000;
  fake.throws = true;

  for (int i = 0; i < 30; ++i)
  {
    EXPECT_FALSE(frame(thumbnails, "a.tga"));
    thumbnails.waitUntilIdle();
  }

  EXPECT_EQ(fake.attempts, 1 + TextureThumbnails::pageLoadRetries);
}

TEST_F(TextureThumbnailsTest, AnUnusableFolderLeavesTheIcons)
{
  writeTexture(project() / "a.tga", 10);
  std::ofstream(root / "blocked") << "a file, not a folder";

  TextureThumbnails blocked(root / "blocked", loader(), noWait);
  blocked.sync(project(), 0);
  EXPECT_FALSE(settle(blocked, "a.tga"));
  EXPECT_TRUE(fake.files.empty());

  TextureThumbnails usable(cache(), loader(), noWait);
  usable.sync(project(), 0);
  EXPECT_TRUE(settle(usable, "a.tga"));
}

TEST_F(TextureThumbnailsTest, RemovesOnlyOldSessionFoldersOfItsOwnNaming)
{
  const auto sessions = cache() / "sessions";
  const auto stale = sessions / "session-0123456789abcdef";
  const auto recent = sessions / "session-fedcba9876543210";
  const auto foreign = sessions / "session-keep";
  const auto old = std::filesystem::file_time_type::clock::now() - std::chrono::hours(48);
  for (const auto& folder : { stale, recent, foreign })
  {
    std::filesystem::create_directories(folder);
  }
  std::filesystem::last_write_time(stale, old);
  std::filesystem::last_write_time(foreign, old);

  const TextureThumbnails thumbnails(cache(), loader(), noWait);

  EXPECT_FALSE(std::filesystem::exists(stale));
  EXPECT_TRUE(std::filesystem::exists(recent));
  EXPECT_TRUE(std::filesystem::exists(foreign));
}

TEST_F(TextureThumbnailsTest, ATileShowsWhatTheDecoderMade)
{
  std::filesystem::create_directories(project());
  std::ofstream(project() / "a.model") << "not an image";
  const ThumbnailStore::Decoder decoder = [](const std::filesystem::path&, const std::span<const std::uint8_t>) {
    thumbnail::RgbaImage image{ 8, 4, std::vector<std::uint8_t>(8 * 4 * 4, 255) };
    for (std::size_t i = 0; i < image.pixels.size(); i += 4)
    {
      image.pixels[i] = 77;
    }
    return std::optional(image);
  };
  TextureThumbnails thumbnails(cache(), loader(), noWait, decoder);
  thumbnails.sync(project(), 0);

  const auto tile = settle(thumbnails, "a.model");

  ASSERT_TRUE(tile);
  EXPECT_FLOAT_EQ(tile->aspect, 2.0f);
  EXPECT_EQ(fake.red(*tile), 77);
}
