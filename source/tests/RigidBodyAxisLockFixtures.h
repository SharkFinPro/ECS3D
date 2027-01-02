#ifndef RIGIDBODYAXISLOCKFIXTURES_H
#define RIGIDBODYAXISLOCKFIXTURES_H

#include "objects/components/RigidBody.h"

#include <cstdint>

namespace axisLockFixtures {
  inline constexpr std::uint8_t everyAxis = axisLock::all;
  inline constexpr std::uint8_t tipping = axisLock::x | axisLock::z;
}

#endif //RIGIDBODYAXISLOCKFIXTURES_H
