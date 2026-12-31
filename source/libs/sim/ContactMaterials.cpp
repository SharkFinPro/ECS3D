#include "ContactMaterials.h"
#include <Log.h>
#include <objects/Object.h>
#include <objects/components/Transform.h>
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/Terrain.h>
#include <terrain/TerrainSampling.h>
#include <terrain/TerrainVolume.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace {
  // The solid sample nearest to at, in sample units, among the eight around it. The surface takes its material from
  // the solid side.
  [[nodiscard]] std::optional<uint8_t> solidMaterialAround(const terrain::TerrainVolume& volume, const glm::vec3& at)
  {
    const glm::ivec3 base(glm::floor(at));

    std::optional<uint8_t> material;
    float nearest = std::numeric_limits<float>::max();
    for (int corner = 0; corner < 8; ++corner)
    {
      const glm::ivec3 sample = base + glm::ivec3(corner & 1, (corner >> 1) & 1, (corner >> 2) & 1);
      const auto offset = glm::vec3(sample) - at;
      const float distance = glm::dot(offset, offset);
      if (distance < nearest && volume.distanceAtSample(sample) <= 0)
      {
        nearest = distance;
        material = volume.materialAtSample(sample);
      }
    }

    return material;
  }

  // Where a contact's points are once the tick's sweep lands them, and how far short of the ground they still are.
  struct Landing {
    glm::vec3 travel{ 0 };
    float gap = 0;
  };

  [[nodiscard]] Landing landingOf(const ContactPair& pair)
  {
    const float gap = std::max(-pair.contact.overlap(), 0.0f);
    const float approach = glm::dot(pair.sweep, -pair.contact.normal());
    if (!(approach > 0.0f))
    {
      return { glm::vec3(0), gap };
    }

    const float share = std::min(gap / approach, 1.0f);

    return { pair.sweep * share, gap - approach * share };
  }

  // The palette index of the ground under a point, or nothing when it hangs over none. local is in the terrain's
  // frame and inward points into the ground.
  [[nodiscard]] std::optional<uint8_t> groundIndexUnder(const terrain::TerrainVolume& volume, const glm::vec3& local,
                                                        const glm::vec3& inward, const float gap)
  {
    terrain::Sampler sampler(volume);
    const float voxelSize = volume.voxelSize();
    const float distance = sampler.distance(local) * voxelSize;
    // Further from all ground than its gap, as the middle of a patch bridging a trench is.
    if (!(distance <= gap + 0.5f * voxelSize))
    {
      return std::nullopt;
    }

    // Onto the surface, which a round shape's point is already on and a box's may be short of.
    const auto surface = (local + inward * distance) / voxelSize;

    // Half a voxel at a time, until there is solid to read.
    constexpr int steps = 5;
    for (int step = 0; step < steps; ++step)
    {
      const auto at = surface + inward * (0.5f * static_cast<float>(step));
      if (!(glm::all(glm::lessThan(glm::abs(at), glm::vec3(1.0e9f)))))
      {
        break;
      }

      if (const auto material = solidMaterialAround(volume, at))
      {
        return material;
      }
    }

    return std::nullopt;
  }

  // The palette index of the ground a contact is on: under the middle of its points, or under its deepest where the
  // middle has no ground.
  [[nodiscard]] std::optional<uint8_t> groundIndexAt(const Terrain& terrain, const ContactPair& pair)
  {
    const auto volume = terrain.volume();
    const auto transform = terrain.getOwner()->findComponent<Transform>(ComponentType::transform);
    const auto points = pair.contact.contactPoints();
    if (!volume || !transform || points.empty())
    {
      return std::nullopt;
    }

    glm::vec3 middle(0);
    size_t deepest = 0;
    for (size_t i = 0; i < points.size(); ++i)
    {
      middle += points[i];
      deepest = pair.contact.depthAt(i) > pair.contact.depthAt(deepest) ? i : deepest;
    }
    middle /= static_cast<float>(points.size());

    const auto landing = landingOf(pair);
    const auto toLocal = glm::conjugate(transform->getOrientation());
    const auto under = [&](const glm::vec3& point)
    {
      return groundIndexUnder(*volume, toLocal * (point + landing.travel - transform->getPosition()),
                              toLocal * -pair.contact.normal(), landing.gap);
    };

    const auto index = under(middle);

    return index ? index : under(points[deepest]);
  }
}

void ContactMaterials::setSources(std::shared_ptr<const PhysicsMaterialTable> table,
                                  std::shared_ptr<const terrain::TerrainStore> terrains)
{
  m_table = std::move(table);
  m_terrains = std::move(terrains);
}

void ContactMaterials::beginTick()
{
  m_ground.clear();
}

const PhysicsMaterial* ContactMaterials::resolve(const Collider& collider)
{
  if (!m_table)
  {
    return nullptr;
  }

  if (collider.isTerrain())
  {
    resolveGround(static_cast<const Terrain&>(collider));
    return nullptr;
  }

  return find(collider.getMaterial());
}

const PhysicsMaterial* ContactMaterials::find(const uuids::uuid& uuid)
{
  if (uuid.is_nil())
  {
    return nullptr;
  }

  const auto* material = m_table->find(uuid);
  if (!material && m_reportedMissing.insert(uuid).second)
  {
    Log::warn(LogCategory::physics, "No physics material has the uuid " + uuids::to_string(uuid) +
                                      "; what names it behaves as if it had none.");
  }

  return material;
}

void ContactMaterials::resolveGround(const Terrain& terrain)
{
  const auto* description = m_terrains ? m_terrains->description(terrain.getTerrainUUID()) : nullptr;
  if (!description)
  {
    return;
  }

  Ground ground{};
  bool any = false;
  const size_t count = std::min(description->palette.size(), ground.size());
  for (size_t i = 0; i < count; ++i)
  {
    ground[i] = find(description->palette[i].physicsMaterial);
    any = any || ground[i] != nullptr;
  }

  if (any)
  {
    m_ground.emplace(&terrain, ground);
  }
}

const ContactMaterials::Ground* ContactMaterials::groundOf(const Collider& terrain) const
{
  if (m_ground.empty())
  {
    return nullptr;
  }

  const auto it = m_ground.find(&terrain);

  return it != m_ground.end() ? &it->second : nullptr;
}

void ContactMaterials::applyGround(const std::span<ContactPair> pairs) const
{
  if (m_ground.empty())
  {
    return;
  }

  for (auto& pair : pairs)
  {
    const auto* ground = pair.other->isTerrain() ? groundOf(*pair.other) : nullptr;
    if (!ground)
    {
      continue;
    }

    const auto index = groundIndexAt(static_cast<const Terrain&>(*pair.other), pair);
    pair.otherMaterial = index && *index < ground->size() ? (*ground)[*index] : nullptr;
  }
}

void ContactMaterials::reset()
{
  m_reportedMissing.clear();
}
