#include "TerrainContactInternal.h"
#include "FaceManifold.h"
#include "Polytope.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "terrain/TerrainSampling.h"
#include "terrain/TerrainVolume.h"
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/trigonometric.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

namespace collisions::detail {
  namespace {
    // The normal is refined this many times from the lowest point toward the ground, so on smooth ground the line or
    // cap the points are taken on is the one that is really lowest.
    constexpr int supportIterations = 3;

    constexpr float settledCosine = 0.99999f;

    // A count of segments is rounded up only past this much of one, as in the polytope path.
    constexpr float spanSlack = 1e-3f;

    constexpr float maxLineSegments = 127.0f;

    constexpr float minRingPoints = 6.0f;

    constexpr float maxCapRings = 7.0f;

    // Lines round the side, the lowest one included: at least this many so a wall beside the cylinder is seen, at
    // most this many however wide it is.
    constexpr float minSideLines = 8.0f;

    constexpr float maxSideLines = 64.0f;

    constexpr float spacingGrowth = 1.25f;

    constexpr int spacingLevels = 64;

    constexpr int rimTraceSamples = 8;

    // A cap counts as facing the ground only within this sine of tilt, however small it is.
    constexpr float maxCapTilt = 0.5f;

    // A count from a float that may be huge or not a number, held to [low, high].
    [[nodiscard]] size_t countOf(const float value, const float low, const float high)
    {
      return static_cast<size_t>(value >= low ? std::min(value, high) : low);
    }

    // The direction the cylinder is pushed into the ground along: opposite the ground's normal under its lowest
    // point, which is taken from straight down in terrain space and refined.
    [[nodiscard]] glm::vec3 downwardOf(const CylinderSupport& support, const TerrainGround& ground,
                                       terrain::Sampler& sampler, const glm::vec3& offset)
    {
      auto down = glm::normalize(ground.frame.rotation * glm::vec3(0, -1, 0));

      for (int i = 0; i < supportIterations; ++i)
      {
        const auto local = ground.frame.toLocal(support.furthestPoint(down) + offset);
        const auto surface = findSurface(sampler, local);
        if (!surface)
        {
          break;
        }

        const auto next = -(ground.frame.rotation * surface->normal);
        const bool settled = glm::dot(next, down) > settledCosine;
        down = next;
        if (settled)
        {
          break;
        }
      }

      return down;
    }

    // The tolerance is the ground margin, not isStandingOnCap's relative one: the cap's points only matter while all
    // of the cap is within the margin of the ground, which a wide cap tilted a few degrees is not.
    [[nodiscard]] bool standsOnCap(const CylinderSupport& support, const glm::vec3& down)
    {
      const auto sideways = glm::length(down - glm::dot(down, support.axis) * support.axis);

      return sideways <= maxCapTilt && 2.0f * support.radius * sideways <= contactMargin;
    }

    [[nodiscard]] size_t segmentsAlong(const float length, const float spacing)
    {
      return countOf(std::ceil(length / spacing - spanSlack), 1.0f, maxLineSegments);
    }

    [[nodiscard]] size_t ringsOf(const float radius, const float spacing)
    {
      return countOf(std::ceil(radius / spacing - spanSlack), 1.0f, maxCapRings);
    }

    [[nodiscard]] size_t ringPoints(const float radius, const float spacing)
    {
      return countOf(std::ceil(glm::two_pi<float>() * radius / spacing - spanSlack), minRingPoints, 1024.0f);
    }

    // The cap's center, then rings out to its rim, a voxel apart, or wider where that would pass maxCapRings rings.
    void appendCap(const glm::vec3& capCenter, const CylinderSupport& support, const float voxelSize,
                   std::vector<glm::vec3>& points)
    {
      const float spacing = std::max(voxelSize, support.radius / maxCapRings);
      const auto [first, second] = capBasisOf(support.axis);
      const size_t rings = ringsOf(support.radius, spacing);

      points.push_back(capCenter);
      for (size_t ring = 1; ring <= rings; ++ring)
      {
        const float radius = support.radius * static_cast<float>(ring) / static_cast<float>(rings);
        const size_t count = ringPoints(radius, spacing);
        for (size_t i = 0; i < count; ++i)
        {
          const float angle = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(count);
          points.push_back(capCenter + radius * (std::cos(angle) * first + std::sin(angle) * second));
        }
      }
    }

    [[nodiscard]] size_t capPointCount(const CylinderSupport& support, const float voxelSize)
    {
      const float spacing = std::max(voxelSize, support.radius / maxCapRings);
      const size_t rings = ringsOf(support.radius, spacing);

      size_t count = 1;
      for (size_t ring = 1; ring <= rings; ++ring)
      {
        count += ringPoints(support.radius * static_cast<float>(ring) / static_cast<float>(rings), spacing);
      }

      return count;
    }

    void appendLine(const CylinderSupport& support, const glm::vec3& direction, const size_t segments,
                    std::vector<glm::vec3>& points)
    {
      const float length = 2.0f * support.halfHeight;
      const auto start = support.center + direction * support.radius - support.axis * support.halfHeight;

      for (size_t i = 0; i <= segments; ++i)
      {
        points.push_back(start + support.axis * (length * static_cast<float>(i) / static_cast<float>(segments)));
      }
    }
  }

  CylinderPoints cylinderQueryPoints(CylinderCollider& cylinder, const TerrainGround& ground,
                                     terrain::Sampler& sampler, const glm::vec3& offset)
  {
    const CylinderSupport support = cylinder.getWorldSupport();
    const float voxelSize = ground.volume->voxelSize();
    const auto down = downwardOf(support, ground, sampler, offset);

    const float along = glm::dot(down, support.axis);
    const auto sideways = down - along * support.axis;
    const float sidewaysLength = glm::length(sideways);
    const auto radial = sidewaysLength > 1e-6f ? sideways / sidewaysLength : capBasisOf(support.axis).first;

    const float length = 2.0f * support.halfHeight;

    CylinderPoints result;
    appendLine(support, radial, segmentsAlong(length, voxelSize), result.points);

    result.onCap = standsOnCap(support, down);
    if (result.onCap)
    {
      appendCap(support.center + (along >= 0.0f ? support.halfHeight : -support.halfHeight) * support.axis, support,
                voxelSize, result.points);
    }

    result.lowest = result.points.size();

    // The other lines see walls and valleys the lowest one cannot. They share what is left of the budget, and a
    // wide or long cylinder coarsens their spacing rather than losing lines.
    const size_t left = maxTerrainQueryPoints > result.lowest ? maxTerrainQueryPoints - result.lowest : 0;
    float spacing = voxelSize;
    size_t lines = 0;
    size_t segments = 0;
    for (int level = 0; level < spacingLevels; ++level, spacing *= spacingGrowth)
    {
      lines = countOf(std::ceil(glm::two_pi<float>() * support.radius / spacing - spanSlack), minSideLines,
                      maxSideLines);
      segments = segmentsAlong(length, spacing);
      if ((lines - 1) * (segments + 1) <= left)
      {
        break;
      }
    }

    const auto across = glm::cross(support.axis, radial);
    for (size_t line = 1; line < lines; ++line)
    {
      const float angle = glm::two_pi<float>() * static_cast<float>(line) / static_cast<float>(lines);
      appendLine(support, std::cos(angle) * radial + std::sin(angle) * across, segments, result.points);
    }

    return result;
  }

  std::vector<glm::vec3> cylinderRimPoints(CylinderCollider& cylinder)
  {
    const CylinderSupport support = cylinder.getWorldSupport();
    const auto [first, second] = capBasisOf(support.axis);

    std::vector<glm::vec3> points;
    for (int cap = 0; cap < 2; ++cap)
    {
      const float side = cap == 0 ? -1.0f : 1.0f;
      const auto capCenter = support.center + side * support.halfHeight * support.axis;
      for (int i = 0; i < rimTraceSamples; ++i)
      {
        const float angle = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(rimTraceSamples);
        points.push_back(capCenter + support.radius * (std::cos(angle) * first + std::sin(angle) * second));
      }
    }

    return points;
  }
}
