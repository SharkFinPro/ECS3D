#include "Ragdoll.h"
#include "../objects/components/FiniteCheck.h"
#include "../objects/components/RigidBody.h"
#include <glm/geometric.hpp>
#include <cmath>
#include <cstddef>
#include <string_view>
#include <unordered_set>

namespace {
  // The comparisons below are written so that NaN fails them.
  bool isPositive(const float value)
  {
    return finiteCheck::isFinite(value) && value > 0.0f;
  }

  bool isWithin(const float value, const float lowest, const float highest)
  {
    return value >= lowest && value <= highest;
  }

  std::optional<std::string> shapeProblem(const RagdollShape& shape, const std::string& bone)
  {
    const auto& halfExtents = shape.halfExtents;
    if (!finiteCheck::isFinite(shape.center) || !isNearUnit(shape.rotation))
    {
      return "bone '" + bone + "' has a bad shape center or rotation";
    }

    if (!isPositive(halfExtents.x) || !isPositive(halfExtents.y) || !isPositive(halfExtents.z))
    {
      return "bone '" + bone + "' has half extents that are not above 0";
    }

    if (!isPositive(shape.radius) || !isPositive(shape.height))
    {
      return "bone '" + bone + "' has a radius or height that is not above 0";
    }

    return std::nullopt;
  }

  std::optional<std::string> jointProblem(const RagdollJoint& joint, const std::string& bone)
  {
    if (!(std::abs(glm::dot(joint.axis, joint.axis) - 1.0f) <= rotationLengthTolerance))
    {
      return "bone '" + bone + "' has a joint axis that is not a unit vector";
    }

    if (!isWithin(joint.lowerLimit, -180.0f, joint.upperLimit) || !(joint.upperLimit <= 180.0f))
    {
      return "bone '" + bone + "' has joint limits that are out of order or outside -180 to 180";
    }

    if (!isWithin(joint.swingLimit, 0.0f, 180.0f))
    {
      return "bone '" + bone + "' has a swing limit outside 0 to 180";
    }

    if (!finiteCheck::isFinite(joint.damping) || !(joint.damping >= 0.0f))
    {
      return "bone '" + bone + "' has a bad joint damping";
    }

    return std::nullopt;
  }

  std::optional<std::string> bodyProblem(const RagdollBody& body)
  {
    if (!finiteCheck::isFinite(body.mass) || !(body.mass >= RigidBody::minMass))
    {
      return "bone '" + body.bone + "' has a mass below " + std::to_string(RigidBody::minMass);
    }

    if (auto problem = shapeProblem(body.shape, body.bone))
    {
      return problem;
    }

    return jointProblem(body.joint, body.bone);
  }
}

std::optional<std::string> ragdollProblem(const RagdollDefinition& definition)
{
  const auto& bodies = definition.bodies;
  if (bodies.empty() || bodies.size() > Skeleton::maxBones)
  {
    return "a ragdoll needs 1 to " + std::to_string(Skeleton::maxBones) + " bodies";
  }

  std::unordered_set<std::string_view> names;
  for (std::size_t i = 0; i < bodies.size(); ++i)
  {
    if (bodies[i].bone.empty())
    {
      return "body " + std::to_string(i) + " has no bone name";
    }

    if (!names.insert(bodies[i].bone).second)
    {
      return "two bodies are on bone '" + bodies[i].bone + "'";
    }

    if (auto problem = bodyProblem(bodies[i]))
    {
      return problem;
    }
  }

  return std::nullopt;
}

RagdollBinding bindRagdoll(const RagdollDefinition& definition, const Skeleton& skeleton)
{
  const auto& bones = skeleton.getBones();
  RagdollBinding binding;
  binding.links.resize(definition.bodies.size());

  std::vector<int32_t> bodyOfBone(bones.size(), -1);
  for (std::size_t i = 0; i < definition.bodies.size(); ++i)
  {
    const int bone = skeleton.findBone(definition.bodies[i].bone);
    binding.links[i].bone = bone;
    if (bone >= 0)
    {
      bodyOfBone[bone] = static_cast<int32_t>(i);
    }
  }

  // Parents come before their children, so one pass finds the nearest body above every bone.
  std::vector<int32_t> bodyAbove(bones.size(), -1);
  for (std::size_t i = 0; i < bones.size(); ++i)
  {
    if (const int parent = bones[i].parent; parent >= 0)
    {
      bodyAbove[i] = bodyOfBone[parent] >= 0 ? bodyOfBone[parent] : bodyAbove[parent];
    }
  }

  for (auto& [bone, parentBody] : binding.links)
  {
    if (bone >= 0)
    {
      parentBody = bodyAbove[bone];
    }
  }

  return binding;
}
