#ifndef AUDIOATTENUATION_H
#define AUDIOATTENUATION_H

#include <cmath>

// The distance gain of a spatial voice: 1 at or inside minDistance, 0 at or beyond maxDistance and linear between.
// It is the formula of miniaudio's linear model, so code deciding what is audible agrees with what is mixed.
// The mix reaches 0 within 0.1% short of maxDistance.
[[nodiscard]] inline float audioAttenuation(const float distance, const float minDistance, const float maxDistance)
{
  if (std::isnan(distance))
  {
    return 0.0f;
  }

  if (distance <= minDistance)
  {
    return 1.0f;
  }

  if (distance >= maxDistance)
  {
    return 0.0f;
  }

  return (maxDistance - distance) / (maxDistance - minDistance);
}

#endif  // AUDIOATTENUATION_H
