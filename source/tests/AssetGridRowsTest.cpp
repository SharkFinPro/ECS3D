#include <AssetGridRows.h>

#include <gtest/gtest.h>

#include <random>
#include <vector>

namespace {
  // Every row drawn, listed.
  std::vector<int> drawn(const AssetGridRows& rows)
  {
    std::vector<int> result;

    for (int row = rows.first; row <= rows.last; ++row)
    {
      result.push_back(row);
    }

    return result;
  }
}

// Three rows of 80 every 100, from 0.
TEST(AssetGridRows, ARowTouchingTheClipEdgeIsNotDrawn)
{
  EXPECT_EQ(drawn(assetGridRowsInView(12, 4, 100.0f, 80.0f, 0.0f, 80.0f, 200.0f)), std::vector<int>{ 1 });
  EXPECT_EQ(drawn(assetGridRowsInView(12, 4, 100.0f, 80.0f, 0.0f, 79.0f, 201.0f)), (std::vector<int>{ 0, 1, 2 }));
}

TEST(AssetGridRows, AScrolledGridStartsAtTheFirstRowStillInView)
{
  EXPECT_EQ(drawn(assetGridRowsInView(12, 4, 100.0f, 80.0f, -150.0f, 0.0f, 100.0f)), (std::vector<int>{ 1, 2 }));
}

TEST(AssetGridRows, APartlyFilledLastRowAndOneColumnCount)
{
  EXPECT_EQ(drawn(assetGridRowsInView(9, 4, 100.0f, 80.0f, 0.0f, 0.0f, 1000.0f)), (std::vector<int>{ 0, 1, 2 }));
  EXPECT_EQ(drawn(assetGridRowsInView(3, 1, 100.0f, 80.0f, 0.0f, 0.0f, 1000.0f)), (std::vector<int>{ 0, 1, 2 }));
}

TEST(AssetGridRows, NothingIsDrawnWithoutItemsOrAwayFromTheGrid)
{
  EXPECT_TRUE(drawn(assetGridRowsInView(0, 4, 100.0f, 80.0f, 0.0f, 0.0f, 1000.0f)).empty());
  EXPECT_TRUE(drawn(assetGridRowsInView(12, 4, 100.0f, 80.0f, 500.0f, 0.0f, 400.0f)).empty());
  EXPECT_TRUE(drawn(assetGridRowsInView(12, 4, 100.0f, 80.0f, 0.0f, 500.0f, 900.0f)).empty());
  EXPECT_FALSE(drawn(assetGridRowsInView(12, 4, 100.0f, 80.0f, 0.0f, 0.0f, 400.0f)).empty());
}

// Against the overlap test ImGui makes of each tile's rectangle, over random layouts on whole numbers, so that
// touching edges come up often.
TEST(AssetGridRows, DrawsExactlyTheRowsThatOverlapTheClipRectangle)
{
  std::mt19937 random(1234);
  const auto pick = [&random](const int low, const int high) {
    return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
  };

  for (int layout = 0; layout < 20000; ++layout)
  {
    const int items = pick(0, 40);
    const int columns = pick(1, 6);
    const auto cellHeight = static_cast<float>(pick(1, 12));
    const float rowPitch = cellHeight + static_cast<float>(pick(0, 4));
    const auto gridTop = static_cast<float>(pick(-200, 100));
    const auto clipTop = static_cast<float>(pick(-50, 50));
    const float clipBottom = clipTop + static_cast<float>(pick(0, 60));

    std::vector<int> expected;

    for (int item = 0; item < items; item += columns)
    {
      const int row = item / columns;
      const float top = gridTop + static_cast<float>(row) * rowPitch;

      if (top < clipBottom && top + cellHeight > clipTop)
      {
        expected.push_back(row);
      }
    }

    const auto rows = assetGridRowsInView(items, columns, rowPitch, cellHeight, gridTop, clipTop, clipBottom);
    ASSERT_EQ(drawn(rows), expected) << "layout " << layout;
  }
}
