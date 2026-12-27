#include <gtest/gtest.h>

#include <ScenePreviewBoxLayout.h>

#include <optional>
#include <string>

namespace {
  [[nodiscard]] float tenPerLetter(const std::string& text)
  {
    return 10.0f * static_cast<float>(text.size());
  }
}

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

TEST(ScenePreviewBoxLayout, AFailureUsesTheFullSentenceOnlyWhereItFits)
{
  const std::string full = "Preview of Cycle failed; the Console says why";
  const float needed = tenPerLetter(full) + 2.0f * scenePreviewBox::margin;

  EXPECT_EQ(scenePreviewBox::text("Cycle", true, needed, tenPerLetter), full);
  EXPECT_EQ(scenePreviewBox::text("Cycle", true, needed - 1.0f, tenPerLetter), "Preview failed");
}

TEST(ScenePreviewBoxLayout, ARunningPreviewNamesItsScript)
{
  EXPECT_EQ(scenePreviewBox::text("Cycle", false, 0.0f, tenPerLetter), "Previewing Cycle");
}
