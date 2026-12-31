#include "TerrainCast.h"
#include "QueryInternal.h"
#include "../collisions/TerrainContact.h"
#include <objects/components/Transform.h>
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/Terrain.h>
#include <terrain/TerrainSampling.h>
#include <terrain/TerrainTypes.h>
#include <terrain/TerrainVolume.h>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/vector_relational.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace queryDetail {
  namespace {
    // The march steps between these many voxels, by the shape's thinnest half extent, where the ground may be near.
    constexpr float finestStepVoxels = 0.125f;
    constexpr float widestStepVoxels = 0.25f;
    constexpr int maxTerrainSteps = 16384;
    constexpr float touchTolerance = 1e-3f;
    constexpr int maxBisections = 24;
    // Short of a voxel, so the contacts are read where the probe stands rather than traced ahead.
    constexpr float contactReach = 0.1f;
    // In bands: past this a sphere's center can read saturated while its surface is in the ground, as for
    // overlapSphere, so it is cast by points on its surface instead.
    constexpr float wideSphereReach = 0.75f;
    constexpr size_t fewestSurfacePoints = 32;
    constexpr size_t mostSurfacePoints = 4096;
    // Widens the samples read around the shape, to cover rounding. In voxels.
    constexpr float sampleSlack = 1e-3f;

    [[nodiscard]] bool chunkReaches(const terrain::TerrainChunk& chunk, const glm::ivec3& low, const glm::ivec3& high,
                                    const int16_t bar)
    {
      if (chunk.isUniform())
      {
        return chunk.distances().front() >= bar;
      }

      for (int z = low.z; z <= high.z; ++z)
      {
        for (int y = low.y; y <= high.y; ++y)
        {
          for (int x = low.x; x <= high.x; ++x)
          {
            if (chunk.distances()[terrain::sampleIndex(x, y, z)] < bar)
            {
              return false;
            }
          }
        }
      }

      return true;
    }

    // The stretch of the cast along which the probe can be near any of the terrain's ground.
    [[nodiscard]] std::optional<Span> groundSpan(const ShapeProbe& probe, const terrain::TerrainVolume& volume,
                                                 const Transform& transform, const glm::vec3& dir,
                                                 const float maxDistance)
    {
      const float chunkLength = static_cast<float>(terrain::chunkSize) * volume.voxelSize();
      glm::vec3 low(std::numeric_limits<float>::max());
      glm::vec3 high(std::numeric_limits<float>::lowest());
      for (const auto& [coord, chunk] : volume.chunks())
      {
        if (chunk && !chunk->isAir())
        {
          const glm::vec3 corner = glm::vec3(coord.x, coord.y, coord.z) * chunkLength;
          low = glm::min(low, corner);
          high = glm::max(high, corner + chunkLength);
        }
      }

      if (!(low.x <= high.x))
      {
        return std::nullopt;
      }

      const float grow = glm::length(probe.halfExtents()) + volume.voxelSize();
      const glm::quat inverse = glm::inverse(transform.getOrientation());

      return clipRay(inverse * (probe.center() - transform.getPosition()), inverse * dir, maxDistance, low - grow,
                     high + grow);
    }

    // Whether every sample from low to high is at least bar. A chunk that is not there is air.
    [[nodiscard]] bool samplesReach(const terrain::TerrainVolume& volume, const glm::ivec3& low,
                                    const glm::ivec3& high, const int16_t bar)
    {
      const auto first = terrain::chunkOfSample(low);
      const auto last = terrain::chunkOfSample(high);
      for (int z = first.z; z <= last.z; ++z)
      {
        for (int y = first.y; y <= last.y; ++y)
        {
          for (int x = first.x; x <= last.x; ++x)
          {
            const auto chunk = volume.chunk({ x, y, z });
            const glm::ivec3 origin = terrain::chunkOrigin({ x, y, z });
            if (chunk && !chunkReaches(*chunk, glm::max(low - origin, glm::ivec3(0)),
                                       glm::min(high - origin, glm::ivec3(terrain::chunkSize - 1)), bar))
            {
              return false;
            }
          }
        }
      }

      return true;
    }

    // samplesReach over only the samples outside provenFirst to provenLast, so a large shape reads each step just
    // what it has newly moved over.
    [[nodiscard]] bool newSamplesReach(const terrain::TerrainVolume& volume, glm::ivec3 first, glm::ivec3 last,
                                       const glm::ivec3& provenFirst, const glm::ivec3& provenLast, const int16_t bar)
    {
      const auto reach = [&](const glm::ivec3& low, const glm::ivec3& high)
      {
        return volume.isAirWithin({ low, high + 1 }) || samplesReach(volume, low, high, bar);
      };

      // Cuts away the slabs outside the proven box, an axis at a time.
      for (int axis = 0; axis < 3 && glm::all(glm::lessThanEqual(first, last)); ++axis)
      {
        if (first[axis] < provenFirst[axis])
        {
          glm::ivec3 end = last;
          end[axis] = std::min(last[axis], provenFirst[axis] - 1);
          if (!reach(first, end))
          {
            return false;
          }
          first[axis] = end[axis] + 1;
        }
        if (last[axis] > provenLast[axis] && first[axis] <= last[axis])
        {
          glm::ivec3 begin = first;
          begin[axis] = std::max(first[axis], provenLast[axis] + 1);
          if (!reach(begin, last))
          {
            return false;
          }
          last[axis] = begin[axis] - 1;
        }
      }

      return true;
    }

    // Points over the half of a sphere that faces dir, about spacing apart, relative to its center. A sphere first
    // meets ground with that half.
    [[nodiscard]] std::vector<glm::vec3> frontOfSphere(const glm::vec3& dir, const float radius, const float spacing)
    {
      const float wanted = std::ceil(2.0f * glm::pi<float>() * (radius / spacing) * (radius / spacing));
      const auto count = static_cast<size_t>(std::clamp(wanted, static_cast<float>(fewestSurfacePoints),
                                                        static_cast<float>(mostSurfacePoints)));
      const glm::vec3 reference = std::abs(dir.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
      const glm::vec3 side = glm::normalize(glm::cross(dir, reference));
      const glm::vec3 other = glm::cross(dir, side);
      const float turn = glm::pi<float>() * (3.0f - std::sqrt(5.0f));

      std::vector<glm::vec3> points{ dir * radius };
      points.reserve(count + 1);
      for (size_t i = 0; i < count; ++i)
      {
        const float along = 1.0f - (static_cast<float>(i) + 0.5f) / static_cast<float>(count);
        const float out = std::sqrt(1.0f - along * along);
        const float angle = turn * static_cast<float>(i);
        points.push_back(radius * (along * dir + out * (std::cos(angle) * side + std::sin(angle) * other)));
      }

      return points;
    }

    // The probe walking over one terrain. It skips ahead only past samples that prove nothing there can overlap, never
    // by the field's distance, which beside a cliff reads saturated air two samples from the wall.
    class TerrainMarch {
    public:
      TerrainMarch(ShapeProbe& probe, const std::shared_ptr<Collider>& collider, const Transform& transform,
                   const terrain::TerrainVolume& volume, const glm::vec3& dir);

      [[nodiscard]] std::optional<ShapeContact> walk(const Span& span);

    private:
      // Whether nothing can overlap between the two distances along the cast.
      [[nodiscard]] bool clear(float from, float to);

      [[nodiscard]] bool overlaps(float distance);

      // The first overlapping distance between one that is clear and one that is not.
      [[nodiscard]] float bisect(float clearAt, float touching);

      [[nodiscard]] ShapeContact touch(float distance);

      [[nodiscard]] ShapeContact sphereTouch(float distance);

      [[nodiscard]] ShapeContact contactTouch(float distance);

      // The surface point deepest in the ground with the sphere at the terrain-local center, if one is near it.
      [[nodiscard]] std::optional<glm::vec3> deepestPoint(const glm::vec3& center);

      ShapeProbe& m_probe;
      const std::shared_ptr<Collider>& m_collider;
      const Transform& m_transform;
      const terrain::TerrainVolume& m_volume;
      terrain::Sampler m_sampler;
      terrain::SampleBox m_occupied;
      glm::vec3 m_dir;
      glm::vec3 m_origin{ 0 };
      glm::vec3 m_localDir{ 0 };
      // Around the center, in the terrain's space, of what the overlap test reads: no sample there below m_bar means
      // no overlap.
      glm::vec3 m_half{ 0 };
      int16_t m_bar = 0;
      // The samples last found to reach m_bar; none to begin with.
      glm::ivec3 m_provenFirst{ 1 };
      glm::ivec3 m_provenLast{ 0 };
      float m_fineStep = 0.0f;
      // Set only for a wide sphere.
      std::vector<glm::vec3> m_surface;
    };

    TerrainMarch::TerrainMarch(ShapeProbe& probe, const std::shared_ptr<Collider>& collider,
                               const Transform& transform, const terrain::TerrainVolume& volume, const glm::vec3& dir)
      : m_probe(probe),
        m_collider(collider),
        m_transform(transform),
        m_volume(volume),
        m_sampler(volume),
        m_occupied(volume.occupiedBounds()),
        m_dir(dir)
    {
      const glm::quat inverse = glm::inverse(transform.getOrientation());
      m_origin = inverse * (probe.center() - transform.getPosition());
      m_localDir = inverse * dir;

      const float voxelSize = volume.voxelSize();
      const glm::vec3& half = probe.halfExtents();
      m_fineStep = std::clamp(std::min({ half.x, half.y, half.z }), finestStepVoxels * voxelSize,
                              widestStepVoxels * voxelSize);

      glm::vec3 read = half;
      if (probe.kind() == QueryShape::Kind::capsule)
      {
        // The test reads along the capsule's segment, for ground within the radius.
        read = glm::max(half - probe.radius(), glm::vec3(0));
        m_bar = terrain::encodeDistance(probe.radius() / voxelSize);
      }
      else if (probe.kind() == QueryShape::Kind::sphere)
      {
        if (probe.radius() < wideSphereReach * terrain::bandVoxels * voxelSize)
        {
          read = glm::vec3(0);
          m_bar = terrain::airDistance;
        }
        else
        {
          m_surface = frontOfSphere(m_localDir, probe.radius(), 0.5f * voxelSize);
        }
      }

      const glm::mat3 turn = glm::mat3_cast(inverse);
      m_half = glm::abs(turn[0]) * read.x + glm::abs(turn[1]) * read.y + glm::abs(turn[2]) * read.z;
    }

    bool TerrainMarch::clear(const float from, const float to)
    {
      const glm::vec3 a = m_origin + m_localDir * from;
      const glm::vec3 b = m_origin + m_localDir * to;
      const float voxelSize = m_volume.voxelSize();
      const auto within = [&](const glm::vec3& low, const glm::vec3& high, const int16_t bar,
                              glm::ivec3& provenFirst, glm::ivec3& provenLast)
      {
        // Held to the occupied samples, past which all is air.
        const glm::vec3 first = glm::max(glm::floor(low / voxelSize - sampleSlack), glm::vec3(m_occupied.min));
        const glm::vec3 last = glm::min(glm::floor(high / voxelSize + sampleSlack) + 1.0f, glm::vec3(m_occupied.max));
        if (glm::any(glm::greaterThan(first, last)))
        {
          return true;
        }
        if (!newSamplesReach(m_volume, glm::ivec3(first), glm::ivec3(last), provenFirst, provenLast, bar))
        {
          return false;
        }
        provenFirst = glm::ivec3(first);
        provenLast = glm::ivec3(last);

        return true;
      };

      if (!within(glm::min(a, b) - m_half, glm::max(a, b) + m_half, m_bar, m_provenFirst, m_provenLast))
      {
        return false;
      }

      // A wide sphere is also tested as overlapSphere tests it, at its center.
      glm::ivec3 noneFirst{ 1 };
      glm::ivec3 noneLast{ 0 };

      return m_surface.empty() || within(glm::min(a, b), glm::max(a, b), terrain::airDistance, noneFirst, noneLast);
    }

    std::optional<glm::vec3> TerrainMarch::deepestPoint(const glm::vec3& center)
    {
      std::optional<glm::vec3> deepest;
      float least = 0.5f;
      for (const auto& offset : m_surface)
      {
        if (const float distance = m_sampler.distance(center + offset); distance < least)
        {
          least = distance;
          deepest = center + offset;
        }
      }

      return deepest;
    }

    bool TerrainMarch::overlaps(const float distance)
    {
      const glm::vec3 center = m_probe.center() + m_dir * distance;
      if (m_probe.kind() != QueryShape::Kind::sphere)
      {
        m_probe.moveTo(center);

        return collisions::intersectsTerrain(*m_probe.collider(), static_cast<Terrain&>(*m_collider));
      }

      const glm::vec3 local = m_origin + m_localDir * distance;

      return std::ranges::any_of(m_surface, [&](const glm::vec3& offset)
             {
               return m_sampler.distance(local + offset) < 0.0f;
             }) ||
             sphereOverlapsCollider(m_collider, m_transform, center, m_probe.radius());
    }

    float TerrainMarch::bisect(float clearAt, float touching)
    {
      for (int i = 0; i < maxBisections && touching - clearAt > touchTolerance; ++i)
      {
        const float middle = 0.5f * (clearAt + touching);
        (overlaps(middle) ? touching : clearAt) = middle;
      }

      return touching;
    }

    // Reads the field's gradient where the sphere's surface is in the ground, or at its center.
    ShapeContact TerrainMarch::sphereTouch(const float distance)
    {
      const glm::vec3 center = m_probe.center() + m_dir * distance;
      const glm::vec3 local = m_origin + m_localDir * distance;
      const auto surface = deepestPoint(local);
      const glm::vec3 normal = m_transform.getOrientation() * m_sampler.gradient(surface.value_or(local));
      const float length = glm::length(normal);
      if (!(length > 0.0f) || glm::dot(normal, m_dir) > 0.0f)
      {
        return { center + m_dir * m_probe.radius(), -m_dir, distance };
      }

      const glm::vec3 unit = normal / length;
      const glm::vec3 point = surface ? m_transform.getPosition() + m_transform.getOrientation() * *surface
                                      : center - unit * m_probe.radius();

      return { point, unit, distance };
    }

    // The terrain contact of a box or capsule that faces the cast most.
    ShapeContact TerrainMarch::contactTouch(const float distance)
    {
      m_probe.moveTo(m_probe.center() + m_dir * distance);
      ShapeContact result{ m_probe.collider()->findFurthestPoint(m_dir), -m_dir, distance };
      float facing = 0.0f;
      auto& terrain = static_cast<Terrain&>(*m_collider);
      for (const auto& contact : collisions::findTerrainContacts(*m_probe.collider(), terrain, m_dir * contactReach))
      {
        if (const float closing = -glm::dot(m_dir, contact.normal()); closing > facing)
        {
          facing = closing;
          result.point = contact.point;
          result.normal = contact.normal();
        }
      }

      return result;
    }

    ShapeContact TerrainMarch::touch(const float distance)
    {
      return m_probe.kind() == QueryShape::Kind::sphere ? sphereTouch(distance) : contactTouch(distance);
    }

    std::optional<ShapeContact> TerrainMarch::walk(const Span& span)
    {
      // castShape asked overlapSphere's question of the start; a wide sphere's surface can say more.
      if (!m_surface.empty() && overlaps(0.0f))
      {
        return ShapeContact{ m_probe.center(), -m_dir, 0.0f };
      }

      // Nothing overlaps at `at`: it is outside the ground's box, proven clear or tested.
      float at = span.enter;
      for (int step = 0; step < maxTerrainSteps && at < span.exit; ++step)
      {
        float next = std::min(at + m_volume.voxelSize(), span.exit);
        if (!clear(at, next))
        {
          next = std::min(at + m_fineStep, span.exit);
          if (overlaps(next))
          {
            return touch(bisect(at, next));
          }
        }
        at = next;
      }

      return std::nullopt;
    }
  }

  // Terrain has no surface to sweep against, so the shape is walked along the cast and the first step found inside
  // the ground is bisected. It asks what an overlap asks.
  std::optional<ShapeContact> castAtTerrain(ShapeProbe& probe, const std::shared_ptr<Collider>& collider,
                                            const Transform& transform, const glm::vec3& dir, const float maxDistance)
  {
    const auto& terrain = static_cast<const Terrain&>(*collider);
    const auto volume = terrain.volume();
    if (!volume || !terrain.getCollisionEnabled())
    {
      return std::nullopt;
    }

    const auto span = groundSpan(probe, *volume, transform, dir, maxDistance);
    if (!span)
    {
      return std::nullopt;
    }

    return TerrainMarch(probe, collider, transform, *volume, dir).walk(*span);
  }
}
