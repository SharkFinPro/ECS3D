#ifndef DEFAULTTERRAIN_H
#define DEFAULTTERRAIN_H

#include <glm/vec3.hpp>

namespace terrain
{
  class TerrainStore;
  class TerrainVolume;
}

// The built-in Terrain Showcase: a rolling landscape with a tunnel through a ridge, a natural arch, an overhanging
// cliff and a floating island, features a heightmap cannot hold. Positions are sample coordinates (voxels), so they
// hold for any voxel size. The scene centers the landscape on the world origin, puts the base ground at y = 0 and
// stands a player on the flat ground south of the tunnel.
namespace showcase
{
  inline constexpr int columns = 320;

  inline constexpr int groundHeight = 40;

  // World units per voxel: 0.3 m at the engine's 5 units per meter.
  inline constexpr float voxelSize = 1.5f;

  // The tunnel runs along z at x = tunnelX through the ridge; its floor is the ground height.
  // The chain spans where the ridge stands above the roof plus a short run-out, so both mouths open.
  inline constexpr int tunnelX = 160;
  inline constexpr int tunnelY = 49;
  inline constexpr int tunnelRadius = 9;
  inline constexpr int tunnelStartZ = 118;
  inline constexpr int tunnelEndZ = 202;

  // A half ring in the x-y plane at z = archZ, standing on the ground; its opening is centered on archX.
  inline constexpr int archX = 70;
  inline constexpr int archZ = 70;
  inline constexpr int archRingRadius = 22;
  inline constexpr int archTubeRadius = 7;

  // Spheres sticking out of the mesa wall, in a grid of x by z.
  inline constexpr int overhangX = 210;
  inline constexpr int overhangZ = 255;
  inline constexpr int overhangY = 76;

  inline constexpr int islandX = 70;
  inline constexpr int islandY = 108;
  inline constexpr int islandZ = 250;

  // The Terrain object's position: the landscape is centered over the origin in x and z, and the base ground level
  // (also the tunnel floor) is at world y = 0.
  [[nodiscard]] inline glm::vec3 terrainOrigin()
  {
    const float half = static_cast<float>(columns) * voxelSize * 0.5f;

    return { -half, -static_cast<float>(groundHeight) * voxelSize, -half };
  }

  // The island's center in world units; its grassy top is about 21 units above it.
  [[nodiscard]] inline glm::vec3 islandCenter()
  {
    return terrainOrigin() + glm::vec3(static_cast<float>(islandX), static_cast<float>(islandY),
                                       static_cast<float>(islandZ)) * voxelSize;
  }

  // Where the scene's player stands, on the flat ground south of the tunnel and facing it.
  [[nodiscard]] inline glm::vec3 playerSpawn()
  {
    return { 0.0f, 3.0f, -100.0f };
  }
}

// The ground only: the heightmap pass, with no carved or added features and no material bands.
void generateShowcaseGround(terrain::TerrainVolume& volume);

// Deterministic; fills the volume with the whole showcase.
void generateShowcaseTerrain(terrain::TerrainVolume& volume);

// Generates the showcase into the store's volume for the built-in project's terrain record and sets the
// description's chunk count to what it holds. Does nothing when the store holds no such terrain.
void installDefaultTerrains(terrain::TerrainStore& store);

#endif //DEFAULTTERRAIN_H
