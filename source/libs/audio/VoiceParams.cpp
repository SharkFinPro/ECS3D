#include "VoiceParams.h"
#include <algorithm>
#include <cmath>

namespace {
  float finiteClamped(const float value, const float fallback, const float low, const float high)
  {
    return std::clamp(std::isfinite(value) ? value : fallback, low, high);
  }
}

VoiceParams sanitizeVoiceParams(const VoiceParams& params)
{
  using namespace audioLimits;
  const VoiceParams defaults;

  VoiceParams result = params;
  result.gain = finiteClamped(params.gain, defaults.gain, 0.0f, maxGain);
  result.pitch = finiteClamped(params.pitch, defaults.pitch, minPitch, maxPitch);

  for (int axis = 0; axis < 3; ++axis)
  {
    result.position[axis] = finiteClamped(params.position[axis], 0.0f, -maxCoordinate, maxCoordinate);
  }

  result.minDistance = finiteClamped(params.minDistance, defaults.minDistance, 0.0f, maxCoordinate);
  result.maxDistance = std::max(result.minDistance,
                                finiteClamped(params.maxDistance, defaults.maxDistance, 0.0f, maxCoordinate));

  return result;
}
