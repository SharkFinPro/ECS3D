#ifndef RAGDOLL_H
#define RAGDOLL_H

#include "Skeleton.h"
#include <glm/vec3.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

enum class RagdollShapeKind : uint8_t { Capsule, Box, Sphere };
enum class RagdollJointKind : uint8_t { Ball, Hinge, Fixed };

// In the bone's own space, so a bone's scale applies to it.
struct RagdollShape {
  RagdollShapeKind kind = RagdollShapeKind::Capsule;
  glm::vec3 center{0.0f};
  glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};   // w, x, y, z
  glm::vec3 halfExtents{0.1f};                  // boxes
  float radius = 0.1f;                          // capsules and spheres
  // Capsules: along local +Y, both caps included. Below twice the radius it is a sphere, as in CapsuleCollider.
  float height = 0.4f;

  bool operator==(const RagdollShape&) const = default;
};

// Holds a body to the nearest body above it, at the bone's origin. Angles are in degrees from the skeleton's rest pose.
struct RagdollJoint {
  RagdollJointKind kind = RagdollJointKind::Ball;
  glm::vec3 axis{1.0f, 0.0f, 0.0f};   // unit, in the bone's space: a hinge turns about it, a ball twists about it
  float lowerLimit = -45.0f;          // the turn about the axis; a fixed joint ignores both limits
  float upperLimit = 45.0f;
  float swingLimit = 45.0f;           // balls: how far the axis may lean from its rest direction
  float damping = 0.0f;               // per second, at least zero, as HingeJoint's bearing damping

  bool operator==(const RagdollJoint&) const = default;
};

struct RagdollBody {
  std::string bone;
  RagdollShape shape;
  float mass = 1.0f;
  RagdollJoint joint;   // unused for a body with none above

  bool operator==(const RagdollBody&) const = default;
};

struct RagdollDefinition {
  std::vector<RagdollBody> bodies;

  bool operator==(const RagdollDefinition&) const = default;
};

// Why the definition cannot be used, or nothing when it can.
[[nodiscard]] std::optional<std::string> ragdollProblem(const RagdollDefinition& definition);

// Where a definition's bodies sit on a skeleton, one link per body in the definition's order.
struct RagdollBinding {
  struct Link {
    int32_t bone = -1;         // -1 when the skeleton lacks it
    int32_t parentBody = -1;   // index of the body on the nearest ancestor bone that has one, or -1

    bool operator==(const Link&) const = default;
  };

  std::vector<Link> links;
};

[[nodiscard]] RagdollBinding bindRagdoll(const RagdollDefinition& definition, const Skeleton& skeleton);

#endif //RAGDOLL_H
