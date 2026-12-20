#include <gtest/gtest.h>

#include <array>
#include <cmath>

#include "EditorTitleBarLayout.h"

namespace
{
  EditorTitleBarGeometry layoutAt(const float width, const float scale, const float leftInset = 0.0f,
                                  const bool windowButtons = true)
  {
    return layoutEditorTitleBar({ .width = width, .scale = scale, .leftInset = leftInset,
                                  .windowButtons = windowButtons });
  }

  void expectBox(const TitleBarBox& box, const float x, const float y, const float width, const float height)
  {
    EXPECT_FLOAT_EQ(box.x, x);
    EXPECT_FLOAT_EQ(box.y, y);
    EXPECT_FLOAT_EQ(box.width, width);
    EXPECT_FLOAT_EQ(box.height, height);
  }
}

TEST(EditorTitleBarLayoutTest, BoxIsEmptyWithZeroWidth)
{
  EXPECT_TRUE((TitleBarBox{ 5.0f, 5.0f, 0.0f, 10.0f }).isEmpty());
}

TEST(EditorTitleBarLayoutTest, BoxIsEmptyWithZeroHeight)
{
  EXPECT_TRUE((TitleBarBox{ 5.0f, 5.0f, 10.0f, 0.0f }).isEmpty());
}

TEST(EditorTitleBarLayoutTest, RealBoxIsNotEmptyAndReportsEdges)
{
  const TitleBarBox box{ 5.0f, 6.0f, 10.0f, 20.0f };

  EXPECT_FALSE(box.isEmpty());
  EXPECT_FLOAT_EQ(box.right(), 15.0f);
  EXPECT_FLOAT_EQ(box.bottom(), 26.0f);
}

TEST(EditorTitleBarLayoutTest, UnscaledBarMatchesTheLauncher)
{
  const auto geometry = layoutAt(1280.0f, 1.0f);

  EXPECT_FLOAT_EQ(geometry.height, 42.0f);
  expectBox(geometry.caption, 0.0f, 0.0f, 1280.0f, 42.0f);
  expectBox(geometry.mark, 13.0f, 10.0f, 22.0f, 22.0f);
  EXPECT_FLOAT_EQ(geometry.brandLeft, 13.0f);
  expectBox(geometry.close, 1240.0f, 7.0f, 34.0f, 28.0f);
  EXPECT_FLOAT_EQ(geometry.maximize.right() + 2.0f, geometry.close.x);
  EXPECT_FLOAT_EQ(geometry.minimize.right() + 2.0f, geometry.maximize.x);
  EXPECT_FLOAT_EQ(geometry.buttonsLeft, geometry.minimize.x);
  EXPECT_FLOAT_EQ(geometry.buttonsLeft, 1168.0f);
}

TEST(EditorTitleBarLayoutTest, ScaledBarRoundsEachValue)
{
  const auto geometry = layoutAt(1600.0f, 1.25f);

  EXPECT_FLOAT_EQ(geometry.height, std::round(42.0f * 1.25f));
  EXPECT_FLOAT_EQ(geometry.close.width, std::round(34.0f * 1.25f));
  EXPECT_FLOAT_EQ(geometry.close.height, std::round(28.0f * 1.25f));
  EXPECT_FLOAT_EQ(geometry.close.right(), 1600.0f - std::round(6.0f * 1.25f));
  EXPECT_FLOAT_EQ(geometry.mark.width, std::round(22.0f * 1.25f));
}

TEST(EditorTitleBarLayoutTest, DoubleScaleDoublesTheBar)
{
  const auto geometry = layoutAt(2560.0f, 2.0f);

  EXPECT_FLOAT_EQ(geometry.height, 84.0f);
  expectBox(geometry.close, 2560.0f - 12.0f - 68.0f, 14.0f, 68.0f, 56.0f);
  expectBox(geometry.mark, 26.0f, 20.0f, 44.0f, 44.0f);
}

TEST(EditorTitleBarLayoutTest, ButtonsStayInsideTheBarAndCentered)
{
  for (const float scale : { 1.0f, 1.25f, 1.5f, 2.0f })
  {
    const auto geometry = layoutAt(1280.0f * scale, scale);

    for (const TitleBarBox& box : { geometry.minimize, geometry.maximize, geometry.close })
    {
      EXPECT_GE(box.y, 0.0f);
      EXPECT_LE(box.bottom(), geometry.height);
      EXPECT_LE(std::abs(box.y - (geometry.height - box.bottom())), 1.0f);
    }
  }
}

TEST(EditorTitleBarLayoutTest, LeftInsetMovesTheMark)
{
  EXPECT_FLOAT_EQ(layoutAt(1280.0f, 1.0f, 0.0f).mark.x, 13.0f);
  EXPECT_FLOAT_EQ(layoutAt(1280.0f, 1.0f, 70.0f).mark.x, 81.0f);
  EXPECT_FLOAT_EQ(layoutAt(1280.0f, 1.0f, 70.0f).brandLeft, 81.0f);
}

TEST(EditorTitleBarLayoutTest, NoWindowButtonsLeavesTheBoxesEmpty)
{
  const auto without = layoutAt(1280.0f, 1.0f, 0.0f, false);

  EXPECT_TRUE(without.minimize.isEmpty());
  EXPECT_TRUE(without.maximize.isEmpty());
  EXPECT_TRUE(without.close.isEmpty());
  EXPECT_FLOAT_EQ(without.buttonsLeft, 1280.0f);

  const auto with = layoutAt(1280.0f, 1.0f, 0.0f, true);

  EXPECT_FALSE(with.minimize.isEmpty());
  EXPECT_FALSE(with.maximize.isEmpty());
  EXPECT_FALSE(with.close.isEmpty());
}

TEST(EditorTitleBarLayoutTest, LabelCentersWhenThereIsRoom)
{
  const auto x = centeredLabelX(1000.0f, 200.0f, 100.0f, 900.0f);

  ASSERT_TRUE(x.has_value());
  EXPECT_FLOAT_EQ(*x, 400.0f);
}

TEST(EditorTitleBarLayoutTest, LabelIsNudgedRightOfTheMenus)
{
  const auto x = centeredLabelX(1000.0f, 200.0f, 450.0f, 900.0f);

  ASSERT_TRUE(x.has_value());
  EXPECT_FLOAT_EQ(*x, 450.0f);
}

TEST(EditorTitleBarLayoutTest, LabelIsNudgedLeftOfTheBadge)
{
  const auto x = centeredLabelX(1000.0f, 200.0f, 100.0f, 550.0f);

  ASSERT_TRUE(x.has_value());
  EXPECT_FLOAT_EQ(*x, 350.0f);
}

TEST(EditorTitleBarLayoutTest, LabelWiderThanTheGapDoesNotFit)
{
  EXPECT_FALSE(centeredLabelX(1000.0f, 801.0f, 100.0f, 900.0f).has_value());
}

TEST(EditorTitleBarLayoutTest, LabelExactlyFillingTheGapFits)
{
  const auto x = centeredLabelX(1000.0f, 800.0f, 100.0f, 900.0f);

  ASSERT_TRUE(x.has_value());
  EXPECT_FLOAT_EQ(*x, 100.0f);
}

TEST(EditorTitleBarLayoutTest, MenusStartPastTheDivider)
{
  const auto divider = titleBarDivider(100.0f, 1.0f, 42.0f);

  expectBox(divider, 112.0f, 13.0f, 1.0f, 16.0f);
  EXPECT_FLOAT_EQ(titleBarMenusLeft(100.0f, 1.0f), 121.0f);
}

TEST(EditorTitleBarLayoutTest, MenuButtonsMatchTheWindowButtons)
{
  const std::array<float, 3> widths { 20.0f, 30.0f, 40.0f };
  const auto boxes = layoutTitleBarMenus(widths, 121.0f, 1.0f, 42.0f);

  ASSERT_EQ(boxes.size(), 3u);
  expectBox(boxes[0], 121.0f, 7.0f, 40.0f, 28.0f);
  expectBox(boxes[1], 163.0f, 7.0f, 50.0f, 28.0f);
  expectBox(boxes[2], 215.0f, 7.0f, 60.0f, 28.0f);
}

TEST(EditorTitleBarLayoutTest, MenuButtonsScaleAndRound)
{
  const std::array<float, 1> widths { 20.0f };
  const auto boxes = layoutTitleBarMenus(widths, 100.0f, 1.25f, std::round(42.0f * 1.25f));

  ASSERT_EQ(boxes.size(), 1u);
  EXPECT_FLOAT_EQ(boxes[0].width, std::round(20.0f + 2.0f * 10.0f * 1.25f));
  EXPECT_FLOAT_EQ(boxes[0].height, std::round(28.0f * 1.25f));
  EXPECT_FLOAT_EQ(boxes[0].y, std::round((53.0f - boxes[0].height) * 0.5f));
}

TEST(EditorTitleBarLayoutTest, PopupMinimumWidthScalesAndRounds)
{
  EXPECT_FLOAT_EQ(menuPopupMinWidth(1.0f), 180.0f);
  EXPECT_FLOAT_EQ(menuPopupMinWidth(1.25f), 225.0f);
  EXPECT_FLOAT_EQ(menuPopupMinWidth(1.5f), 270.0f);
}

TEST(EditorTitleBarLayoutTest, NoLabelsGiveNoBoxes)
{
  EXPECT_TRUE(layoutTitleBarMenus({}, 100.0f, 1.0f, 42.0f).empty());
}

TEST(EditorTitleBarLayoutTest, HoveringWithNothingOpenDoesNotOpenAMenu)
{
  TitleMenuState state;

  EXPECT_EQ(state.update(-1, -1, 2, -1), -1);
  EXPECT_EQ(state.update(-1, -1, -1, -1), -1);
}

TEST(EditorTitleBarLayoutTest, ClickingAButtonOpensItsMenu)
{
  TitleMenuState state;

  EXPECT_EQ(state.update(-1, -1, 2, 2), 2);
}

TEST(EditorTitleBarLayoutTest, HoveringAnotherButtonWhileOpenSwitchesToExactlyThatMenu)
{
  TitleMenuState state;

  EXPECT_EQ(state.update(0, 0, 2, -1), 2);
  EXPECT_EQ(state.update(2, 2, -1, -1), 2);
  EXPECT_EQ(state.update(2, 2, 0, -1), 0);
}

TEST(EditorTitleBarLayoutTest, AnOpenMenuStaysOpenWhileTheButtonIsNotHovered)
{
  TitleMenuState state;

  for (int frame = 0; frame < 1000; ++frame)
  {
    EXPECT_EQ(state.update(1, 1, -1, -1), 1);
  }
}

TEST(EditorTitleBarLayoutTest, ClickingTheOpenMenusButtonClosesItWhenTheClickReachesTheButton)
{
  TitleMenuState state;

  EXPECT_EQ(state.update(1, 1, 1, 1), -1);
  EXPECT_EQ(state.update(-1, -1, 1, -1), -1);
}

TEST(EditorTitleBarLayoutTest, ClickingTheOpenMenusButtonClosesItAtTheEndOfThePressFrame)
{
  TitleMenuState state;

  EXPECT_EQ(state.update(1, 1, 1, -1), 1);
  EXPECT_EQ(state.update(1, -1, 1, -1), -1);
  EXPECT_EQ(state.update(-1, -1, 1, -1), -1);
}

TEST(EditorTitleBarLayoutTest, AClosedMenuStaysClosedWhileHoveredAndReopensOnAClickAfterLeaving)
{
  TitleMenuState state;

  EXPECT_EQ(state.update(1, -1, 1, -1), -1);
  EXPECT_EQ(state.update(-1, -1, 1, 1), -1);

  EXPECT_EQ(state.update(-1, -1, -1, -1), -1);
  EXPECT_EQ(state.update(-1, -1, 1, 1), 1);
}

TEST(EditorTitleBarLayoutTest, ClickingADifferentMenuWhileSuppressedOpensThatOne)
{
  TitleMenuState state;

  EXPECT_EQ(state.update(1, -1, 1, -1), -1);
  EXPECT_EQ(state.update(-1, -1, 2, 2), 2);
}

TEST(EditorTitleBarLayoutTest, AMenuClosedExternallyWithNothingHoveredStaysClosed)
{
  TitleMenuState state;

  EXPECT_EQ(state.update(2, -1, -1, -1), -1);
  EXPECT_EQ(state.update(-1, -1, -1, -1), -1);
}

TEST(EditorTitleBarLayoutTest, NativeChromeInteractionDismissesAnOpenMenu)
{
  EXPECT_TRUE(shouldDismissTitleMenu(true, false, false, false));
  EXPECT_TRUE(shouldDismissTitleMenu(false, true, false, false));
  EXPECT_TRUE(shouldDismissTitleMenu(false, false, true, false));
  EXPECT_TRUE(shouldDismissTitleMenu(false, false, false, true));
}

TEST(EditorTitleBarLayoutTest, NothingChangedKeepsTheMenuOpen)
{
  EXPECT_FALSE(shouldDismissTitleMenu(false, false, false, false));
}

TEST(EditorTitleBarLayoutTest, InteractiveRectIsTheMenusWhileNoMenuIsOpen)
{
  const TitleBarBox menus { 120.0f, 7.0f, 300.0f, 28.0f };
  const TitleBarBox caption { 0.0f, 0.0f, 1280.0f, 42.0f };

  expectBox(titleBarInteractiveBox(menus, caption, false), 120.0f, 7.0f, 300.0f, 28.0f);
}

TEST(EditorTitleBarLayoutTest, InteractiveRectIsTheWholeBarWhileAMenuIsOpen)
{
  const TitleBarBox menus { 120.0f, 7.0f, 300.0f, 28.0f };
  const TitleBarBox caption { 0.0f, 0.0f, 1280.0f, 42.0f };

  expectBox(titleBarInteractiveBox(menus, caption, true), 0.0f, 0.0f, 1280.0f, 42.0f);
}
