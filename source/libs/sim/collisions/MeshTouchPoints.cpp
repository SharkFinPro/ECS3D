#include "MeshTouchPoints.h"
#include "MeshBody.h"
#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace collisions::detail {
  namespace {
    void addPoint(const Query& query, const Touch& touch, const glm::vec3& point, const float depth)
    {
      auto& points = query.scratch.points;
      const bool known = std::any_of(points.begin() + static_cast<std::ptrdiff_t>(touch.first), points.end(),
                                     [&point](const Candidate& kept)
      {
        return glm::distance(kept.point, point) < detail::dedupeDistance;
      });
      if (!known)
      {
        points.push_back({ point, std::min(depth, touch.depth) });
      }
    }

    // Cuts the scratch polygon down to what lies on the inward side of the plane through origin.
    void clipBy(Scratch& scratch, const glm::vec3& origin, const glm::vec3& inward)
    {
      auto& input = scratch.polygon;
      auto& output = scratch.clipped;
      output.clear();
      for (size_t i = 0; i < input.size(); ++i)
      {
        const glm::vec3& current = input[i];
        const glm::vec3& next = input[(i + 1) % input.size()];
        const float here = glm::dot(inward, current - origin);
        const float there = glm::dot(inward, next - origin);
        if (here >= -detail::dedupeDistance)
        {
          output.push_back(current);
        }
        if ((here > detail::dedupeDistance && there < -detail::dedupeDistance) ||
            (here < -detail::dedupeDistance && there > detail::dedupeDistance))
        {
          output.push_back(current + (next - current) * (here / (here - there)));
        }
      }
      input.swap(output);
    }
  }

  [[nodiscard]] Touch startTouch(const Query& query, const Face& face, const glm::vec3& normal, const float depth)
  {
    auto& corners = query.scratch.corners;
    const Touch touch{ normal, depth, query.scratch.points.size(), 0, corners.size(), face.corners.size(),
                       normal != face.normal };
    corners.insert(corners.end(), face.corners.begin(), face.corners.end());

    return touch;
  }

  // The part of the body's facing side that lies over the triangle.
  void addFacePoints(const Query& query, const Face& face, const Touch& touch)
  {
    auto& polygon = query.scratch.polygon;
    const auto& feature = query.body.feature(face.normal);
    polygon.assign(feature.begin(), feature.end());
    for (size_t edge = 0; edge < face.corners.size() && !polygon.empty(); ++edge)
    {
      clipBy(query.scratch, face.corner(edge), -outwardOf(face, edge));
    }

    for (const auto& point : polygon)
    {
      addPoint(query, touch, point, -glm::dot(point - face.corner(0), face.normal));
    }
  }

  namespace {
    // Cuts the scratch polygon down to what the body's side covers along the normal.
    void clipToSide(Scratch& scratch, const std::vector<glm::vec3>& side, const glm::vec3& normal)
    {
      auto& polygon = scratch.polygon;
      for (size_t i = 0; i < side.size() && !polygon.empty(); ++i)
      {
        // Square to the normal, the direction the points are then taken to the body's side along.
        const glm::vec3 inward = glm::cross(normal, side[(i + 1) % side.size()] - side[i]);
        const float winding = glm::dot(inward, side[(i + 2) % side.size()] - side[i]);
        clipBy(scratch, side[i], glm::normalize(winding < 0.0f ? -inward : inward));
      }
    }

    // Where the face, or its edge that leads along the normal, runs across the body's facing side.
    void addEdgePoints(const Query& query, const Face& face, const Touch& touch)
    {
      const auto edge = leadingEdge(face, touch.normal, detail::dedupeDistance);
      const auto& feature = query.body.feature(touch.normal);
      if (feature.size() < 3)
      {
        return;
      }

      const glm::vec3 across = glm::normalize(glm::cross(feature[1] - feature[0], feature[2] - feature[0]));
      const float facing = glm::dot(touch.normal, across);
      if (!(std::abs(facing) > 0.5f))
      {
        return;
      }

      auto& polygon = query.scratch.polygon;
      polygon.assign(face.corners.begin(), face.corners.end());
      if (edge && glm::distance((*edge)[0], (*edge)[1]) > detail::dedupeDistance)
      {
        polygon.assign(edge->begin(), edge->end());
      }
      clipToSide(query.scratch, feature, touch.normal);

      for (const auto& point : polygon)
      {
        const glm::vec3 on = point - touch.normal * (glm::dot(point - feature[0], across) / facing);
        addPoint(query, touch, on, glm::dot(point - on, touch.normal));
      }
    }
  }

  // witness is a point of the body's surface to stand in when its sides give none, or lie less deep.
  [[nodiscard]] Touch touchOf(const Query& query, const Face& face, const glm::vec3& normal, const float depth,
                              const glm::vec3& witness)
  {
    auto& points = query.scratch.points;
    Touch touch = startTouch(query, face, normal, depth);
    if (normal == face.normal)
    {
      addFacePoints(query, face, touch);
    }
    else
    {
      addEdgePoints(query, face, touch);
    }

    float deepest = std::numeric_limits<float>::lowest();
    for (size_t i = touch.first; i < points.size(); ++i)
    {
      deepest = std::max(deepest, points[i].depth);
    }
    if (!(deepest >= depth - detail::dedupeDistance))
    {
      addPoint(query, touch, witness, depth);
    }

    touch.count = points.size() - touch.first;

    return touch;
  }
}
