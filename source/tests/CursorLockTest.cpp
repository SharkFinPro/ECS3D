#include <gtest/gtest.h>

#include "CursorLock.h"
#include "InputView.h"

#include <string>

namespace {
  input::CursorLockInputs playing()
  {
    return { .wanted = true, .windowFocused = true, .sceneRunning = true, .throughPlayerCamera = true };
  }

  input::InputSnapshot movedMouse()
  {
    input::InputSnapshot snapshot;
    snapshot.mouseDeltaX = 30.0f;
    snapshot.mouseDeltaY = -12.0f;
    return snapshot;
  }

  // The motion left after the lock filters one capture.
  float filteredDelta(input::CursorLock& lock)
  {
    auto snapshot = movedMouse();
    lock.filterCapture(snapshot);
    return snapshot.mouseDeltaX;
  }

  struct HoldCase {
    const char* name;
    void (*change)(input::CursorLockInputs&);
    // Whether the lock comes back by itself once the condition is gone.
    bool comesBack;
  };
}

TEST(CursorLock, LocksOnlyWhenEveryConditionHolds)
{
  input::CursorLock lock;
  lock.update(playing());
  EXPECT_TRUE(lock.isLocked());
}

TEST(CursorLock, EachReleaseConditionFreesTheCursorAndSomeHoldUntilAClick)
{
  const HoldCase cases[] = {
    { "no wish", [](input::CursorLockInputs& in) { in.wanted = false; }, true },
    { "unfocused", [](input::CursorLockInputs& in) { in.windowFocused = false; }, false },
    { "escape", [](input::CursorLockInputs& in) { in.escapePressed = true; }, false },
    { "menu open", [](input::CursorLockInputs& in) { in.menuOpen = true; }, true },
    { "scene not running", [](input::CursorLockInputs& in) { in.sceneRunning = false; }, true },
    { "another camera", [](input::CursorLockInputs& in) { in.throughPlayerCamera = false; }, true }
  };

  for (const auto& [name, change, comesBack] : cases)
  {
    SCOPED_TRACE(name);
    input::CursorLock lock;
    lock.update(playing());
    ASSERT_TRUE(lock.isLocked());

    auto changed = playing();
    change(changed);
    lock.update(changed);
    EXPECT_FALSE(lock.isLocked());

    lock.update(playing());
    EXPECT_EQ(lock.isLocked(), comesBack);

    auto clicked = playing();
    clicked.sceneClicked = true;
    lock.update(clicked);
    EXPECT_TRUE(lock.isLocked());
  }
}

TEST(CursorLock, AClickDoesNotRetakeTheCursorWhileAMenuIsOpen)
{
  input::CursorLock lock;
  auto escaped = playing();
  escaped.escapePressed = true;
  lock.update(escaped);

  auto clicked = playing();
  clicked.sceneClicked = true;
  clicked.menuOpen = true;
  lock.update(clicked);
  lock.update(playing());

  EXPECT_FALSE(lock.isLocked());
}

TEST(CursorLock, ANewWishForgetsAnEarlierEscape)
{
  input::CursorLock lock;
  auto escaped = playing();
  escaped.escapePressed = true;
  lock.update(escaped);

  auto withdrawn = playing();
  withdrawn.wanted = false;
  lock.update(withdrawn);
  lock.update(playing());

  EXPECT_TRUE(lock.isLocked());
}

TEST(CursorLock, TheTwoCapturesAroundALockAndAReleaseCarryNoMotion)
{
  input::CursorLock lock;
  EXPECT_FLOAT_EQ(filteredDelta(lock), 30.0f);

  lock.update(playing());
  EXPECT_FLOAT_EQ(filteredDelta(lock), 0.0f);
  EXPECT_FLOAT_EQ(filteredDelta(lock), 0.0f);
  EXPECT_FLOAT_EQ(filteredDelta(lock), 30.0f);

  auto withdrawn = playing();
  withdrawn.wanted = false;
  lock.update(withdrawn);
  EXPECT_FLOAT_EQ(filteredDelta(lock), 0.0f);
  EXPECT_FLOAT_EQ(filteredDelta(lock), 0.0f);
  EXPECT_FLOAT_EQ(filteredDelta(lock), 30.0f);
}

TEST(CursorLock, AWantedLockThatIsReleasedSendsNoMotion)
{
  input::CursorLock lock;
  lock.update(playing());

  auto escaped = playing();
  escaped.escapePressed = true;
  lock.update(escaped);

  for (int capture = 0; capture < 4; ++capture)
  {
    lock.update(playing());
    EXPECT_FLOAT_EQ(filteredDelta(lock), 0.0f);
  }
}

TEST(CursorLock, ALockedCursorSitsAtTheCenterOfTheView)
{
  input::InputSnapshot snapshot;
  input::pinToViewCenter(snapshot, { 300.0f, 200.0f, 640.0f, 360.0f }, 100.0f, 50.0f);

  EXPECT_FLOAT_EQ(snapshot.view.cursorX, 320.0f);
  EXPECT_FLOAT_EQ(snapshot.view.cursorY, 180.0f);
  EXPECT_FLOAT_EQ(snapshot.mouseX, 520.0f);
  EXPECT_FLOAT_EQ(snapshot.mouseY, 330.0f);
}
