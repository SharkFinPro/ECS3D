#include <gtest/gtest.h>

#include "KeyEventLog.h"

#include <vector>

TEST(KeyEventLog, RecordsPressesAndReleasesInOrderAndTakeClears)
{
  input::KeyEventLog log;
  log.record(65, input::keyActionPress);
  log.record(32, input::keyActionPress);
  log.record(65, input::keyActionRelease);

  EXPECT_EQ(log.take(), (std::vector<KeyEvent>{ { 65, true }, { 32, true }, { 65, false } }));
  EXPECT_TRUE(log.take().empty());
}

TEST(KeyEventLog, IgnoresRepeatsAndKeysScriptsCannotName)
{
  constexpr int keyRepeat = 2;

  input::KeyEventLog log;
  log.record(65, keyRepeat);
  log.record(-1, input::keyActionPress);
  log.record(256, input::keyActionPress);
  log.record(344, input::keyActionPress);

  EXPECT_EQ(log.take(), (std::vector<KeyEvent>{ { 344, true } }));
}

TEST(KeyEventLog, ExposesEachEndOfEveryKeyRange)
{
  for (const int key : { 32, 65, 90, 340, 344, 262, 265 })
  {
    EXPECT_TRUE(input::isExposedKey(key)) << key;
  }

  for (const int key : { 31, 33, 64, 91, 261, 266, 339, 341, 345 })
  {
    EXPECT_FALSE(input::isExposedKey(key)) << key;
  }
}

TEST(KeyEventLog, KeepsNoMoreThanOneMessageCanCarry)
{
  input::KeyEventLog log;
  for (int i = 0; i < 100; ++i)
  {
    log.record(65, input::keyActionPress);
  }

  EXPECT_EQ(log.take().size(), replication::maxKeyEvents);
}
