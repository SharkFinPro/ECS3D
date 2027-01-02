#ifndef BONESAMPLING_H
#define BONESAMPLING_H

#include "AnimationPlayback.h"
#include "ClipBindings.h"
#include <cstddef>

// One bone in model space at a tick, in the order of a view's pose (sample, solve, resolve). A fade or a glide is
// something a view adds. clip may be null (the rest pose) and must otherwise be bound to this skeleton.
[[nodiscard]] BoneTransform boneAt(const Skeleton& skeleton, const BoundClip* clip, const AnimationState& state,
                                   double tick, float tickSeconds, std::size_t bone);

#endif //BONESAMPLING_H
