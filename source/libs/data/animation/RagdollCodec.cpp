#include "RagdollCodec.h"
#include "JsonBody.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

using json = nlohmann::json;
using jsonBody::hasVersion;
using jsonBody::member;
using jsonBody::readFloat;
using jsonBody::readFloats;
using jsonBody::readString;
using jsonBody::refuse;

namespace {
  constexpr int formatVersion = 1;

  // In the enumerators' order.
  constexpr std::array<const char*, 3> shapeKinds{"capsule", "box", "sphere"};
  constexpr std::array<const char*, 3> jointKinds{"ball", "hinge", "fixed"};

  template <typename Kind, std::size_t Count>
  bool readKind(const json* value, const std::array<const char*, Count>& names, Kind& out)
  {
    std::string name;
    if (!readString(value, name))
    {
      return false;
    }

    const auto found = std::ranges::find_if(names, [&name](const char* candidate) { return name == candidate; });
    if (found == names.end())
    {
      return false;
    }

    out = static_cast<Kind>(found - names.begin());
    return true;
  }

  bool readVector(const json* value, glm::vec3& out)
  {
    std::array<float, 3> components{};
    if (!readFloats(value, components))
    {
      return false;
    }

    out = { components[0], components[1], components[2] };
    return true;
  }

  // Written as x, y, z, w.
  bool readRotation(const json* value, glm::quat& out)
  {
    std::array<float, 4> components{};
    if (!readFloats(value, components))
    {
      return false;
    }

    out = glm::quat(components[3], components[0], components[1], components[2]);
    return true;
  }

  json vectorToJSON(const glm::vec3& vector)
  {
    return {vector.x, vector.y, vector.z};
  }

  json shapeToJSON(const RagdollShape& shape)
  {
    return {
      {"kind", shapeKinds[static_cast<std::size_t>(shape.kind)]},
      {"center", vectorToJSON(shape.center)},
      {"rotation", {shape.rotation.x, shape.rotation.y, shape.rotation.z, shape.rotation.w}},
      {"halfExtents", vectorToJSON(shape.halfExtents)},
      {"radius", shape.radius},
      {"height", shape.height}
    };
  }

  json jointToJSON(const RagdollJoint& joint)
  {
    return {
      {"kind", jointKinds[static_cast<std::size_t>(joint.kind)]},
      {"axis", vectorToJSON(joint.axis)},
      {"lowerLimit", joint.lowerLimit},
      {"upperLimit", joint.upperLimit},
      {"swingLimit", joint.swingLimit},
      {"damping", joint.damping}
    };
  }

  bool readShape(const json* body, RagdollShape& shape)
  {
    return body && readKind(member(*body, "kind"), shapeKinds, shape.kind) &&
           readVector(member(*body, "center"), shape.center) &&
           readRotation(member(*body, "rotation"), shape.rotation) &&
           readVector(member(*body, "halfExtents"), shape.halfExtents) &&
           readFloat(member(*body, "radius"), shape.radius) && readFloat(member(*body, "height"), shape.height);
  }

  bool readJoint(const json* body, RagdollJoint& joint)
  {
    return body && readKind(member(*body, "kind"), jointKinds, joint.kind) &&
           readVector(member(*body, "axis"), joint.axis) &&
           readFloat(member(*body, "lowerLimit"), joint.lowerLimit) &&
           readFloat(member(*body, "upperLimit"), joint.upperLimit) &&
           readFloat(member(*body, "swingLimit"), joint.swingLimit) &&
           readFloat(member(*body, "damping"), joint.damping);
  }

  bool readBody(const json& entry, RagdollBody& body)
  {
    return readString(member(entry, "bone"), body.bone) && readFloat(member(entry, "mass"), body.mass) &&
           readShape(member(entry, "shape"), body.shape) && readJoint(member(entry, "joint"), body.joint);
  }
}

json ragdollToJSON(const RagdollDefinition& definition)
{
  json bodies = json::array();
  for (const auto& [bone, shape, mass, joint] : definition.bodies)
  {
    bodies.push_back({
      {"bone", bone},
      {"mass", mass},
      {"shape", shapeToJSON(shape)},
      {"joint", jointToJSON(joint)}
    });
  }

  return {{"version", formatVersion}, {"bodies", std::move(bodies)}};
}

std::optional<RagdollDefinition> ragdollFromJSON(const json& body, std::string* problem)
{
  const json* entries = member(body, "bodies");
  if (!hasVersion(body, formatVersion) || !entries || !entries->is_array())
  {
    return refuse(problem, "not a version " + std::to_string(formatVersion) + " ragdoll");
  }

  RagdollDefinition definition;
  for (const auto& entry : *entries)
  {
    if (!readBody(entry, definition.bodies.emplace_back()))
    {
      return refuse(problem,
                    "body " + std::to_string(definition.bodies.size() - 1) + " has a missing or unusable value");
    }
  }

  if (auto found = ragdollProblem(definition))
  {
    return refuse(problem, std::move(*found));
  }

  return definition;
}
