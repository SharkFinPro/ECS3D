#include <gtest/gtest.h>

#include <ScenePreviewBoxLayout.h>

#include <optional>

TEST(ScenePreviewBoxLayout, SitsInTheTopLeftCorner)
{
  EXPECT_FLOAT_EQ(scenePreviewBox::top(100.0f, 50.0f, 200.0f, std::nullopt), 50.0f + scenePreviewBox::margin);
  EXPECT_FLOAT_EQ(scenePreviewBox::top(100.0f, 50.0f, 200.0f, scenePreviewBox::StatsReadout{ 600.0f, 120.0f }),
                  50.0f + scenePreviewBox::margin);
}

TEST(ScenePreviewBoxLayout, DropsBelowAStatsReadoutItWouldCover)
{
  EXPECT_FLOAT_EQ(scenePreviewBox::top(100.0f, 50.0f, 200.0f, scenePreviewBox::StatsReadout{ 310.0f, 120.0f }),
                  120.0f + scenePreviewBox::margin);
}
