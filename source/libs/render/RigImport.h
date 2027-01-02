#ifndef RIGIMPORT_H
#define RIGIMPORT_H

#include <animation/AnimationClip.h>
#include <animation/Skeleton.h>
#include <VulkanEngine/components/assets/objects/RigBones.h>
#include <span>
#include <string>
#include <vector>

struct ImportedRig {
  Skeleton skeleton;
  std::vector<AnimationClip> clips;
  std::vector<std::string> warnings;  // the reader's first
};

// Throws std::runtime_error when the bones cannot make a Skeleton. A clip that cannot be used is left out with a warning.
[[nodiscard]] ImportedRig convertRig(std::span<const vke::RigBone> bones, std::span<const vke::RigClip> clips,
                                     std::span<const std::string> readerWarnings);

// The names convertRig gives these bones, in the same order.
[[nodiscard]] std::vector<std::string> rigBoneNames(std::span<const vke::RigBone> bones);

#endif //RIGIMPORT_H
