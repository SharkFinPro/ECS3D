#include "DefaultProjectParts.h"
#include "DefaultTerrainCaves.h"
#include "DefaultTerrainTiles.h"
#include "objects/components/LightRenderer.h"
#include <nlohmann/json.hpp>
#include <glm/vec3.hpp>
#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using nlohmann::json;

namespace defaultproject {

namespace {

void addTorch(json& objects, const glm::vec3& postCenter, const glm::vec3& postHalfExtents)
{
  objects.push_back(pedestal("Torch Post", postCenter, postHalfExtents, paletteOrangeTexture));
  objects.push_back(emitterObject("Torch", postCenter + glm::vec3(0.0f, postHalfExtents.y + 0.1f, 0.0f),
                                  torchEffect));
}

void addFountain(json& objects, const glm::vec3& basinCenter, const glm::vec3& basinHalfExtents)
{
  objects.push_back(pedestal("Fountain Basin", basinCenter, basinHalfExtents, paletteBlueTexture));
  objects.push_back(emitterObject("Fountain", basinCenter + glm::vec3(0.0f, basinHalfExtents.y, 0.0f),
                                  fountainEffect));
}

}

json buildScene1()
{
  json objects = json::array({
    daySun(60.0f),
    pointLight({ -4, -6.5f, 3 }, { 0.0f, 1.0f, 1.0f }, 8.0f, 4.0f, 20.0f),
    pointLight({ 4, -6.5f, 3 }, { 1.0f, 0.0f, 0.0f }, 8.0f, 4.0f, 20.0f),
    spotLight({ 0, 8, 0 }, { 0, -1, 0 }, 28.0f, { 1.0f, 0.8f, 0.5f }, 30.0f, 15.0f, 25.0f),
    rigidBlock({ 0, -10, 0 }, { 10, 1, 10 }),
    block({ 5, 5, 0 }),
    rigidBlock({ 15, -15, 0 }, { 10, 0.25f, 10 }, { 0, 0, 30 }),
    sphere({ 2, 0, 0 }),
    sphere({ 0, 2, 0 }),
    sphere({ 0, -2, 2 }),
    // Two players so an editor (slot 0) and a client (slot 1) each have their own camera POV when testing.
    // Each camera's direction aims back toward the scene (origin) from opposite sides.
    player({ 5, 0, 5 }, 0, glm::normalize(glm::vec3(-5, 0, -5))),
    player({ -5, 0, 5 }, 1, glm::normalize(glm::vec3(5, 0, -5)))
  });

  // Torches on the far corners, where both players look, and sparkles between the two colored lights.
  addTorch(objects, { -8, -8.5f, -7 }, { 0.4f, 0.5f, 0.4f });
  addTorch(objects, { 8, -8.5f, -7 }, { 0.4f, 0.5f, 0.4f });
  objects.push_back(emitterObject("Magic Twinkles", { 0, -7.0f, -1 }, magicTwinklesEffect));
  objects.push_back(emitterObject("Fireflies", { 0, -7.3f, 3 }, firefliesEffect));

  return objects;
}

json buildScene2()
{
  json objects = json::array({
    daySun(60.0f),
    pointLight({ -4, -6.5f, 3 }, { 0.0f, 1.0f, 1.0f }, 8.0f, 4.0f, 20.0f),
    pointLight({ 4, -6.5f, 3 }, { 1.0f, 0.0f, 0.0f }, 8.0f, 4.0f, 20.0f),
    rigidBlock({ 0, -10, 0 }, { 10, 1, 10 }),
    rigidBlock({ 18, -5, 0 }, { 10, 1, 10 }, { 0, 0, 30 }),
    rigidBlock({ -18, -5, 0 }, { 10, 1, 10 }, { 0, 0, -30 }),
    block({ -22, 10, -3 }),
    sphere({ 2, 0, 3 }),
    player({ 5, 0, 5 }, 0, glm::normalize(glm::vec3(-5, 0, -5)))
  });

  // A fountain on the floor ahead of the player and dust where each ramp meets it.
  addFountain(objects, { -4, -8.7f, -7 }, { 0.8f, 0.3f, 0.8f });
  objects.push_back(emitterObject("Dust Puffs", { -8, -8.8f, -1 }, dustPuffsEffect));
  objects.push_back(emitterObject("Dust Puffs", { 8, -8.8f, -1 }, dustPuffsEffect));

  return objects;
}

namespace {

void addTower(json& objects)
{
  constexpr int gridSize = 6;
  constexpr int gridHeight = 15;
  constexpr int ballSpacing = 5;

  std::random_device rd;
  std::mt19937 gen(rd());
  std::uniform_real_distribution<float> dist(-0.75f, 0.75f);
  std::uniform_real_distribution<float> sphereSize(0.25f, 1.5f);
  std::uniform_int_distribution<int> shouldUseSphere(0, 1);
  std::uniform_real_distribution<float> rot(0.0f, 360.0f);

  for (int i = 0; i < gridHeight; i++)
  {
    for (int j = 0; j < gridSize; j++)
    {
      for (int k = 0; k < gridSize; k++)
      {
        constexpr float bottomY = 6.0f;
        constexpr float offsetXZ = (gridSize - 1) * ballSpacing / 2.0f;

        const float x = static_cast<float>(j) * ballSpacing + dist(gen) - offsetXZ;
        const float y = static_cast<float>(i) * ballSpacing + bottomY;
        const float z = static_cast<float>(k) * ballSpacing + dist(gen) - offsetXZ;

        if (shouldUseSphere(gen))
        {
          objects.push_back(sphere({ x, y, z }, glm::vec3(sphereSize(gen))));

          continue;
        }

        objects.push_back(block({ x, y, z },
          { sphereSize(gen), sphereSize(gen), sphereSize(gen) },
          { rot(gen), rot(gen), rot(gen) }));
      }
    }
  }
}

}

// Procedurally-generated tower of random spheres/blocks.
json buildScene3()
{
  json objects = json::array({
    daySun(LightRenderer::maxShadowDistance),
    pointLight({ -25, 3.0f, 3 }, { 0.0f, 1.0f, 1.0f }, 40.0f, 20.0f, 40.0f),
    pointLight({ 25, 3.0f, 3 }, { 1.0f, 0.0f, 0.0f }, 40.0f, 20.0f, 40.0f),
    rigidBlock({ 0, -9, 0 }, { 100, 10, 100 })
  });

  // The free camera starts at (0, 5, -50) looking +z, so the effects sit on its side of the tower.
  addTorch(objects, { -12, 2.0f, -24 }, { 0.5f, 1.0f, 0.5f });
  addTorch(objects, { 12, 2.0f, -24 }, { 0.5f, 1.0f, 0.5f });
  objects.push_back(emitterObject("Dust Puffs", { -16, 1.2f, -18 }, dustPuffsEffect));
  objects.push_back(emitterObject("Dust Puffs", { 16, 1.2f, -18 }, dustPuffsEffect));

  addTower(objects);

  return objects;
}

// Procedurally-generated grid of falling spheres.
json buildFallingBalls()
{
  constexpr int gridSize = 5;
  constexpr int gridHeight = 5;
  constexpr int ballSpacing = 3;

  json objects = json::array({
    daySun(100.0f),
    pointLight({ -10, -9.5f, 3 }, { 0.0f, 1.0f, 1.0f }, 12.0f, 6.0f, 30.0f),
    pointLight({ 10, -9.5f, 3 }, { 1.0f, 0.0f, 0.0f }, 12.0f, 6.0f, 30.0f),
    rigidBlock({ 0, -15, 0 }, { 100, 3, 100 })
  });

  // The free camera starts far off at (0, 5, -50), so tall fountains flank the pile and the smaller effects sit in
  // front of it. The pad stands between them, and its blast catches only the balls that rolled out toward it.
  addFountain(objects, { -16, -11.7f, 0 }, { 0.8f, 0.3f, 0.8f });
  addFountain(objects, { 16, -11.7f, 0 }, { 0.8f, 0.3f, 0.8f });
  objects.push_back(emitterObject("Bubbles", { -10, -11.8f, -18 }, bubblesEffect));
  objects.push_back(emitterObject("Confetti", { 10, -11.8f, -18 }, confettiEffect));
  objects.push_back(explosionObject("Blast Pad", { 0, -11.9f, -14 }, 6.0f, blastEffect));

  std::random_device rd;
  std::mt19937 gen(rd());
  std::uniform_real_distribution<float> dist(-0.5f, 0.5f);

  for (int i = 0; i < gridHeight; i++)
  {
    for (int j = 0; j < gridSize; j++)
    {
      for (int k = 0; k < gridSize; k++)
      {
        objects.push_back(sphere({
          static_cast<float>(j) * ballSpacing + dist(gen) - (gridSize * ballSpacing / 2.0f),
          static_cast<float>(i) * ballSpacing,
          static_cast<float>(k) * ballSpacing + dist(gen)
        }));
      }
    }
  }

  return objects;
}

namespace {

// How far a slot's body may be jittered in x and z, and the bounding radius a body may reach so that no two
// neighbors overlap at spawn even when their jitters oppose.
constexpr float stackJitter = 0.75f;
constexpr float bodyReach = basin::stackSpacing / 2.0f - stackJitter - 0.05f;

// A prefab the basin's stacks instantiate at a uniform scale, with its bounding radius at scale one.
struct ScaledBody
{
  const json* body;
  float radius;
};

float hullRadius(const ConvexHull& hull)
{
  float radius = 0.0f;
  for (const auto& vertex : hull.vertices)
  {
    radius = std::max(radius, glm::length(vertex));
  }

  return radius;
}

const std::vector<ScaledBody>& scaledBodies()
{
  static const std::vector<ScaledBody> bodies = []
  {
    // The capsule's collider is four units tall, so no point of it is farther than two from the center.
    std::vector<ScaledBody> list = { { &capsuleBody(), 2.0f }, { &cylinderBody(), hullRadius(cylinderHull()) } };
    for (const auto& shape : libraryShapes())
    {
      list.push_back({ &libraryBody(shape.name), hullRadius(shape.hull()) });
    }

    return list;
  }();

  return bodies;
}

float massOf(const json& body)
{
  for (const auto& component : body.at("components"))
  {
    if (component.at("type") == "RigidBody")
    {
      return component.at("mass").get<float>();
    }
  }

  throw std::runtime_error("no RigidBody in " + body.at("name").get<std::string>());
}

// One of the thirteen kinds: a Sphere, a Block, or a prefab at a uniform scale that keeps its density.
json randomBody(std::mt19937& gen, const glm::vec3& position)
{
  const auto& bodies = scaledBodies();
  std::uniform_int_distribution<size_t> pick(0, bodies.size() + 1);
  std::uniform_real_distribution<float> rot(0.0f, 360.0f);
  const glm::vec3 rotation(rot(gen), rot(gen), rot(gen));
  const size_t kind = pick(gen);

  if (kind == 0)
  {
    return sphere(position, glm::vec3(std::uniform_real_distribution<float>(0.25f, 1.5f)(gen)));
  }

  if (kind == 1)
  {
    // A block's reach is its corner, so its per-axis size stops short of the other kinds'.
    std::uniform_real_distribution<float> size(0.25f, bodyReach / std::sqrt(3.0f));

    return block(position, { size(gen), size(gen), size(gen) }, rotation);
  }

  const auto& [body, radius] = bodies[kind - 2];
  const float largest = bodyReach / radius;
  const float scale = std::uniform_real_distribution<float>(0.45f * largest, largest)(gen);

  return withMass(instanceOf(*body, position, glm::vec3(scale), rotation), massOf(*body) * scale * scale * scale);
}

// The highest ground, in world units, under a square of the given half width.
float highestGround(const float centerX, const float centerZ, const float halfWidth)
{
  float highest = basin::worldGroundY(centerX, centerZ);
  for (float dz = -halfWidth; dz <= halfWidth; dz += basin::voxelSize)
  {
    for (float dx = -halfWidth; dx <= halfWidth; dx += basin::voxelSize)
    {
      highest = std::max(highest, basin::worldGroundY(centerX + dx, centerZ + dz));
    }
  }

  return highest;
}

// A columns x columns x layers stack of random bodies centered over (centerX, centerZ), whose lowest layer is at
// bottomY.
void addStackAt(json& objects, std::mt19937& gen, const float centerX, const float centerZ, const float bottomY,
                const int columns, const int layers)
{
  std::uniform_real_distribution<float> jitter(-stackJitter, stackJitter);
  const float half = static_cast<float>(columns - 1) * basin::stackSpacing / 2.0f;

  for (int layer = 0; layer < layers; ++layer)
  {
    for (int j = 0; j < columns; ++j)
    {
      for (int k = 0; k < columns; ++k)
      {
        objects.push_back(randomBody(gen, {
          centerX + static_cast<float>(j) * basin::stackSpacing + jitter(gen) - half,
          bottomY + static_cast<float>(layer) * basin::stackSpacing,
          centerZ + static_cast<float>(k) * basin::stackSpacing + jitter(gen) - half
        }));
      }
    }
  }
}

// A stack starting six units above the highest ground under it.
void addStack(json& objects, std::mt19937& gen, const float centerX, const float centerZ, const int columns,
              const int layers)
{
  const float half = static_cast<float>(columns - 1) * basin::stackSpacing / 2.0f;
  const float bottomY = highestGround(centerX, centerZ, half + stackJitter + bodyReach) + 6.0f;

  addStackAt(objects, gen, centerX, centerZ, bottomY, columns, layers);
}

void addBasinEffects(json& objects)
{
  constexpr float campX = -6.0f;
  constexpr float campZ = -48.0f;
  const float campGround = basin::worldGroundY(campX, campZ);
  objects.push_back(emitterObject("Campfire", { campX, campGround + 0.3f, campZ }, fireEffect));
  objects.push_back(emitterObject("Campfire Smoke", { campX, campGround + 1.8f, campZ }, billowingSmokeEffect));
  objects.push_back(emitterObject("Falling Leaves", { 7.0f, basin::worldGroundY(7.0f, -46.0f) + 11.0f, -46.0f },
                                  fallingLeavesEffect));
}

void addTileStacks(json& objects, std::mt19937& gen)
{
  for (int row = 0; row < basin::tilesPerSide; ++row)
  {
    for (int col = 0; col < basin::tilesPerSide; ++col)
    {
      if (row == 1 && col == 1)
      {
        continue;
      }

      const glm::vec3 origin = basin::tileOrigin(row, col);
      addStack(objects, gen, origin.x + static_cast<float>(basin::tileStride / 2) * basin::voxelSize,
               origin.z + static_cast<float>(basin::tileStride / 2) * basin::voxelSize, basin::stackColumns,
               basin::stackLayers);
    }
  }
}

}

// Nine terrain tiles that join into one basin, a tower of mixed bodies over the arena and a smaller stack over each
// outer tile, plus a stack on top of and inside each of its caves and arches (basin::caves). The tower and tile stack
// sizes are the basin constants; the placement is random per launch.
json buildTerrainBasin()
{
  json objects = json::array();

  for (int row = 0; row < basin::tilesPerSide; ++row)
  {
    for (int col = 0; col < basin::tilesPerSide; ++col)
    {
      objects.push_back(makeObject("Terrain Tile " + std::to_string(row) + " " + std::to_string(col), json::array({
        transform(basin::tileOrigin(row, col)),
        terrainCollider(basinTerrains[static_cast<size_t>(row * basin::tilesPerSide + col)],
                        basin::tileOpenSides(row, col))
      })));
    }
  }

  objects.push_back(daySun(LightRenderer::maxShadowDistance));
  objects.push_back(player({ 0.0f, 3.0f, -60.0f }, 0, glm::vec3(0.0f, 0.0f, -1.0f), 180.0f));

  // A campfire with smoke and a drift of leaves on the arena floor ahead of the player. They are emitters only, so
  // the bodies stay the whole physics load.
  addBasinEffects(objects);

  std::random_device rd;
  std::mt19937 gen(rd());
  addStack(objects, gen, 0.0f, 0.0f, basin::towerColumns, basin::towerLayers);
  addTileStacks(objects, gen);

  for (const auto& stack : basin::caves::stacks())
  {
    addStackAt(objects, gen, stack.worldX, stack.worldZ, stack.surfaceY + basin::caves::stackLift, stack.columns,
               stack.layers);
  }

  return objects;
}

json scene(const std::string& name, const std::string& uuid, json objects)
{
  return {
    { "name", name },
    { "objects", std::move(objects) },
    { "uuid", uuid }
  };
}

}
