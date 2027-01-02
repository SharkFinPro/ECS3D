#ifndef SKELETONMATCH_H
#define SKELETONMATCH_H

#include "AnimationClip.h"
#include "Skeleton.h"
#include <string>
#include <vector>

// Whether the two have the same bones by name, with the same parents and rest transforms up to rounding, in any order.
[[nodiscard]] bool bonesMatch(const Skeleton& a, const Skeleton& b);

// The bones the clip moves that the skeleton lacks, in track order.
[[nodiscard]] std::vector<std::string> bonesMissing(const AnimationClip& clip, const Skeleton& skeleton);

#endif //SKELETONMATCH_H
