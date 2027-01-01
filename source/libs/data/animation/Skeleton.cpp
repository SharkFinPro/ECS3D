#include "Skeleton.h"
#include "../objects/components/FiniteCheck.h"
#include <cmath>
#include <unordered_set>
#include <utility>

namespace {
  // A rotation closer to unit length than this is kept as given, so that a skeleton's own bones create it unchanged.
  constexpr float normalizedTolerance = 1e-6f;

  std::optional<std::string> boneProblem(const Bone& bone, const std::size_t index)
  {
    if (bone.name.empty())
    {
      return "bone " + std::to_string(index) + " has no name";
    }

    if (bone.parent < -1 || bone.parent >= static_cast<int>(index))
    {
      return "bone '" + bone.name + "' does not come after its parent";
    }

    if (!finiteCheck::isFinite(bone.rest.translation) || !finiteCheck::isFinite(bone.rest.scale) ||
        !(bone.rest.scale > 0.0f))
    {
      return "bone '" + bone.name + "' has a bad rest translation or scale";
    }

    if (!isNearUnit(bone.rest.rotation))
    {
      return "bone '" + bone.name + "' has a rest rotation that is not a unit quaternion";
    }

    return std::nullopt;
  }

  std::optional<std::string> bonesProblem(const std::vector<Bone>& bones)
  {
    if (bones.empty() || bones.size() > Skeleton::maxBones)
    {
      return "a skeleton needs 1 to " + std::to_string(Skeleton::maxBones) + " bones";
    }

    std::unordered_set<std::string_view> names;
    for (std::size_t i = 0; i < bones.size(); ++i)
    {
      if (auto problem = boneProblem(bones[i], i))
      {
        return problem;
      }

      if (!names.insert(bones[i].name).second)
      {
        return "two bones are named '" + bones[i].name + "'";
      }
    }

    return std::nullopt;
  }
}

std::optional<Skeleton> Skeleton::create(std::vector<Bone> bones, std::string* problem)
{
  if (auto found = bonesProblem(bones))
  {
    if (problem)
    {
      *problem = std::move(*found);
    }

    return std::nullopt;
  }

  for (auto& bone : bones)
  {
    auto& rotation = bone.rest.rotation;
    if (std::abs(glm::dot(rotation, rotation) - 1.0f) > normalizedTolerance)
    {
      rotation = glm::normalize(rotation);
    }
  }

  return Skeleton(std::move(bones));
}

Skeleton::Skeleton(std::vector<Bone> bones)
  : m_bones(std::move(bones))
{}

const std::vector<Bone>& Skeleton::getBones() const
{
  return m_bones;
}

int Skeleton::findBone(const std::string_view name) const
{
  for (std::size_t i = 0; i < m_bones.size(); ++i)
  {
    if (m_bones[i].name == name)
    {
      return static_cast<int>(i);
    }
  }

  return -1;
}
