#include <gtest/gtest.h>

#include "PhysicsCombinationFixtures.h"

#include <cstdint>

namespace {
  using namespace hingeFixtures;
  using namespace physicsCombinationFixtures;
}

TEST(PhysicsCombinationLong, ATumblingBouncyCubeGainsNoEnergyWithAnyAxisLocked)
{
  struct Locks {
    std::uint8_t movement;
    std::uint8_t rotation;
  };

  for (const Locks locks : { Locks{ axisLock::x, 0 }, Locks{ axisLock::z, 0 },
                             Locks{ axisLock::x | axisLock::z, 0 }, Locks{ 0, axisLock::x }, Locks{ 0, axisLock::y },
                             Locks{ 0, axisLock::z }, Locks{ 0, axisLock::x | axisLock::z },
                             Locks{ 0, axisLock::all }, Locks{ axisLock::x, axisLock::y } })
  {
    for (const auto& tumble : tumbles)
    {
      SCOPED_TRACE(testing::Message() << int(locks.movement) << ' ' << int(locks.rotation) << ' ' << tumble.tilt << ' '
                                      << tumble.roll << ' ' << tumble.height << ' ' << tumble.spin);
      const float gain = mostEnergyGained(tumble, [&locks](const Part& box)
      {
        box.body->setLockedMovement(locks.movement);
        box.body->setLockedRotation(locks.rotation);
      });

      // The tick's gravity not yet moved by shows as a few percent.
      EXPECT_LT(gain, 0.08f);
    }
  }
}
