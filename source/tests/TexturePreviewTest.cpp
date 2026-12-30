#include <gtest/gtest.h>

#include "TexturePreview.h"
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <stdexcept>
#include <string>

using namespace std::chrono_literals;

namespace
{
  // Hands out made-up texture ids and counts how each was released.
  struct FakeTextures
  {
    std::set<std::uint64_t> live;
    std::map<std::uint64_t, int> releases;
    std::uint64_t next = 0;
    int attempts = 0;
    bool fails = false;
    bool throws = false;
    std::uint64_t swaps = 0;  // added to every drawn id, as if the engine had swapped the images
    bool drawable = true;

    TextureThumbnails::PageLoader loader()
    {
      return {
        [this](const std::filesystem::path&) -> std::uint64_t {
          ++attempts;
          if (throws)
          {
            throw std::runtime_error("no texture");
          }
          if (fails)
          {
            return 0;
          }

          live.insert(++next);
          return next;
        },
        [this](const std::uint64_t id) {
          ++releases[id];
          live.erase(id);
        },
        [this](const std::uint64_t id) { return drawable ? id + swaps : 0; }
      };
    }
  };

  class TexturePreviewTest : public ::testing::Test
  {
  protected:
    static TexturePreview::Source source(const std::string& id)
    {
      return { id, id + ".png", "project", 0 };
    }

    // One frame with the preview on screen.
    std::uint64_t frame(TexturePreview& preview, const TexturePreview::Source& shown,
                        const std::uint64_t sceneTexture = 0)
    {
      const auto texture = preview.show(shown, sceneTexture);
      preview.endFrame();
      return texture;
    }

    std::uint64_t rest(TexturePreview& preview, const TexturePreview::Source& shown)
    {
      static_cast<void>(frame(preview, shown));
      time += TexturePreview::restDelay;
      return frame(preview, shown);
    }

    TexturePreview make()
    {
      return TexturePreview(textures.loader(), [this] { return time; });
    }

    FakeTextures textures;
    TexturePreview::Clock::time_point time{};
  };
}

TEST_F(TexturePreviewTest, LoadsOnlyOnceTheSameTextureHasRested)
{
  auto preview = make();

  EXPECT_EQ(frame(preview, source("a")), 0u);
  time += TexturePreview::restDelay - 1ms;
  EXPECT_EQ(frame(preview, source("a")), 0u);
  EXPECT_EQ(textures.attempts, 0);

  time += 1ms;
  EXPECT_EQ(frame(preview, source("a")), 1u);
  EXPECT_EQ(frame(preview, source("a")), 1u);
  EXPECT_EQ(textures.attempts, 1);
}

TEST_F(TexturePreviewTest, TheCopyIsDrawnByTheIdItHasThatFrame)
{
  {
    auto preview = make();
    EXPECT_EQ(rest(preview, source("a")), 1u);

    textures.swaps = 100;
    EXPECT_EQ(frame(preview, source("a")), 101u);
  }

  EXPECT_EQ(textures.attempts, 1);
  EXPECT_TRUE(textures.live.empty());
}

TEST_F(TexturePreviewTest, ACopyThatCannotBeDrawnForAWhileIsNotLoadedAgain)
{
  auto preview = make();
  EXPECT_EQ(rest(preview, source("a")), 1u);

  textures.drawable = false;
  EXPECT_EQ(rest(preview, source("a")), 0u);

  textures.drawable = true;
  EXPECT_EQ(frame(preview, source("a")), 1u);
  EXPECT_EQ(textures.attempts, 1);
}

TEST_F(TexturePreviewTest, RestsAgainWhenTheSceneTextureGoesAway)
{
  auto preview = make();

  EXPECT_EQ(frame(preview, source("a"), 900), 900u);
  time += TexturePreview::restDelay * 2;
  EXPECT_EQ(frame(preview, source("a"), 900), 900u);

  EXPECT_EQ(frame(preview, source("a")), 0u);
  EXPECT_EQ(textures.attempts, 0);

  time += TexturePreview::restDelay;
  EXPECT_EQ(frame(preview, source("a")), 1u);
}

TEST_F(TexturePreviewTest, ClickingQuicklyThroughTexturesLoadsNone)
{
  auto preview = make();

  for (int i = 0; i < 200; ++i)
  {
    EXPECT_EQ(frame(preview, source(std::to_string(i))), 0u);
    time += TexturePreview::restDelay / 2;
  }

  EXPECT_EQ(textures.attempts, 0);
}

TEST_F(TexturePreviewTest, HoldsOneCopyAtATimeAndReleasesEachOnce)
{
  {
    auto preview = make();

    for (int i = 0; i < 200; ++i)
    {
      const auto texture = rest(preview, source(std::to_string(i)));
      EXPECT_NE(texture, 0u);
      EXPECT_EQ(textures.live, std::set<std::uint64_t>{ texture });
    }
  }

  EXPECT_TRUE(textures.live.empty());
  ASSERT_EQ(textures.releases.size(), 200u);
  for (const auto& [id, count] : textures.releases)
  {
    EXPECT_EQ(count, 1) << "texture " << id;
  }
}

TEST_F(TexturePreviewTest, SelectingAnotherTextureReleasesTheCopyAtOnce)
{
  auto preview = make();
  ASSERT_EQ(rest(preview, source("a")), 1u);

  EXPECT_EQ(frame(preview, source("b")), 0u);
  EXPECT_TRUE(textures.live.empty());
}

TEST_F(TexturePreviewTest, AFrameWithoutThePreviewReleasesTheCopyAndRestsAgain)
{
  auto preview = make();
  ASSERT_EQ(rest(preview, source("a")), 1u);

  preview.endFrame();
  EXPECT_TRUE(textures.live.empty());

  EXPECT_EQ(frame(preview, source("a")), 0u);
  EXPECT_EQ(rest(preview, source("a")), 2u);
}

TEST_F(TexturePreviewTest, AResetAReplacedFileOrAnotherProjectReleasesTheCopy)
{
  auto preview = make();
  auto shown = source("a");

  ASSERT_NE(rest(preview, shown), 0u);
  shown.resetCount = 1;
  EXPECT_EQ(frame(preview, shown), 0u);
  EXPECT_TRUE(textures.live.empty());

  ASSERT_NE(rest(preview, shown), 0u);
  shown.file = "replaced.png";
  EXPECT_EQ(frame(preview, shown), 0u);
  EXPECT_TRUE(textures.live.empty());

  ASSERT_NE(rest(preview, shown), 0u);
  shown.projectRoot = "other";
  EXPECT_EQ(frame(preview, shown), 0u);
  EXPECT_TRUE(textures.live.empty());
  EXPECT_EQ(textures.releases.size(), 3u);
}

TEST_F(TexturePreviewTest, AFailedLoadIsNotRetriedUntilTheSourceChanges)
{
  auto preview = make();
  textures.fails = true;

  EXPECT_EQ(rest(preview, source("a")), 0u);
  EXPECT_EQ(rest(preview, source("a")), 0u);
  EXPECT_EQ(textures.attempts, 1);

  textures.fails = false;
  textures.throws = true;
  EXPECT_EQ(rest(preview, source("b")), 0u);
  EXPECT_EQ(rest(preview, source("b")), 0u);
  EXPECT_EQ(textures.attempts, 2);

  textures.throws = false;
  EXPECT_NE(rest(preview, source("a")), 0u);
  EXPECT_TRUE(textures.releases.empty());
}

TEST_F(TexturePreviewTest, TheScenesTextureIsDrawnAndNeverReleased)
{
  constexpr std::uint64_t sceneTexture = 900;
  {
    auto preview = make();

    EXPECT_EQ(frame(preview, source("a"), sceneTexture), sceneTexture);
    time += TexturePreview::restDelay;
    EXPECT_EQ(frame(preview, source("a"), sceneTexture), sceneTexture);
    EXPECT_EQ(textures.attempts, 0);

    ASSERT_NE(rest(preview, source("b")), 0u);
    EXPECT_EQ(frame(preview, source("b"), sceneTexture), sceneTexture);
    EXPECT_TRUE(textures.live.empty());

    preview.endFrame();
  }

  EXPECT_EQ(textures.releases.count(sceneTexture), 0u);
  EXPECT_EQ(textures.releases.size(), 1u);
}
