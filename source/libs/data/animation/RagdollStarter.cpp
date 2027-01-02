#include "RagdollStarter.h"
#include "PoseMath.h"
#include "../objects/components/FiniteCheck.h"
#include "../objects/components/RigidBody.h"
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <numeric>

namespace {
  // The ratios are of the skeleton's size unless they say otherwise.
  constexpr double shortestBone = 0.04;
  constexpr double shortestSegment = 1e-4;   // anything shorter has no direction
  constexpr double leafRadius = 0.05;
  constexpr double capsuleRadiusPerLength = 0.2;
  constexpr double thinnestCapsule = 0.02;
  constexpr double thickestCapsule = 0.06;
  constexpr double boxPadding = 0.04;
  constexpr double halfTurnTolerance = 1e-6;
  // Of the average share: a solver handles a light body jointed between heavy ones badly.
  constexpr double lightestShare = 0.5;
  constexpr float twistLimit = 20.0f;
  constexpr float swingLimit = 45.0f;

  constexpr glm::vec3 up{0.0f, 1.0f, 0.0f};

  struct Rig {
    const std::vector<Bone>& bones;
    std::vector<BoneTransform> model;
    std::vector<std::vector<std::size_t>> children;
    double size = 0.0;   // the largest side of the box around the bone origins, or 0 when there is none to use
  };

  struct Selection {
    std::vector<bool> kept;
    std::vector<bool> reaches;   // the bone or one below it is kept
  };

  double originsSize(const std::vector<BoneTransform>& model)
  {
    glm::dvec3 lowest(model.front().translation);
    glm::dvec3 highest = lowest;
    for (const auto& transform : model)
    {
      if (!finiteCheck::isFinite(transform.translation))
      {
        return 0.0;
      }

      lowest = glm::min(lowest, glm::dvec3(transform.translation));
      highest = glm::max(highest, glm::dvec3(transform.translation));
    }

    const glm::dvec3 sides = highest - lowest;

    return std::max({sides.x, sides.y, sides.z});
  }

  Rig readRig(const Skeleton& skeleton)
  {
    Rig rig{.bones = skeleton.getBones()};

    Pose rest;
    rest.reserve(rig.bones.size());
    for (const auto& bone : rig.bones)
    {
      rest.push_back(bone.rest);
    }

    resolveModelPose(skeleton, rest, rig.model);
    rig.size = originsSize(rig.model);

    rig.children.resize(rig.bones.size());
    for (std::size_t i = 0; i < rig.bones.size(); ++i)
    {
      if (const int parent = rig.bones[i].parent; parent >= 0)
      {
        rig.children[parent].push_back(i);
      }
    }

    return rig;
  }

  double distanceBetween(const Rig& rig, const std::size_t a, const std::size_t b)
  {
    return glm::distance(glm::dvec3(rig.model[a].translation), glm::dvec3(rig.model[b].translation));
  }

  double boneLength(const Rig& rig, const std::size_t bone)
  {
    if (rig.children[bone].empty())
    {
      const int parent = rig.bones[bone].parent;

      return parent < 0 ? 0.0 : distanceBetween(rig, bone, static_cast<std::size_t>(parent));
    }

    double farthest = 0.0;
    for (const auto child : rig.children[bone])
    {
      farthest = std::max(farthest, distanceBetween(rig, bone, child));
    }

    return farthest;
  }

  std::vector<std::size_t> reachingChildren(const Rig& rig, const Selection& selection, const std::size_t bone)
  {
    std::vector<std::size_t> reaching;
    for (const auto child : rig.children[bone])
    {
      if (selection.reaches[child])
      {
        reaching.push_back(child);
      }
    }

    return reaching;
  }

  Selection selectBones(const Rig& rig, const double minLength)
  {
    Selection selection{std::vector<bool>(rig.bones.size()), std::vector<bool>(rig.bones.size())};

    // Children come after their parents, so going backward has them decided first.
    for (std::size_t i = rig.bones.size(); i-- > 0;)
    {
      const auto reaching = reachingChildren(rig, selection, i).size();
      const double length = boneLength(rig, i);
      selection.kept[i] = reaching >= 2 || (length > 0.0 && length >= minLength);
      selection.reaches[i] = reaching > 0 || selection.kept[i];
    }

    return selection;
  }

  // The bones from a root down to its tree's first branch are not a part of the body. A tree without one is a chain.
  void dropLeadingBones(const Rig& rig, Selection& selection, std::size_t bone)
  {
    std::vector<std::size_t> leading;
    auto next = reachingChildren(rig, selection, bone);
    while (next.size() == 1)
    {
      leading.push_back(bone);
      bone = next.front();
      next = reachingChildren(rig, selection, bone);
    }

    if (next.empty())
    {
      return;
    }

    for (const auto dropped : leading)
    {
      selection.kept[dropped] = false;
    }
  }

  Selection chooseBones(const Rig& rig)
  {
    Selection selection = selectBones(rig, shortestBone * rig.size);

    // A rope of many short links would otherwise be left with nothing.
    if (std::ranges::find(selection.kept, true) == selection.kept.end())
    {
      selection = selectBones(rig, 0.0);
    }

    for (std::size_t i = 0; i < rig.bones.size(); ++i)
    {
      if (rig.bones[i].parent < 0)
      {
        dropLeadingBones(rig, selection, i);
      }
    }

    return selection;
  }

  // Takes +Y to a unit direction.
  glm::quat turnFromUp(const glm::dvec3& direction)
  {
    const double w = 1.0 + direction.y;

    // Straight down has no shortest turn, so any half turn will do: this one is about X.
    if (w < halfTurnTolerance)
    {
      return {0.0f, 1.0f, 0.0f, 0.0f};
    }

    return glm::quat(glm::normalize(glm::dquat(w, direction.z, 0.0, -direction.x)));
  }

  // Lengths below are in the bone's space: a model length divided by the bone's scale in the model.
  RagdollShape sphereShape(const Rig& rig, const std::size_t bone)
  {
    return {
      .kind = RagdollShapeKind::Sphere,
      .radius = static_cast<float>(leafRadius * rig.size / rig.model[bone].scale)
    };
  }

  RagdollShape capsuleShape(const Rig& rig, const std::size_t bone, const std::size_t child)
  {
    const double scale = rig.model[bone].scale;
    const glm::dvec3 end(rig.bones[child].rest.translation);
    const double height = glm::length(end);
    const double length = height * scale;
    if (!(length > shortestSegment * rig.size))
    {
      return sphereShape(rig, bone);
    }

    const double radius = std::min(std::clamp(capsuleRadiusPerLength * length, thinnestCapsule * rig.size,
                                              thickestCapsule * rig.size), 0.5 * length);

    return {
      .kind = RagdollShapeKind::Capsule,
      .center = glm::vec3(end * 0.5),
      .rotation = turnFromUp(end / height),
      .radius = static_cast<float>(radius / scale),
      .height = static_cast<float>(height)
    };
  }

  RagdollShape boxShape(const Rig& rig, const std::size_t bone, const std::vector<std::size_t>& children)
  {
    glm::dvec3 lowest{0.0};
    glm::dvec3 highest{0.0};
    for (const auto child : children)
    {
      lowest = glm::min(lowest, glm::dvec3(rig.bones[child].rest.translation));
      highest = glm::max(highest, glm::dvec3(rig.bones[child].rest.translation));
    }

    const double padding = boxPadding * rig.size / rig.model[bone].scale;

    return {
      .kind = RagdollShapeKind::Box,
      .center = glm::vec3((lowest + highest) * 0.5),
      .halfExtents = glm::vec3((highest - lowest) * 0.5 + padding)
    };
  }

  RagdollShape boneShape(const Rig& rig, const Selection& selection, const std::size_t bone)
  {
    const auto children = reachingChildren(rig, selection, bone);
    if (children.empty())
    {
      return sphereShape(rig, bone);
    }

    return children.size() == 1 ? capsuleShape(rig, bone, children.front()) : boxShape(rig, bone, children);
  }

  // Away from the parent bone's origin, in the bone's own space.
  glm::vec3 awayFromParent(const Bone& bone)
  {
    const glm::dvec3 offset(bone.rest.translation);
    const double length = glm::length(offset);
    if (bone.parent < 0 || !(length > 0.0))
    {
      return up;
    }

    return glm::normalize(glm::conjugate(bone.rest.rotation) * glm::vec3(offset / length));
  }

  RagdollJoint startingJoint(const glm::vec3& axis)
  {
    return {
      .kind = RagdollJointKind::Ball,
      .axis = axis,
      .lowerLimit = -twistLimit,
      .upperLimit = twistLimit,
      .swingLimit = swingLimit,
      .damping = 0.0f
    };
  }

  RagdollBody boneBody(const Rig& rig, const Selection& selection, const std::size_t bone)
  {
    const RagdollShape shape = boneShape(rig, selection, bone);
    const glm::vec3 axis = shape.kind == RagdollShapeKind::Capsule ? shape.rotation * up
                                                                  : awayFromParent(rig.bones[bone]);

    RagdollBody body{.bone = rig.bones[bone].name, .shape = shape, .joint = startingJoint(glm::normalize(axis))};

    // Scales and lengths at the ends of the float range can leave a size of 0 or infinity.
    if (ragdollProblem({.bodies = {body}}))
    {
      body.shape = {.kind = RagdollShapeKind::Sphere};
      body.joint = startingJoint(up);
    }

    return body;
  }

  // In model units, or 0 when it cannot be told.
  double shapeVolume(const RagdollShape& shape, const double scale)
  {
    const double radius = shape.radius;
    const double ball = 4.0 / 3.0 * std::numbers::pi * radius * radius * radius;
    double volume = ball;
    if (shape.kind == RagdollShapeKind::Box)
    {
      volume = 8.0 * shape.halfExtents.x * shape.halfExtents.y * shape.halfExtents.z;
    }
    else if (shape.kind == RagdollShapeKind::Capsule)
    {
      volume += std::numbers::pi * radius * radius * std::max(shape.height - 2.0 * radius, 0.0);
    }

    volume *= scale * scale * scale;

    return std::isfinite(volume) ? volume : 0.0;
  }

  void shareMass(std::vector<RagdollBody>& bodies, const std::vector<double>& volumes, const double totalMass)
  {
    const double total = std::accumulate(volumes.begin(), volumes.end(), 0.0);
    const double average = 1.0 / static_cast<double>(bodies.size());

    std::vector<double> shares;
    shares.reserve(volumes.size());
    for (const double volume : volumes)
    {
      shares.push_back(std::max(total > 0.0 ? volume / total : average, lightestShare * average));
    }

    const double raised = std::accumulate(shares.begin(), shares.end(), 0.0);
    for (std::size_t i = 0; i < bodies.size(); ++i)
    {
      bodies[i].mass = std::max(static_cast<float>(totalMass * shares[i] / raised), RigidBody::minMass);
    }
  }
}

RagdollDefinition starterRagdoll(const Skeleton& skeleton, float totalMass)
{
  if (!finiteCheck::isFinite(totalMass) || !(totalMass > 0.0f))
  {
    totalMass = defaultRagdollMass;
  }

  const Rig rig = readRig(skeleton);
  RagdollDefinition definition;
  std::vector<double> volumes;

  if (rig.size > 0.0)
  {
    const Selection selection = chooseBones(rig);
    for (std::size_t i = 0; i < rig.bones.size(); ++i)
    {
      if (selection.kept[i])
      {
        definition.bodies.push_back(boneBody(rig, selection, i));
        volumes.push_back(shapeVolume(definition.bodies.back().shape, rig.model[i].scale));
      }
    }
  }

  if (definition.bodies.empty())
  {
    definition.bodies.push_back({.bone = rig.bones.front().name,
                                 .shape = {.kind = RagdollShapeKind::Sphere},
                                 .joint = startingJoint(up)});
    volumes.push_back(1.0);
  }

  shareMass(definition.bodies, volumes, totalMass);

  return definition;
}
