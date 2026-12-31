#include "MeshContact.h"
#include "FaceManifold.h"
#include "ManifoldInternal.h"
#include "MeshBody.h"
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/StaticMeshCollider.h>
#include <objects/components/collisions/TriangleEdges.h>
#include <objects/components/collisions/TriangleTree.h>
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <tuple>

namespace collisions {
  namespace {
    using detail::Candidate;
    using detail::MeshBody;

    // Contacts and seams within 5 degrees of each other count as one direction.
    constexpr float sameDirectionCosine = 0.9961947f;
    constexpr float minimumContactDepth = 1e-6f;

    // A triangle in the world, counter-clockwise about normal. Edge e runs from corner e to corner (e + 1) % 3.
    struct Face {
      std::array<glm::vec3, 3> corners;
      glm::vec3 normal;
      std::array<bool, 3> outer{};   // contacts may take their normal from this edge
      std::array<float, 3> fold{};   // for an outer edge, the cosine of the turn to the neighbor, -1 when open
      std::array<float, 3> spread{}; // for a convex edge that is not outer, the sine of its turn
    };

    // Body surface points pressing along one direction, with how far each is past the mesh now.
    struct Touch {
      glm::vec3 normal;
      std::vector<Candidate> points;
      float deepest = std::numeric_limits<float>::lowest();
    };

    // An edge's touch, with the edge and the point of it the body is nearest.
    struct EdgeContact {
      std::array<glm::vec3, 2> ends;
      glm::vec3 nearest;
      Touch touch;
    };

    struct Found {
      std::vector<Touch> faces;
      std::vector<EdgeContact> edges;
    };

    void add(Touch& touch, const glm::vec3& point, const float depth)
    {
      touch.points.push_back({ point, depth });
      touch.deepest = std::max(touch.deepest, depth);
    }

    struct MeshFrame {
      const StaticMeshCollider* collider;
      const TriangleMesh* mesh;
      glm::mat4 matrix;
      bool mirrored;
    };

    void describeEdge(Face& face, const MeshFrame& frame, const size_t triangle, const size_t edge,
                      const size_t stored)
    {
      const uint8_t flags = frame.mesh->edgeFlags(triangle);
      face.fold[edge] = -1.0f;
      if ((flags & outerEdgeBit(static_cast<uint32_t>(stored))) != 0)
      {
        face.outer[edge] = true;
        return;
      }
      if ((flags & convexEdgeBit(static_cast<uint32_t>(stored))) == 0)
      {
        return;
      }

      // Scale changes how sharp a ridge is, so that is judged in the world.
      const auto opposite = frame.mesh->oppositeVertex(triangle, stored);
      const glm::vec3 far(frame.matrix * glm::vec4(frame.mesh->positions()[opposite], 1.0f));
      const glm::vec3& a = face.corners[edge];
      const glm::vec3& b = face.corners[(edge + 1) % 3];
      const glm::vec3 across = glm::cross(a - b, far - b);
      const float length = glm::length(across);
      const float cosine = length > 0.0f ? glm::dot(face.normal, across / length) : -1.0f;

      face.outer[edge] = cosine < sameDirectionCosine;
      face.fold[edge] = cosine;
      face.spread[edge] = face.outer[edge] ? 0.0f : std::sqrt(std::max(1.0f - cosine * cosine, 0.0f));
    }

    [[nodiscard]] std::optional<Face> faceOf(const MeshFrame& frame, const size_t triangle)
    {
      // A mirrored mesh swaps two corners, which keeps the outside outside, and so renumbers the edges.
      const std::array<size_t, 3> order = frame.mirrored ? std::array<size_t, 3>{ 0, 2, 1 }
                                                         : std::array<size_t, 3>{ 0, 1, 2 };
      const std::array<size_t, 3> stored = frame.mirrored ? std::array<size_t, 3>{ 2, 1, 0 }
                                                          : std::array<size_t, 3>{ 0, 1, 2 };
      Face face;
      for (size_t i = 0; i < 3; ++i)
      {
        const uint32_t vertex = frame.mesh->indices()[3 * triangle + order[i]];
        face.corners[i] = glm::vec3(frame.matrix * glm::vec4(frame.mesh->positions()[vertex], 1.0f));
      }

      const auto& [a, b, c] = face.corners;
      if (!hasArea(a, b, c))
      {
        return std::nullopt;
      }
      face.normal = glm::normalize(glm::cross(b - a, c - a));

      for (size_t edge = 0; edge < 3; ++edge)
      {
        describeEdge(face, frame, triangle, edge, stored[edge]);
      }

      return face;
    }

    // Away from the triangle in its plane, across the edge.
    [[nodiscard]] glm::vec3 outwardOf(const Face& face, const size_t edge)
    {
      return glm::normalize(glm::cross(face.corners[(edge + 1) % 3] - face.corners[edge], face.normal));
    }

    [[nodiscard]] bool isOver(const Face& face, const glm::vec3& point)
    {
      for (size_t edge = 0; edge < 3; ++edge)
      {
        if (glm::dot(outwardOf(face, edge), point - face.corners[edge]) > detail::dedupeDistance)
        {
          return false;
        }
      }

      return true;
    }

    // The triangle's outline, widened over a slightly convex seam by the gap that opens between the two faces'
    // normals at this height, so a round body crossing it is always over one of them.
    [[nodiscard]] std::vector<glm::vec3> outlineOf(const Face& face, const float height)
    {
      std::vector<glm::vec3> outline(face.corners.begin(), face.corners.end());
      for (size_t edge = 0; edge < 3; ++edge)
      {
        if (face.spread[edge] > 0.0f)
        {
          const glm::vec3 out = outwardOf(face, edge) * (height * face.spread[edge]);
          outline[edge] += out;
          outline[(edge + 1) % 3] += out;
        }
      }

      return outline;
    }

    struct Query {
      const MeshBody& body;
      glm::vec3 sweep;
    };

    // The part of the body's facing feature over the triangle, once the sweep has brought it to the plane.
    [[nodiscard]] Touch faceTouch(const Query& query, const Face& face, const glm::vec3& moved)
    {
      std::vector<glm::vec3> feature = query.body.feature(face.normal);
      for (auto& point : feature)
      {
        point += moved;
      }

      const float height = std::max(glm::dot(query.body.center() - face.corners[0], face.normal), 0.0f);
      Touch touch{ face.normal };
      for (const auto& point : detail::clipToPolygon(std::move(feature), outlineOf(face, height), face.normal))
      {
        const glm::vec3 now = point - moved;
        add(touch, now, -glm::dot(now - face.corners[0], face.normal));
      }

      return touch;
    }

    // Whether an edge's contact may point along normal: on the outer side of the edge and no further round than the
    // neighbor's face.
    [[nodiscard]] bool pointsOffEdge(const Face& face, const size_t edge, const glm::vec3& normal)
    {
      constexpr float tolerance = 1e-3f;

      return glm::dot(normal, outwardOf(face, edge)) >= -tolerance &&
             glm::dot(normal, face.normal) >= std::max(face.fold[edge], -tolerance) - tolerance;
    }

    [[nodiscard]] std::optional<detail::SegmentHit> hitEdge(const Query& query, const Face& face, const size_t edge)
    {
      const glm::vec3& a = face.corners[edge];
      const glm::vec3& b = face.corners[(edge + 1) % 3];
      constexpr float reach = contactMargin * 0.9f;
      if (const auto hit = query.body.cast(a, b, glm::vec3(0), query.sweep, reach))
      {
        return hit;
      }

      // A body already across the edge is asked again from above the face, coming down onto it.
      const float below = -glm::dot(query.body.surfacePoint(-face.normal) - face.corners[0], face.normal);
      if (!(below > 0.0f))
      {
        return std::nullopt;
      }
      const glm::vec3 lift = face.normal * (below + contactMargin * 2.0f);

      return query.body.cast(a, b, lift, -lift, reach);
    }

    // Where the edge runs across the body's face, or else the body's nearest point.
    [[nodiscard]] Touch edgeTouch(const Query& query, const Face& face, const size_t edge,
                                  const detail::SegmentHit& hit)
    {
      const glm::vec3& normal = hit.normal;
      Touch touch{ normal };

      const std::vector<glm::vec3> feature = query.body.feature(normal);
      if (feature.size() >= 3)
      {
        const glm::vec3 across = glm::normalize(glm::cross(feature[1] - feature[0], feature[2] - feature[0]));
        const float facing = glm::dot(normal, across);
        const std::vector<glm::vec3> segment{ face.corners[edge], face.corners[(edge + 1) % 3] };
        const std::vector<glm::vec3> outline = facing > 0.0f ? feature
                                                             : std::vector(feature.rbegin(), feature.rend());
        for (const auto& point : std::abs(facing) > 0.5f ? detail::clipToPolygon(segment, outline, normal)
                                                         : std::vector<glm::vec3>{})
        {
          const float depth = glm::dot(point - feature[0], across) / facing;
          add(touch, point - normal * depth, depth);
        }
      }

      const float depth = glm::dot(hit.point - query.body.surfacePoint(-normal), normal);
      if (!(touch.deepest >= depth - detail::dedupeDistance))
      {
        add(touch, hit.point - normal * depth, depth);
      }

      return touch;
    }

    void collectEdges(const Query& query, const Face& face, std::vector<EdgeContact>& edges)
    {
      for (size_t edge = 0; edge < 3; ++edge)
      {
        if (!face.outer[edge])
        {
          continue;
        }

        const auto hit = hitEdge(query, face, edge);
        if (hit && pointsOffEdge(face, edge, hit->normal))
        {
          edges.push_back({ { face.corners[edge], face.corners[(edge + 1) % 3] }, hit->point,
                            edgeTouch(query, face, edge, *hit) });
        }
      }
    }

    void collectTriangle(const Query& query, const Face& face, Found& found)
    {
      const glm::vec3& normal = face.normal;
      if (!(glm::dot(query.body.center() - face.corners[0], normal) > 0.0f))
      {
        return;
      }

      const glm::vec3 lowest = query.body.surfacePoint(-normal);
      const float height = glm::dot(lowest - face.corners[0], normal);
      const float approach = std::min(glm::dot(query.sweep, normal), 0.0f);
      if (!(height + approach < contactMargin))
      {
        return;
      }

      const float fraction = approach < 0.0f && height > 0.0f ? std::min(height / -approach, 1.0f) : 0.0f;
      const glm::vec3 moved = query.sweep * fraction;
      Touch over = faceTouch(query, face, moved);

      // With its lowest point over the triangle the body meets the face, and no edge can be nearer.
      const size_t before = found.edges.size();
      if (!isOver(face, lowest + moved))
      {
        collectEdges(query, face, found.edges);
      }

      // An edge turned from the face that the body is less deep past is the real contact, as over a peak.
      const bool replaced = std::any_of(found.edges.begin() + static_cast<std::ptrdiff_t>(before), found.edges.end(),
                                        [&over, &normal](const EdgeContact& edge)
      {
        return glm::dot(edge.touch.normal, normal) < 0.9999f && edge.touch.deepest < over.deepest;
      });
      if (!over.points.empty() && !replaced)
      {
        found.faces.push_back(std::move(over));
      }
    }

    // An edge's end is not the nearest point of the mesh when another edge through it comes closer elsewhere.
    [[nodiscard]] bool isPastItsEdge(const EdgeContact& contact, const std::vector<EdgeContact>& edges)
    {
      const auto& nearest = contact.nearest;
      const auto isEnd = [&nearest](const std::array<glm::vec3, 2>& ends)
      {
        return glm::distance(ends[0], nearest) < detail::dedupeDistance ||
               glm::distance(ends[1], nearest) < detail::dedupeDistance;
      };

      return isEnd(contact.ends) && std::ranges::any_of(edges, [&](const EdgeContact& other)
      {
        return isEnd(other.ends) && glm::distance(other.nearest, nearest) >= detail::dedupeDistance &&
               other.touch.deepest >= contact.touch.deepest;
      });
    }

    [[nodiscard]] TriangleBox localQueryBox(Collider& collider, const glm::vec3& sweep, const glm::mat4& toLocal)
    {
      const auto& box = collider.getBoundingBox();
      const glm::vec3 low = glm::vec3(box.minX, box.minY, box.minZ) + glm::min(sweep, glm::vec3(0)) - contactMargin;
      const glm::vec3 high = glm::vec3(box.maxX, box.maxY, box.maxZ) + glm::max(sweep, glm::vec3(0)) + contactMargin;

      TriangleBox local;
      for (int i = 0; i < 8; ++i)
      {
        const glm::vec3 corner((i & 1) ? high.x : low.x, (i & 2) ? high.y : low.y, (i & 4) ? high.z : low.z);
        local.add(glm::vec3(toLocal * glm::vec4(corner, 1.0f)));
      }

      return local;
    }

    [[nodiscard]] std::vector<Touch> touchesOf(Collider& collider, StaticMeshCollider& mesh, const glm::vec3& sweep)
    {
      const auto geometry = mesh.getMesh();
      const auto body = MeshBody::of(collider);
      if (!geometry || !body)
      {
        return {};
      }

      const glm::mat4 matrix = mesh.getWorldMatrix();
      const float determinant = glm::determinant(glm::mat3(matrix));
      if (!(std::abs(determinant) > 1e-12f))
      {
        return {};
      }

      const MeshFrame frame{ &mesh, geometry.get(), matrix, determinant < 0.0f };
      const Query query{ *body, sweep };
      Found found;
      geometry->tree().forEachOverlapping(localQueryBox(collider, sweep, glm::inverse(matrix)),
                                          [&](const uint32_t triangle)
      {
        if (const auto face = faceOf(frame, triangle))
        {
          collectTriangle(query, *face, found);
        }
      });

      for (const auto& contact : found.edges)
      {
        if (!isPastItsEdge(contact, found.edges))
        {
          found.faces.push_back(contact.touch);
        }
      }

      return std::move(found.faces);
    }

    // Deepest first, and by place among equals, so the order does not follow the tree's.
    [[nodiscard]] bool comesBefore(const Touch& a, const Touch& b)
    {
      const auto key = [](const Touch& touch)
      {
        const auto& point = touch.points.front().point;

        return std::make_tuple(-touch.deepest, point.x, point.y, point.z, touch.normal.x, touch.normal.y,
                               touch.normal.z);
      };

      return key(a) < key(b);
    }

    // At most four of the points: the far ends of the patch and the widest on each side between them, which span a
    // face's corners, with the deepest in place of the one nearest it.
    [[nodiscard]] std::vector<Candidate> corners(const Touch& touch)
    {
      const auto& points = touch.points;
      if (points.size() <= 4)
      {
        return points;
      }

      const auto furthest = [&points](const auto& measure)
      {
        return *std::ranges::max_element(points, {}, measure);
      };

      glm::vec3 middle(0);
      for (const auto& candidate : points)
      {
        middle += candidate.point / static_cast<float>(points.size());
      }

      const Candidate first = furthest([&](const Candidate& c) { return glm::distance(c.point, middle); });
      const Candidate second = furthest([&](const Candidate& c) { return glm::distance(c.point, first.point); });
      const glm::vec3 side = glm::cross(touch.normal, second.point - first.point);
      std::vector<Candidate> chosen{ first, second,
                                     furthest([&](const Candidate& c) { return glm::dot(side, c.point); }),
                                     furthest([&](const Candidate& c) { return -glm::dot(side, c.point); }) };

      const Candidate deepest = furthest([](const Candidate& c) { return c.depth; });
      const auto nearest = std::ranges::min_element(chosen, {}, [&deepest](const Candidate& c)
      {
        return glm::distance(c.point, deepest.point);
      });
      if (deepest.depth > nearest->depth + detail::dedupeDistance)
      {
        *nearest = deepest;
      }

      return chosen;
    }

    [[nodiscard]] Contact makeContact(const Touch& touch, const glm::vec3& sweep)
    {
      const std::vector<Candidate> points = corners(touch);

      float advance = std::max(glm::dot(sweep, -touch.normal), 0.0f);
      if (!(touch.deepest + advance > minimumContactDepth))
      {
        advance = minimumContactDepth - touch.deepest;
      }

      Contact contact{ touch.normal * (touch.deepest + advance), points.front().point };
      contact.advance = advance;
      if (points.size() < 2)
      {
        return contact;
      }

      contact.pointCount = static_cast<std::uint8_t>(points.size());
      for (size_t i = 0; i < points.size(); ++i)
      {
        contact.points[i] = points[i].point;
        contact.depths[i] = points[i].depth;
      }

      return contact;
    }

    // Deepest first picks which are kept, but depths trade places from tick to tick, and the solver warm starts a
    // contact by its place. Directions this far apart keep theirs.
    void sortByDirection(std::vector<Touch>& touches)
    {
      std::ranges::sort(touches, {}, [](const Touch& touch)
      {
        return glm::dot(touch.normal, glm::vec3(0.771f, 0.514f, 0.376f));
      });
    }

    // One contact for each direction, at most maxMeshManifolds.
    [[nodiscard]] std::vector<Contact> mergeTouches(std::vector<Touch> touches, const glm::vec3& sweep)
    {
      std::erase_if(touches, [&sweep](const Touch& touch)
      {
        return !(touch.deepest + std::max(glm::dot(sweep, -touch.normal), 0.0f) > -contactMargin);
      });
      std::ranges::sort(touches, comesBefore);

      std::vector<Touch> merged;
      for (const auto& touch : touches)
      {
        const auto same = std::ranges::find_if(merged, [&touch](const Touch& other)
        {
          return glm::dot(touch.normal, other.normal) >= sameDirectionCosine;
        });
        if (same == merged.end())
        {
          if (merged.size() < maxMeshManifolds)
          {
            merged.push_back(touch);
          }
          continue;
        }

        for (const auto& candidate : touch.points)
        {
          const bool known = std::ranges::any_of(same->points, [&candidate](const Candidate& kept)
          {
            return glm::distance(kept.point, candidate.point) < detail::dedupeDistance;
          });
          if (!known)
          {
            add(*same, candidate.point, candidate.depth);
          }
        }
      }

      sortByDirection(merged);

      std::vector<Contact> contacts;
      contacts.reserve(merged.size());
      for (const auto& touch : merged)
      {
        contacts.push_back(makeContact(touch, sweep));
      }

      return contacts;
    }

    [[nodiscard]] bool isTouching(const std::vector<Touch>& touches)
    {
      return std::ranges::any_of(touches, [](const Touch& touch)
      {
        return touch.deepest > 0.0f;
      });
    }
  }

  std::vector<Contact> findMeshContacts(Collider& collider, StaticMeshCollider& mesh, const glm::vec3& sweep)
  {
    return mergeTouches(touchesOf(collider, mesh, sweep), sweep);
  }

  bool intersectsMesh(Collider& collider, StaticMeshCollider& mesh)
  {
    return isTouching(touchesOf(collider, mesh, glm::vec3(0)));
  }

  std::optional<float> distanceToMesh(StaticMeshCollider& mesh, const glm::vec3& point, const glm::vec3& direction)
  {
    const auto geometry = mesh.getMesh();
    const glm::mat4 matrix = geometry ? mesh.getWorldMatrix() : glm::mat4(0.0f);
    const float determinant = glm::determinant(glm::mat3(matrix));
    if (!(std::abs(determinant) > 1e-12f))
    {
      return std::nullopt;
    }

    constexpr float reach = 4.0f;
    const glm::mat4 toLocal = glm::inverse(matrix);
    TriangleBox box;
    box.add(glm::vec3(toLocal * glm::vec4(point - direction * reach, 1.0f)));
    box.add(glm::vec3(toLocal * glm::vec4(point + direction * reach, 1.0f)));

    const MeshFrame frame{ &mesh, geometry.get(), matrix, determinant < 0.0f };
    std::optional<float> nearest;
    geometry->tree().forEachOverlapping(box, [&](const uint32_t triangle)
    {
      const auto face = faceOf(frame, triangle);
      const float facing = face ? glm::dot(direction, face->normal) : 0.0f;
      if (!(facing < 0.0f))
      {
        return;
      }

      const float distance = glm::dot(face->corners[0] - point, face->normal) / facing;
      if (std::abs(distance) <= std::abs(nearest.value_or(reach)) && isOver(*face, point + direction * distance))
      {
        nearest = distance;
      }
    });

    return nearest;
  }

  MeshProbe probeMesh(Collider& collider, StaticMeshCollider& mesh, const glm::vec3& sweep)
  {
    auto touches = touchesOf(collider, mesh, sweep);
    const bool touching = isTouching(touches);

    return { touching, mergeTouches(std::move(touches), sweep) };
  }
}
