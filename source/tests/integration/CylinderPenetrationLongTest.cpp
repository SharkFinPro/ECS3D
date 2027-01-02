#include "CylinderPenetrationFixtures.h"

#include <gtest/gtest.h>
#include <span>

namespace {
  using namespace cylinderPenetrationFixtures;
}

TEST(CylinderPenetrationLongTest, CylindersAreAsDeepInBoxesHullsAndCylindersAsASearchSays)
{
  expectAccurate(cylinders, flats);
  expectAccurate(cylinders, std::span(cylinders).subspan(0, 1));
  expectAccurate(cylinders, std::span(cylinders).subspan(3, 1));
}
