#include "TerrainContact.h"
#include "FaceManifold.h"
#include "ManifoldInternal.h"
#include "TerrainContactInternal.h"
#include "objects/Object.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/Collider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "objects/components/collisions/Terrain.h"
#include "terrain/TerrainSampling.h"
#include "terrain/TerrainTypes.h"
#include "terrain/TerrainVolume.h"
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace collisions {
  namespace {
    // cos(15 degrees): normals closer than this count as one wall.
    constexpr float sameWallCosine = 0.9659258f;

    // The smallest depth a contact is reported with, so a point hovering within the margin still has a direction.
    constexpr float minimumContactDepth = 1e-6f;

    // Depths and ordering are compared at this resolution so float noise cannot pick which of equally deep points
    // along a capsule leads.
    constexpr float depthQuantum = 1e3f;

    constexpr float maxSampleCoordinate = 1e7f;

    constexpr int maxDeepSteps = 64;

    constexpr int maxTraceSteps = 256;

    // The least a trace advances in one step, in voxels, so grazing the ground still makes progress.
    constexpr float minTraceStep = 0.1f;

    constexpr int bisectionSteps = 24;

    // The sine of about six degrees: ground the sweep meets at less than this runs along it, so a trace goes past.
    constexpr float grazingSine = 0.1f;

    // In voxels: the longest step a trace takes past ground it runs along, whose clearance says nothing about what
    // is ahead. Half of the thinnest wall the lattice holds.
    constexpr float alongGroundStep = 0.5f;

    // The cosine of 45 degrees: ground tilted further than that from flat is a wall, as for the solver's supports.
    constexpr float wallTilt = 0.7071f;

    // A trilinear cell holding a crease reads a gradient shorter than one voxel per voxel, and its normal blends the
    // two walls.
    constexpr float reliableGradientLength = 0.9f;

    struct RoundShape {
      glm::vec3 start;
      glm::vec3 end;
      float radius;
      bool sphere;
    };

    using detail::findSurface;
    using detail::reachesAlong;
    using Surface = detail::TerrainSurface;
    using detail::TerrainCandidate;

    struct Setup : detail::TerrainGround {
      RoundShape shape;
    };

    struct CorePoint {
      Surface surface;
      glm::vec3 center;
      float centerDistance;
      TerrainCandidate candidate;
    };

    struct TerrainPoint {
      glm::vec3 point;
      float depth;
    };

    using Cluster = std::vector<TerrainCandidate>;

    [[nodiscard]] std::optional<RoundShape> roundShapeOf(Collider& collider)
    {
      if (collider.getColliderType() == ColliderType::capsuleCollider)
      {
        auto& capsule = dynamic_cast<CapsuleCollider&>(collider);
        const auto [start, end] = capsule.getSegment();

        return RoundShape{ start, end, capsule.getRadius(), false };
      }

      if (collider.getColliderType() == ColliderType::sphereCollider)
      {
        const auto center = collider.getPosition();

        return RoundShape{ center, center, dynamic_cast<SphereCollider&>(collider).getRadius(), true };
      }

      return std::nullopt;
    }

    [[nodiscard]] bool chunkHoldsGround(const terrain::TerrainVolume& volume, const terrain::ChunkCoord coord)
    {
      const auto chunk = volume.chunk(coord);

      return chunk && !chunk->isAir();
    }
  }

  namespace detail {
    std::optional<terrain::SampleBox> reachableSamples(const TerrainGround& ground, const glm::vec3& low,
                                                       const glm::vec3& high, const float reach)
    {
      const float voxelSize = ground.volume->voxelSize();

      glm::vec3 localLow(std::numeric_limits<float>::max());
      glm::vec3 localHigh(std::numeric_limits<float>::lowest());
      for (int corner = 0; corner < 8; ++corner)
      {
        const glm::vec3 world((corner & 1) != 0 ? high.x + reach : low.x - reach,
                              (corner & 2) != 0 ? high.y + reach : low.y - reach,
                              (corner & 4) != 0 ? high.z + reach : low.z - reach);
        const auto local = ground.frame.toLocal(world);
        localLow = glm::min(localLow, local);
        localHigh = glm::max(localHigh, local);
      }

      if (!std::isfinite(glm::dot(localLow, localLow) + glm::dot(localHigh, localHigh)))
      {
        return std::nullopt;
      }

      const auto toSamples = [voxelSize](const glm::vec3& local)
      {
        return glm::clamp(local / voxelSize, -maxSampleCoordinate, maxSampleCoordinate);
      };

      return terrain::SampleBox{ glm::ivec3(glm::floor(toSamples(localLow))),
                                 glm::ivec3(glm::ceil(toSamples(localHigh))) + 1 };
    }

    // Walks the chunks of the box, or the volume's own chunks when there are fewer, so a huge box costs no more than
    // the terrain holds.
    bool reachesGround(const TerrainGround& ground, const glm::vec3& low, const glm::vec3& high, const float reach)
    {
      const auto box = reachableSamples(ground, low, high, reach);
      if (!box || box->empty())
      {
        return false;
      }

      const auto first = terrain::chunkOfSample(box->min);
      const auto last = terrain::chunkOfSample(box->max - glm::ivec3(1));
      const auto& volume = *ground.volume;

      const int64_t inBox = static_cast<int64_t>(last.x - first.x + 1) * static_cast<int64_t>(last.y - first.y + 1) *
        static_cast<int64_t>(last.z - first.z + 1);

      if (inBox > static_cast<int64_t>(volume.chunks().size()))
      {
        return std::ranges::any_of(volume.chunks(), [&first, &last](const auto& entry)
        {
          const auto& coord = entry.first;

          return coord.x >= first.x && coord.x <= last.x && coord.y >= first.y && coord.y <= last.y &&
            coord.z >= first.z && coord.z <= last.z && entry.second && !entry.second->isAir();
        });
      }

      for (int32_t z = first.z; z <= last.z; ++z)
      {
        for (int32_t y = first.y; y <= last.y; ++y)
        {
          for (int32_t x = first.x; x <= last.x; ++x)
          {
            if (chunkHoldsGround(volume, { x, y, z }))
            {
              return true;
            }
          }
        }
      }

      return false;
    }

    std::optional<TerrainGround> prepareGround(Terrain& terrain)
    {
      if (!terrain.getCollisionEnabled() || terrain.getOwner() == nullptr)
      {
        return std::nullopt;
      }

      auto volume = terrain.volume();
      const auto transform = terrain.getOwner()->findComponent<Transform>(ComponentType::transform);
      if (!volume || !transform || !(volume->voxelSize() > 0.0f))
      {
        return std::nullopt;
      }

      const auto rotation = transform->getOrientation();

      return TerrainGround{ std::move(volume), { transform->getPosition(), rotation, glm::inverse(rotation) } };
    }
  }

  namespace {
    [[nodiscard]] std::optional<Setup> prepare(Collider& collider, Terrain& terrain, const glm::vec3& sweep)
    {
      const auto shape = roundShapeOf(collider);
      if (!shape)
      {
        return std::nullopt;
      }

      auto ground = detail::prepareGround(terrain);
      if (!ground)
      {
        return std::nullopt;
      }

      const auto low = glm::min(glm::min(shape->start, shape->end),
                                glm::min(shape->start + sweep, shape->end + sweep));
      const auto high = glm::max(glm::max(shape->start, shape->end),
                                 glm::max(shape->start + sweep, shape->end + sweep));
      const float reach = shape->radius + contactMargin + ground->volume->voxelSize();

      if (!detail::reachesGround(*ground, low, high, reach))
      {
        return std::nullopt;
      }

      return Setup{ std::move(*ground), *shape };
    }
  }

  namespace {
    // Whether the ground nearest at faces against direction. Ground with no gradient counts.
    [[nodiscard]] bool runsInto(terrain::Sampler& sampler, const glm::vec3& at, const glm::vec3& direction)
    {
      const auto gradient = sampler.gradient(at);
      const float length = glm::length(gradient);

      return !(length >= terrain::minGradientLength) || glm::dot(gradient, -direction) > grazingSine * length;
    }
  }

  namespace {
    // Whether a traced sphere within the contact margin of ground stops there, at ground facing the sweep. The first
    // place it sinks below deepest into other ground is kept in sunk, at fraction.
    [[nodiscard]] bool stopsOn(terrain::Sampler& sampler, const glm::vec3& at, const glm::vec3& direction,
                               const float clearance, const float fraction, float& deepest,
                               std::optional<float>& sunk)
    {
      if (runsInto(sampler, at, direction))
      {
        return true;
      }

      if (clearance < deepest)
      {
        sunk = fraction;
        deepest = std::numeric_limits<float>::lowest();
      }

      return false;
    }
  }

  namespace detail {
    // The ground surface nearest from, refined once: the first estimate runs along the gradient at from, the second
    // along the gradient at that estimate.
    std::optional<TerrainSurface> findSurface(terrain::Sampler& sampler, const glm::vec3& from)
    {
      const auto gradient = sampler.gradient(from);
      const float length = glm::length(gradient);
      if (!(length >= terrain::minGradientLength))
      {
        return std::nullopt;
      }

      const auto firstNormal = gradient / length;
      auto point = from - firstNormal * sampler.metricDistance(from);

      const auto refined = sampler.gradient(point);
      const float refinedLength = glm::length(refined);
      const auto normal = refinedLength >= terrain::minGradientLength ? refined / refinedLength : firstNormal;

      point -= normal * sampler.metricDistance(point);

      return TerrainSurface{ point, normal, length };
    }

    // The tangent plane at the surface point is the exact distance on a concave wall but passes under the shape on a
    // ridge or dome, so the field's own distance at the center bounds it from below. The raw field is used rather than
    // metricDistance, which overshoots in a crease cell.
    TerrainCandidate measureCandidate(const TerrainFrame& frame, const TerrainSurface& surface,
                                      const glm::vec3& center, const float centerDistance, const float radius)
    {
      const float planeDistance = glm::dot(center - surface.point, surface.normal) - radius;

      return { frame.pointToWorld(surface.point), frame.rotation * surface.normal,
               std::max(planeDistance, centerDistance - radius) };
    }

    bool reachesAlong(const TerrainCandidate& candidate, const glm::vec3& sweep)
    {
      return candidate.distance < contactMargin + std::max(glm::dot(sweep, -candidate.normal), 0.0f);
    }

    glm::vec3 stepBackDirection(const TerrainFrame& frame, const glm::vec3& sweep)
    {
      const auto local = frame.inverse * sweep;
      const float length = glm::length(local);

      return length > 1e-6f ? -local / length : glm::vec3(0, 1, 0);
    }

    std::optional<TerrainSurface> findDeepSurface(terrain::Sampler& sampler, const glm::vec3& from,
                                                  const glm::vec3& backward, const float voxelSize,
                                                  const float rawDistance)
    {
      if (!(rawDistance <= -deepVoxels * voxelSize))
      {
        return std::nullopt;
      }

      // Where the step lands depends on the lattice, so a step that jumps from saturated inside to a reading at or
      // above zero bisects for the crossing instead of depending on whether it landed mid-cell.
      auto inside = from;
      for (int step = 1; step <= maxDeepSteps; ++step)
      {
        const auto point = from + backward * (static_cast<float>(step) * voxelSize);
        const float raw = sampler.distance(point);
        if (raw >= 0.0f)
        {
          auto low = inside;
          auto high = point;
          for (int i = 0; i < bisectionSteps; ++i)
          {
            const auto middle = 0.5f * (low + high);
            (sampler.distance(middle) < 0.0f ? low : high) = middle;
          }

          const auto crossing = 0.5f * (low + high);
          const auto gradient = sampler.gradient(crossing);
          const float length = glm::length(gradient);
          const bool usable = length >= terrain::minGradientLength;

          return TerrainSurface{ crossing, usable ? gradient / length : backward,
                                 usable ? length : 1.0f / voxelSize };
        }

        if (raw > -deepVoxels)
        {
          if (const auto surface = findSurface(sampler, point))
          {
            return surface;
          }
        }

        inside = point;
      }

      return std::nullopt;
    }

    // The step is the sphere's clearance less half the margin, so the trace settles inside the margin rather than
    // on its edge. The raw distance caps the metric one, which overshoots where the band's edge clamps the corners.
    // Past ground it runs along, the sphere stops at ground facing it. Sinking a margin deeper than it began is the
    // stop only when none is found: a wall may stand past a floor that rises.
    std::optional<float> reachAlongSweep(terrain::Sampler& sampler, const TerrainFrame& frame, const glm::vec3& center,
                                         const float radius, const glm::vec3& sweep, const float voxelSize,
                                         bool& passed)
    {
      const auto local = frame.inverse * sweep;
      const float length = glm::length(local);
      if (!std::isfinite(length) || !(length > voxelSize))
      {
        return std::nullopt;
      }

      const auto start = frame.toLocal(center);
      const auto direction = local / length;
      float minStep = std::min(minTraceStep * voxelSize, 0.5f * contactMargin);
      float deepest = 0.0f;

      float travelled = 0.0f;
      std::optional<float> sunk;
      for (int i = 0; i < maxTraceSteps; ++i)
      {
        const auto at = start + direction * travelled;
        const float clearance = std::min(sampler.metricDistance(at), sampler.distance(at) * voxelSize) - radius;
        if (i == 0)
        {
          deepest = std::min(clearance, contactMargin) - contactMargin;
        }

        if (clearance <= contactMargin)
        {
          if (stopsOn(sampler, at, direction, clearance, travelled / length, deepest, sunk))
          {
            return travelled / length;
          }

          passed = true;
          minStep = alongGroundStep * voxelSize;
        }

        if (travelled >= length)
        {
          return sunk;
        }

        travelled = std::min(travelled + std::max(clearance - 0.5f * contactMargin, minStep), length);
      }

      return travelled / length;
    }

    void trimToNearest(TerrainCluster& cluster, const float slack)
    {
      const auto nearest = std::ranges::min_element(cluster, [](const TerrainCandidate& a, const TerrainCandidate& b)
      {
        return a.distance < b.distance;
      });
      const float limit = nearest->distance + slack;

      std::erase_if(cluster, [limit](const TerrainCandidate& member)
      {
        return member.distance > limit;
      });
    }

    std::optional<float> firstMet(const std::optional<float> whole, const std::optional<float> points,
                                  const float reach)
    {
      if (!points || (whole && *whole < *points - reach))
      {
        return whole;
      }

      return points;
    }

    void addContactsAhead(std::vector<Contact>& contacts, const std::vector<Contact>& ahead, const glm::vec3& sweep)
    {
      const auto direction = glm::normalize(sweep);
      const auto faces = [&direction](const Contact& contact)
      {
        return glm::dot(direction, -contact.normal()) > grazingSine;
      };

      // What faces the sweep is measured better ahead: at the start, the floor blurs into the foot of a wall.
      if (std::ranges::any_of(ahead, faces))
      {
        std::erase_if(contacts, faces);
      }

      for (const auto& contact : ahead)
      {
        const auto normal = contact.normal();
        const bool seen = std::ranges::any_of(contacts, [&normal](const Contact& other)
        {
          return glm::dot(other.normal(), normal) >= sameWallCosine;
        });

        if (!seen)
        {
          contacts.push_back(contact);
        }
      }

      // Those that face the sweep are kept over ground resting under the shape.
      if (contacts.size() > maxTerrainManifolds)
      {
        std::stable_partition(contacts.begin(), contacts.end(), faces);
        contacts.erase(contacts.begin() + static_cast<std::ptrdiff_t>(maxTerrainManifolds), contacts.end());
      }
    }

    // Turns a contact's normal level. A gap measured along the old normal is longer along the new one.
    void turnLevel(Contact& contact, const glm::vec3& center)
    {
      const auto normal = contact.normal();
      const auto level = glm::normalize(glm::vec3(normal.x, 0.0f, normal.z));
      const float stretch = contact.overlap() < 0.0f ? 1.0f / glm::dot(normal, level) : 1.0f;

      contact.minimumTranslationVector = level * (contact.depth() * stretch);
      contact.advance *= stretch;
      contact.point = center;
      contact.pointCount = 0;
    }

    void levelFootOfWall(std::vector<Contact>& contacts, const glm::vec3& sweep, const glm::vec3& center)
    {
      if (sweep == glm::vec3(0))
      {
        return;
      }

      const auto direction = glm::normalize(sweep);
      const bool supported = std::ranges::any_of(contacts, [&direction](const Contact& contact)
      {
        const auto normal = contact.normal();

        return normal.y >= wallTilt && contact.overlap() > -contactMargin &&
               glm::dot(direction, -normal) <= grazingSine;
      });
      if (!supported)
      {
        return;
      }

      for (auto& contact : contacts)
      {
        const auto normal = contact.normal();
        if (normal.y > 0.0f && normal.y < wallTilt && glm::dot(direction, -normal) > grazingSine)
        {
          turnLevel(contact, center);
        }
      }
    }

    void shiftTracedContact(Contact& contact, const glm::vec3& sweep, const float fraction)
    {
      const float closed = fraction * std::max(glm::dot(sweep, -contact.normal()), 0.0f);
      const auto travelled = sweep * fraction;

      // The points move back with the collider so their arms about its center are as they were where it touched.
      contact.advance += closed;
      contact.point -= travelled;
      for (size_t i = 0; i < contact.pointCount; ++i)
      {
        contact.depths[i] -= closed;
        contact.points[i] -= travelled;
      }
    }
  }

  namespace {
    [[nodiscard]] TerrainCandidate measure(const Setup& setup, const Surface& surface, const glm::vec3& center,
                                           const float centerDistance)
    {
      return detail::measureCandidate(setup.frame, surface, center, centerDistance, setup.shape.radius);
    }

    [[nodiscard]] std::vector<glm::vec3> queryPoints(const RoundShape& shape, const float voxelSize)
    {
      const float length = glm::distance(shape.start, shape.end);
      if (!(length > 0.0f))
      {
        return { shape.start };
      }

      const int segments = std::max(1, static_cast<int>(std::ceil(length / voxelSize)));
      std::vector<glm::vec3> points;
      points.reserve(static_cast<size_t>(segments) + 1);

      for (int i = 0; i <= segments; ++i)
      {
        points.push_back(glm::mix(shape.start, shape.end, static_cast<float>(i) / static_cast<float>(segments)));
      }

      return points;
    }

    [[nodiscard]] std::vector<CorePoint> probeCore(const Setup& setup, terrain::Sampler& sampler,
                                                   const glm::vec3& sweep)
    {
      std::vector<CorePoint> cores;
      const float voxelSize = setup.volume->voxelSize();
      const auto backward = detail::stepBackDirection(setup.frame, sweep);

      for (const auto& world : queryPoints(setup.shape, voxelSize))
      {
        const auto center = setup.frame.toLocal(world);
        auto surface = findSurface(sampler, center);
        float centerDistance = sampler.distance(center) * voxelSize;
        if (!surface)
        {
          surface = detail::findDeepSurface(sampler, center, backward, voxelSize, centerDistance);
          centerDistance = detail::unknownDepth;
        }

        if (surface)
        {
          cores.push_back({ *surface, center, centerDistance, measure(setup, *surface, center, centerDistance) });
        }
      }

      return cores;
    }

    [[nodiscard]] bool sameWall(const glm::vec3& first, const glm::vec3& second)
    {
      return glm::dot(first, second) >= sameWallCosine;
    }

    [[nodiscard]] std::array<glm::vec3, 4> probeOffsets(const glm::vec3& normal, const float radius)
    {
      const auto reference = std::abs(normal.x) < 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
      const auto first = glm::normalize(glm::cross(normal, reference)) * (0.5f * radius);
      const auto second = glm::normalize(glm::cross(normal, first)) * (0.5f * radius);

      return { first, -first, second, -second };
    }

    // A single sample at the center blends the two walls of a V gully into one normal, so a sphere also looks from
    // beside its center. A probe on the same wall as one already kept adds nothing, and on a convex hilltop its
    // tangent plane would overstate the depth, so only a probe that sees another wall is kept.
    [[nodiscard]] std::vector<TerrainCandidate> wallProbes(const Setup& setup, terrain::Sampler& sampler,
                                                           const CorePoint& core, const glm::vec3& sweep)
    {
      std::vector<TerrainCandidate> kept;

      for (const auto& offset : probeOffsets(core.surface.normal, setup.shape.radius))
      {
        const auto surface = findSurface(sampler, core.center + offset);
        if (!surface)
        {
          continue;
        }

        const auto candidate = measure(setup, *surface, core.center, core.centerDistance);
        const bool seen = sameWall(candidate.normal, core.candidate.normal) ||
          std::ranges::any_of(kept, [&candidate](const TerrainCandidate& other)
          {
            return sameWall(candidate.normal, other.normal);
          });

        if (!seen && reachesAlong(candidate, sweep))
        {
          kept.push_back(candidate);
        }
      }

      return kept;
    }

    // Whether two walls face each other, each in front of the other's plane.
    [[nodiscard]] bool formsGully(const std::vector<TerrainCandidate>& walls, const float slack)
    {
      return std::ranges::any_of(walls, [&walls, slack](const TerrainCandidate& wall)
      {
        return std::ranges::any_of(walls, [&wall, slack](const TerrainCandidate& other)
        {
          return glm::dot(other.point - wall.point, wall.normal) > slack;
        });
      });
    }

    [[nodiscard]] std::vector<TerrainCandidate> gatherCandidates(const Setup& setup, terrain::Sampler& sampler,
                                                                 const glm::vec3& sweep)
    {
      const auto cores = probeCore(setup, sampler, sweep);

      std::vector<TerrainCandidate> candidates;
      for (const auto& core : cores)
      {
        if (reachesAlong(core.candidate, sweep))
        {
          candidates.push_back(core.candidate);
        }
      }

      if (setup.shape.sphere && !cores.empty())
      {
        const auto probes = wallProbes(setup, sampler, cores.front(), sweep);

        // The core of a sphere over a gully apex between samples is a normal blended from both walls and is deeper
        // than either, so the walls the probes found replace it.
        const float voxelSize = setup.volume->voxelSize();
        if (cores.front().surface.gradientLength * voxelSize < reliableGradientLength &&
            formsGully(probes, 0.1f * voxelSize))
        {
          candidates.clear();
        }

        candidates.insert(candidates.end(), probes.begin(), probes.end());
      }

      return candidates;
    }

    [[nodiscard]] float quantized(const float distance)
    {
      return std::round(distance * depthQuantum);
    }
  }

  namespace detail {
    std::vector<TerrainCluster> clusterByWall(std::vector<TerrainCandidate> candidates)
    {
      std::ranges::stable_sort(candidates, [](const TerrainCandidate& a, const TerrainCandidate& b)
      {
        return quantized(a.distance) < quantized(b.distance);
      });

      std::vector<TerrainCluster> clusters;
      for (const auto& candidate : candidates)
      {
        const auto home = std::ranges::find_if(clusters, [&candidate](const TerrainCluster& cluster)
        {
          return sameWall(cluster.front().normal, candidate.normal);
        });

        if (home != clusters.end())
        {
          home->push_back(candidate);
        }
        else if (clusters.size() < maxTerrainManifolds)
        {
          clusters.push_back({ candidate });
        }
      }

      return clusters;
    }
  }

  namespace {
    // At most maxPoints: the deepest, then each time the one furthest from those chosen, so a capsule lying on the
    // ground rests on both ends, an upright one on a single point and a box on its corners.
    [[nodiscard]] std::vector<TerrainPoint> spreadPoints(const Cluster& cluster, const size_t maxPoints)
    {
      std::vector<detail::Candidate> candidates;
      candidates.reserve(cluster.size());
      for (const auto& member : cluster)
      {
        candidates.push_back({ member.point, std::round(-member.distance * depthQuantum) / depthQuantum });
      }

      std::vector<TerrainPoint> points;
      for (const auto& chosen : detail::spreadOut(candidates, maxPoints))
      {
        const bool repeated = std::ranges::any_of(points, [&chosen](const TerrainPoint& other)
        {
          return glm::distance(other.point, chosen) < detail::dedupeDistance;
        });
        const auto member = std::ranges::find_if(cluster, [&chosen](const TerrainCandidate& other)
        {
          return other.point == chosen;
        });

        if (!repeated && member != cluster.end())
        {
          points.push_back({ chosen, -member->distance });
        }
      }

      return points;
    }

  }

  namespace detail {
    Contact makeTerrainContact(const TerrainCluster& cluster, const size_t maxPoints, const glm::vec3& sweep)
    {
      const auto& seed = cluster.front();
      const auto points = maxPoints > 1 ? spreadPoints(cluster, maxPoints)
                                        : std::vector<TerrainPoint>{ { seed.point, -seed.distance } };

      float overlap = points.front().depth;
      for (const auto& point : points)
      {
        overlap = std::max(overlap, point.depth);
      }

      float advance = std::max(glm::dot(sweep, -seed.normal), 0.0f);
      if (!(overlap + advance > minimumContactDepth))
      {
        advance = minimumContactDepth - overlap;
      }

      Contact contact{ seed.normal * (overlap + advance), points.front().point };
      contact.advance = advance;

      if (points.size() > 1)
      {
        contact.pointCount = static_cast<std::uint8_t>(std::min(points.size(), contact.points.size()));
        for (size_t i = 0; i < contact.pointCount; ++i)
        {
          contact.points[i] = points[i].point;
          contact.depths[i] = points[i].depth;
        }
      }

      return contact;
    }
  }

  namespace {
    // The contacts of the shape carried fraction of sweep along, relative to where it is.
    [[nodiscard]] std::vector<Contact> contactsAt(const Setup& setup, terrain::Sampler& sampler,
                                                  const glm::vec3& sweep, const float fraction)
    {
      auto shifted = setup;
      shifted.shape.start += sweep * fraction;
      shifted.shape.end += sweep * fraction;
      const auto remaining = sweep - sweep * fraction;

      std::vector<Contact> contacts;
      for (auto& cluster : detail::clusterByWall(gatherCandidates(shifted, sampler, remaining)))
      {
        if (glm::length(sweep) > setup.volume->voxelSize())
        {
          detail::trimToNearest(cluster, 0.5f * setup.volume->voxelSize());
        }

        contacts.push_back(detail::makeTerrainContact(cluster, setup.shape.sphere ? 1 : 2, remaining));
        detail::shiftTracedContact(contacts.back(), sweep, fraction);
      }

      return contacts;
    }

    // The earliest of the traces of the shape's query points, each as a sphere of the radius.
    [[nodiscard]] std::optional<float> traceCore(const Setup& setup, terrain::Sampler& sampler, const glm::vec3& sweep,
                                                 const float radius, bool& passed)
    {
      const float voxelSize = setup.volume->voxelSize();

      std::optional<float> earliest;
      for (const auto& world : queryPoints(setup.shape, voxelSize))
      {
        if (const auto reached = detail::reachAlongSweep(sampler, setup.frame, world, radius, sweep, voxelSize,
                                                         passed))
        {
          earliest = std::min(earliest.value_or(1.0f), *reached);
        }
      }

      return earliest;
    }

    // How far along sweep the shape first meets ground, zero when it meets none. passed is set when it runs along
    // some on the way, and then its core is traced too, as far as its surface reaches. A core at a wall reads the
    // wall's own normal, where one short of it blends in the floor.
    [[nodiscard]] float traceShape(const Setup& setup, terrain::Sampler& sampler, const glm::vec3& sweep,
                                   bool& passed)
    {
      const float voxelSize = setup.volume->voxelSize();
      const float length = glm::length(sweep);
      if (!(length > voxelSize))
      {
        return 0.0f;
      }

      const float radius = setup.shape.radius;
      auto earliest = traceCore(setup, sampler, sweep, radius, passed);
      // Stopped where it stands counts too: the floor can blur into a wall from there.
      passed = passed || earliest == 0.0f;
      if (passed)
      {
        const float stretch = 1.0f + radius / length;
        auto core = traceCore(setup, sampler, sweep * stretch, -contactMargin, passed);
        if (core)
        {
          core = std::min(*core * stretch, 1.0f);
        }

        earliest = detail::firstMet(earliest, core, (2.0f * radius + voxelSize) / length);
      }

      return earliest.value_or(0.0f);
    }
  }

  std::vector<Contact> findTerrainContacts(Collider& collider, Terrain& terrain, const glm::vec3& sweep)
  {
    if (detail::isPolytopeCollider(collider))
    {
      return detail::findPolytopeTerrainContacts(collider, terrain, sweep);
    }

    const auto setup = prepare(collider, terrain, sweep);
    if (!setup)
    {
      return {};
    }

    terrain::Sampler sampler(*setup->volume);

    // The shape is taken to where it first meets the ground; the contacts are then moved back to where it is. Ground
    // it runs along on the way is measured where it starts.
    bool passed = false;
    const float fraction = traceShape(*setup, sampler, sweep, passed);

    auto contacts = contactsAt(*setup, sampler, sweep, passed ? 0.0f : fraction);
    if (passed && fraction > 0.0f)
    {
      detail::addContactsAhead(contacts, contactsAt(*setup, sampler, sweep, fraction), sweep);
    }
    if (passed)
    {
      detail::levelFootOfWall(contacts, sweep, 0.5f * (setup->shape.start + setup->shape.end));
    }

    return contacts;
  }

  bool intersectsTerrain(Collider& collider, Terrain& terrain)
  {
    if (detail::isPolytopeCollider(collider))
    {
      return detail::polytopeIntersectsTerrain(collider, terrain);
    }

    const auto setup = prepare(collider, terrain, glm::vec3(0));
    if (!setup)
    {
      return false;
    }

    terrain::Sampler sampler(*setup->volume);

    return std::ranges::any_of(probeCore(*setup, sampler, glm::vec3(0)), [](const CorePoint& core)
    {
      return core.candidate.distance < 0.0f;
    });
  }

  bool approachesTerrain(Collider& collider, Terrain& terrain, const glm::vec3& sweep)
  {
    return !findTerrainContacts(collider, terrain, sweep).empty();
  }

  TerrainProbe probeTerrain(Collider& collider, Terrain& terrain, const glm::vec3& sweep)
  {
    if (detail::isPolytopeCollider(collider))
    {
      return detail::probePolytopeTerrain(collider, terrain, sweep);
    }

    return { intersectsTerrain(collider, terrain), findTerrainContacts(collider, terrain, sweep) };
  }
}
