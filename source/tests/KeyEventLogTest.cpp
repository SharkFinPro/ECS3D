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
  log.record(261, input::keyActionPress);
  log.record(344, input::keyActionPress);

  EXPECT_EQ(log.take(), (std::vector<KeyEvent>{ { 344, true } }));
}

TEST(KeyEventLog, ExposesEachEndOfEveryKeyRange)
{
  for (const int key : { 32, 48, 57, 65, 90, 256, 259, 262, 265, 290, 293, 298, 301, 340, 342, 344, 346 })
  {
    EXPECT_TRUE(input::isExposedKey(key)) << key;
  }

  // 291, 292, 299 and 300 are F2, F3, F10 and F11, which the apps bind.
  for (const int key : { 31, 33, 47, 58, 64, 91, 255, 260, 261, 266, 289, 291, 292, 299, 300, 302, 339, 343, 347 })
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
