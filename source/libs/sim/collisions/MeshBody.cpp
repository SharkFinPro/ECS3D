#include "MeshBody.h"
#include "ManifoldInternal.h"
#include "SupportFaces.h"
#include <objects/components/collisions/Collider.h>
#include <glm/geometric.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace collisions::detail {
  namespace {
    constexpr int rimSides = 16;
    // Nearer than this, the two give no direction.
    constexpr float touching = 1e-5f;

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

    // As the cylinder's own support, but still a furthest point when the direction is all but along the axis, where
    // what rounding leaves of its sideways part points anywhere.
    [[nodiscard]] glm::vec3 rimPoint(const CylinderSupport& cylinder, const glm::vec3& direction)
    {
      const float along = glm::dot(direction, cylinder.axis);
      const glm::vec3 cap = cylinder.center + cylinder.axis * (along >= 0.0f ? cylinder.halfHeight
                                                                             : -cylinder.halfHeight);
      glm::vec3 sideways = direction - cylinder.axis * along;
      sideways -= cylinder.axis * glm::dot(sideways, cylinder.axis);
      const float length = glm::length(sideways);

      return length > 1e-5f ? cap + sideways * (cylinder.radius / length) : cap;
    }

    void cylinderFeature(const CylinderSupport& cylinder, const glm::vec3& normal, std::vector<glm::vec3>& out)
    {
      const float alignment = glm::dot(cylinder.axis, normal);
      if (std::abs(alignment) < 0.7071f)
      {
        const glm::vec3 radial = cylinder.axis * alignment - normal;
        const float length = glm::length(radial);
        const glm::vec3 side = length > 0.0f ? radial * (cylinder.radius / length) : glm::vec3(0);
        const glm::vec3 half = cylinder.axis * cylinder.halfHeight;
        out.assign({ cylinder.center - half + side, cylinder.center + half + side });

        return;
      }

      const glm::vec3 cap = cylinder.center + cylinder.axis * (alignment > 0.0f ? -cylinder.halfHeight
                                                                                : cylinder.halfHeight);
      const glm::vec3 seed = std::abs(cylinder.axis.x) < 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
      const glm::vec3 u = glm::normalize(glm::cross(cylinder.axis, seed));
      const glm::vec3 v = glm::cross(cylinder.axis, u);

      out.clear();
      for (int i = 0; i < rimSides; ++i)
      {
        const float angle = 6.2831853f * static_cast<float>(i) / static_cast<float>(rimSides);
        out.push_back(cap + (u * std::cos(angle) + v * std::sin(angle)) * cylinder.radius);
      }
    }

    [[nodiscard]] glm::vec3 closestOnTrianglePoint(const glm::vec3& p, const std::array<glm::vec3, 3>& t)
    {
      const auto& [a, b, c] = t;
      const glm::vec3 normal = glm::cross(b - a, c - a);
      const float area = glm::dot(normal, normal);
      const float v = glm::dot(glm::cross(p - a, c - a), normal) / area;
      const float w = glm::dot(glm::cross(b - a, p - a), normal) / area;
      if (v >= 0.0f && w >= 0.0f && v + w <= 1.0f)
      {
        return a + (b - a) * v + (c - a) * w;
      }

      glm::vec3 best = closestPointOnSegment(p, a, b);
      for (const glm::vec3& point : { closestPointOnSegment(p, b, c), closestPointOnSegment(p, c, a) })
      {
        best = glm::distance(point, p) < glm::distance(best, p) ? point : best;
      }

      return best;
    }

    // The closest points of two segments, the first's and then the second's. They must not be parallel to matter:
    // the ends of each against the other are tried as well by the caller.
    [[nodiscard]] std::pair<glm::vec3, glm::vec3> crossingPoints(const glm::vec3& p, const glm::vec3& q,
                                                                 const glm::vec3& a, const glm::vec3& b)
    {
      const glm::vec3 first = q - p;
      const glm::vec3 second = b - a;
      const glm::vec3 across = glm::cross(first, second);
      const float area = glm::dot(across, across);
      const float along = area > 1e-12f ? glm::dot(glm::cross(a - p, second), across) / area : 0.0f;
      const glm::vec3 on = p + first * std::clamp(along, 0.0f, 1.0f);
      const glm::vec3 onSecond = closestPointOnSegment(on, a, b);

      return { closestPointOnSegment(onSecond, p, q), onSecond };
    }

    [[nodiscard]] bool crosses(const glm::vec3& p, const glm::vec3& q, const std::array<glm::vec3, 3>& t)
    {
      const auto& [a, b, c] = t;
      const glm::vec3 normal = glm::cross(b - a, c - a);
      const float from = glm::dot(normal, p - a);
      const float to = glm::dot(normal, q - a);
      if (from * to > 0.0f || from == to)
      {
        return false;
      }

      const glm::vec3 point = p + (q - p) * (from / (from - to));

      return glm::dot(glm::cross(b - a, point - a), normal) >= 0.0f &&
             glm::dot(glm::cross(c - b, point - b), normal) >= 0.0f &&
             glm::dot(glm::cross(a - c, point - c), normal) >= 0.0f;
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

    m_rim = type == ColliderType::cylinderCollider;

    const auto& box = collider.getBoundingBox();
    m_center = glm::vec3(box.minX + box.maxX, box.minY + box.maxY, box.minZ + box.maxZ) * 0.5f;
    m_feature.reserve(rimSides);
  }

  glm::vec3 MeshBody::corePoint(const glm::vec3& direction) const
  {
    if (m_collider.getColliderType() == ColliderType::cylinderCollider)
    {
      return rimPoint(static_cast<CylinderCollider&>(m_collider).getWorldSupport(), direction);
    }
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

  const std::vector<glm::vec3>& MeshBody::feature(const glm::vec3& normal)
  {
    if (m_featureNormal != normal)
    {
      buildFeature(normal);
      m_featureNormal = normal;
    }

    return m_feature;
  }

  void MeshBody::buildFeature(const glm::vec3& normal)
  {
    if (m_round)
    {
      const glm::vec3 down = normal * m_radius;
      m_feature.assign({ m_start - down });
      if (m_start != m_end)
      {
        m_feature.push_back(m_end - down);
      }

      return;
    }

    if (m_collider.getColliderType() == ColliderType::cylinderCollider)
    {
      cylinderFeature(static_cast<CylinderCollider&>(m_collider).getWorldSupport(), normal, m_feature);

      return;
    }

    if (const auto face = supportFaceToward(m_collider, -normal))
    {
      m_feature.assign(face->corners.begin(), face->corners.end());
    }
    else
    {
      m_feature.assign({ corePoint(-normal) });
    }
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

  std::optional<Nearest> MeshBody::closestRound(const std::array<glm::vec3, 3>& triangle) const
  {
    if (m_start != m_end && crosses(m_start, m_end, triangle))
    {
      return std::nullopt;
    }

    std::pair<glm::vec3, glm::vec3> best{ m_start, closestOnTrianglePoint(m_start, triangle) };
    const auto offer = [&best](const glm::vec3& core, const glm::vec3& on)
    {
      if (glm::distance(core, on) < glm::distance(best.first, best.second))
      {
        best = { core, on };
      }
    };
    if (m_start != m_end)
    {
      offer(m_end, closestOnTrianglePoint(m_end, triangle));
      for (size_t edge = 0; edge < 3; ++edge)
      {
        const auto [core, on] = crossingPoints(m_start, m_end, triangle[edge], triangle[(edge + 1) % 3]);
        offer(core, on);
      }
    }

    const float length = glm::distance(best.first, best.second);
    if (!(length > touching))
    {
      return std::nullopt;
    }

    return Nearest{ length - m_radius, (best.first - best.second) / length, best.second };
  }

  std::optional<Nearest> MeshBody::closest(const std::array<glm::vec3, 3>& triangle) const
  {
    if (m_round)
    {
      return closestRound(triangle);
    }

    glm::vec3 onTriangle;
    const glm::vec3 away = separation(triangle, glm::vec3(0), onTriangle);
    const float length = glm::length(away);
    if (!(length > touching))
    {
      return std::nullopt;
    }

    return Nearest{ length, away / length, onTriangle };
  }

  bool MeshBody::isClear(const std::array<glm::vec3, 3>& triangle, const glm::vec3& offset) const
  {
    glm::vec3 onTriangle;

    return glm::length(separation(triangle, offset, onTriangle)) > std::max(m_radius - 1e-3f, touching);
  }

  void MeshBody::findAxes()
  {
    const auto type = m_collider.getColliderType();
    if (m_round)
    {
      if (m_start != m_end)
      {
        m_edgeDirections.push_back(glm::normalize(m_end - m_start));
      }
    }
    else if (type == ColliderType::cylinderCollider)
    {
      const auto cylinder = static_cast<CylinderCollider&>(m_collider).getWorldSupport();
      m_faceNormals.push_back(cylinder.axis);
      m_edgeDirections.push_back(cylinder.axis);
      std::vector<glm::vec3> rim;
      cylinderFeature(cylinder, cylinder.axis, rim);
      for (size_t i = 0; i < rim.size() / 2; ++i)
      {
        m_edgeDirections.push_back(glm::normalize(rim[i + 1] - rim[i]));
        m_faceNormals.push_back(glm::normalize(glm::cross(m_edgeDirections.back(), cylinder.axis)));
      }
    }
    else
    {
      for (const auto& face : supportFacesOf(m_collider))
      {
        m_faceNormals.push_back(face.normal);
        for (size_t i = 0; i < face.corners.size(); ++i)
        {
          addEdgeDirection(face.corners[(i + 1) % face.corners.size()] - face.corners[i]);
        }
      }
    }
  }

  void MeshBody::addEdgeDirection(const glm::vec3& edge)
  {
    const float length = glm::length(edge);
    if (!(length > 0.0f))
    {
      return;
    }

    const glm::vec3 direction = edge / length;
    const bool known = std::ranges::any_of(m_edgeDirections, [&direction](const glm::vec3& other)
    {
      return std::abs(glm::dot(direction, other)) > 0.9999f;
    });
    if (!known)
    {
      m_edgeDirections.push_back(direction);
    }
  }

  void MeshBody::axes(const std::array<glm::vec3, 3>& triangle, std::vector<glm::vec3>& out)
  {
    if (!m_hasAxes)
    {
      findAxes();
      m_hasAxes = true;
    }

    out.clear();
    const auto offer = [&out](const glm::vec3& axis)
    {
      const float length = glm::length(axis);
      if (length > 1e-4f)
      {
        out.push_back(axis / length);
        out.push_back(-axis / length);
      }
    };

    const glm::vec3 normal = glm::cross(triangle[1] - triangle[0], triangle[2] - triangle[0]);
    for (const auto& face : m_faceNormals)
    {
      offer(face);
    }
    for (size_t edge = 0; edge < 3; ++edge)
    {
      const glm::vec3 along = glm::normalize(triangle[(edge + 1) % 3] - triangle[edge]);
      offer(glm::normalize(glm::cross(along, normal)));
      for (const auto& direction : m_edgeDirections)
      {
        offer(glm::cross(along, direction));
      }
      if (m_round || m_collider.getColliderType() == ColliderType::cylinderCollider)
      {
        // Out from the core to a corner, square to a cylinder's axis.
        const glm::vec3 core = m_round ? closestPointOnSegment(triangle[edge], m_start, m_end)
                                       : m_center + m_faceNormals.front() *
                                           glm::dot(triangle[edge] - m_center, m_faceNormals.front());
        offer(triangle[edge] - core);
      }
    }
  }
}
