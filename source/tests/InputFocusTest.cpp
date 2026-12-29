#include <gtest/gtest.h>

#include "InputFocus.h"

namespace {

input::InputSnapshot movingSnapshot()
{
  input::InputSnapshot snapshot;
  snapshot.keys = { 87 };
  snapshot.keyEvents = { { 87, true } };
  snapshot.mouseDeltaX = 4.0f;
  snapshot.mouseDeltaY = -3.0f;
  snapshot.scrollY = 2.0f;
  snapshot.buttons = input::mouseButtonLeft | input::mouseButtonRight;
  return snapshot;
}

}

TEST(InputFocus, TheMainWindowAloneCountsAsFocused)
{
  EXPECT_TRUE(input::anyWindowFocused(true, false));
}

TEST(InputFocus, AFocusedDetachedWindowCountsWhenTheMainWindowIsNot)
{
  EXPECT_TRUE(input::anyWindowFocused(false, true));
}

TEST(InputFocus, NoFocusedWindowMeansUnfocused)
{
  EXPECT_FALSE(input::anyWindowFocused(false, false));
}

TEST(InputFocus, TheUiOwnsTheKeyboardWhileTypingOrCapturingAwayFromTheScene)
{
  struct Case
  {
    bool wantTextInput;
    bool wantCaptureKeyboard;
    bool sceneFocused;
    bool uiOwns;
  };

  constexpr Case cases[] = {
    { false, false, false, false },
    { false, false, true, false },
    { false, true, false, true },
    // A mouse button held on the scene view.
    { false, true, true, false },
    { true, false, false, true },
    { true, false, true, true },
    { true, true, false, true },
    { true, true, true, true }
  };

  for (const Case& testCase : cases)
  {
    EXPECT_EQ(
      input::uiOwnsKeyboard(testCase.wantTextInput, testCase.wantCaptureKeyboard, testCase.sceneFocused),
      testCase.uiOwns)
      << "text input " << testCase.wantTextInput << ", capture " << testCase.wantCaptureKeyboard << ", scene focused "
      << testCase.sceneFocused;
  }
}

TEST(InputFocus, FocusKeepsMouseMotionScrollButtonsAndKeys)
{
  auto snapshot = movingSnapshot();
  input::applyFocus(snapshot, input::anyWindowFocused(false, true));

  EXPECT_TRUE(snapshot.focused);
  EXPECT_FLOAT_EQ(snapshot.mouseDeltaX, 4.0f);
  EXPECT_FLOAT_EQ(snapshot.mouseDeltaY, -3.0f);
  EXPECT_FLOAT_EQ(snapshot.scrollY, 2.0f);
  EXPECT_EQ(snapshot.buttons, input::mouseButtonLeft | input::mouseButtonRight);
  EXPECT_EQ(snapshot.keys.size(), 1u);
  EXPECT_EQ(snapshot.keyEvents.size(), 1u);
}

TEST(InputFocus, NoFocusCarriesNoKeysMouseMotionScrollOrButtons)
{
  auto snapshot = movingSnapshot();
  input::applyFocus(snapshot, input::anyWindowFocused(false, false));

  EXPECT_FALSE(snapshot.focused);
  EXPECT_FLOAT_EQ(snapshot.mouseDeltaX, 0.0f);
  EXPECT_FLOAT_EQ(snapshot.mouseDeltaY, 0.0f);
  EXPECT_FLOAT_EQ(snapshot.scrollY, 0.0f);
  EXPECT_EQ(snapshot.buttons, 0);
  EXPECT_TRUE(snapshot.keys.empty());
  EXPECT_TRUE(snapshot.keyEvents.empty());
}
