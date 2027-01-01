#ifndef SKELETON_H
#define SKELETON_H

#include "BoneTransform.h"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct Bone {
  std::string name;
  int16_t parent = -1;   // an earlier bone, or -1 for a root
  BoneTransform rest;
};

// Bones with parents before their children and unique names.
class Skeleton {
public:
  static constexpr std::size_t maxBones = 256;

  // Nothing when the bones cannot make a skeleton; problem, when given, then says why.
  [[nodiscard]] static std::optional<Skeleton> create(std::vector<Bone> bones, std::string* problem = nullptr);

  [[nodiscard]] const std::vector<Bone>& getBones() const;

  [[nodiscard]] int findBone(std::string_view name) const;   // -1 when absent

private:
  explicit Skeleton(std::vector<Bone> bones);

  std::vector<Bone> m_bones;
};

#endif //SKELETON_H
