#include <gtest/gtest.h>

#include "InputState.h"
#include "Replication.h"

#include <cstdint>
#include <initializer_list>
#include <vector>

namespace {
  constexpr int32_t slotA = 41;
  constexpr int32_t slotB = 42;
  constexpr int32_t unknownSlot = 43;
  constexpr int keyW = 87;
  constexpr int keyS = 83;

  class InputStateTest : public ::testing::Test {
  protected:
    void SetUp() override
    {
      removeAll();
    }

    void TearDown() override
    {
      removeAll();
    }

  private:
    static void removeAll()
    {
      // InputState is process-wide static, so a slot left behind would leak into the next test.
      InputState::removeSlot(slotA);
      InputState::removeSlot(slotB);
      InputState::removeSlot(unknownSlot);
    }
  };

  TEST_F(InputStateTest, KeyEdgesAreVisibleForOneTickAfterAPressAndARelease)
  {
    InputState::setKeysPressed(slotA, { keyW });
    EXPECT_TRUE(InputState::wasKeyPressedThisTick(slotA, keyW));
    EXPECT_FALSE(InputState::wasKeyReleasedThisTick(slotA, keyW));
    EXPECT_FALSE(InputState::wasKeyPressedThisTick(slotA, keyS));

    InputState::setKeysPressed(slotB, { keyS });
    EXPECT_TRUE(InputState::wasKeyPressedThisTick(slotB, keyS));

    InputState::commitInputEdges();
    EXPECT_FALSE(InputState::wasKeyPressedThisTick(slotB, keyS));
    EXPECT_TRUE(InputState::isKeyPressed(slotB, keyS));
    EXPECT_TRUE(InputState::isKeyPressed(slotA, keyW));
    EXPECT_FALSE(InputState::wasKeyPressedThisTick(slotA, keyW));
    EXPECT_FALSE(InputState::wasKeyReleasedThisTick(slotA, keyW));

    InputState::setKeysPressed(slotA, {});
    EXPECT_TRUE(InputState::wasKeyReleasedThisTick(slotA, keyW));
    EXPECT_FALSE(InputState::wasKeyPressedThisTick(slotA, keyW));

    InputState::commitInputEdges();
    EXPECT_FALSE(InputState::wasKeyReleasedThisTick(slotA, keyW));
    EXPECT_FALSE(InputState::wasKeyPressedThisTick(slotA, keyW));
  }

  struct Edges {
    bool pressed = false;
    bool released = false;

    [[nodiscard]] bool operator==(const Edges&) const = default;
  };

  Edges keyEdges(const int32_t slot, const int key)
  {
    return { InputState::wasKeyPressedThisTick(slot, key), InputState::wasKeyReleasedThisTick(slot, key) };
  }

  Edges buttonEdges(const int32_t slot, const int button)
  {
    return { InputState::wasMouseButtonPressedThisTick(slot, button),
             InputState::wasMouseButtonReleasedThisTick(slot, button) };
  }

  constexpr Edges noEdges{};
  constexpr Edges bothEdges{ true, true };
  constexpr Edges pressedEdge{ true, false };
  constexpr Edges releasedEdge{ false, true };

  TEST_F(InputStateTest, ATapWithinOneTickIsPressedAndReleasedThatTickOnly)
  {
    InputState::setKeysPressed(slotA, {}, { { keyW, true }, { keyW, false } });

    EXPECT_FALSE(InputState::isKeyPressed(slotA, keyW));
    EXPECT_EQ(keyEdges(slotA, keyW), bothEdges);

    InputState::commitInputEdges();
    EXPECT_EQ(keyEdges(slotA, keyW), noEdges);
  }

  TEST_F(InputStateTest, TwoTapsWithinOneTickAreReportedOnTwoTicks)
  {
    InputState::setKeysPressed(slotA, {}, { { keyW, true }, { keyW, false }, { keyW, true }, { keyW, false } });

    EXPECT_EQ(keyEdges(slotA, keyW), bothEdges);
    InputState::commitInputEdges();
    EXPECT_EQ(keyEdges(slotA, keyW), bothEdges);
    InputState::commitInputEdges();
    EXPECT_EQ(keyEdges(slotA, keyW), noEdges);
  }

  TEST_F(InputStateTest, AHeldKeyIsPressedOnceHoweverOftenItIsReported)
  {
    InputState::setKeysPressed(slotA, { keyW }, { { keyW, true } });
    InputState::setKeysPressed(slotA, { keyW });
    EXPECT_EQ(keyEdges(slotA, keyW), pressedEdge);

    InputState::commitInputEdges();
    for (int message = 0; message < 3; ++message)
    {
      InputState::setKeysPressed(slotA, { keyW }, { { keyW, true } });
      EXPECT_EQ(keyEdges(slotA, keyW), noEdges);
      InputState::commitInputEdges();
    }

    EXPECT_TRUE(InputState::isKeyPressed(slotA, keyW));
  }

  TEST_F(InputStateTest, TheHeldListSettlesAMissedEvent)
  {
    InputState::setKeysPressed(slotA, { keyW }, { { keyW, true }, { keyS, true } });

    EXPECT_FALSE(InputState::isKeyPressed(slotA, keyS));
    EXPECT_EQ(keyEdges(slotA, keyS), bothEdges);
    EXPECT_EQ(keyEdges(slotA, keyW), pressedEdge);
  }

  TEST_F(InputStateTest, LosingFocusReleasesKeysAndButtonsOnce)
  {
    InputState::setFocused(slotA, true);
    InputState::setKeysPressed(slotA, { keyW });
    InputState::setMouse(slotA, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0b001u);
    InputState::commitInputEdges();

    InputState::setFocused(slotA, false);

    EXPECT_FALSE(InputState::isKeyPressed(slotA, keyW));
    EXPECT_FALSE(InputState::isMouseButtonPressed(slotA, 0));
    EXPECT_EQ(keyEdges(slotA, keyW), releasedEdge);
    EXPECT_EQ(buttonEdges(slotA, 0), releasedEdge);

    InputState::commitInputEdges();
    InputState::setFocused(slotA, false);
    EXPECT_EQ(keyEdges(slotA, keyW), noEdges);
    EXPECT_EQ(buttonEdges(slotA, 0), noEdges);
  }

  TEST_F(InputStateTest, AnUnfocusedMessagePressesNothing)
  {
    replication::InputStatePayload message;
    message.focused = false;
    message.keysPressed = { keyW };
    message.keyEvents = { { keyS, true }, { keyS, false } };
    message.hasMouse = true;
    message.buttons = 0b001u;

    InputState::applyMessage(slotA, message);

    EXPECT_EQ(keyEdges(slotA, keyW), noEdges);
    EXPECT_EQ(keyEdges(slotA, keyS), noEdges);
    EXPECT_EQ(buttonEdges(slotA, 0), noEdges);
    EXPECT_FALSE(InputState::isKeyPressed(slotA, keyW));
    EXPECT_FALSE(InputState::isMouseButtonPressed(slotA, 0));

    // Positive control: the same message focused presses all of it.
    message.focused = true;
    InputState::applyMessage(slotA, message);
    EXPECT_TRUE(InputState::isFocused(slotA));
    EXPECT_EQ(keyEdges(slotA, keyW), pressedEdge);
    EXPECT_EQ(keyEdges(slotA, keyS), bothEdges);
    EXPECT_EQ(buttonEdges(slotA, 0), pressedEdge);
  }

  TEST_F(InputStateTest, AClickBetweenTicksIsPressedAndReleasedAndLeavesOtherButtonsAndSlotsAlone)
  {
    InputState::setMouse(slotA, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0b001u);
    InputState::setMouse(slotA, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0);

    EXPECT_EQ(buttonEdges(slotA, 0), bothEdges);
    EXPECT_EQ(buttonEdges(slotA, 1), noEdges);
    EXPECT_EQ(buttonEdges(slotB, 0), noEdges);
    EXPECT_EQ(keyEdges(slotB, keyW), noEdges);

    InputState::commitInputEdges();
    EXPECT_EQ(buttonEdges(slotA, 0), noEdges);
  }

  TEST_F(InputStateTest, OutOfRangeButtonsHaveNoEdges)
  {
    InputState::setMouse(slotA, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0xFFu);

    EXPECT_EQ(buttonEdges(slotA, 7), pressedEdge);
    for (const int button : { -1, 8, 32 })
    {
      EXPECT_EQ(buttonEdges(slotA, button), noEdges) << button;
    }
  }

  TEST_F(InputStateTest, PendingPressesAreCappedPerKey)
  {
    static_assert(InputState::maxPendingEdges == 8);

    for (int tap = 0; tap < 20; ++tap)
    {
      InputState::setKeysPressed(slotA, {}, { { keyW, true }, { keyW, false } });
    }

    for (int tick = 0; tick < 8; ++tick)
    {
      EXPECT_EQ(keyEdges(slotA, keyW), bothEdges) << tick;
      InputState::commitInputEdges();
    }

    EXPECT_EQ(keyEdges(slotA, keyW), noEdges);
  }

  TEST_F(InputStateTest, KeysPastThePendingBoundAreIgnoredWithoutLeavingAnyKeyStuck)
  {
    static_assert(InputState::maxPendingKeys == 256);

    InputState::setKeysPressed(slotA, { keyS });
    InputState::commitInputEdges();

    std::vector<KeyEvent> taps;
    for (int key = 1000; key < 1256; ++key)
    {
      taps.push_back({ key, true });
      taps.push_back({ key, false });
    }
    InputState::setKeysPressed(slotA, { keyS }, taps);

    // Full: the new key is ignored, and the held one is still released, with no edge for either.
    InputState::setKeysPressed(slotA, { keyW });
    EXPECT_FALSE(InputState::isKeyPressed(slotA, keyS));
    EXPECT_FALSE(InputState::isKeyPressed(slotA, keyW));
    EXPECT_EQ(keyEdges(slotA, keyW), noEdges);
    EXPECT_EQ(keyEdges(slotA, keyS), noEdges);
    EXPECT_EQ(keyEdges(slotA, 1000), bothEdges);

    // Positive control: once the tick has consumed them, the same message presses the key.
    InputState::commitInputEdges();
    InputState::setKeysPressed(slotA, { keyW });
    EXPECT_TRUE(InputState::isKeyPressed(slotA, keyW));
    EXPECT_EQ(keyEdges(slotA, keyW), pressedEdge);
  }

  TEST_F(InputStateTest, DiscardingDropsEveryQueuedEdgeAndKeepsWhatIsHeld)
  {
    InputState::setKeysPressed(slotA, { keyW }, { { keyS, true }, { keyS, false }, { keyS, true }, { keyS, false } });
    InputState::setMouse(slotA, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0b001u);
    ASSERT_EQ(keyEdges(slotA, keyS), bothEdges);

    InputState::discardInputEdges();

    EXPECT_EQ(keyEdges(slotA, keyS), noEdges);
    EXPECT_EQ(keyEdges(slotA, keyW), noEdges);
    EXPECT_EQ(buttonEdges(slotA, 0), noEdges);
    EXPECT_TRUE(InputState::isKeyPressed(slotA, keyW));
    EXPECT_TRUE(InputState::isMouseButtonPressed(slotA, 0));
  }

  TEST_F(InputStateTest, MouseAccumulatesDeltaAndScrollButKeepsTheLatestPositionAndButtons)
  {
    InputState::setMouse(slotA, 10.0f, 20.0f, 1.5f, -2.0f, 0.5f, 0b001u);
    InputState::setMouse(slotA, 30.0f, 40.0f, 2.0f, 4.0f, 0.25f, 0b100u);

    float x = 0.0f;
    float y = 0.0f;
    InputState::getMousePosition(slotA, x, y);
    EXPECT_FLOAT_EQ(x, 30.0f);
    EXPECT_FLOAT_EQ(y, 40.0f);

    InputState::getMouseDelta(slotA, x, y);
    EXPECT_FLOAT_EQ(x, 3.5f);
    EXPECT_FLOAT_EQ(y, 2.0f);
    EXPECT_FLOAT_EQ(InputState::getScroll(slotA), 0.75f);

    EXPECT_FALSE(InputState::isMouseButtonPressed(slotA, 0));
    EXPECT_TRUE(InputState::isMouseButtonPressed(slotA, 2));
  }

  TEST_F(InputStateTest, ClearMouseDeltasZeroesDeltaAndScrollOnly)
  {
    InputState::setMouse(slotA, 10.0f, 20.0f, 1.5f, -2.0f, 0.5f, 0b010u);
    InputState::setMouse(slotB, 5.0f, 6.0f, 3.0f, 4.0f, 1.0f, 0b001u);

    InputState::clearMouseDeltas();

    float x = -1.0f;
    float y = -1.0f;
    for (const auto slot : { slotA, slotB })
    {
      InputState::getMouseDelta(slot, x, y);
      EXPECT_FLOAT_EQ(x, 0.0f);
      EXPECT_FLOAT_EQ(y, 0.0f);
      EXPECT_FLOAT_EQ(InputState::getScroll(slot), 0.0f);
    }

    InputState::getMousePosition(slotA, x, y);
    EXPECT_FLOAT_EQ(x, 10.0f);
    EXPECT_FLOAT_EQ(y, 20.0f);
    EXPECT_TRUE(InputState::isMouseButtonPressed(slotA, 1));
    EXPECT_TRUE(InputState::isMouseButtonPressed(slotB, 0));

    // Deltas accumulate again after a clear.
    InputState::setMouse(slotA, 10.0f, 20.0f, 2.0f, 0.0f, 0.0f, 0b010u);
    InputState::getMouseDelta(slotA, x, y);
    EXPECT_FLOAT_EQ(x, 2.0f);
  }

  TEST_F(InputStateTest, MouseButtonsReadFromTheBitmaskAndOutOfRangeIndicesAreFalse)
  {
    InputState::setMouse(slotA, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0b101u);

    EXPECT_TRUE(InputState::isMouseButtonPressed(slotA, 0));
    EXPECT_FALSE(InputState::isMouseButtonPressed(slotA, 1));
    EXPECT_TRUE(InputState::isMouseButtonPressed(slotA, 2));

    InputState::setMouse(slotA, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0xFFu);
    EXPECT_TRUE(InputState::isMouseButtonPressed(slotA, 7));
    EXPECT_FALSE(InputState::isMouseButtonPressed(slotA, -1));
    EXPECT_FALSE(InputState::isMouseButtonPressed(slotA, 8));

    // Past 31 the shift count wraps on x86, so without the range check button 32 would read bit 0.
    EXPECT_FALSE(InputState::isMouseButtonPressed(slotA, 32));
    EXPECT_FALSE(InputState::isMouseButtonPressed(slotA, 64));
  }

  TEST_F(InputStateTest, AnUnknownSlotReadsNeutralNotAnotherSlotsState)
  {
    InputState::setKeysPressed(slotA, { keyW });
    InputState::setFocused(slotA, true);
    InputState::setMouse(slotA, 10.0f, 20.0f, 1.5f, -2.0f, 0.5f, 0b001u);

    float x = 9.0f;
    float y = 9.0f;

    EXPECT_FALSE(InputState::isKeyPressed(unknownSlot, keyW));
    EXPECT_FALSE(InputState::wasKeyPressedThisTick(unknownSlot, keyW));
    EXPECT_FALSE(InputState::wasKeyReleasedThisTick(unknownSlot, keyW));
    EXPECT_FALSE(InputState::isFocused(unknownSlot));
    EXPECT_FALSE(InputState::isMouseButtonPressed(unknownSlot, 0));
    EXPECT_FLOAT_EQ(InputState::getScroll(unknownSlot), 0.0f);
    InputState::getMousePosition(unknownSlot, x, y);
    EXPECT_FLOAT_EQ(x, 0.0f);
    EXPECT_FLOAT_EQ(y, 0.0f);
    x = 9.0f;
    y = 9.0f;
    InputState::getMouseDelta(unknownSlot, x, y);
    EXPECT_FLOAT_EQ(x, 0.0f);
    EXPECT_FLOAT_EQ(y, 0.0f);

    // Positive control: the written slot does read its state back.
    EXPECT_TRUE(InputState::isKeyPressed(slotA, keyW));
    EXPECT_TRUE(InputState::isFocused(slotA));
    EXPECT_TRUE(InputState::isMouseButtonPressed(slotA, 0));
    EXPECT_FLOAT_EQ(InputState::getScroll(slotA), 0.5f);
    EXPECT_TRUE(InputState::isKeyPressed(slotA, keyW));
  }

  TEST_F(InputStateTest, RemoveSlotClearsOnlyThatSlot)
  {
    InputState::setKeysPressed(slotA, { keyW });
    InputState::setFocused(slotA, true);
    InputState::setMouse(slotA, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 0b001u);
    InputState::setKeysPressed(slotB, { keyW });
    InputState::setFocused(slotB, true);

    InputState::removeSlot(slotA);

    EXPECT_FALSE(InputState::isKeyPressed(slotA, keyW));
    EXPECT_FALSE(InputState::isFocused(slotA));
    EXPECT_FALSE(InputState::isMouseButtonPressed(slotA, 0));
    EXPECT_FLOAT_EQ(InputState::getScroll(slotA), 0.0f);
    float x = 9.0f;
    float y = 9.0f;
    InputState::getMousePosition(slotA, x, y);
    EXPECT_FLOAT_EQ(x, 0.0f);
    EXPECT_FLOAT_EQ(y, 0.0f);
    EXPECT_TRUE(InputState::isKeyPressed(slotB, keyW));
    EXPECT_TRUE(InputState::isFocused(slotB));
  }

  TEST_F(InputStateTest, AggregatesReadAcrossEverySlot)
  {
    EXPECT_FALSE(InputState::isAnyKeyPressed(keyW));
    EXPECT_FALSE(InputState::isAnyFocused());

    InputState::setKeysPressed(slotA, {});
    InputState::setKeysPressed(slotB, { keyW });
    InputState::setFocused(slotA, false);
    InputState::setFocused(slotB, true);

    EXPECT_TRUE(InputState::isAnyKeyPressed(keyW));
    EXPECT_FALSE(InputState::isAnyKeyPressed(keyS));
    EXPECT_TRUE(InputState::isAnyFocused());

    InputState::setKeysPressed(slotB, {});
    InputState::setFocused(slotB, false);
    EXPECT_FALSE(InputState::isAnyKeyPressed(keyW));
    EXPECT_FALSE(InputState::isAnyFocused());

    // The holder is the other slot now, so a loop that only looks at the first slot it visits fails
    // whichever order the slots are stored in.
    InputState::setKeysPressed(slotA, { keyW });
    InputState::setFocused(slotA, true);
    EXPECT_TRUE(InputState::isAnyKeyPressed(keyW));
    EXPECT_TRUE(InputState::isAnyFocused());
  }
}

namespace {
  TEST_F(InputStateTest, EachSlotKeepsItsOwnLatestViewAndRemovingASlotDropsIt)
  {
    EXPECT_FALSE(InputState::getView(slotA).has_value());

    InputState::setView(slotA, { "cam-a", 1.0f, 2.0f, 300.0f, 200.0f });
    InputState::setView(slotB, { "cam-b", 3.0f, 4.0f, 500.0f, 250.0f });

    const auto a = InputState::getView(slotA);
    ASSERT_TRUE(a.has_value());
    EXPECT_EQ(a->camera, "cam-a");
    EXPECT_FLOAT_EQ(a->cursorX, 1.0f);
    EXPECT_FLOAT_EQ(a->width, 300.0f);
    const auto b = InputState::getView(slotB);
    ASSERT_TRUE(b.has_value());
    EXPECT_EQ(b->camera, "cam-b");
    EXPECT_FLOAT_EQ(b->height, 250.0f);

    // Latest value, not accumulated.
    InputState::setView(slotA, { "cam-a2", 9.0f, 8.0f, 100.0f, 100.0f });
    EXPECT_EQ(InputState::getView(slotA)->camera, "cam-a2");
    EXPECT_FLOAT_EQ(InputState::getView(slotA)->cursorX, 9.0f);

    InputState::removeSlot(slotA);
    EXPECT_FALSE(InputState::getView(slotA).has_value());
    EXPECT_TRUE(InputState::getView(slotB).has_value());
    EXPECT_FALSE(InputState::getView(unknownSlot).has_value());
  }
}
