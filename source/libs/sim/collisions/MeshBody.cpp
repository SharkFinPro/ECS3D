#include "MeshBody.h"
#include "NarrowPhase.h"
#include "SupportFaces.h"
#include <objects/components/collisions/Collider.h>
#include <glm/geometric.hpp>
#include <algorithm>
#include <array>
#include <cmath>

namespace collisions::detail {
  namespace {
    // A corner of the difference of the two shapes, with the point of the segment it came from.
    struct Vertex {
      glm::dvec3 w;
      glm::dvec3 on;
    };

    struct Simplex {
      std::array<Vertex, 4> vertices{};
      int count = 0;
    };

    // The closest point to the origin of a part of the simplex: which corners span it and their weights.
    struct Closest {
      std::array<int, 3> corners{};
      std::array<double, 3> weights{};
      int count = 0;
      double squared = 0.0;
    };

    [[nodiscard]] Closest closestOf(const Simplex& s, const std::array<int, 3>& corners,
                                    const std::array<double, 3>& weights, const int count)
    {
      Closest closest{ corners, weights, count, 0.0 };
      glm::dvec3 point(0.0);
      for (int i = 0; i < count; ++i)
      {
        point += s.vertices[corners[i]].w * weights[i];
      }
      closest.squared = glm::dot(point, point);

      return closest;
    }

    [[nodiscard]] Closest closestOnEdge(const Simplex& s, const int i, const int j)
    {
      const auto& a = s.vertices[i].w;
      const glm::dvec3 ab = s.vertices[j].w - a;
      const double length = glm::dot(ab, ab);
      const double t = length > 0.0 ? std::clamp(-glm::dot(a, ab) / length, 0.0, 1.0) : 0.0;

      if (t <= 0.0)
      {
        return closestOf(s, { i }, { 1.0 }, 1);
      }

      return t >= 1.0 ? closestOf(s, { j }, { 1.0 }, 1) : closestOf(s, { i, j }, { 1.0 - t, t }, 2);
    }

    [[nodiscard]] Closest closestOnTriangle(const Simplex& s, const int i, const int j, const int k)
    {
      const auto& a = s.vertices[i].w;
      const glm::dvec3 ab = s.vertices[j].w - a;
      const glm::dvec3 ac = s.vertices[k].w - a;
      const glm::dvec3 normal = glm::cross(ab, ac);
      const double area = glm::dot(normal, normal);
      if (area > 1e-20 * glm::dot(ab, ab) * glm::dot(ac, ac))
      {
        const double v = glm::dot(glm::cross(-a, ac), normal) / area;
        const double w = glm::dot(glm::cross(ab, -a), normal) / area;
        if (v >= 0.0 && w >= 0.0 && v + w <= 1.0)
        {
          return closestOf(s, { i, j, k }, { 1.0 - v - w, v, w }, 3);
        }
      }

      Closest best = closestOnEdge(s, i, j);
      for (const Closest& edge : { closestOnEdge(s, i, k), closestOnEdge(s, j, k) })
      {
        best = edge.squared < best.squared ? edge : best;
      }

      return best;
    }

    // Empty when the tetrahedron holds the origin.
    [[nodiscard]] std::optional<Closest> closestOnTetrahedron(const Simplex& s)
    {
      constexpr std::array<std::array<int, 4>, 4> faces{ { { 0, 1, 2, 3 }, { 0, 1, 3, 2 }, { 0, 2, 3, 1 },
                                                           { 1, 2, 3, 0 } } };
      std::optional<Closest> best;
      for (const auto& [i, j, k, other] : faces)
      {
        const auto& a = s.vertices[i].w;
        const glm::dvec3 normal = glm::cross(s.vertices[j].w - a, s.vertices[k].w - a);
        const double apex = glm::dot(normal, s.vertices[other].w - a);
        const double origin = glm::dot(normal, -a);
        if (std::abs(apex) > 1e-12 * glm::length(normal) && origin * apex >= 0.0)
        {
          continue;
        }

        const Closest face = closestOnTriangle(s, i, j, k);
        if (!best || face.squared < best->squared)
        {
          best = face;
        }
      }

      return best;
    }

    // Drops the corners the closest point does not lean on, and gives that point. Empty when the origin is inside.
    [[nodiscard]] std::optional<glm::dvec3> reduce(Simplex& s, glm::dvec3& onSegment)
    {
      std::optional<Closest> closest;
      switch (s.count)
      {
        case 1:
          closest = closestOf(s, { 0 }, { 1.0 }, 1);
          break;
        case 2:
          closest = closestOnEdge(s, 0, 1);
          break;
        case 3:
          closest = closestOnTriangle(s, 0, 1, 2);
          break;
        default:
          closest = closestOnTetrahedron(s);
          break;
      }
      if (!closest)
      {
        return std::nullopt;
      }

      Simplex kept;
      glm::dvec3 point(0.0);
      onSegment = glm::dvec3(0.0);
      for (int i = 0; i < closest->count; ++i)
      {
        kept.vertices[i] = s.vertices[closest->corners[i]];
        point += kept.vertices[i].w * closest->weights[i];
        onSegment += kept.vertices[i].on * closest->weights[i];
      }
      kept.count = closest->count;
      s = kept;

      return point;
    }

    [[nodiscard]] std::vector<glm::vec3> cylinderFeature(const CylinderSupport& cylinder, const glm::vec3& normal)
    {
      const float alignment = glm::dot(cylinder.axis, normal);
      if (std::abs(alignment) < 0.7071f)
      {
        const glm::vec3 radial = cylinder.axis * alignment - normal;
        const float length = glm::length(radial);
        const glm::vec3 side = length > 0.0f ? radial * (cylinder.radius / length) : glm::vec3(0);
        const glm::vec3 half = cylinder.axis * cylinder.halfHeight;

        return { cylinder.center - half + side, cylinder.center + half + side };
      }

      const glm::vec3 cap = cylinder.center + cylinder.axis * (alignment > 0.0f ? -cylinder.halfHeight
                                                                                : cylinder.halfHeight);
      const glm::vec3 seed = std::abs(cylinder.axis.x) < 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
      const glm::vec3 u = glm::normalize(glm::cross(cylinder.axis, seed));
      const glm::vec3 v = glm::cross(cylinder.axis, u);

      constexpr int sides = 16;
      std::vector<glm::vec3> rim;
      rim.reserve(sides);
      for (int i = 0; i < sides; ++i)
      {
        const float angle = 6.2831853f * static_cast<float>(i) / static_cast<float>(sides);
        rim.push_back(cap + (u * std::cos(angle) + v * std::sin(angle)) * cylinder.radius);
      }

      return rim;
    }
  }

  std::optional<MeshBody> MeshBody::of(Collider& collider)
  {
    switch (collider.getColliderType())
    {
      case ColliderType::boxCollider:
      case ColliderType::sphereCollider:
      case ColliderType::capsuleCollider:
      case ColliderType::cylinderCollider:
      case ColliderType::convexMeshCollider:
        return MeshBody(collider);
      case ColliderType::terrainCollider:
      case ColliderType::staticMeshCollider:
        break;
    }

    return std::nullopt;
  }

  MeshBody::MeshBody(Collider& collider)
    : m_collider(collider), m_shape(collider)
  {
    const auto type = collider.getColliderType();
    if (type == ColliderType::sphereCollider)
    {
      const auto sphere = static_cast<SphereCollider&>(collider).getWorldSupport();
      m_start = m_end = sphere.transformPosition + sphere.offset;
      m_radius = sphere.radius;
      m_round = true;
    }
    else if (type == ColliderType::capsuleCollider)
    {
      const auto capsule = static_cast<CapsuleCollider&>(collider).getWorldSupport();
      m_start = capsule.segment.start;
      m_end = capsule.segment.end;
      m_radius = capsule.radius;
      m_round = true;
    }

    const auto& box = collider.getBoundingBox();
    m_center = glm::vec3(box.minX + box.maxX, box.minY + box.maxY, box.minZ + box.maxZ) * 0.5f;
  }

  glm::vec3 MeshBody::corePoint(const glm::vec3& direction) const
  {
    if (!m_round)
    {
      return m_shape.furthestPoint(direction);
    }

    return glm::dot(direction, m_end - m_start) > 0.0f ? m_end : m_start;
  }

  glm::vec3 MeshBody::surfacePoint(const glm::vec3& direction) const
  {
    return m_round ? corePoint(direction) + direction * m_radius : corePoint(direction);
  }

  std::vector<glm::vec3> MeshBody::feature(const glm::vec3& normal) const
  {
    if (m_round)
    {
      const glm::vec3 down = normal * m_radius;

      return m_start == m_end ? std::vector{ m_start - down } : std::vector{ m_start - down, m_end - down };
    }

    if (m_collider.getColliderType() == ColliderType::cylinderCollider)
    {
      return cylinderFeature(static_cast<CylinderCollider&>(m_collider).getWorldSupport(), normal);
    }

    if (const auto face = supportFaceToward(m_collider, -normal))
    {
      return face->corners;
    }

    return { corePoint(-normal) };
  }

  glm::vec3 MeshBody::separation(const std::span<const glm::vec3> points, const glm::vec3& offset,
                                 glm::vec3& onShape) const
  {
    const auto vertexToward = [&](const glm::dvec3& direction)
    {
      const glm::vec3 toward(direction);
      const glm::vec3 on = *std::ranges::max_element(points, {}, [&toward](const glm::vec3& point)
      {
        return glm::dot(-toward, point);
      });

      return Vertex{ glm::dvec3(corePoint(toward)) + glm::dvec3(offset) - glm::dvec3(on), glm::dvec3(on) };
    };

    Simplex simplex;
    simplex.vertices[0] = vertexToward(glm::dvec3(0, 1, 0));
    simplex.count = 1;

    glm::dvec3 on = simplex.vertices[0].on;
    glm::dvec3 closest = simplex.vertices[0].w;
    constexpr int maxIterations = 32;
    for (int i = 0; i < maxIterations; ++i)
    {
      const double squared = glm::dot(closest, closest);
      const Vertex next = vertexToward(-glm::normalize(closest));
      // No support lies meaningfully nearer the origin than the closest point already does.
      if (!(squared > 1e-12) || squared - glm::dot(closest, next.w) <= 1e-6 * squared)
      {
        break;
      }

      simplex.vertices[simplex.count++] = next;
      const auto point = reduce(simplex, on);
      if (!point)
      {
        closest = glm::dvec3(0.0);
        break;
      }
      closest = *point;
    }

    onShape = glm::vec3(on);

    return glm::dot(closest, closest) > 1e-12 ? glm::vec3(closest) : glm::vec3(0);
  }

  std::optional<SegmentHit> MeshBody::cast(const glm::vec3& a, const glm::vec3& b, const glm::vec3& offset,
                                           const glm::vec3& sweep, const float reach) const
  {
    // The distance is convex along a straight move, so stepping to where its slope says it closes never overshoots.
    constexpr int maxSteps = 24;
    const std::array<glm::vec3, 2> segment{ a, b };
    float fraction = 0.0f;
    for (int step = 0; step < maxSteps; ++step)
    {
      glm::vec3 onSegment;
      const glm::vec3 away = separation(segment, offset + sweep * fraction, onSegment);
      const float length = glm::length(away);
      if (!(length > 0.0f))
      {
        return std::nullopt;
      }

      const glm::vec3 normal = away / length;
      const float gap = length - m_radius;
      if (gap <= reach)
      {
        return SegmentHit{ fraction, gap, normal, onSegment };
      }

      const float closing = -glm::dot(normal, sweep);
      if (!(closing > 0.0f))
      {
        break;
      }

      fraction += (gap - reach * 0.5f) / closing;
      if (fraction > 1.0f)
      {
        break;
      }
    }

    return std::nullopt;
  }
  float MeshBody::gapTo(const std::span<const glm::vec3> points, const glm::vec3& offset) const
  {
    glm::vec3 onShape;

    return glm::length(separation(points, offset, onShape)) - m_radius;
  }

  bool MeshBody::clears(const std::span<const glm::vec3> triangle, const glm::vec3& start, const glm::vec3& move,
                        const float slack) const
  {
    constexpr int maxSteps = 24;
    float fraction = 0.0f;
    for (int step = 0; step < maxSteps && fraction <= 1.0f; ++step)
    {
      glm::vec3 onShape;
      const glm::vec3 away = separation(triangle, start + move * fraction, onShape);
      const float length = glm::length(away);
      if (!(length > 0.0f) || length - m_radius < -slack)
      {
        return false;
      }

      const float closing = -glm::dot(away / length, move);
      if (!(closing > 0.0f))
      {
        return true;
      }
      fraction += std::max(length - m_radius, slack) / closing;
    }

    return fraction > 1.0f;
  }

  std::optional<SegmentHit> MeshBody::overlapOf(const glm::vec3& a, const glm::vec3& b, const glm::vec3& up,
                                                 const glm::vec3& out, const glm::vec3& apex) const
  {
    const std::array<glm::vec3, 2> segment{ a, b };
    // Off the segment alone the shortest way may lead down into the mesh. The ground under the face is taken as solid
    // further than the body reaches, and behind the face it falls away, which leaves the ways up and out.
    const float reach = glm::distance(surfacePoint(up), surfacePoint(-up)) +
                        glm::distance(surfacePoint(out), surfacePoint(-out)) + 1.0f;
    const glm::vec3 down = -up * reach;
    const glm::vec3 back = -out * reach;
    const std::array<glm::vec3, 8> ground{ a, b, apex, a + down, b + down, apex + down, a + back + down,
                                           b + back + down };
    const auto push = gapTo(segment, glm::vec3(0)) > 0.0f ? std::nullopt : pushOffPoints(m_collider, ground);
    if (!push)
    {
      return std::nullopt;
    }

    const float depth = glm::length(*push);
    const glm::vec3 normal = *push / depth;
    // Just past touching, the closest point of the segment is well defined.
    glm::vec3 onSegment;
    separation(segment, *push + normal * 1e-3f, onSegment);

    return SegmentHit{ 0.0f, -depth, normal, onSegment };
  }
}
