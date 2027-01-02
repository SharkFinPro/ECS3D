#ifndef ANIMATIONLAYER_H
#define ANIMATIONLAYER_H

#include <cstddef>
#include <string>
#include <vector>

// A layer an Animator plays over its base, as authored.
struct AnimationLayer {
  std::string maskBone;      // the bones at and below it; empty: every bone
  float weight = 1.0f;       // 0..1
  bool syncToBase = false;   // take the base's phase and loop

  bool operator==(const AnimationLayer&) const = default;
};

using AnimationLayers = std::vector<AnimationLayer>;

// The base included.
inline constexpr std::size_t maxAnimationLayers = 4;

#endif //ANIMATIONLAYER_H
