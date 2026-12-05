#include "ContactManifold.h"
#include "ManifoldInternal.h"
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace collisions {
  namespace detail {
    [[nodiscard]] glm::vec3 centroidOf(const std::span<const glm::vec3> points)
    {
      glm::vec3 sum{ 0 };

      for (const auto& point : points)
      {
        sum += point;
      }

      return sum / static_cast<float>(points.size());
    }

    [[nodiscard]] bool containsNear(const std::vector<glm::vec3>& points, const glm::vec3& point)
    {
      return std::ranges::any_of(points, [&point](const glm::vec3& existing) {
        return glm::distance(existing, point) < dedupeDistance;
      });
    }

    [[nodiscard]] glm::vec3 closestPointOnSegment(const glm::vec3& p, const glm::vec3& a, const glm::vec3& b)
    {
      const glm::vec3 ab = b - a;

      return a + ab * std::clamp(glm::dot(p - a, ab) / glm::dot(ab, ab), 0.0f, 1.0f);
    }

    // The deepest candidate, then repeatedly the one furthest from everything chosen so far.
    [[nodiscard]] std::vector<glm::vec3> spreadOut(const std::vector<Candidate>& candidates, const size_t maxPoints)
    {
      std::vector<glm::vec3> chosen;
      chosen.reserve(std::min(candidates.size(), maxPoints));

      if (candidates.size() <= maxPoints)
      {
        for (const auto& candidate : candidates)
        {
          chosen.push_back(candidate.point);
        }

        return chosen;
      }

      size_t deepest = 0;
      for (size_t i = 1; i < candidates.size(); ++i)
      {
        if (candidates[i].depth > candidates[deepest].depth)
        {
          deepest = i;
        }
      }

      chosen.push_back(candidates[deepest].point);

      while (chosen.size() < maxPoints)
      {
        size_t best = 0;
        float bestSeparation = -1.0f;

        for (size_t i = 0; i < candidates.size(); ++i)
        {
          float separation = std::numeric_limits<float>::max();
          for (const auto& picked : chosen)
          {
            separation = std::min(separation, glm::distance(candidates[i].point, picked));
          }

          if (separation > bestSeparation)
          {
            bestSeparation = separation;
            best = i;
          }
        }

        chosen.push_back(candidates[best].point);
      }

      return chosen;
    }
  }

  using detail::Candidate;
  using detail::centroidOf;
  using detail::closestPointOnSegment;
  using detail::clipToPolygon;
  using detail::containsNear;
  using detail::dedupeDistance;
  using detail::segmentEpsilon;
  using detail::spreadOut;

  namespace {
    // A reference polygon thinner than this fraction of its squared radius has no usable edge planes.
    constexpr float minPolygonAreaRatio = 1e-5f;

    // Two lines side by side count as parallel within about a degree, the same 2% the round features take as flush.
    // The same fraction of their shared length bounds how far a tilt that small can carry one line off the other.
    constexpr float parallelSine = 0.02f;

    [[nodiscard]] float featureEpsilon(const std::span<const glm::vec3> vertices)
    {
      glm::vec3 low = vertices.front();
      glm::vec3 high = vertices.front();

      for (const auto& vertex : vertices)
      {
        low = glm::min(low, vertex);
        high = glm::max(high, vertex);
      }

      const glm::vec3 half = (high - low) * 0.5f;

      return 1e-3f * std::max({ half.x, half.y, half.z, 1.0f });
    }

    // Counter-clockwise about normal, so an edge's inward side is cross(normal, edge).
    [[nodiscard]] std::vector<glm::vec3> orderedPolygon(const std::span<const glm::vec3> feature,
                                                        const glm::vec3& normal)
    {
      std::vector<glm::vec3> unique;
      for (const auto& point : feature)
      {
        if (!containsNear(unique, point))
        {
          unique.push_back(point);
        }
      }

      if (unique.size() < 3)
      {
        return unique;
      }

      const glm::vec3 center = centroidOf(unique);
      const glm::vec3 seed = std::fabs(normal.x) < 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
      const glm::vec3 u = glm::normalize(glm::cross(normal, seed));
      const glm::vec3 v = glm::cross(normal, u);

      std::vector<std::pair<float, glm::vec3>> keyed;
      keyed.reserve(unique.size());
      for (const auto& point : unique)
      {
        const glm::vec3 offset = point - center;
        keyed.emplace_back(std::atan2(glm::dot(offset, v), glm::dot(offset, u)), point);
      }

      std::stable_sort(keyed.begin(), keyed.end(), [](const auto& first, const auto& second) {
        return first.first < second.first;
      });

      std::vector<glm::vec3> ordered;
      ordered.reserve(keyed.size());
      for (const auto& entry : keyed)
      {
        ordered.push_back(entry.second);
      }

      return ordered;
    }

    [[nodiscard]] bool hasUsableArea(const std::vector<glm::vec3>& polygon, const glm::vec3& normal)
    {
      if (polygon.size() < 3)
      {
        return false;
      }

      const glm::vec3 center = centroidOf(polygon);

      float doubleArea = 0.0f;
      float radiusSquared = 0.0f;
      for (size_t i = 0; i < polygon.size(); ++i)
      {
        const glm::vec3 current = polygon[i] - center;
        const glm::vec3 next = polygon[(i + 1) % polygon.size()] - center;

        doubleArea += glm::dot(glm::cross(current, next), normal);
        radiusSquared = std::max(radiusSquared, glm::dot(current, current));
      }

      return doubleArea * 0.5f > minPolygonAreaRatio * radiusSquared;
    }

    // Both segments longer than a point.
    [[nodiscard]] std::pair<glm::vec3, glm::vec3> closestOfProperSegments(const glm::vec3& p1, const glm::vec3& q1,
                                                                          const glm::vec3& p2, const glm::vec3& q2)
    {
      const glm::vec3 d1 = q1 - p1;
      const glm::vec3 d2 = q2 - p2;
      const glm::vec3 r = p1 - p2;
      const float a = glm::dot(d1, d1);
      const float e = glm::dot(d2, d2);
      const float f = glm::dot(d2, r);
      const float c = glm::dot(d1, r);
      const float b = glm::dot(d1, d2);
      const float denominator = a * e - b * b;

      float s = denominator > segmentEpsilon ? std::clamp((b * f - c * e) / denominator, 0.0f, 1.0f) : 0.0f;
      float t = (b * s + f) / e;

      if (t < 0.0f)
      {
        t = 0.0f;
        s = std::clamp(-c / a, 0.0f, 1.0f);
      }
      else if (t > 1.0f)
      {
        t = 1.0f;
        s = std::clamp((b - c) / a, 0.0f, 1.0f);
      }

      return { p1 + d1 * s, p2 + d2 * t };
    }

    // The nearest points of segments (p1, q1) and (p2, q2); either may be a single point.
    [[nodiscard]] std::pair<glm::vec3, glm::vec3> closestSegmentPoints(const glm::vec3& p1, const glm::vec3& q1,
                                                                       const glm::vec3& p2, const glm::vec3& q2)
    {
      const bool firstIsPoint = glm::dot(q1 - p1, q1 - p1) <= segmentEpsilon;
      const bool secondIsPoint = glm::dot(q2 - p2, q2 - p2) <= segmentEpsilon;

      if (firstIsPoint && secondIsPoint)
      {
        return { p1, p2 };
      }

      if (firstIsPoint)
      {
        return { p1, closestPointOnSegment(p1, p2, q2) };
      }

      if (secondIsPoint)
      {
        return { closestPointOnSegment(p2, p1, q1), p2 };
      }

      return closestOfProperSegments(p1, q1, p2, q2);
    }

    // A feature with no area: its first point and the one furthest from it.
    [[nodiscard]] std::pair<glm::vec3, glm::vec3> segmentOf(const std::span<const glm::vec3> feature)
    {
      glm::vec3 farthest = feature.front();
      float farDistance = 0.0f;

      for (const auto& point : feature)
      {
        if (const float distance = glm::distance(point, feature.front()); distance > farDistance)
        {
          farDistance = distance;
          farthest = point;
        }
      }

      return { feature.front(), farthest };
    }

    [[nodiscard]] glm::vec3 midwayPoint(const std::span<const glm::vec3> featureA,
                                        const std::span<const glm::vec3> featureB)
    {
      const auto [startA, endA] = segmentOf(featureA);
      const auto [startB, endB] = segmentOf(featureB);
      const auto [closestA, closestB] = closestSegmentPoints(startA, endA, startB, endB);

      return (closestA + closestB) * 0.5f;
    }

    // The two ends of a feature that is a straight line of points, or nothing when it is a point or has width.
    [[nodiscard]] std::optional<std::pair<glm::vec3, glm::vec3>> lineEnds(const std::span<const glm::vec3> feature)
    {
      const auto farthestFrom = [&feature](const glm::vec3& from) {
        return *std::ranges::max_element(feature, [&from](const glm::vec3& a, const glm::vec3& b) {
          return glm::distance(a, from) < glm::distance(b, from);
        });
      };

      const glm::vec3 start = farthestFrom(feature.front());
      const glm::vec3 end = farthestFrom(start);
      const float length = glm::distance(start, end);
      if (length <= dedupeDistance)
      {
        return std::nullopt;
      }

      const bool straight = std::ranges::all_of(feature, [&](const glm::vec3& point) {
        return glm::distance(point, closestPointOnSegment(point, start, end)) <= 1e-3f * std::max(length, 1.0f);
      });

      return straight ? std::optional(std::pair{ start, end }) : std::nullopt;
    }

    // The ends of the stretch two near-parallel line features share, on the reference line's contact plane; empty
    // when either is not a line, they cross, or they do not overlap along their length.
    [[nodiscard]] std::vector<glm::vec3> parallelOverlap(const std::span<const glm::vec3> reference,
                                                         const std::span<const glm::vec3> incident,
                                                         const glm::vec3& normal)
    {
      const auto referenceEnds = lineEnds(reference);
      const auto incidentEnds = lineEnds(incident);
      if (!referenceEnds || !incidentEnds)
      {
        return {};
      }

      const glm::vec3 origin = referenceEnds->first;
      const glm::vec3 referenceSpan = referenceEnds->second - origin;
      const glm::vec3 incidentSpan = incidentEnds->second - incidentEnds->first;
      const glm::vec3 direction = glm::normalize(referenceSpan);
      if (glm::length(glm::cross(direction, incidentSpan)) > parallelSine * glm::length(incidentSpan))
      {
        return {};
      }

      const float incidentLow = glm::dot(incidentEnds->first - origin, direction);
      const float incidentHigh = glm::dot(incidentEnds->second - origin, direction);
      const float low = std::max(0.0f, std::min(incidentLow, incidentHigh));
      const float high = std::min(glm::length(referenceSpan), std::max(incidentLow, incidentHigh));
      if (high - low <= dedupeDistance)
      {
        return {};
      }

      // Side by side in the contact plane, not just parallel: a line shifted sideways is not held along its length.
      const float middle = (low + high) * 0.5f;
      const glm::vec3 incidentMiddle = incidentEnds->first +
                                       incidentSpan * ((middle - incidentLow) / (incidentHigh - incidentLow));
      glm::vec3 sideways = incidentMiddle - (origin + direction * middle);
      sideways -= normal * glm::dot(sideways, normal);
      if (glm::length(sideways) > parallelSine * (high - low))
      {
        return {};
      }

      const glm::vec3 planePoint = origin + referenceSpan * 0.5f;
      std::vector<glm::vec3> ends;
      for (const float along : { low, high })
      {
        const glm::vec3 point = origin + direction * along;
        ends.push_back(point - normal * glm::dot(point - planePoint, normal));
      }

      return ends;
    }
  }

  namespace detail {
    std::vector<glm::vec3> clipAgainstPlane(const std::vector<glm::vec3>& input, const glm::vec3& origin,
                                            const glm::vec3& inward, const float tolerance)
    {
      std::vector<glm::vec3> output;

      for (size_t i = 0; i < input.size(); ++i)
      {
        const glm::vec3& current = input[i];
        const glm::vec3& previous = input[(i + input.size() - 1) % input.size()];

        const float currentDistance = glm::dot(inward, current - origin) + tolerance;
        const float previousDistance = glm::dot(inward, previous - origin) + tolerance;
        const bool currentInside = currentDistance >= 0.0f;
        const bool previousInside = previousDistance >= 0.0f;

        if (currentInside != previousInside)
        {
          const float t = previousDistance / (previousDistance - currentDistance);
          output.push_back(previous + (current - previous) * t);
        }

        if (currentInside)
        {
          output.push_back(current);
        }
      }

      return output;
    }

    std::vector<glm::vec3> clipToPolygon(std::vector<glm::vec3> subject, const std::vector<glm::vec3>& polygon,
                                         const glm::vec3& normal)
    {
      // An edge lying on a side plane is that plane's to within the float rounding of the coordinates, so a point
      // this close counts as inside rather than splitting the edge at a crossing that is only noise.
      float magnitude = 1.0f;
      for (const auto& corner : polygon)
      {
        magnitude = std::max({ magnitude, std::fabs(corner.x), std::fabs(corner.y), std::fabs(corner.z) });
      }
      const float tolerance = coincidentUlps * std::numeric_limits<float>::epsilon() * magnitude;

      for (size_t i = 0; i < polygon.size() && !subject.empty(); ++i)
      {
        const glm::vec3 edge = polygon[(i + 1) % polygon.size()] - polygon[i];
        const float length = glm::length(edge);

        if (length < dedupeDistance)
        {
          continue;
        }

        subject = clipAgainstPlane(subject, polygon[i], glm::cross(normal, edge / length), tolerance);
      }

      return subject;
    }
  }

  std::vector<glm::vec3> touchingFeature(const std::span<const glm::vec3> vertices, const glm::vec3& direction)
  {
    if (vertices.empty())
    {
      return {};
    }

    return touchingFeature(vertices, direction, featureEpsilon(vertices));
  }

  std::vector<glm::vec3> touchingFeature(const std::span<const glm::vec3> vertices, const glm::vec3& direction,
                                         const float epsilon)
  {
    if (vertices.empty())
    {
      return {};
    }

    float extreme = std::numeric_limits<float>::lowest();
    for (const auto& vertex : vertices)
    {
      extreme = std::max(extreme, glm::dot(vertex, direction));
    }

    std::vector<glm::vec3> selected;
    for (const auto& vertex : vertices)
    {
      if (glm::dot(vertex, direction) >= extreme - epsilon)
      {
        selected.push_back(vertex);
      }
    }

    return selected;
  }

  std::vector<glm::vec3> clipManifold(const std::span<const glm::vec3> featureA,
                                      const std::span<const glm::vec3> featureB,
                                      const glm::vec3& normal, const size_t maxPoints)
  {
    if (featureA.empty() || featureB.empty())
    {
      const auto& present = featureA.empty() ? featureB : featureA;

      return std::vector<glm::vec3>(present.begin(), present.end());
    }

    const bool aIsReference = featureA.size() >= featureB.size();
    const auto reference = aIsReference ? featureA : featureB;
    const auto incident = aIsReference ? featureB : featureA;

    const auto polygon = orderedPolygon(reference, normal);
    if (!hasUsableArea(polygon, normal))
    {
      if (maxPoints >= 2)
      {
        if (auto overlap = parallelOverlap(reference, incident, normal); !overlap.empty())
        {
          return overlap;
        }
      }

      return { midwayPoint(featureA, featureB) };
    }

    // Sutherland-Hodgman walks the subject as a loop, so it needs the incident feature in order around its
    // face too; a box's touching vertices come out crossed.
    auto clipped = clipToPolygon(orderedPolygon(incident, normal), polygon, normal);
    if (clipped.empty())
    {
      clipped.assign(incident.begin(), incident.end());
    }

    const glm::vec3 planePoint = centroidOf(polygon);
    const glm::vec3 outward = aIsReference ? normal : -normal;

    std::vector<Candidate> candidates;
    std::vector<glm::vec3> projectedPoints;
    for (const auto& point : clipped)
    {
      const glm::vec3 projected = point - normal * glm::dot(point - planePoint, normal);

      if (!containsNear(projectedPoints, projected))
      {
        projectedPoints.push_back(projected);
        candidates.push_back({ projected, -glm::dot(point - planePoint, outward) });
      }
    }

    return spreadOut(candidates, std::max<size_t>(maxPoints, 1));
  }
}
