#ifndef BLENDSPACE_H
#define BLENDSPACE_H

#include <uuid.h>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

struct BlendSpaceEntry {
  uuids::uuid clip;
  float value = 0.0f;

  bool operator==(const BlendSpaceEntry&) const = default;
};

// Lets one number pick between clips of a skeleton, such as walking to running by speed.
struct BlendSpace {
  static constexpr std::size_t minEntries = 2;
  static constexpr std::size_t maxEntries = 16;

  uuids::uuid skeleton;
  std::vector<BlendSpaceEntry> entries;   // rising values

  bool operator==(const BlendSpace&) const = default;
};

// Why a blend space cannot be used, or nothing.
[[nodiscard]] std::optional<std::string> blendSpaceProblem(const BlendSpace& space);

// The entries on either side of a parameter, by index. On an entry or outside the range both are that one entry.
struct BlendSpaceSample {
  std::size_t from = 0;
  std::size_t to = 0;
  float weight = 0.0f;   // of `to`
};

// A parameter that is not finite counts as the lowest value.
[[nodiscard]] BlendSpaceSample sampleBlendSpace(const BlendSpace& space, float parameter);

#endif //BLENDSPACE_H
