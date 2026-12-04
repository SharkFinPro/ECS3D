#include "TerrainContactInternal.h"
#include "FaceManifold.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "terrain/TerrainSampling.h"
#include "terrain/TerrainVolume.h"
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/trigonometric.hpp>
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace collisions::detail {
  namespace {
    // The normal is refined this many times from the lowest point toward the ground, so on smooth ground the line or
    // cap the points are taken on is the one that is really lowest.
    constexpr int supportIterations = 3;

    constexpr float settledCosine = 0.99999f;

    // A count of segments is rounded up only past this much of one, as in the polytope path.
    constexpr float spanSlack = 1e-3f;

    constexpr size_t maxLineSegments = 127;

    constexpr size_t maxCapPoints = 256;

    constexpr size_t minRingPoints = 6;

    constexpr float spacingGrowth = 1.25f;

    constexpr int spacingLevels = 64;

    constexpr int rimTraceSamples = 8;

    std::pair<glm::vec3, glm::vec3> basisOf(const glm::vec3& axis)
    {
      const auto least = std::abs(axis.x) <= std::abs(axis.y) && std::abs(axis.x) <= std::abs(axis.z)
                           ? glm::vec3(1, 0, 0)
                           : (std::abs(axis.y) <= std::abs(axis.z) ? glm::vec3(0, 1, 0) : glm::vec3(0, 0, 1));
      const auto first = glm::normalize(glm::cross(axis, least));

      return { first, glm::cross(axis, first) };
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

    [[nodiscard]] size_t ringPoints(const float radius, const float spacing)
    {
      return std::max(minRingPoints, static_cast<size_t>(std::ceil(glm::two_pi<float>() * radius / spacing -
                                                                    spanSlack)));
    }

    [[nodiscard]] size_t ringCount(const float radius, const float spacing)
    {
      return std::max<size_t>(1, static_cast<size_t>(std::ceil(radius / spacing - spanSlack)));
    }

    [[nodiscard]] size_t capPointCount(const float radius, const float spacing)
    {
      const size_t rings = ringCount(radius, spacing);

      size_t count = 1;
      for (size_t ring = 1; ring <= rings; ++ring)
      {
        count += ringPoints(radius * static_cast<float>(ring) / static_cast<float>(rings), spacing);
      }

      return count;
    }

    // The cap's center, then rings out to its rim, at the finest spacing from a voxel up that keeps to the budget.
    void appendCap(const glm::vec3& capCenter, const CylinderSupport& support, const float voxelSize,
                   std::vector<glm::vec3>& points)
    {
      float spacing = voxelSize;
      for (int level = 0; level < spacingLevels && capPointCount(support.radius, spacing) > maxCapPoints; ++level)
      {
        spacing *= spacingGrowth;
      }

      const auto [first, second] = basisOf(support.axis);
      const size_t rings = ringCount(support.radius, spacing);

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
  }

  bool cylinderStandsOnCap(const CylinderSupport& support, const glm::vec3& down)
  {
    const auto sideways = down - glm::dot(down, support.axis) * support.axis;

    return 2.0f * support.radius * glm::length(sideways) <= contactMargin;
  }

  std::vector<glm::vec3> cylinderQueryPoints(CylinderCollider& cylinder, const TerrainGround& ground,
                                             terrain::Sampler& sampler, const glm::vec3& offset)
  {
    const CylinderSupport support = cylinder.getWorldSupport();
    const float voxelSize = ground.volume->voxelSize();
    const auto down = downwardOf(support, ground, sampler, offset);

    const float along = glm::dot(down, support.axis);
    const auto sideways = down - along * support.axis;
    const float sidewaysLength = glm::length(sideways);
    const auto radial = sidewaysLength > 1e-6f ? sideways / sidewaysLength : basisOf(support.axis).first;

    const float length = 2.0f * support.halfHeight;
    const auto segments = std::clamp(static_cast<size_t>(std::ceil(length / voxelSize - spanSlack)), size_t(1),
                                     maxLineSegments);

    std::vector<glm::vec3> points;
    const auto lineStart = support.center + radial * support.radius - support.axis * support.halfHeight;
    for (size_t i = 0; i <= segments; ++i)
    {
      points.push_back(lineStart + support.axis * (length * static_cast<float>(i) / static_cast<float>(segments)));
    }

    if (cylinderStandsOnCap(support, down))
    {
      appendCap(support.center + (along >= 0.0f ? support.halfHeight : -support.halfHeight) * support.axis, support,
                voxelSize, points);
    }

    return points;
  }

  std::vector<glm::vec3> cylinderRimPoints(CylinderCollider& cylinder)
  {
    const CylinderSupport support = cylinder.getWorldSupport();
    const auto [first, second] = basisOf(support.axis);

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

  size_t cylinderManifoldPoints(CylinderCollider& cylinder, const glm::vec3& normal)
  {
    return cylinderStandsOnCap(cylinder.getWorldSupport(), -normal) ? 4 : 2;
  }
}
