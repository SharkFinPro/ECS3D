#ifndef RAGDOLLEDITS_H
#define RAGDOLLEDITS_H

#include <animation/Ragdoll.h>
#include <animation/RagdollCodec.h>
#include <animation/RagdollStarter.h>
#include <assets/AnimationAssets.h>
#include <assets/AssetRegistry.h>
#include <objects/components/RigidBody.h>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Smallest shape size an edit can set. Sizes are in bone space, so a scaled bone makes it larger in the world.
inline constexpr float minRagdollSize = 1e-4f;

// A body as the inspector lists it.
struct RagdollRow {
  std::size_t body = 0;
  int bone = -1;       // -1 when the skeleton lacks it
  std::string above;   // bone of the body above, empty when there is none
};

// In skeleton order, with the bodies on missing bones last.
[[nodiscard]] inline std::vector<RagdollRow> ragdollRows(const RagdollDefinition& definition, const Skeleton& skeleton)
{
  const auto binding = bindRagdoll(definition, skeleton);

  std::vector<RagdollRow> rows;
  rows.reserve(binding.links.size());
  for (std::size_t i = 0; i < binding.links.size(); ++i)
  {
    const auto& [bone, above] = binding.links[i];
    rows.push_back({ i, bone, above < 0 ? std::string() : definition.bodies[above].bone });
  }

  std::ranges::stable_sort(rows, {}, [](const RagdollRow& row) {
    return row.bone < 0 ? std::numeric_limits<int>::max() : row.bone;
  });

  return rows;
}

[[nodiscard]] inline std::vector<std::string> bonesWithoutBody(const RagdollDefinition& definition,
                                                               const Skeleton& skeleton)
{
  std::vector<std::string> bones;
  for (const auto& bone : skeleton.getBones())
  {
    if (!std::ranges::any_of(definition.bodies, [&](const RagdollBody& body) { return body.bone == bone.name; }))
    {
      bones.push_back(bone.name);
    }
  }

  return bones;
}

// The addAsset that gives a model's own skeleton its first ragdoll.
[[nodiscard]] inline nlohmann::json newRagdollAsset(const uuids::uuid& model, const Skeleton& skeleton)
{
  const AssetRecord record = makeRagdollRecord(model, starterRagdoll(skeleton));

  return { { "assetType", "ragdoll" }, { "uuid", uuids::to_string(record.uuid) }, { "name", record.path },
           { "body", record.body } };
}

// Shows a rotation as degrees. Many angle triples make one rotation, so the shown ones are kept until the rotation
// changes from outside, or the fields would jump under the cursor.
class RagdollRotationField {
public:
  [[nodiscard]] glm::vec3 degrees(const glm::quat& rotation)
  {
    if (!m_rotation || *m_rotation != rotation)
    {
      m_degrees = glm::degrees(glm::eulerAngles(rotation));
      m_rotation = rotation;
    }

    return m_degrees;
  }

  [[nodiscard]] glm::quat turnedTo(const glm::vec3& degrees)
  {
    m_degrees = degrees;
    m_rotation = glm::quat(glm::radians(degrees));

    return *m_rotation;
  }

private:
  std::optional<glm::quat> m_rotation;
  glm::vec3 m_degrees{0.0f};
};

// The decisions behind editing a ragdoll asset in place, without any drawing, with the commit contract of
// PhysicsMaterialEdits: a drag commits once, when no widget is active or another record is shown.
class RagdollEdits {
public:
  using CommitCallback = std::function<void(const uuids::uuid& assetUUID, const std::string& name,
                                            const std::string& body)>;

  void setCommitCallback(CommitCallback callback)
  {
    m_commit = std::move(callback);
  }

  // Moves to the record being shown, settling the pending change of another one first. A body that changed
  // underneath (an undo, another editor) replaces the working copy unless a change is pending.
  void select(const uuids::uuid& assetUUID, const std::string& name, const std::string& body)
  {
    if (assetUUID != m_uuid)
    {
      settle();
      m_uuid = assetUUID;
      m_syncedBody.reset();
      m_selectedBone.clear();
    }

    if (m_pending)
    {
      return;
    }

    m_name = name;

    if (m_syncedBody != body)
    {
      load(body);
    }
  }

  // Null when the body does not load.
  [[nodiscard]] const RagdollDefinition* definition() const
  {
    return m_working ? &*m_working : nullptr;
  }

  // The first body when the chosen one is gone.
  [[nodiscard]] const RagdollBody* selectedBody() const
  {
    if (!m_working)
    {
      return nullptr;
    }

    const auto found = std::ranges::find(m_working->bodies, m_selectedBone, &RagdollBody::bone);

    return found == m_working->bodies.end() ? &m_working->bodies.front() : &*found;
  }

  // The selected body as its fields show it: an axis being edited stays as entered, not as held.
  [[nodiscard]] std::optional<RagdollBody> shownBody() const
  {
    const RagdollBody* body = selectedBody();
    if (!body)
    {
      return std::nullopt;
    }

    RagdollBody shown = *body;
    shown.joint.axis = shownAxis(*body);

    return shown;
  }

  void selectBone(std::string bone)
  {
    m_selectedBone = std::move(bone);
  }

  // The starter's body where it has one for the bone, at the mean mass of the others. Selects it.
  bool addBody(const Skeleton& skeleton, const std::string& bone)
  {
    if (!m_working || skeleton.findBone(bone) < 0)
    {
      return false;
    }

    const auto starter = starterRagdoll(skeleton);
    const auto found = std::ranges::find(starter.bodies, bone, &RagdollBody::bone);
    RagdollBody body = found == starter.bodies.end() ? RagdollBody{ .bone = bone } : *found;

    float total = 0.0f;
    for (const auto& other : m_working->bodies)
    {
      total += other.mass;
    }
    body.mass = std::max(total / static_cast<float>(m_working->bodies.size()), RigidBody::minMass);

    RagdollDefinition next = *m_working;
    next.bodies.push_back(std::move(body));
    if (!replace(std::move(next)))
    {
      return false;
    }

    m_selectedBone = bone;

    return true;
  }

  // Refuses the last body.
  bool removeBody(const std::string& bone)
  {
    if (!m_working)
    {
      return false;
    }

    RagdollDefinition next = *m_working;
    std::erase_if(next.bodies, [&](const RagdollBody& body) { return body.bone == bone; });

    return replace(std::move(next));
  }

  bool reset(const Skeleton& skeleton)
  {
    return m_working && replace(starterRagdoll(skeleton));
  }

  // Takes value's fields for the body on its bone, as far as a ragdoll accepts them. Typing applies every keystroke,
  // so the limit not being edited and a zero axis come from the start of the gesture, which lasts until settle().
  bool editBody(const RagdollBody& value)
  {
    if (!m_working)
    {
      return false;
    }

    RagdollDefinition next = *m_working;
    const auto found = std::ranges::find(next.bodies, value.bone, &RagdollBody::bone);
    if (found == next.bodies.end())
    {
      return false;
    }

    if (m_gesture.bone != value.bone)
    {
      m_gesture = { .bone = value.bone };
    }

    const RagdollJoint& start = startOf(*found).joint;
    RagdollBody body = value;
    clampShape(body.shape);
    editAxis(body.joint, *found, start.axis);
    editLimits(body.joint, found->joint, start);
    body.joint.swingLimit = std::clamp(body.joint.swingLimit, 0.0f, 180.0f);
    body.joint.damping = std::max(body.joint.damping, 0.0f);
    body.mass = std::max(body.mass, RigidBody::minMass);
    *found = std::move(body);

    return replace(std::move(next));
  }

  [[nodiscard]] bool hasPendingChange() const
  {
    return m_pending;
  }

  // Once the inspector's display returned: commits a pending change when no widget is active.
  void endFrame(const bool anyItemActive)
  {
    if (!anyItemActive)
    {
      settle();
    }
  }

  // A change that ended where it began commits nothing.
  void settle()
  {
    m_gesture = {};

    if (!m_pending)
    {
      return;
    }

    m_pending = false;

    if (m_working == m_synced || !m_commit)
    {
      return;
    }

    nlohmann::json body = ragdollToJSON(*m_working);
    body["skeleton"] = m_skeleton;

    m_synced = m_working;
    m_syncedBody = body.dump();
    m_commit(m_uuid, m_name, *m_syncedBody);
  }

private:
  // What was entered for one body since its gesture began.
  struct Gesture {
    std::string bone;
    std::optional<float> lowerLimit;
    std::optional<float> upperLimit;
    std::optional<glm::vec3> axis;   // as entered, so not a unit vector
  };

  CommitCallback m_commit;
  Gesture m_gesture;

  uuids::uuid m_uuid{};
  std::string m_name;
  std::optional<std::string> m_syncedBody;
  std::optional<RagdollDefinition> m_synced;
  std::optional<RagdollDefinition> m_working;
  nlohmann::json m_skeleton;
  std::string m_selectedBone;
  bool m_pending = false;

  void load(const std::string& body)
  {
    m_syncedBody = body;
    m_gesture = {};

    const auto parsed = nlohmann::json::parse(body, nullptr, false);
    m_synced = parsed.is_discarded() ? std::nullopt : ragdollFromJSON(parsed);
    m_working = m_synced;
    m_skeleton = m_synced ? parsed.value("skeleton", nlohmann::json()) : nlohmann::json();
  }

  [[nodiscard]] glm::vec3 shownAxis(const RagdollBody& body) const
  {
    return m_gesture.bone == body.bone ? m_gesture.axis.value_or(body.joint.axis) : body.joint.axis;
  }

  // The body as it was before the gesture, or as it is when it is new since then.
  [[nodiscard]] const RagdollBody& startOf(const RagdollBody& current) const
  {
    if (m_synced)
    {
      const auto found = std::ranges::find(m_synced->bodies, current.bone, &RagdollBody::bone);
      if (found != m_synced->bodies.end())
      {
        return *found;
      }
    }

    return current;
  }

  // The held axis is the unit vector along the entered one, and the gesture's start while that has no direction.
  void editAxis(RagdollJoint& joint, const RagdollBody& current, const glm::vec3& start)
  {
    if (joint.axis == shownAxis(current))
    {
      joint.axis = current.joint.axis;
      return;
    }

    m_gesture.axis = joint.axis;

    // Entering the start again gives it back exactly, so that the gesture commits nothing.
    const float length = glm::length(joint.axis);
    if (joint.axis != start)
    {
      joint.axis = length > 0.0f && std::isfinite(length) ? joint.axis / length : start;
    }
  }

  // The limit being edited drags the other one along, only as far as it has to from where that one was.
  void editLimits(RagdollJoint& joint, const RagdollJoint& current, const RagdollJoint& start)
  {
    const bool lowerEdited = joint.lowerLimit != current.lowerLimit;
    const bool upperEdited = joint.upperLimit != current.upperLimit;
    if (!lowerEdited && !upperEdited)
    {
      return;
    }

    if (lowerEdited)
    {
      m_gesture.lowerLimit = std::clamp(joint.lowerLimit, -180.0f, 180.0f);
    }
    if (upperEdited)
    {
      m_gesture.upperLimit = std::clamp(joint.upperLimit, -180.0f, 180.0f);
    }

    joint.lowerLimit = m_gesture.lowerLimit.value_or(start.lowerLimit);
    joint.upperLimit = m_gesture.upperLimit.value_or(start.upperLimit);
    if (joint.lowerLimit <= joint.upperLimit)
    {
      return;
    }

    if (upperEdited)
    {
      joint.lowerLimit = joint.upperLimit;
    }
    else
    {
      joint.upperLimit = joint.lowerLimit;
    }
  }

  // Holds a definition for the commit, unless it cannot be used or changes nothing.
  bool replace(RagdollDefinition next)
  {
    if (next == *m_working || ragdollProblem(next))
    {
      return false;
    }

    m_working = std::move(next);
    m_pending = true;

    return true;
  }

  static void clampShape(RagdollShape& shape)
  {
    const auto size = [](const float value) { return value > minRagdollSize ? value : minRagdollSize; };

    shape.halfExtents = { size(shape.halfExtents.x), size(shape.halfExtents.y), size(shape.halfExtents.z) };
    shape.radius = size(shape.radius);
    shape.height = size(shape.height);
  }
};

#endif //RAGDOLLEDITS_H
