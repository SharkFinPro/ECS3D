#ifndef NARROWPHASE_H
#define NARROWPHASE_H

#include "Simplex.h"
#include <glm/vec3.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

class Collider;

// Namespaced, unlike getSupport beside it: Contact, findContact and intersects are generic enough names
// that leaving them global in a header CollisionSystem.h drags into the apps would be asking for a
// collision later. Nothing here is reachable by argument-dependent lookup, so callers qualify.
namespace collisions {
  // What the narrow phase found where two colliders overlap, from the first collider's point of view.
  struct Contact {
    // Moves the first collider clear of the second: its direction is the contact normal and its length
    // the penetration depth. Never the zero vector - a degenerate result is reported as no contact at
    // all rather than as a contact with nothing to resolve.
    glm::vec3 minimumTranslationVector;

    // A point on the overlap, in world space.
    glm::vec3 point;

    // Up to four points spanning the overlap on a box, convex hull or cylinder pair, or two on a capsule lying along
    // its support or another capsule, so a resting body can be supported across its footprint. pointCount is zero
    // when only point applies.
    std::array<glm::vec3, 4> points{};
    std::uint8_t pointCount = 0;

    // How deep each of points is, along the normal. A box or hull face reports the corners of its overlap that are
    // still a little short of the other face too, with a negative depth: how far they have left to go.
    std::array<float, 4> depths{};

    // The manifold, or just point when there is none. Refers into this Contact.
    [[nodiscard]] std::span<const glm::vec3> contactPoints() const;

    [[nodiscard]] float depth() const;

    // How much of depth() the first collider's sweep this tick accounts for, when the contact was asked for with
    // one. The rest is the overlap there is now.
    float advance = 0.0f;

    // How far the shapes are into each other now: depth() without the sweep's share, so negative while they are
    // still apart.
    [[nodiscard]] float overlap() const;

    // The depth of contactPoints()[index].
    [[nodiscard]] float depthAt(std::size_t index) const;

    // Unit length, pointing the way the first collider has to move.
    [[nodiscard]] glm::vec3 normal() const;
  };

  // GJK's terminating simplex for an overlapping pair, with the state of both colliders it was found in. While
  // neither collider has moved or changed since, GJK would build the same simplex again, so findContact starts EPA
  // from it instead.
  struct OverlapWitness {
    Simplex simplex;
    uint64_t colliderUpdateID = 0;
    uint64_t colliderRevision = 0;
    uint64_t otherUpdateID = 0;
    uint64_t otherRevision = 0;
  };

  // GJK for the overlap, then EPA for the depth, normal and contact point.
  //
  // Both colliders by reference, like getSupport beside it: this reads their geometry, owns neither, and
  // does not outlive the call, so it has no business in their lifetime - and a caller that holds a
  // collider any other way than in a shared_ptr can still ask. Not const only because findFurthestPoint
  // is a non-const virtual.
  [[nodiscard]] std::optional<Contact> findContact(Collider& collider, Collider& other);

  // The same, skipping GJK when witness was recorded for this ordered pair and is still current.
  [[nodiscard]] std::optional<Contact> findContact(Collider& collider, Collider& other,
                                                   const std::optional<OverlapWitness>& witness);

  // The contact of a pair that does not overlap yet but would once collider has moved by sweep, its displacement
  // relative to other over the coming tick: the normal it will meet along, and through overlap() and depthAt() the
  // distance still between them. A pair that overlaps already answers as without a sweep.
  [[nodiscard]] std::optional<Contact> findContact(Collider& collider, Collider& other, const glm::vec3& sweep);

  // The fraction of sweep collider has moved when it first touches other: zero when they overlap already, nullopt
  // when they do not meet within it.
  [[nodiscard]] std::optional<float> timeOfImpact(Collider& collider, Collider& other, const glm::vec3& sweep);

  // Whether collider, carried along sweep, passes through other.
  [[nodiscard]] bool approaches(Collider& collider, Collider& other, const glm::vec3& sweep);

  // For a caller that only needs to know whether the pair touches, which is what the sweep asks. It
  // skips the work findContact does to describe the overlap - EPA on a general pair, the contact point
  // on a pair of spheres.
  //
  // The two agree except in one case: on the general path this answers yes for a pair whose translation
  // out of the overlap EPA could not build, which findContact reports as no contact at all.
  [[nodiscard]] bool intersects(Collider& collider, Collider& other);

  // The same, also recording the GJK result for findContact. witness stays empty for a pair of round shapes,
  // which need no GJK, and for a pair apart.
  [[nodiscard]] bool intersects(Collider& collider, Collider& other, std::optional<OverlapWitness>& witness);

  // The least move of collider that takes it off the convex hull of the points; nullopt when they do not overlap.
  [[nodiscard]] std::optional<glm::vec3> pushOffPoints(Collider& collider, std::span<const glm::vec3> points);

  // Fills every cache findContact and the contact response build lazily on a collider (box world frame, hull face
  // normals and support faces), so threads that only read the collider afterward never write it.
  void warmContactCaches(Collider& collider);
}

#endif //NARROWPHASE_H
