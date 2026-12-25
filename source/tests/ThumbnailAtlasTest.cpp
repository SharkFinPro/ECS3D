#include <gtest/gtest.h>

#include "AtlasPageSchedule.h"
#include "ThumbnailAtlas.h"
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

using namespace thumbnail;

namespace
{
  // Red holds the column and green the row, so a copied texel tells where it came from.
  RgbaImage coordinateImage(const std::uint32_t width, const std::uint32_t height)
  {
    RgbaImage image{ width, height, {} };
    for (std::uint32_t y = 0; y < height; ++y)
    {
      for (std::uint32_t x = 0; x < width; ++x)
      {
        image.pixels.insert(image.pixels.end(),
                            { static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y), 7, 255 });
      }
    }
    return image;
  }

  std::array<std::uint8_t, 4> texel(const std::vector<std::uint8_t>& page, const std::size_t x, const std::size_t y)
  {
    const std::size_t at = (y * pageSide + x) * 4;
    return { page[at], page[at + 1], page[at + 2], page[at + 3] };
  }
}

TEST(ThumbnailAtlas, KeepsASlotPerIdAndReusesReleasedOnes)
{
  ThumbnailAtlas atlas;
  EXPECT_EQ(cellsPerPage, 49u);

  for (std::uint32_t i = 0; i <= cellsPerPage; ++i)
  {
    ASSERT_TRUE(atlas.assign(std::to_string(i), 128, 128));
  }
  EXPECT_EQ(atlas.find("48")->page, 0u);
  EXPECT_EQ(atlas.find("49")->page, 1u);
  EXPECT_EQ(atlas.find("49")->cell, 0u);

  const auto again = atlas.assign("5", 64, 32);
  ASSERT_TRUE(again);
  EXPECT_EQ(again->cell, 5u);
  EXPECT_EQ(again->height, 32u);

  atlas.release("5");
  EXPECT_FALSE(atlas.find("5"));
  EXPECT_EQ(atlas.assign("new", 128, 128)->cell, 5u);

  EXPECT_FALSE(atlas.assign("wide", 129, 1));
  EXPECT_FALSE(atlas.assign("empty", 0, 1));

  atlas.clear();
  EXPECT_FALSE(atlas.find("49"));
  EXPECT_EQ(atlas.assign("first", 1, 1)->cell, 0u);
}

TEST(ThumbnailAtlas, UvRectCoversTheImageAndNotTheGutter)
{
  const UvRect uv = uvRect({ 0, cellsPerRow + 1, 128, 64 });

  EXPECT_FLOAT_EQ(uv.u0 * pageSide, 134.0f);
  EXPECT_FLOAT_EQ(uv.v0 * pageSide, 134.0f);
  EXPECT_FLOAT_EQ(uv.u1 * pageSide, 262.0f);
  EXPECT_FLOAT_EQ(uv.v1 * pageSide, 198.0f);
}

TEST(ThumbnailAtlas, ComposingRepeatsTheEdgesIntoTheGutter)
{
  std::vector<std::uint8_t> page(std::size_t{pageSide} * pageSide * 4, 99);
  ASSERT_TRUE(composeCell(page, 1, coordinateImage(10, 6)));

  const std::size_t left = cellStride + cellGutter;
  const std::size_t top = cellGutter;
  using Texel = std::array<std::uint8_t, 4>;
  EXPECT_EQ(texel(page, left + 3, top + 4), (Texel{ 3, 4, 7, 255 }));
  EXPECT_EQ(texel(page, left - 2, top - 2), (Texel{ 0, 0, 7, 255 }));
  EXPECT_EQ(texel(page, left + 11, top + 7), (Texel{ 9, 5, 7, 255 }));
  EXPECT_EQ(texel(page, left + 12, top), (Texel{ 0, 0, 0, 0 }));
  EXPECT_EQ(texel(page, left, top + 8), (Texel{ 0, 0, 0, 0 }));

  // Neighboring cells are left alone.
  EXPECT_EQ(texel(page, cellStride - 1, 0), (Texel{ 99, 99, 99, 99 }));
  EXPECT_EQ(texel(page, 2 * cellStride, 0), (Texel{ 99, 99, 99, 99 }));

  EXPECT_FALSE(composeCell(page, cellsPerPage, coordinateImage(10, 6)));
  EXPECT_FALSE(composeCell(page, 0, RgbaImage{ 4, 4, {} }));
}

TEST(AtlasPageSchedule, HoldsEachPageToOneWritePerInterval)
{
  using std::chrono::milliseconds;
  AtlasPageSchedule schedule(milliseconds(250));
  const AtlasPageSchedule::TimePoint start = AtlasPageSchedule::TimePoint{} + std::chrono::hours(1);

  EXPECT_FALSE(schedule.nextDue());
  schedule.markDirty(0);
  EXPECT_EQ(schedule.takeDue(start), 0u);
  EXPECT_FALSE(schedule.takeDue(start));

  schedule.markDirty(0);
  EXPECT_FALSE(schedule.takeDue(start + milliseconds(249)));
  EXPECT_EQ(schedule.nextDue(), start + milliseconds(250));

  schedule.markDirty(1);
  EXPECT_EQ(schedule.takeDue(start + milliseconds(1)), 1u);
  EXPECT_EQ(schedule.takeDue(start + milliseconds(250)), 0u);
  EXPECT_FALSE(schedule.nextDue());
}
