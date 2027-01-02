#ifndef TERRAINRAYCASTFIXTURES_H
#define TERRAINRAYCASTFIXTURES_H

#include "terrain/TerrainChunk.h"
#include "terrain/TerrainTypes.h"
#include "terrain/TerrainVolume.h"

#include <glm/vec3.hpp>
#include <cstdint>
#include <functional>
#include <span>
#include <utility>
#include <vector>

namespace terrainRaycastFixtures {
  using Field = std::function<float(glm::vec3)>;

  inline void fillChunks(terrain::TerrainVolume& volume, const Field& signedDistanceUnits,
                  const std::span<const terrain::ChunkCoord> coords)
  {
    const float voxelSize = volume.voxelSize();

    for (const terrain::ChunkCoord coord : coords)
    {
      std::vector<int16_t> distances(terrain::samplesPerChunk);
      std::vector<uint8_t> materials(terrain::samplesPerChunk, 1);
      const glm::ivec3 origin = terrain::chunkOrigin(coord);

      for (int z = 0; z < terrain::chunkSize; ++z)
      {
        for (int y = 0; y < terrain::chunkSize; ++y)
        {
          for (int x = 0; x < terrain::chunkSize; ++x)
          {
            const glm::vec3 position = voxelSize * glm::vec3(origin + glm::ivec3(x, y, z));
            distances[static_cast<size_t>(terrain::sampleIndex(x, y, z))] =
              terrain::encodeDistance(signedDistanceUnits(position) / voxelSize);
          }
        }
      }

      volume.setChunk(coord, terrain::TerrainChunk::dense(std::move(distances), std::move(materials)));
    }
  }
}

#endif //TERRAINRAYCASTFIXTURES_H
