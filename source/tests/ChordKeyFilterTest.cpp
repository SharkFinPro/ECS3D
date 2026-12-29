#include <gtest/gtest.h>

#include "ChordKeyFilter.h"

#include <vector>

namespace {
  constexpr int keyS = 83;
  constexpr int keyW = 87;
  constexpr int keyOne = 49;
  constexpr int leftControl = 341;
  constexpr int modShift = 0x1;
  constexpr int modControl = 0x2;
  constexpr int modAlt = 0x4;
  constexpr int modSuper = 0x8;
}

TEST(ChordKeyFilter, WithholdsTheCommandKeyUntilItGoesUp)
{
  ChordKeyFilter filter;
  filter.claim({ keyS, modControl });

  std::vector<int> keys{ keyW, keyS, leftControl };
  std::vector<KeyEvent> events{ { leftControl, true }, { keyS, true }, { keyW, true } };
  filter.filter(keys, events);

  EXPECT_EQ(keys, (std::vector<int>{ keyW, leftControl }));
  EXPECT_EQ(events, (std::vector<KeyEvent>{ { leftControl, true }, { keyW, true } }));

  // Ctrl is up but S is still down.
  keys = { keyS };
  events.clear();
  filter.filter(keys, events);
  EXPECT_TRUE(keys.empty());

  keys.clear();
  events = { { keyS, false } };
  filter.filter(keys, events);
  EXPECT_TRUE(events.empty());

  keys = { keyS };
  events = { { keyS, true } };
  filter.filter(keys, events);
  EXPECT_EQ(keys, (std::vector<int>{ keyS }));
  EXPECT_EQ(events, (std::vector<KeyEvent>{ { keyS, true } }));
}

TEST(ChordKeyFilter, DropsATapThatEndedBeforeTheCapture)
{
  ChordKeyFilter filter;
  filter.claim({ keyS, modControl | modShift });

  std::vector<int> keys;
  std::vector<KeyEvent> events{ { keyS, true }, { keyS, false } };
  filter.filter(keys, events);

  EXPECT_TRUE(events.empty());
}

TEST(ChordKeyFilter, OnlyCtrlAltAndSuperChordsAreCommands)
{
  for (const int mods : { modControl, modAlt, modSuper })
  {
    ChordKeyFilter filter;
    filter.claim({ keyOne, mods });

    std::vector<int> keys{ keyOne };
    std::vector<KeyEvent> events;
    filter.filter(keys, events);
    EXPECT_TRUE(keys.empty()) << mods;
  }

  for (const int mods : { 0, modShift })
  {
    ChordKeyFilter filter;
    filter.claim({ keyOne, mods });

    std::vector<int> keys{ keyOne };
    std::vector<KeyEvent> events{ { keyOne, true } };
    filter.filter(keys, events);
    EXPECT_EQ(keys, (std::vector<int>{ keyOne })) << mods;
    EXPECT_EQ(events.size(), 1u) << mods;
  }
}
