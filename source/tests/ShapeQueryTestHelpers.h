#ifndef SHAPEQUERYTESTHELPERS_H
#define SHAPEQUERYTESTHELPERS_H

#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "objects/components/collisions/Terrain.h"
#include "queries/SceneQueries.h"
#include "terrain/TerrainGenerators.h"
#include "terrain/TerrainOps.h"
#include "terrain/TerrainVolume.h"

#include <glm/vec3.hpp>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>
#include <uuid.h>

namespace shapeFixtures {
  constexpr float terrainHeight = 10.0f;

  inline QueryShape sphereShape(const glm::vec3& center, const float radius = 0.5f)
  {
    return { .kind = QueryShape::Kind::sphere, .center = center, .radius = radius };
  }

  inline QueryShape boxShape(const glm::vec3& center, const glm::vec3& halfExtents = glm::vec3(0.5f),
                             const glm::vec3& rotation = glm::vec3(0))
  {
    return { .kind = QueryShape::Kind::box, .center = center, .rotation = rotation, .halfExtents = halfExtents };
  }

  inline QueryShape capsuleShape(const glm::vec3& center, const float radius = 0.5f, const float halfHeight = 1.0f,
                                 const glm::vec3& rotation = glm::vec3(0))
  {
    return { .kind = QueryShape::Kind::capsule, .center = center, .rotation = rotation, .radius = radius,
             .halfHeight = halfHeight };
  }

  inline std::optional<QueryHit> cast(const fixtures::Scene& scene, const QueryShape& shape,
                                      const glm::vec3& direction, const float maxDistance = 1000.0f,
                                      const QueryFilter& filter = {})
  {
    QueryHit hit;
    const bool found =
      SceneQueries::shapeCast(*scene.objectManager, shape, direction, maxDistance, filter, hit);

    return found ? std::optional(hit) : std::nullopt;
  }

  inline std::vector<uuids::uuid> overlapping(const fixtures::Scene& scene, const QueryShape& shape,
                                              const QueryFilter& filter = {})
  {
    std::vector<uuids::uuid> results;
    SceneQueries::overlapShape(*scene.objectManager, shape, filter, results);

    return results;
  }

  // A box whose transform scale is its half extents.
  inline std::shared_ptr<Object> addBox(const fixtures::Scene& scene, const glm::vec3& position,
                                        const glm::vec3& halfExtents = glm::vec3(1),
                                        const glm::vec3& rotation = glm::vec3(0))
  {
    const auto object = fixtures::addObject(scene, "Box", position, halfExtents);
    fixtures::transformOf(object)->setRotation(rotation);
    fixtures::addBoxCollider(object);

    return object;
  }

  struct Ground {
    std::shared_ptr<Object> object;
    // The terrain only borrows its volume.
    std::shared_ptr<terrain::TerrainVolume> volume;
  };

  inline Ground addTerrain(const fixtures::Scene& scene, const std::shared_ptr<terrain::TerrainVolume>& volume)
  {
    const auto object = fixtures::addObject(scene, "Ground", glm::vec3(0));
    const auto terrain = std::make_shared<Terrain>();
    object->addComponent(terrain);
    terrain->setVolume(volume);

    return { object, volume };
  }

  // Flat ground at y = terrainHeight over x and z in [0, 126].
  inline Ground addGround(const fixtures::Scene& scene)
  {
    auto volume = std::make_shared<terrain::TerrainVolume>(2.0f);
    terrain::commit(*volume, terrain::fillFlat(*volume, { 64, 64 }, terrainHeight, 20.0f, 4));

    return addTerrain(scene, volume);
  }

  // A heightmap terrain of side x side columns, one sample apart at voxelSize, its heights in world units.
  template<typename Height>
  Ground addHeightfield(const fixtures::Scene& scene, const int side, const float voxelSize, const Height& heightAt)
  {
    constexpr float tallest = 64.0f;
    std::vector<uint16_t> pixels(static_cast<size_t>(side) * static_cast<size_t>(side));
    for (int z = 0; z < side; ++z)
    {
      for (int x = 0; x < side; ++x)
      {
        pixels[static_cast<size_t>(z * side + x)] =
          static_cast<uint16_t>(std::lround(heightAt(x, z) / tallest * 65535.0f));
      }
    }

    auto volume = std::make_shared<terrain::TerrainVolume>(voxelSize);
    terrain::commit(*volume, terrain::fillFromHeightmap(*volume, { pixels, side, side }, tallest, 8.0f, 4));

    return addTerrain(scene, volume);
  }

  // Rolling ground between heights 6 and 14 over x and z in [0, 126].
  inline Ground addHills(const fixtures::Scene& scene)
  {
    constexpr int side = 64;
    constexpr float tallest = 20.0f;
    std::vector<uint16_t> pixels(side * side);
    for (int z = 0; z < side; ++z)
    {
      for (int x = 0; x < side; ++x)
      {
        const float height = terrainHeight + 4.0f * std::sin(static_cast<float>(x) * 0.25f)
                                                  * std::cos(static_cast<float>(z) * 0.18f);
        pixels[z * side + x] = static_cast<uint16_t>(height / tallest * 65535.0f);
      }
    }

    auto volume = std::make_shared<terrain::TerrainVolume>(2.0f);
    terrain::commit(*volume, terrain::fillFromHeightmap(*volume, { pixels, side, side }, tallest, 20.0f, 4));

    return addTerrain(scene, volume);
  }
}

#endif //SHAPEQUERYTESTHELPERS_H
