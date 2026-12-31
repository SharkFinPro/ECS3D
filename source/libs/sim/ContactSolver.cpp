#include "ContactSolver.h"
#include "CenterOfMass.h"
#include <assets/PhysicsMaterial.h>
#include "ComponentAccess.h"
#include "PhysicsSystem.h"
#include "UnsweptMotion.h"
#include "collisions/TerrainContact.h"
#include <objects/Object.h>
#include <objects/components/Component.h>
#include <objects/components/RigidBody.h>
#include <objects/components/Transform.h>
#include <objects/components/collisions/CapsuleCollider.h>
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/CylinderCollider.h>
#include <objects/components/collisions/SphereCollider.h>
#include <glm/gtc/constants.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <tuple>
#include <utility>

namespace {
  // Each pass hands load one contact further through a stack, and the impulses carried over from the last tick
  // do the rest. Thirty or so is what a stack ten bodies high needs to stand without leaning.
  constexpr int velocityPasses = 32;
  constexpr int separationPasses = 4;

  // A resting pair is left this far into each other, so its contact is an overlap the narrow phase measures
  // rather than a touch it has to be pressed together to find.
  constexpr float penetrationSlop = 0.0005f;

  // The share of the overlap past the slop taken out in one tick. Short of all of it, so the contacts of a pile
  // do not overshoot one another.
  constexpr float separationShare = 0.8f;

  // Units per second. Two bodies closing slower than this - one settling, or pressed on by gravity each tick - do
  // not bounce, or a resting pile would keep hopping.
  constexpr float minBounceSpeed = 2.0f;

  // Radians in one tick: the most the impulse stopping a fast body at static geometry is let turn it. Friction and
  // a face settling flat can add to it.
  constexpr float maxUnsweptTurn = 0.12f;

  // Two moving bodies with at least this much restitution are about level with each other on their supports, so
  // they trade their speed however much their colliders bounce, or rounding in a level hit's normal would decide.
  constexpr float nearlyLevelRestitution = 0.75f;

  // Cosine of 45 degrees. A contact presses a resting body into its support, as a body stacked on it does, only
  // this close to the support's normal.
  constexpr float stackedNormalCosine = 0.7071f;

  // A contact whose normal leans this little from level is a side contact, which holds no body up.
  constexpr float sideContactNormalY = 0.0175f;

  // Rolling resistance as a share of the friction coefficient: a ball on a rough floor stops within a few of its
  // own widths rather than rolling on until the angular damping wears it down.
  constexpr float rollingResistanceShare = 0.1f;

  // Carried-over impulses belong to a point only while it stays about where it was.
  constexpr float cachedPointReach = 0.2f;
  constexpr float cachedNormalCosine = 0.95f;

  constexpr float minMove = 1e-7f;

  // A side answers an impulse when it moves by this share of what its mass alone would give, and locks can leave it
  // less. With no side answering, dividing by the little left would fling one to close what its lock all but forbids.
  constexpr float minLockedResponse = 0.01f;

  // The share of a joint matrix's trace added to its diagonal when a side is locked and it may be singular.
  constexpr double lockedJointDamping = 1e-3;

  // Joint velocity passes run again after the settle pass, which moves a body's velocity without its joints.
  constexpr int postSettleJointPasses = 4;

  // A joint holds a body up when the impulse it gives the body upward is at least this share of the body's weight over
  // the tick. A body in free fall feels none, and one hanging from or standing on its joints feels all of it.
  constexpr float jointCarryShare = 0.25f;

  struct SolverBody {
    RigidBody* body = nullptr;
    Transform* transform = nullptr;
    glm::vec3 center{ 0 };
    float inverseMass = 0.0f;
    glm::mat3 inverseInertia{ 0.0f };
    // axisLock bits. The inertia already leaves the locked rotations out.
    std::uint8_t lockedMovement = 0;
    std::uint8_t lockedRotation = 0;
    // Units and radians per tick.
    glm::vec3 velocity{ 0 };
    glm::vec3 spin{ 0 };
    // The move out of overlap, kept apart from the velocity so it adds no speed.
    glm::vec3 push{ 0 };
    glm::vec3 turn{ 0 };
    // Its weight as the impulse gravity gives it over one tick.
    float weight = 0.0f;
    // What gravity added to its velocity this tick, before the solve.
    glm::vec3 gravity{ 0 };
    bool resting = false;
    bool bouncedOffStatic = false;
    // The fastest velocity of the static or kinematic surfaces it bounces off this tick.
    glm::vec3 surface{ 0 };
    // Touches or is jointed to another moving body.
    bool linked = false;
    glm::vec3 supportNormal{ 0.0f, 1.0f, 0.0f };
    // Held steady on a support this tick, and the spin of what holds it.
    bool supported = false;
    glm::vec3 supportSpin{ 0 };
    // The points of every contact that carried load this tick, whichever way it faced.
    size_t loadedPoints = 0;
  };

  struct SolverPoint {
    glm::vec3 position{ 0 };
    glm::vec3 arm{ 0 };
    glm::vec3 otherArm{ 0 };
    float normalMass = 0.0f;
    std::array<float, 2> tangentMass{};
    float normalImpulse = 0.0f;
    std::array<float, 2> tangentImpulse{};
    float pushImpulse = 0.0f;
    float bounceImpulse = 0.0f;
    // Leaves at its bounce speed this tick, so its impulse holds nothing up and is not carried over.
    bool bounced = false;
    // Negative for a point still short of the other shape by that much.
    float depth = 0.0f;
    // The least speed the point may separate at: negative for a point short of its resting overlap, which may
    // close the distance it has left this tick and no more.
    float separatingSpeed = 0.0f;
    // The spin a unit impulse along the normal, or along each tangent, gives each side before its share:
    // inverseInertia * cross(arm, direction). The velocity passes scale these rather than turning every impulse
    // through the inertia again, which rounds differently from doing so (see physics.md, "Precomputed turns").
    glm::vec3 normalTurn{ 0 };
    glm::vec3 otherNormalTurn{ 0 };
    std::array<glm::vec3, 2> tangentTurn{};
    std::array<glm::vec3, 2> otherTangentTurn{};
  };

  // The island's body slot standing for all static geometry: no inverse mass, so no impulse moves it.
  constexpr size_t staticSlot = 0;

  struct Constraint {
    size_t body = 0;
    size_t other = 0;
    const ContactPair* pair = nullptr;
    glm::vec3 normal{ 0 };
    std::array<glm::vec3, 2> tangents{};
    // What a turning kinematic side adds to the velocity of the other side along its arc, past what its spin gives
    // in a straight line. One for the whole contact, taken at the other side's center, so its points agree.
    glm::vec3 arc{ 0 };
    bool curved = false;
    // How much of each impulse the two sides take themselves. Less than all of it for a resting body under a
    // heavier one, whose support takes the rest.
    float share = 1.0f;
    float otherShare = 1.0f;
    float friction = 0.0f;
    // How much of the speed its bodies close at they part with again.
    float restitution = 0.0f;
    // The colliders' bounciness when the velocity rows bounce the pair by it, otherwise zero.
    float bounciness = 0.0f;
    float closingSpeed = 0.0f;
    std::array<SolverPoint, 4> points{};
    size_t pointCount = 0;
    // Angular impulse per unit of load that resists rolling, zero when neither side rolls.
    float rollingGrip = 0.0f;
    // The only axis a capsule lying along its contact rolls about, or zero when it rolls about any.
    glm::vec3 rollAxis{ 0 };
    glm::vec3 rollingImpulse{ 0 };
  };

  // The hinge as the solver holds it: a point row (the anchors move together) and two angular rows (the bodies turn
  // together about every direction but the axis). The velocity rows keep their accumulated impulses, and the drift
  // is corrected by pushes kept apart from them, as a contact's overlap is.
  struct JointConstraint {
    size_t body = 0;
    size_t other = 0;
    const JointPair* pair = nullptr;
    glm::vec3 arm{ 0 };
    glm::vec3 otherArm{ 0 };
    // The inverse of the point's effective mass, zero when it has none.
    glm::mat3 pointMass{ 0.0f };
    glm::vec3 axis{ 1, 0, 0 };
    std::array<glm::vec3, 2> perpendicular{};
    // The inverse effective mass of the spin on the two perpendicular directions, as a symmetric 2x2: (00, 01, 11).
    glm::vec3 angularMass{ 0 };
    float axialMass = 0.0f;
    // The angle limit rows, one-sided about the axis. The impulses are accumulated like the velocity rows', the
    // pushes like the drift pushes.
    bool limited = false;
    float angle = 0.0f;
    float lower = 0.0f;
    float upper = 0.0f;
    float lowerImpulse = 0.0f;
    float upperImpulse = 0.0f;
    float lowerPush = 0.0f;
    float upperPush = 0.0f;
    // How far the anchors are apart, and the turn that takes the axis to the other side's.
    glm::vec3 gap{ 0 };
    glm::vec3 misalignment{ 0 };
    glm::vec3 linearImpulse{ 0 };
    glm::vec2 angularImpulse{ 0 };
    glm::vec3 pushLinear{ 0 };
    glm::vec3 pushAngular{ 0 };
  };

  [[nodiscard]] glm::mat3 skew(const glm::vec3& r)
  {
    return glm::mat3(0.0f, r.z, -r.y, -r.z, 0.0f, r.x, r.y, -r.x, 0.0f);
  }

  [[nodiscard]] bool isFinite(const glm::vec3& v)
  {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
  }

  // Static geometry and kinematic bodies: no impulse moves them.
  [[nodiscard]] bool isFixed(const SolverBody& body)
  {
    return body.inverseMass == 0.0f;
  }

  // Where a kinematic body turning about the normal takes the point this tick, less where its spin would in a straight
  // line: without it a rider would creep outward on a turntable. A turn across the normal, as a roller's, carries
  // nothing around.
  [[nodiscard]] glm::vec3 arcOf(const SolverBody& body, const glm::vec3& position, const glm::vec3& normal)
  {
    const auto about = normal * glm::dot(body.spin, normal);
    const float angle = glm::length(about);
    if (!isFixed(body) || !(angle > 0.0f))
    {
      return glm::vec3(0);
    }

    const auto arm = position - body.center;

    return glm::angleAxis(angle, about / angle) * arm - arm - glm::cross(about, arm);
  }

  [[nodiscard]] glm::vec3 velocityAt(const SolverBody& body, const glm::vec3& arm)
  {
    return body.velocity + glm::cross(body.spin, arm);
  }

  [[nodiscard]] glm::vec3 pushAt(const SolverBody& body, const glm::vec3& arm)
  {
    return body.push + glm::cross(body.turn, arm);
  }

  // Locked axes hold no velocity to begin with, so clearing them after a change leaves the free ones as they are.
  void holdLocked(glm::vec3& motion, const SolverBody& body)
  {
    motion = withoutAxes(motion, body.lockedMovement);
  }

  void applyImpulse(SolverBody& body, const glm::vec3& impulse, const glm::vec3& arm)
  {
    body.velocity += impulse * body.inverseMass;
    holdLocked(body.velocity, body);
    body.spin += body.inverseInertia * glm::cross(arm, impulse);
  }

  void applyPush(SolverBody& body, const glm::vec3& impulse, const glm::vec3& arm)
  {
    body.push += impulse * body.inverseMass;
    holdLocked(body.push, body);
    body.turn += body.inverseInertia * glm::cross(arm, impulse);
  }

  // How fast a unit impulse along direction moves the center along it.
  [[nodiscard]] float linearResponse(const SolverBody& body, const glm::vec3& direction)
  {
    if (body.lockedMovement == 0)
    {
      return body.inverseMass;
    }

    const auto allowed = withoutAxes(direction, body.lockedMovement);

    return body.inverseMass * glm::dot(allowed, allowed);
  }

  // How fast a unit impulse along direction at arm moves that point along it.
  [[nodiscard]] float responseAlong(const SolverBody& body, const glm::vec3& arm, const glm::vec3& direction)
  {
    return linearResponse(body, direction) +
           glm::dot(glm::cross(body.inverseInertia * glm::cross(arm, direction), arm), direction);
  }

  // Static geometry never answers, and an unlocked body always does.
  [[nodiscard]] bool answers(const SolverBody& body, const float response)
  {
    return body.inverseMass > 0.0f && response >= minLockedResponse * body.inverseMass;
  }

  [[nodiscard]] float inverseOrZero(const float value)
  {
    return value > 1e-12f ? 1.0f / value : 0.0f;
  }

  // The mass the body alone puts against an impulse along direction at arm, zero when it does not answer.
  [[nodiscard]] float massAlone(const SolverBody& body, const glm::vec3& arm, const glm::vec3& direction)
  {
    const float response = responseAlong(body, arm, direction);

    return answers(body, response) ? inverseOrZero(response) : 0.0f;
  }

  [[nodiscard]] bool hasLocks(const SolverBody& body)
  {
    return body.lockedMovement != 0 || body.lockedRotation != 0;
  }

  [[nodiscard]] glm::mat3 linearMassOf(const SolverBody& body)
  {
    const auto mass = withoutAxes(glm::vec3(body.inverseMass), body.lockedMovement);

    return { mass.x, 0.0f, 0.0f, 0.0f, mass.y, 0.0f, 0.0f, 0.0f, mass.z };
  }

  // The inverse of the point's effective mass, zero when it has none.
  [[nodiscard]] glm::mat3 pointMassOf(const SolverBody& body, const SolverBody& other, const glm::vec3& arm,
                                      const glm::vec3& otherArm)
  {
    const auto armSkew = skew(arm);
    const auto otherArmSkew = skew(otherArm);
    const glm::mat3 response = linearMassOf(body) + linearMassOf(other) -
                               armSkew * body.inverseInertia * armSkew -
                               otherArmSkew * other.inverseInertia * otherArmSkew;
    // The matrix is symmetric positive definite, so a double inverse stays accurate however far the anchor is from
    // the center; only a non-positive or non-finite result is refused. Locks can leave it singular, and the damping
    // then keeps the directions neither side can move in from taking any part.
    glm::dmat3 wideResponse(response);
    if (hasLocks(body) || hasLocks(other))
    {
      // No smaller than the bodies' own inverse masses: with their movement locked, all that is left of the trace can
      // be the rounding in a short arm.
      const double trace = std::max(wideResponse[0][0] + wideResponse[1][1] + wideResponse[2][2],
                                    static_cast<double>(body.inverseMass) + other.inverseMass);
      wideResponse += glm::dmat3(trace * lockedJointDamping);
    }

    const double determinant = glm::determinant(wideResponse);
    if (!std::isfinite(determinant) || !(determinant > 0.0))
    {
      return glm::mat3(0.0f);
    }

    const glm::mat3 inverse(glm::inverse(wideResponse));

    return isFinite(inverse[0]) && isFinite(inverse[1]) && isFinite(inverse[2]) ? inverse : glm::mat3(0.0f);
  }

  // The inverse effective mass of the spin on two directions, as a symmetric 2x2: (00, 01, 11).
  [[nodiscard]] glm::vec3 angularMassOf(const glm::mat3& inverseInertia, const std::array<glm::vec3, 2>& directions,
                                        const bool locked)
  {
    double m00 = glm::dot(directions[0], inverseInertia * directions[0]);
    const double m01 = glm::dot(directions[0], inverseInertia * directions[1]);
    double m11 = glm::dot(directions[1], inverseInertia * directions[1]);
    // Locks can leave one direction, or both, with nothing but rounding. Damping by the whole inertia keeps that from
    // passing for a tiny mass.
    const double damping =
      locked ? (inverseInertia[0][0] + inverseInertia[1][1] + inverseInertia[2][2]) * lockedJointDamping : 0.0;
    m00 += damping;
    m11 += damping;

    const double determinant = m00 * m11 - m01 * m01;
    if (!std::isfinite(determinant) || !(determinant > 0.0))
    {
      return glm::vec3(0);
    }

    const glm::vec3 inverse(glm::dvec3(m11, -m01, m00) / determinant);

    return isFinite(inverse) ? inverse : glm::vec3(0);
  }

  [[nodiscard]] float axialMassOf(const glm::mat3& inverseInertia, const glm::vec3& axis, const bool locked)
  {
    const float response = glm::dot(axis, inverseInertia * axis);
    const float mean = (inverseInertia[0][0] + inverseInertia[1][1] + inverseInertia[2][2]) / 3.0f;

    return locked && response < minLockedResponse * mean ? 0.0f : inverseOrZero(response);
  }

  // A resting body pressed into its support by a heavier one moves as if it weighed what presses on it: the
  // support takes the rest of the push. Each contact of a stack then joins two bodies of like mass, however
  // unlike the masses in it, and the stack settles as one of equal bodies does instead of the heavy body
  // sinking through the light one for as long as their impulses take to even out.
  [[nodiscard]] float shareTakenBy(const SolverBody& side, const SolverBody& pusher, const glm::vec3& pushDirection)
  {
    if (isFixed(side) || isFixed(pusher) || !side.resting ||
        glm::dot(pushDirection, side.supportNormal) >= -stackedNormalCosine)
    {
      return 1.0f;
    }

    return std::min(1.0f, pusher.inverseMass / side.inverseMass);
  }

  // How much of a hit on the side bounces: all of it for a body in flight or one struck level with its support,
  // as one ball striking another on a table, and less the more the hit presses the body into what holds it up,
  // down to none from 45 degrees on. What lands on a resting body lands on its support too, and like anything
  // landing on static geometry it does not bounce.
  [[nodiscard]] float bounceOf(const SolverBody& side, const glm::vec3& pushDirection)
  {
    if (!side.resting)
    {
      return 1.0f;
    }

    const float intoSupport = -glm::dot(pushDirection, side.supportNormal);

    return std::clamp(1.0f - intoSupport / stackedNormalCosine, 0.0f, 1.0f);
  }

  // Free bodies trade their closing speed.
  [[nodiscard]] float restitutionOf(const SolverBody& body, const SolverBody& other, const glm::vec3& normal)
  {
    if (isFixed(body) || isFixed(other))
    {
      return 0.0f;
    }

    return std::min(bounceOf(body, normal), bounceOf(other, -normal));
  }

  // Where the colliders' bounciness is more than what two free bodies would trade, the velocity rows bounce the
  // pair by it instead, unless the two are moving bodies hit about level.
  void setUpRestitution(Constraint& constraint, const SolverBody& body, const SolverBody& other)
  {
    const auto& pair = *constraint.pair;
    constraint.restitution = restitutionOf(body, other, constraint.normal);
    const float bounciness = std::max(pair.material ? pair.material->bounciness : pair.collider->getBounciness(),
                                      pair.otherMaterial ? pair.otherMaterial->bounciness : pair.other->getBounciness());
    if (!(bounciness > constraint.restitution))
    {
      return;
    }

    if (body.body && other.body && constraint.restitution >= nearlyLevelRestitution)
    {
      constraint.restitution = bounciness;
      return;
    }

    constraint.restitution = 0.0f;
    constraint.bounciness = bounciness;
  }

  // One side's coefficient: its material's, or else its body's. Negative for static geometry with no material.
  [[nodiscard]] float sideFriction(const SolverBody& side, const PhysicsMaterial* material)
  {
    if (material)
    {
      return material->friction;
    }

    return side.body ? std::max(side.body->getFriction(), 0.0f) : -1.0f;
  }

  // The geometric mean of the two sides' coefficients. A side with none takes no part, so the other's applies.
  [[nodiscard]] float frictionOf(const SolverBody& body, const SolverBody& other, const ContactPair& pair)
  {
    const float own = sideFriction(body, pair.material);
    const float others = sideFriction(other, pair.otherMaterial);
    if (own < 0.0f)
    {
      return std::max(others, 0.0f);
    }

    return others < 0.0f ? own : std::sqrt(own * others);
  }

  struct Rolling {
    float radius = 0.0f;
    glm::vec3 axis{ 0 };
  };

  // The world radius a sphere, capsule or cylinder rolls with, and a capsule's or cylinder's axis. No radius for
  // any other shape.
  [[nodiscard]] Rolling rollingOf(Collider& collider)
  {
    if (collider.getColliderType() == ColliderType::sphereCollider)
    {
      return { static_cast<SphereCollider&>(collider).getRadius(), glm::vec3(0) };
    }

    if (collider.getColliderType() == ColliderType::cylinderCollider)
    {
      auto& cylinder = static_cast<CylinderCollider&>(collider);
      return { cylinder.getRadius(), cylinder.getAxis() };
    }

    if (collider.getColliderType() != ColliderType::capsuleCollider)
    {
      return {};
    }

    auto& capsule = static_cast<CapsuleCollider&>(collider);
    const auto core = capsule.getSegment();
    const auto along = core.end - core.start;
    const float length = glm::length(along);

    return { capsule.getRadius(), length > 1e-6f ? along / length : glm::vec3(0) };
  }

  // A cylinder whose contact normal is within 45 degrees of its axis rests on a cap face like a box.
  constexpr float capStandingCosine = 0.7071f;

  // A cylinder's two contact points count as a line along its axis within about 11 degrees; other pairs of points
  // (crossed shapes, a rim point and a cap sample) leave it free to roll about any axis.
  constexpr float axisLineCosine = 0.98f;

  [[nodiscard]] bool isRolling(Collider& collider, const Rolling& rolling, const glm::vec3& normal)
  {
    return rolling.radius > 0.0f &&
           (collider.getColliderType() != ColliderType::cylinderCollider ||
            std::fabs(glm::dot(rolling.axis, normal)) <= capStandingCosine);
  }

  // Capsule contacts are always a line along the axis; a cylinder's two points are checked.
  [[nodiscard]] bool onAxisLine(const Constraint& constraint, const Collider& roller, const glm::vec3& axis)
  {
    if (roller.getColliderType() != ColliderType::cylinderCollider)
    {
      return true;
    }

    const auto line = constraint.points[1].position - constraint.points[0].position;
    const float length = glm::length(line);

    return length > 1e-6f && std::fabs(glm::dot(line, axis)) >= axisLineCosine * length;
  }

  void setUpRolling(Constraint& constraint, const ContactPair& pair)
  {
    auto* roller = pair.collider;
    auto rolling = rollingOf(*roller);
    if (!isRolling(*roller, rolling, constraint.normal))
    {
      // A standing cylinder falls through to the other collider's roll, if it has one.
      roller = pair.other;
      rolling = rollingOf(*roller);
      if (!isRolling(*roller, rolling, constraint.normal))
      {
        return;
      }
    }

    constraint.rollingGrip = rollingResistanceShare * constraint.friction * rolling.radius;

    // Lying along a line, a capsule's or cylinder's contacts already hold it against pitching, so only its own axis
    // is free.
    if (constraint.pointCount == 2 && onAxisLine(constraint, *roller, rolling.axis))
    {
      const auto inPlane = rolling.axis - glm::dot(rolling.axis, constraint.normal) * constraint.normal;
      const float length = glm::length(inPlane);
      constraint.rollAxis = length > 1e-6f ? inPlane / length : glm::vec3(0);
    }
  }

  class Island {
  public:
    Island(const std::span<const ContactPair> pairs, const std::span<const JointPair> joints,
           const ContactSolver::Cache& previous, const float dt)
      : m_dt(dt)
    {
      // The first slot is staticSlot.
      m_bodies.emplace_back();

      m_constraints.reserve(pairs.size());
      for (const auto& pair : pairs)
      {
        addConstraint(pair, previous);
      }

      m_joints.reserve(joints.size());
      for (const auto& joint : joints)
      {
        addJoint(joint);
      }
    }

    void solve()
    {
      bounce();

      for (auto& constraint : m_constraints)
      {
        warmStart(constraint);
      }

      for (auto& joint : m_joints)
      {
        warmStartJoint(joint);
        dampBearing(joint);
      }

      // Alternating the direction carries a change both up and down a stack within two passes. The joints follow the
      // contacts going forward and lead them coming back, so a change still travels both ways through a body held by
      // contacts on one side and joints on the other.
      for (int pass = 0; pass < velocityPasses; ++pass)
      {
        if (pass % 2 == 0)
        {
          std::ranges::for_each(m_constraints, [this](Constraint& constraint) { relax(constraint); });
          std::ranges::for_each(m_joints, [this](JointConstraint& joint) { relaxJoint(joint); });
        }
        else
        {
          std::ranges::for_each(m_joints.rbegin(), m_joints.rend(),
                                [this](JointConstraint& joint) { relaxJoint(joint); });
          std::ranges::for_each(m_constraints.rbegin(), m_constraints.rend(),
                                [this](Constraint& constraint) { relax(constraint); });
        }
      }

      settleOnSupports(false);

      for (int pass = 0; pass < postSettleJointPasses; ++pass)
      {
        for (auto& joint : m_joints)
        {
          relaxJoint(joint);
        }
      }

      for (int pass = 0; pass < separationPasses; ++pass)
      {
        for (auto& constraint : m_constraints)
        {
          separate(constraint);
        }

        for (auto& joint : m_joints)
        {
          separateJoint(joint);
        }
      }

      settleOnSupports(true);
    }

    void finish(std::vector<ContactSolver::CachedContact>& resolved, std::vector<JointImpulse>& resolvedJoints)
    {
      for (const auto& constraint : m_constraints)
      {
        noteSupport(constraint);
        resolved.push_back(cached(constraint));
      }

      for (const auto& joint : m_joints)
      {
        resolvedJoints.push_back({ joint.pair->joint, joint.linearImpulse,
                                   angularTorque(joint, joint.angularImpulse) +
                                     joint.axis * (joint.lowerImpulse + joint.upperImpulse) });
      }

      noteJointSupport();

      for (size_t i = 1; i < m_bodies.size(); ++i)
      {
        if (!isFixed(m_bodies[i]))
        {
          limitBounceEnergy(m_bodies[i]);
          write(m_bodies[i]);
        }
      }
    }

  private:
    float m_dt;
    std::vector<SolverBody> m_bodies;
    std::unordered_map<const RigidBody*, size_t> m_bodyIndex;
    std::vector<Constraint> m_constraints;
    std::vector<JointConstraint> m_joints;

    [[nodiscard]] size_t indexOf(RigidBody* body)
    {
      if (!body)
      {
        return 0;
      }

      const auto [entry, inserted] = m_bodyIndex.try_emplace(body, m_bodies.size());
      if (!inserted)
      {
        return entry->second;
      }

      const auto transform = componentAccess::own<Transform>(*body->getOwner(), ComponentType::transform);
      const float mass = body->getMass();
      if (!transform || !(mass > 0.0f))
      {
        entry->second = 0;
        return 0;
      }

      SolverBody solverBody;
      solverBody.body = body;
      solverBody.transform = transform;
      if (body->isKinematic())
      {
        setUpKinematic(solverBody);
      }
      else
      {
        setUpDynamic(solverBody, mass);
      }

      m_bodies.push_back(solverBody);

      return entry->second;
    }

    void setUpDynamic(SolverBody& side, const float mass) const
    {
      side.center = centerOfMass::worldOf(*side.body, *side.transform);
      side.inverseMass = 1.0f / mass;
      side.lockedMovement = side.body->getLockedMovement();
      side.lockedRotation = side.body->getLockedRotation();
      side.weight = side.body->getDoGravity()
                    ? mass * std::fabs(side.body->getGravity()) * PhysicsSystem::unitsPerMeter * m_dt * m_dt
                    : 0.0f;
      if (const auto inverseInertia = PhysicsSystem::worldInverseInertia(*side.body, *side.transform))
      {
        side.inverseInertia = *inverseInertia * side.inverseMass;
      }
      if (side.body->getDoGravity())
      {
        side.gravity = PhysicsSystem::gravityStep(*side.body, m_dt);
      }
      side.velocity = side.body->getVelocity();
      side.spin = glm::radians(side.body->getAngularVelocity()) * m_dt;
      side.resting = !side.body->isFalling();
      const auto supportNormal = side.body->getSupportNormal();
      if (glm::dot(supportNormal, supportNormal) > 0.0f)
      {
        side.supportNormal = supportNormal;
      }
    }

    // Static geometry that has a velocity: no inverse mass or inertia, and never resting on anything.
    static void setUpKinematic(SolverBody& side)
    {
      side.center = side.transform->getPosition();
      const auto& step = side.body->getKinematicStep();
      if (!step)
      {
        return;
      }

      side.velocity = step->motion;
      side.spin = step->turn;
    }

    void addConstraint(const ContactPair& pair, const ContactSolver::Cache& previous)
    {
      // A contact with no direction has nothing to resolve, and its normal would carry NaN into every body of the
      // island.
      const float mtvLength = glm::length(pair.contact.minimumTranslationVector);
      if (!(mtvLength > 0.0f) || !std::isfinite(mtvLength))
      {
        return;
      }

      Constraint constraint;
      constraint.pair = &pair;
      constraint.body = indexOf(pair.body);
      constraint.other = indexOf(pair.otherBody);
      if (constraint.body == constraint.other)
      {
        return;
      }

      const auto& body = m_bodies[constraint.body];
      const auto& other = m_bodies[constraint.other];
      const auto normal = pair.contact.normal();

      constraint.normal = normal;
      constraint.tangents[0] = glm::normalize(std::fabs(normal.x) > 0.57735f ? glm::vec3(normal.y, -normal.x, 0.0f)
                                                                              : glm::vec3(0.0f, normal.z, -normal.y));
      constraint.tangents[1] = glm::cross(normal, constraint.tangents[0]);
      constraint.friction = frictionOf(body, other, pair);
      constraint.share = shareTakenBy(body, other, normal);
      constraint.otherShare = shareTakenBy(other, body, -normal);

      setUpRestitution(constraint, body, other);
      setUpPoints(constraint);

      noteLinks(constraint);
      constraint.closingSpeed = closingSpeedOf(constraint);
      setUpRolling(constraint, pair);
      loadCached(constraint, previous);
      m_constraints.push_back(constraint);
    }

    void setUpPoints(Constraint& constraint) const
    {
      const auto& pair = *constraint.pair;
      const auto& body = m_bodies[constraint.body];
      const auto& other = m_bodies[constraint.other];
      const auto contactPoints = pair.contact.contactPoints();
      const float leverShare = leverShareOf(constraint);
      constraint.pointCount = std::min(contactPoints.size(), constraint.points.size());
      const float deepest = deepestOf(pair.contact, constraint.pointCount);
      constraint.arc = arcOf(body, other.center, constraint.normal) - arcOf(other, body.center, constraint.normal);
      constraint.curved = constraint.arc != glm::vec3(0);
      // Only a moving body's levers are drawn in: a kinematic body moves at its true ones.
      const float share = isFixed(body) ? 1.0f : leverShare;
      const float otherShare = isFixed(other) ? 1.0f : leverShare;

      for (size_t i = 0; i < constraint.pointCount; ++i)
      {
        auto& point = constraint.points[i];
        point.position = contactPoints[i];
        // The gaps between points draw in with their levers, or the shorter levers would have to turn the body
        // further to close them.
        point.depth = leverShare < 1.0f ? std::lerp(deepest, pair.contact.depthAt(i), leverShare)
                                        : pair.contact.depthAt(i);
        point.arm = (point.position - body.center) * share;
        point.otherArm = (point.position - other.center) * otherShare;
        setUpRows(constraint, point);
        setUpBounce(constraint, point);
      }
    }

    void setUpRows(const Constraint& constraint, SolverPoint& point) const
    {
      const auto& body = m_bodies[constraint.body];
      const auto& other = m_bodies[constraint.other];
      const auto& normal = constraint.normal;
      point.normalMass = inverseOrZero(response(constraint, point, normal));
      point.normalTurn = body.inverseInertia * glm::cross(point.arm, normal);
      point.otherNormalTurn = other.inverseInertia * glm::cross(point.otherArm, normal);
      for (size_t t = 0; t < 2; ++t)
      {
        point.tangentMass[t] = inverseOrZero(response(constraint, point, constraint.tangents[t]));
        point.tangentTurn[t] = body.inverseInertia * glm::cross(point.arm, constraint.tangents[t]);
        point.otherTangentTurn[t] = other.inverseInertia * glm::cross(point.otherArm, constraint.tangents[t]);
      }

      point.separatingSpeed = std::min(point.depth - penetrationSlop, 0.0f);
    }

    // A point that touches, or reaches the other shape this tick, leaves at its share of the speed it struck at.
    // That speed leaves out the gravity this tick added, or a perfect bounce would climb by a tick of it each time.
    void setUpBounce(const Constraint& constraint, SolverPoint& point) const
    {
      if (!(constraint.bounciness > 0.0f))
      {
        return;
      }

      const float closing = -glm::dot(relativeVelocity(constraint, point), constraint.normal);
      const auto fall = m_bodies[constraint.body].gravity - m_bodies[constraint.other].gravity;
      const float struck = closing + glm::dot(fall, constraint.normal);
      if (closing > -point.depth && struck >= minBounceSpeed * m_dt)
      {
        point.bounced = true;
        point.separatingSpeed = constraint.bounciness * struck;
      }
    }

    void noteLinks(const Constraint& constraint)
    {
      auto& body = m_bodies[constraint.body];
      auto& other = m_bodies[constraint.other];
      if (!isFixed(body) && !isFixed(other))
      {
        body.linked = true;
        other.linked = true;
        return;
      }

      const bool first = !isFixed(body);
      auto& moving = first ? body : other;
      const auto& fixed = first ? other : body;
      for (size_t i = 0; i < constraint.pointCount; ++i)
      {
        const auto& point = constraint.points[i];
        moving.bouncedOffStatic = moving.bouncedOffStatic || point.bounced;
        const auto surface = velocityAt(fixed, point.position - fixed.center);
        if (point.bounced && glm::dot(surface, surface) > glm::dot(moving.surface, moving.surface))
        {
          moving.surface = surface;
        }
      }
    }

    // A locked axis has no inverse inertia and neither spin nor change on it, so any value stands in for its inertia.
    [[nodiscard]] static glm::mat3 inertiaOf(glm::mat3 inverseInertia)
    {
      for (int axis = 0; axis < 3; ++axis)
      {
        if (!(inverseInertia[axis][axis] > 0.0f))
        {
          inverseInertia[axis][axis] = 1.0f;
        }
      }

      return glm::inverse(inverseInertia);
    }

    // Friction and the points bounced together can hand a tumbling body more energy than it struck with. A body that
    // bounced off static geometry and is linked to nothing that moves is held to what it came with, by taking only
    // the share of the solve's change that keeps its kinetic energy there, as seen from the surface it bounced off.
    void limitBounceEnergy(SolverBody& side) const
    {
      if (!side.bouncedOffStatic || side.linked)
      {
        return;
      }

      // What it struck with: its velocity before the solve, without the gravity this tick added.
      const auto velocity = side.body->getVelocity() - side.gravity;
      const auto spin = glm::radians(side.body->getAngularVelocity()) * m_dt;
      const auto relative = velocity - side.surface;
      const auto change = side.velocity - velocity;
      const auto spinChange = side.spin - spin;
      const float mass = 1.0f / side.inverseMass;
      const auto inertia = inertiaOf(side.inverseInertia);

      // A share s of the change adds s * linear + s * s * square to the kinetic energy.
      const float linear = mass * glm::dot(relative, change) + glm::dot(spin, inertia * spinChange);
      const float square = 0.5f * (mass * glm::dot(change, change) + glm::dot(spinChange, inertia * spinChange));
      if (linear < 0.0f && linear + square > 0.0f)
      {
        const float share = -linear / square;
        if (std::isfinite(share))
        {
          side.velocity = velocity + share * change;
          side.spin = spin + share * spinChange;
        }
      }
    }

    // With the true arms, not the ones drawn in by leverShareOf.
    [[nodiscard]] float closingSpeedOf(const Constraint& constraint) const
    {
      const auto& body = m_bodies[constraint.body];
      const auto& other = m_bodies[constraint.other];
      float closing = 0.0f;
      for (size_t i = 0; i < constraint.pointCount; ++i)
      {
        const auto& position = constraint.points[i].position;
        const auto relative = velocityAt(body, position - body.center) - velocityAt(other, position - other.center);
        closing = std::max(closing, -glm::dot(relative, constraint.normal));
      }

      return closing;
    }

    [[nodiscard]] static float deepestOf(const collisions::Contact& contact, const size_t pointCount)
    {
      float deepest = std::numeric_limits<float>::lowest();
      for (size_t i = 0; i < pointCount; ++i)
      {
        deepest = std::max(deepest, contact.depthAt(i));
      }

      return deepest;
    }

    // How much of its levers a contact with static geometry keeps. Rotation is not swept: a fast hit that turns the
    // body far in one tick lets its center carry on through the other shape, so the levers are drawn in toward the
    // center until the impulse stopping or bouncing it turns it by maxUnsweptTurn. Terrain is left as it is.
    [[nodiscard]] float leverShareOf(const Constraint& constraint) const
    {
      const bool first = !isFixed(m_bodies[constraint.body]);
      const auto& pair = *constraint.pair;
      const auto* fixed = first ? pair.other : pair.collider;
      if (first == !isFixed(m_bodies[constraint.other]) || fixed->getColliderType() == ColliderType::terrainCollider)
      {
        return 1.0f;
      }

      const auto normal = first ? constraint.normal : -constraint.normal;
      const auto& moving = m_bodies[first ? constraint.body : constraint.other];
      const auto velocity = moving.velocity - m_bodies[first ? constraint.other : constraint.body].velocity;
      const float share = shareTurningNoMoreThan(maxUnsweptTurn, moving, velocity, pair.contact, normal,
                                                 constraint.bounciness);
      // A move within the body's half thickness cannot take its center through, and drops and toppling stay as
      // they are. The body is only asked for its thickness when the hit would be held back.
      if (share < 1.0f && !(-glm::dot(velocity, normal) > halfThicknessOf(*moving.body)))
      {
        return 1.0f;
      }

      return share;
    }

    // The share of the arm to the middle of the points the body reaches at which the impulse stopping it there turns
    // it by limit radians a tick: 1 when the whole arm turns it no further. A face landing flat turns nothing. A
    // stop takes the speed past the gap, a bounce all of it and the bounce speed, from wherever the body is.
    [[nodiscard]] static float shareTurningNoMoreThan(const float limit, const SolverBody& body,
                                                      const glm::vec3& velocity, const collisions::Contact& contact,
                                                      const glm::vec3& normal, const float bounciness)
    {
      const float closing = -glm::dot(velocity, normal);
      const auto points = contact.contactPoints();
      glm::vec3 sum(0);
      float gap = closing;
      int count = 0;
      for (size_t i = 0; i < points.size(); ++i)
      {
        const float pointGap = std::max(-contact.depthAt(i), 0.0f);
        if (pointGap < closing)
        {
          sum += points[i];
          gap = std::min(gap, pointGap);
          ++count;
        }
      }

      // A body locked along the normal is not stopped by turning it less.
      const float linear = linearResponse(body, normal);
      if (count == 0 || !(linear > 0.0f))
      {
        return 1.0f;
      }

      // A share s of the arm turns the body by s * spin / (mass + s * s * twist).
      const auto torque = glm::cross(sum / static_cast<float>(count) - body.center, normal);
      const auto spinPerImpulse = body.inverseInertia * torque;
      const float change = bounciness > 0.0f ? (1.0f + bounciness) * closing : closing - gap;
      const float spin = glm::length(spinPerImpulse) * change;
      const float twist = glm::dot(torque, spinPerImpulse);
      if (!(spin > limit * (linear + twist)))
      {
        return 1.0f;
      }

      const float root = std::sqrt(std::max(spin * spin - 4.0f * twist * linear * limit * limit, 0.0f));

      return 2.0f * linear * limit / (spin + root);
    }

    void addJoint(const JointPair& pair)
    {
      // A blown-up transform would carry NaN through the rows into every body of the island.
      if (!isFinite(pair.anchor) || !isFinite(pair.otherAnchor) || !isFinite(pair.axis) || !isFinite(pair.otherAxis) ||
          !isFinite(pair.anchor - pair.otherAnchor))
      {
        return;
      }

      JointConstraint joint;
      joint.pair = &pair;
      joint.body = indexOf(pair.body);
      joint.other = indexOf(pair.otherBody);
      if (joint.body == joint.other)
      {
        return;
      }

      const auto& body = m_bodies[joint.body];
      const auto& other = m_bodies[joint.other];

      joint.arm = pair.anchor - body.center;
      joint.otherArm = pair.otherAnchor - other.center;

      joint.pointMass = pointMassOf(body, other, joint.arm, joint.otherArm);

      joint.axis = pair.axis;
      joint.perpendicular[0] = glm::normalize(std::fabs(joint.axis.x) > 0.57735f
                                                ? glm::vec3(joint.axis.y, -joint.axis.x, 0.0f)
                                                : glm::vec3(0.0f, joint.axis.z, -joint.axis.y));
      joint.perpendicular[1] = glm::cross(joint.axis, joint.perpendicular[0]);

      const glm::mat3 inverseInertia = body.inverseInertia + other.inverseInertia;
      const auto& b1 = joint.perpendicular[0];
      const auto& b2 = joint.perpendicular[1];
      const bool turnLocked = body.lockedRotation != 0 || other.lockedRotation != 0;
      joint.angularMass = angularMassOf(inverseInertia, joint.perpendicular, turnLocked);
      joint.axialMass = axialMassOf(inverseInertia, joint.axis, turnLocked);
      joint.gap = pair.anchor - pair.otherAnchor;
      joint.misalignment = glm::cross(pair.axis, pair.otherAxis);

      joint.linearImpulse = pair.linearImpulse;
      const auto turning = pair.angularImpulse - joint.axis * glm::dot(joint.axis, pair.angularImpulse);
      joint.angularImpulse = { glm::dot(turning, b1), glm::dot(turning, b2) };

      setUpLimits(joint, pair);
      m_bodies[joint.body].linked = true;
      m_bodies[joint.other].linked = true;

      m_joints.push_back(joint);
    }

    // The angle is the turn that takes the other side's reference to this side's, both flattened across the axis.
    // A reference along the axis, or not finite, has no angle, and the hinge then turns freely.
    static void setUpLimits(JointConstraint& joint, const JointPair& pair)
    {
      if (!pair.limitsEnabled || !std::isfinite(pair.lowerLimit) || !std::isfinite(pair.upperLimit))
      {
        return;
      }

      const auto flatten = [&joint](const glm::vec3& direction)
      {
        return direction - joint.axis * glm::dot(joint.axis, direction);
      };
      const auto reference = flatten(pair.reference);
      const auto otherReference = flatten(pair.otherReference);
      constexpr float minLengthSquared = 1e-6f;
      if (!isFinite(reference) || !isFinite(otherReference) || glm::dot(reference, reference) < minLengthSquared ||
          glm::dot(otherReference, otherReference) < minLengthSquared)
      {
        return;
      }

      const float raw = std::atan2(glm::dot(glm::cross(otherReference, reference), joint.axis),
                                   glm::dot(otherReference, reference));
      if (!std::isfinite(raw))
      {
        return;
      }

      // Unwrapped about the middle of the range, so no range of up to a full turn has a jump inside it.
      constexpr float turn = glm::two_pi<float>();
      const float middle = 0.5f * (pair.lowerLimit + pair.upperLimit);
      const float offset = raw - middle;
      joint.angle = middle + (offset - turn * std::floor((offset + glm::pi<float>()) / turn));

      joint.limited = true;
      joint.lower = pair.lowerLimit;
      joint.upper = pair.upperLimit;

      // A limit's impulse only carries over to the row that pushes the same way.
      const float carried = glm::dot(joint.axis, pair.angularImpulse);
      joint.lowerImpulse = std::max(carried, 0.0f);
      joint.upperImpulse = std::min(carried, 0.0f);
    }

    // Moves the first side by the impulse at its anchor and the second back by it; static geometry takes none.
    void applyJoint(const JointConstraint& joint, const glm::vec3& impulse)
    {
      if (joint.body != staticSlot)
      {
        applyImpulse(m_bodies[joint.body], impulse, joint.arm);
      }

      if (joint.other != staticSlot)
      {
        applyImpulse(m_bodies[joint.other], -impulse, joint.otherArm);
      }
    }

    void applyJointTurn(const JointConstraint& joint, const glm::vec3& torque)
    {
      if (joint.body != staticSlot)
      {
        m_bodies[joint.body].spin += m_bodies[joint.body].inverseInertia * torque;
      }

      if (joint.other != staticSlot)
      {
        m_bodies[joint.other].spin -= m_bodies[joint.other].inverseInertia * torque;
      }
    }

    [[nodiscard]] static glm::vec3 angularTorque(const JointConstraint& joint, const glm::vec2& impulse)
    {
      return impulse.x * joint.perpendicular[0] + impulse.y * joint.perpendicular[1];
    }

    // The two angular rows: the impulse that takes the error in the relative spin (or turn) along each direction
    // perpendicular to the axis to zero.
    [[nodiscard]] static glm::vec2 solveAngular(const JointConstraint& joint, const glm::vec2& error)
    {
      return -glm::vec2(joint.angularMass.x * error.x + joint.angularMass.y * error.y,
                        joint.angularMass.y * error.x + joint.angularMass.z * error.y);
    }

    void warmStartJoint(const JointConstraint& joint)
    {
      applyJoint(joint, joint.linearImpulse);
      applyJointTurn(joint, angularTorque(joint, joint.angularImpulse) +
                              joint.axis * (joint.lowerImpulse + joint.upperImpulse));
    }

    // The bearing takes a share of the relative spin about the axis each tick, before the rows run, so it brakes a
    // wheel without fighting them.
    void dampBearing(const JointConstraint& joint)
    {
      const float share = std::min(1.0f, joint.pair->bearingDamping * m_dt);
      if (!(share > 0.0f))
      {
        return;
      }

      const float relative = glm::dot(m_bodies[joint.body].spin - m_bodies[joint.other].spin, joint.axis);
      applyJointTurn(joint, joint.axis * (-share * relative * joint.axialMass));
    }

    void relaxJoint(JointConstraint& joint)
    {
      const auto closing = velocityAt(m_bodies[joint.body], joint.arm) -
                           velocityAt(m_bodies[joint.other], joint.otherArm);
      const auto point = -(joint.pointMass * closing);
      joint.linearImpulse += point;
      applyJoint(joint, point);

      const auto spin = m_bodies[joint.body].spin - m_bodies[joint.other].spin;
      const auto turn = solveAngular(joint, { glm::dot(spin, joint.perpendicular[0]),
                                              glm::dot(spin, joint.perpendicular[1]) });
      joint.angularImpulse += turn;
      applyJointTurn(joint, angularTorque(joint, turn));

      if (joint.limited)
      {
        limitSpin(joint);
      }
    }

    // Each side may only approach its limit as far as is left this tick, and not at all once at or past it. Drift
    // beyond the limit is left to the separation passes, so the rows add no speed.
    void limitSpin(JointConstraint& joint)
    {
      const float spin = glm::dot(m_bodies[joint.body].spin - m_bodies[joint.other].spin, joint.axis);

      const float lowest = std::min(joint.lower - joint.angle, 0.0f);
      const float raised = std::max(joint.lowerImpulse - (spin - lowest) * joint.axialMass, 0.0f);
      applyJointTurn(joint, joint.axis * (raised - joint.lowerImpulse));
      joint.lowerImpulse = raised;

      const float highest = std::max(joint.upper - joint.angle, 0.0f);
      const float spinNow = glm::dot(m_bodies[joint.body].spin - m_bodies[joint.other].spin, joint.axis);
      const float lowered = std::min(joint.upperImpulse - (spinNow - highest) * joint.axialMass, 0.0f);
      applyJointTurn(joint, joint.axis * (lowered - joint.upperImpulse));
      joint.upperImpulse = lowered;
    }

    // Moves the bodies' turn, not their spin.
    void applyJointShift(const JointConstraint& joint, const glm::vec3& torque)
    {
      if (joint.body != staticSlot)
      {
        m_bodies[joint.body].turn += m_bodies[joint.body].inverseInertia * torque;
      }

      if (joint.other != staticSlot)
      {
        m_bodies[joint.other].turn -= m_bodies[joint.other].inverseInertia * torque;
      }
    }

    void separateLimits(JointConstraint& joint)
    {
      const auto turned = glm::dot(m_bodies[joint.body].turn - m_bodies[joint.other].turn, joint.axis);

      const float below = joint.lower - joint.angle;
      if (below > 0.0f)
      {
        const float pushed = std::max(joint.lowerPush - (turned - separationShare * below) * joint.axialMass, 0.0f);
        applyJointShift(joint, joint.axis * (pushed - joint.lowerPush));
        joint.pushAngular += joint.axis * (pushed - joint.lowerPush);
        joint.lowerPush = pushed;
      }

      const float above = joint.upper - joint.angle;
      if (above < 0.0f)
      {
        const auto turnedNow = glm::dot(m_bodies[joint.body].turn - m_bodies[joint.other].turn, joint.axis);
        const float pushed = std::min(joint.upperPush - (turnedNow - separationShare * above) * joint.axialMass,
                                      0.0f);
        applyJointShift(joint, joint.axis * (pushed - joint.upperPush));
        joint.pushAngular += joint.axis * (pushed - joint.upperPush);
        joint.upperPush = pushed;
      }
    }

    void separateJoint(JointConstraint& joint)
    {
      const auto turned = m_bodies[joint.body].turn - m_bodies[joint.other].turn;
      const auto turn = solveAngular(
        joint, { glm::dot(turned, joint.perpendicular[0]) -
                   separationShare * glm::dot(joint.misalignment, joint.perpendicular[0]),
                 glm::dot(turned, joint.perpendicular[1]) -
                   separationShare * glm::dot(joint.misalignment, joint.perpendicular[1]) });
      const auto torque = angularTorque(joint, turn);
      joint.pushAngular += torque;
      applyJointShift(joint, torque);

      if (joint.limited)
      {
        separateLimits(joint);
      }

      const auto apart = pushAt(m_bodies[joint.body], joint.arm) - pushAt(m_bodies[joint.other], joint.otherArm) +
                         separationShare * joint.gap;
      const auto point = -(joint.pointMass * apart);
      joint.pushLinear += point;
      if (joint.body != staticSlot)
      {
        applyPush(m_bodies[joint.body], point, joint.arm);
      }

      if (joint.other != staticSlot)
      {
        applyPush(m_bodies[joint.other], -point, joint.otherArm);
      }
    }

    // The joints on a body hold it up as a contact does when together they push it up with a real share of its
    // weight: the body is then not falling, and steady, since a hinge is a point and an axis held rather than a
    // balance on an edge. Direction alone is not load, or a cart in free fall would count as resting. Only the
    // velocity impulse counts: the push that corrects drift is a move, and carries no weight.
    void noteJointSupport()
    {
      std::vector<glm::vec3> load(m_bodies.size(), glm::vec3(0));
      for (const auto& joint : m_joints)
      {
        load[joint.body] += joint.linearImpulse;
        load[joint.other] -= joint.linearImpulse;
      }

      for (const auto& joint : m_joints)
      {
        for (const auto& [side, support, sign] : { std::tuple{ joint.body, joint.other, 1.0f },
                                                    std::tuple{ joint.other, joint.body, -1.0f } })
        {
          const auto& total = load[side];
          const auto contribution = sign * joint.linearImpulse.y;
          const float length = glm::length(total);
          if (side == staticSlot || contribution <= 0.0f || !(length > 0.0f) || !std::isfinite(length) ||
              !(m_bodies[side].weight > 0.0f) || !(total.y > jointCarryShare * m_bodies[side].weight))
          {
            continue;
          }

          noteSupport(m_bodies[side], m_bodies[support], total / length, true);
        }
      }
    }

    // The cached contact of this pair's own sub-index when it still faces the same way. A terrain orders its
    // contacts by depth, so near-equal walls can swap ordinals between ticks: then the pair's other sub-indices
    // are tried and the best facing one is taken.
    [[nodiscard]] static const ContactSolver::CachedContact* matchingCached(
      const Constraint& constraint, const ContactSolver::Cache& previous)
    {
      const auto* pair = constraint.pair;
      const auto facing = [&](const uint32_t subIndex) -> std::pair<const ContactSolver::CachedContact*, float>
      {
        const auto found = previous.find(ContactSolver::keyOf(pair->collider, pair->other, subIndex));
        if (found == previous.end())
        {
          return { nullptr, -1.0f };
        }

        const float side = found->second.first == pair->collider ? 1.0f : -1.0f;

        return { &found->second, glm::dot(found->second.normal * side, constraint.normal) };
      };

      const auto exact = facing(pair->manifold);
      if (exact.first && exact.second >= cachedNormalCosine)
      {
        return exact.first;
      }

      const ContactSolver::CachedContact* best = nullptr;
      float bestCosine = cachedNormalCosine;
      for (uint32_t subIndex = 0; subIndex < collisions::maxTerrainManifolds; ++subIndex)
      {
        if (subIndex == pair->manifold)
        {
          continue;
        }

        if (const auto [candidate, cosine] = facing(subIndex); candidate && cosine >= bestCosine)
        {
          best = candidate;
          bestCosine = cosine;
        }
      }

      return best;
    }

    static void loadCached(Constraint& constraint, const ContactSolver::Cache& previous)
    {
      const auto* match = matchingCached(constraint, previous);
      if (!match)
      {
        return;
      }

      // The cached impulses are on the cached pair's first collider, which may be this pair's second.
      const auto& cached = *match;
      const float side = cached.first == constraint.pair->collider ? 1.0f : -1.0f;

      // A constraint that does not resist rolling carries no cached roll: nothing would ever clamp it.
      if (constraint.rollingGrip > 0.0f)
      {
        constraint.rollingImpulse = cached.rollingImpulse * side;
      }

      std::array<bool, 4> taken{};
      for (size_t i = 0; i < constraint.pointCount; ++i)
      {
        auto& point = constraint.points[i];
        // A lock set since could leave the point unable to take back what it would be given.
        if (point.normalMass == 0.0f)
        {
          continue;
        }

        size_t nearest = cached.pointCount;
        float nearestDistance = cachedPointReach * cachedPointReach;
        for (size_t c = 0; c < cached.pointCount; ++c)
        {
          const auto offset = cached.points[c].position - point.position;
          const float distance = glm::dot(offset, offset);
          const bool onlyPoint = constraint.pointCount == 1 && cached.pointCount == 1;
          if (!taken[c] && (distance < nearestDistance || onlyPoint))
          {
            nearest = c;
            nearestDistance = distance;
          }
        }

        if (nearest == cached.pointCount)
        {
          continue;
        }

        taken[nearest] = true;
        // A bounce starts from nothing: what held the point last tick would add to it.
        if (point.bounced)
        {
          continue;
        }

        point.normalImpulse = cached.points[nearest].normalImpulse;
        for (size_t t = 0; t < 2; ++t)
        {
          point.tangentImpulse[t] = glm::dot(cached.points[nearest].frictionImpulse * side, constraint.tangents[t]);
        }
      }
    }

    // Bodies that bounce trade their closing speed before anything else is solved, one pair at a time and over
    // again while any pair is still closing fast enough: a ball striking a row of touching ones hands its speed
    // from each to the next and sends the last one off, where solving the row's contacts together would share
    // the blow out among all of them.
    void bounce()
    {
      // A row hands a hit on by one pair a sweep when its contacts happen to be in the wrong order.
      constexpr int maxSweeps = 16;

      bool bounced = true;
      for (int sweep = 0; sweep < maxSweeps && bounced; ++sweep)
      {
        bounced = false;
        for (auto& constraint : m_constraints)
        {
          if (constraint.restitution <= 0.0f)
          {
            continue;
          }

          for (size_t i = 0; i < constraint.pointCount; ++i)
          {
            auto& point = constraint.points[i];
            const float closing = -glm::dot(relativeVelocity(constraint, point), constraint.normal);

            // Only a point that is touching, or reaches the other shape this tick, has anything to bounce off.
            if (closing < minBounceSpeed * m_dt || closing <= -point.depth)
            {
              continue;
            }

            const float impulse = (1.0f + constraint.restitution) * closing * point.normalMass;
            apply(constraint, point, impulse * constraint.normal);
            point.bounceImpulse += impulse;
            bounced = true;
          }
        }
      }
    }

    void warmStart(Constraint& constraint)
    {
      auto& body = m_bodies[constraint.body];
      auto& other = m_bodies[constraint.other];

      for (size_t i = 0; i < constraint.pointCount; ++i)
      {
        const auto& point = constraint.points[i];
        const auto impulse = point.normalImpulse * constraint.normal +
                             point.tangentImpulse[0] * constraint.tangents[0] +
                             point.tangentImpulse[1] * constraint.tangents[1];
        apply(constraint, point, impulse);
      }

      body.spin += body.inverseInertia * constraint.rollingImpulse * constraint.share;
      if (constraint.other != staticSlot)
      {
        other.spin -= other.inverseInertia * constraint.rollingImpulse * constraint.otherShare;
      }
    }

    // How fast a unit impulse along direction closes or opens the point, each side taking its share.
    [[nodiscard]] float response(const Constraint& constraint, const SolverPoint& point,
                                 const glm::vec3& direction) const
    {
      const auto& body = m_bodies[constraint.body];
      const auto& other = m_bodies[constraint.other];
      const float own = responseAlong(body, point.arm, direction);
      const float others = responseAlong(other, point.otherArm, direction);

      // Both are moved once either answers, so the little a locked one gives still counts.
      return answers(body, own) || answers(other, others)
               ? constraint.share * own + constraint.otherShare * others
               : 0.0f;
    }

    // Slot zero never moves: its velocity and push stay zero, so it is left out of the relative motion. Only a second
    // side is skipped, which leaves the arithmetic for the moving sides as it was.
    [[nodiscard]] glm::vec3 relativeVelocity(const Constraint& constraint, const SolverPoint& point) const
    {
      const auto velocity = velocityAt(m_bodies[constraint.body], point.arm);

      const auto relative = constraint.other == staticSlot
                              ? velocity
                              : velocity - velocityAt(m_bodies[constraint.other], point.otherArm);

      return constraint.curved ? relative + constraint.arc : relative;
    }

    [[nodiscard]] glm::vec3 relativePush(const Constraint& constraint, const SolverPoint& point) const
    {
      const auto push = pushAt(m_bodies[constraint.body], point.arm);

      return constraint.other == staticSlot ? push : push - pushAt(m_bodies[constraint.other], point.otherArm);
    }

    // Pushes the first side by the impulse and the second back by it, each by its share; static geometry takes none.
    void apply(const Constraint& constraint, const SolverPoint& point, const glm::vec3& impulse)
    {
      applyImpulse(m_bodies[constraint.body], impulse * constraint.share, point.arm);
      if (constraint.other != staticSlot)
      {
        applyImpulse(m_bodies[constraint.other], -impulse * constraint.otherShare, point.otherArm);
      }
    }

    // As apply, with the spin each side takes given rather than found from the impulse: turn and otherTurn are the
    // point's precomputed turns weighted by the impulse along each direction.
    void applyTurning(const Constraint& constraint, const glm::vec3& impulse, const glm::vec3& turn,
                      const glm::vec3& otherTurn)
    {
      auto& body = m_bodies[constraint.body];
      body.velocity += impulse * constraint.share * body.inverseMass;
      holdLocked(body.velocity, body);
      body.spin += turn * constraint.share;

      if (constraint.other != staticSlot)
      {
        auto& other = m_bodies[constraint.other];
        other.velocity += -impulse * constraint.otherShare * other.inverseMass;
        holdLocked(other.velocity, other);
        other.spin -= otherTurn * constraint.otherShare;
      }
    }

    void relax(Constraint& constraint)
    {
      resistRolling(constraint);

      // Friction first: the normal impulses then have the last word, so no pass ends with a point sinking.
      holdSliding(constraint);

      for (size_t i = 0; i < constraint.pointCount; ++i)
      {
        auto& point = constraint.points[i];
        const float separating = glm::dot(relativeVelocity(constraint, point), constraint.normal);

        // A contact only pushes, so it is the total that stays positive: a later pass may take back what an
        // earlier one gave.
        const float wanted = std::max(point.normalImpulse + point.normalMass * (point.separatingSpeed - separating), 0.0f);
        const float change = wanted - point.normalImpulse;
        point.normalImpulse = wanted;
        applyTurning(constraint, change * constraint.normal, change * point.normalTurn, change * point.otherNormalTurn);
      }
    }

    void holdSliding(Constraint& constraint)
    {
      for (size_t i = 0; i < constraint.pointCount; ++i)
      {
        auto& point = constraint.points[i];
        const auto relative = relativeVelocity(constraint, point);

        auto wanted = point.tangentImpulse;
        for (size_t t = 0; t < 2; ++t)
        {
          wanted[t] -= point.tangentMass[t] * glm::dot(relative, constraint.tangents[t]);
        }

        // Coulomb: the friction at a point holds up to the coefficient times the impulse pressing it together.
        const float grip = constraint.friction * point.normalImpulse;
        const float length = std::sqrt(wanted[0] * wanted[0] + wanted[1] * wanted[1]);
        if (length > grip)
        {
          const float scale = length > 0.0f ? grip / length : 0.0f;
          wanted[0] *= scale;
          wanted[1] *= scale;
        }

        const float first = wanted[0] - point.tangentImpulse[0];
        const float second = wanted[1] - point.tangentImpulse[1];
        point.tangentImpulse = wanted;
        applyTurning(constraint, first * constraint.tangents[0] + second * constraint.tangents[1],
                     first * point.tangentTurn[0] + second * point.tangentTurn[1],
                     first * point.otherTangentTurn[0] + second * point.otherTangentTurn[1]);
      }
    }

    void resistRolling(Constraint& constraint)
    {
      if (constraint.rollingGrip <= 0.0f)
      {
        return;
      }

      auto& body = m_bodies[constraint.body];
      auto& other = m_bodies[constraint.other];

      float load = 0.0f;
      for (size_t i = 0; i < constraint.pointCount; ++i)
      {
        load += constraint.points[i].normalImpulse;
      }

      const auto relative = body.spin - other.spin;
      auto rolling = relative - glm::dot(relative, constraint.normal) * constraint.normal;
      if (glm::dot(constraint.rollAxis, constraint.rollAxis) > 0.0f)
      {
        rolling = glm::dot(rolling, constraint.rollAxis) * constraint.rollAxis;
      }

      const float rate = glm::length(rolling);
      auto wanted = constraint.rollingImpulse;
      if (rate > 1e-9f)
      {
        const auto axis = rolling / rate;
        const float turning = glm::dot(axis, (body.inverseInertia * constraint.share +
                                              other.inverseInertia * constraint.otherShare) * axis);
        wanted -= inverseOrZero(turning) * rolling;
      }

      const float limit = constraint.rollingGrip * load;
      const float length = glm::length(wanted);
      if (length > limit)
      {
        wanted *= length > 0.0f ? limit / length : 0.0f;
      }

      const auto impulse = wanted - constraint.rollingImpulse;
      constraint.rollingImpulse = wanted;
      body.spin += body.inverseInertia * impulse * constraint.share;
      if (constraint.other != staticSlot)
      {
        other.spin -= other.inverseInertia * impulse * constraint.otherShare;
      }
    }

    void separate(Constraint& constraint)
    {
      auto& body = m_bodies[constraint.body];
      auto& other = m_bodies[constraint.other];

      for (size_t i = 0; i < constraint.pointCount; ++i)
      {
        auto& point = constraint.points[i];
        const float target = separationShare * std::max(point.depth - penetrationSlop, 0.0f);
        const float moved = glm::dot(relativePush(constraint, point), constraint.normal);
        const float wanted = std::max(point.pushImpulse + point.normalMass * (target - moved), 0.0f);
        const auto impulse = (wanted - point.pushImpulse) * constraint.normal;
        point.pushImpulse = wanted;
        applyPush(body, impulse * constraint.share, point.arm);
        if (constraint.other != staticSlot)
        {
          applyPush(other, -impulse * constraint.otherShare, point.otherArm);
        }
      }
    }

    // The passes above share a load between the two bodies of each contact, so they can end with a body still
    // sinking a little into the one below. This last pass walks up from the ground and stops each body on the one
    // holding it up as it would on static geometry. The impulse joins the contact's total, so the next tick
    // starts with the body below carrying it too.
    void settleOnSupports(const bool pushes)
    {
      auto grounded = groundedAtStart();

      for (auto& constraint : m_constraints)
      {
        const bool bodyAbove = constraint.normal.y > stackedNormalCosine;
        if (!bodyAbove && constraint.normal.y > -stackedNormalCosine)
        {
          continue;
        }

        const size_t above = bodyAbove ? constraint.body : constraint.other;
        const size_t below = bodyAbove ? constraint.other : constraint.body;
        if (!grounded[below] || isFixed(m_bodies[above]))
        {
          continue;
        }

        if (settleOn(constraint, bodyAbove, pushes) > 0.0f)
        {
          grounded[above] = true;
        }
      }
    }

    // Which bodies already hold what is on them as the ground does.
    [[nodiscard]] std::vector<bool> groundedAtStart() const
    {
      std::vector<bool> grounded(m_bodies.size(), false);
      grounded[0] = true;
      // A body locked along y holds as one that is fixed.
      for (size_t i = 1; i < m_bodies.size(); ++i)
      {
        grounded[i] = isFixed(m_bodies[i]) || (m_bodies[i].lockedMovement & axisLock::y) != 0;
      }

      return grounded;
    }

    // Stops the upper body of the contact against the lower one, which is not moved. Returns the contact's load.
    float settleOn(Constraint& constraint, const bool bodyAbove, const bool pushes)
    {
      auto& body = m_bodies[constraint.body];
      auto& other = m_bodies[constraint.other];
      auto& upper = bodyAbove ? body : other;
      const float side = bodyAbove ? 1.0f : -1.0f;
      float load = 0.0f;

      // Several times over the points, since the impulse at each one disturbs the others.
      for (int pass = 0; pass < 8; ++pass)
      {
        // Its sliding is held the same way, or a stack on a slope would creep for as long as the passes above
        // take to share its friction out. Before the normal impulses, so they have the last word here too.
        for (size_t i = 0; !pushes && i < constraint.pointCount; ++i)
        {
          auto& point = constraint.points[i];
          const auto& arm = bodyAbove ? point.arm : point.otherArm;
          const auto relative = relativeVelocity(constraint, point);

          auto wanted = point.tangentImpulse;
          for (size_t t = 0; t < 2; ++t)
          {
            wanted[t] -= massAlone(upper, arm, constraint.tangents[t]) * glm::dot(relative, constraint.tangents[t]);
          }

          const float grip = constraint.friction * point.normalImpulse;
          const float length = std::sqrt(wanted[0] * wanted[0] + wanted[1] * wanted[1]);
          if (length > grip)
          {
            const float scale = length > 0.0f ? grip / length : 0.0f;
            wanted[0] *= scale;
            wanted[1] *= scale;
          }

          for (size_t t = 0; t < 2; ++t)
          {
            applyImpulse(upper, side * (wanted[t] - point.tangentImpulse[t]) * constraint.tangents[t], arm);
            point.tangentImpulse[t] = wanted[t];
          }
        }

        load = 0.0f;
        for (size_t i = 0; i < constraint.pointCount; ++i)
        {
          auto& point = constraint.points[i];
          const auto& arm = bodyAbove ? point.arm : point.otherArm;
          const float mass = massAlone(upper, arm, constraint.normal);

          if (pushes)
          {
            const float target = separationShare * std::max(point.depth - penetrationSlop, 0.0f);
            const float moved = glm::dot(relativePush(constraint, point),
                                         constraint.normal);
            const float wanted = std::max(point.pushImpulse + mass * (target - moved), 0.0f);
            applyPush(upper, side * (wanted - point.pushImpulse) * constraint.normal, arm);
            point.pushImpulse = wanted;
            load += point.normalImpulse + wanted;
            continue;
          }

          const float separating = glm::dot(relativeVelocity(constraint, point),
                                            constraint.normal);
          const float wanted = std::max(point.normalImpulse + mass * (point.separatingSpeed - separating), 0.0f);
          applyImpulse(upper, side * (wanted - point.normalImpulse) * constraint.normal, arm);
          point.normalImpulse = wanted;
          load += wanted;
        }
      }

      return load;
    }

    void noteSupport(const Constraint& constraint)
    {
      float load = 0.0f;
      size_t held = 0;
      for (size_t i = 0; i < constraint.pointCount; ++i)
      {
        const auto& point = constraint.points[i];
        if (!point.bounced)
        {
          load += point.normalImpulse + point.pushImpulse;
          ++held;
        }
      }

      if (load <= 0.0f)
      {
        return;
      }

      m_bodies[constraint.body].loadedPoints += held;
      m_bodies[constraint.other].loadedPoints += held;

      // A face, or the contact of a shape that rolls, holds a body still. Balanced on an edge or a corner it
      // is not at rest, however slowly it has started to fall.
      const bool steady = held >= 3 || constraint.rollingGrip > 0.0f;
      noteSupport(m_bodies[constraint.body], m_bodies[constraint.other], constraint.normal, steady);
      noteSupport(m_bodies[constraint.other], m_bodies[constraint.body], -constraint.normal, steady);
    }

    // A contact pushing the body up holds it: it is no longer falling, and the flattest such contact is the
    // support it rests on, so a body in a valley rests on the gentler side.
    static void noteSupport(SolverBody& side, const SolverBody& support, const glm::vec3& normal, const bool steady)
    {
      if (isFixed(side) || normal.y <= sideContactNormalY)
      {
        return;
      }

      side.body->setFalling(false);
      side.body->setNextFalling(false);
      if (normal.y > side.body->getNextSupportNormal().y)
      {
        side.body->setNextSupportNormal(normal);
        side.supported = steady;
        side.supportSpin = support.spin;
      }
    }

    [[nodiscard]] static ContactSolver::CachedContact cached(const Constraint& constraint)
    {
      const auto key = ContactSolver::keyOf(constraint.pair->collider, constraint.pair->other,
                                            constraint.pair->manifold);
      const float side = key.first == constraint.pair->collider ? 1.0f : -1.0f;

      ContactSolver::CachedContact result;
      result.first = key.first;
      result.second = key.second;
      result.subIndex = key.subIndex;
      result.normal = constraint.normal * side;
      result.rollingImpulse = constraint.rollingImpulse * side;
      result.pointCount = static_cast<std::uint8_t>(constraint.pointCount);
      result.closingSpeed = constraint.closingSpeed;
      for (size_t i = 0; i < constraint.pointCount; ++i)
      {
        const auto& point = constraint.points[i];
        const float held = point.bounced ? 0.0f : point.normalImpulse;
        const float bounce = point.bounceImpulse + (point.bounced ? point.normalImpulse : 0.0f);
        result.points[i] = { point.position, held,
                             (point.tangentImpulse[0] * constraint.tangents[0] +
                              point.tangentImpulse[1] * constraint.tangents[1]) * side,
                             bounce };
      }

      return result;
    }

    void write(const SolverBody& solved) const
    {
      auto& body = *solved.body;
      // Held on a face or a rolling contact, or at three points or more between its contacts, as a box with an edge
      // on the ground leaning on another is. On one edge alone it is not.
      body.setSteady(solved.supported || solved.loadedPoints >= 3 || (solved.lockedMovement & axisLock::y) != 0);
      if (solved.bouncedOffStatic)
      {
        body.setBouncedBack(true);
      }
      if (solved.velocity != body.getVelocity())
      {
        body.setVelocity(solved.velocity);
      }

      const auto& push = solved.push;
      if (glm::dot(push, push) > minMove * minMove)
      {
        solved.transform->moveWorld(push);
      }

      auto angularVelocity = turnWithSpin(solved, glm::degrees(solved.spin) / m_dt);

      // The passes leave a resting body a trace of spin that only ever approaches zero. Too slow to turn it, it is
      // dropped, so the body comes exactly to rest on its support.
      const auto supportAngularVelocity = glm::degrees(solved.supportSpin) / m_dt;
      if (solved.supported && glm::length(angularVelocity - supportAngularVelocity) < PhysicsSystem::restAngularSpeed)
      {
        angularVelocity = supportAngularVelocity;
      }

      if (angularVelocity != body.getAngularVelocity())
      {
        body.setAngularVelocity(angularVelocity);
      }
    }

    // Applies the separation turn and returns the spin turned with it. A spin left where it was in the world would end
    // up about other axes of the body, turning a thin body's cheap spin about its length into a costly tumble.
    [[nodiscard]] static glm::vec3 turnWithSpin(const SolverBody& solved, const glm::vec3& spin)
    {
      const float angle = glm::length(solved.turn);
      if (!(angle > minMove))
      {
        return spin;
      }

      const auto rotation = glm::angleAxis(angle, solved.turn / angle);
      centerOfMass::turnAbout(*solved.body, *solved.transform, [&solved, &rotation]
      {
        solved.transform->setWorldOrientation(rotation * solved.transform->getOrientation());
      });
      const auto turned = rotation * spin;

      return solved.lockedRotation == 0 ? turned : heldToLocks(solved, spin, turned);
    }

    // A lock drops part of the turned spin, and what is left can still hold more energy than before the turn.
    [[nodiscard]] static glm::vec3 heldToLocks(const SolverBody& solved, const glm::vec3& before, const glm::vec3& turned)
    {
      const auto allowed = withoutAxes(turned, solved.lockedRotation);
      const auto inverse = PhysicsSystem::worldInverseInertia(*solved.body, *solved.transform);
      if (!inverse)
      {
        return allowed;
      }

      const float had = glm::dot(before, inertiaOf(solved.inverseInertia) * before);
      const float has = glm::dot(allowed, inertiaOf(*inverse * solved.inverseMass) * allowed);

      return has > had ? allowed * std::sqrt(had / has) : allowed;
    }
  };
}

ContactSolver::PairKey ContactSolver::keyOf(const Collider* collider, const Collider* other, const uint32_t subIndex)
{
  return std::less<const Collider*>{}(other, collider) ? PairKey{ other, collider, subIndex }
                                                       : PairKey{ collider, other, subIndex };
}

void ContactSolver::solve(const std::span<const ContactPair> pairs, const Cache& previous,
                          std::vector<CachedContact>& resolved, const float dt)
{
  std::vector<JointImpulse> none;
  solve(pairs, {}, previous, resolved, none, dt);
}

void ContactSolver::solve(const std::span<const ContactPair> pairs, const std::span<const JointPair> joints,
                          const Cache& previous, std::vector<CachedContact>& resolved,
                          std::vector<JointImpulse>& resolvedJoints, const float dt)
{
  if (pairs.empty() && joints.empty())
  {
    return;
  }

  Island island(pairs, joints, previous, dt);
  island.solve();
  island.finish(resolved, resolvedJoints);
}
