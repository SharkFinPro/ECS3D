#include "ContactMaterials.h"
#include <Log.h>
#include <objects/Object.h>
#include <objects/components/Transform.h>
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/Terrain.h>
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

  // The palette index of the ground a contact is on: under the middle of its points, going into the ground along
  // the normal until there is solid to read.
  [[nodiscard]] std::optional<uint8_t> groundIndexAt(const Terrain& terrain, const collisions::Contact& contact)
  {
    const auto volume = terrain.volume();
    const auto transform = terrain.getOwner()->findComponent<Transform>(ComponentType::transform);
    const auto points = contact.contactPoints();
    if (!volume || !transform || points.empty())
    {
      return std::nullopt;
    }

    glm::vec3 middle(0);
    for (const auto& point : points)
    {
      middle += point;
    }
    middle /= static_cast<float>(points.size());

    // Points still short of the ground are moved down to it first.
    const auto surface = middle + contact.normal() * std::min(contact.overlap(), 0.0f);
    const auto toLocal = glm::conjugate(transform->getOrientation());
    const auto local = toLocal * (surface - transform->getPosition()) / volume->voxelSize();
    const auto inward = toLocal * -contact.normal();

    // Half a voxel at a time, as far as the distance band reaches.
    constexpr int steps = 9;
    for (int step = 0; step < steps; ++step)
    {
      const auto at = local + inward * (0.5f * static_cast<float>(step));
      if (!(glm::all(glm::lessThan(glm::abs(at), glm::vec3(1.0e9f)))))
      {
        break;
      }

      if (const auto material = solidMaterialAround(*volume, at))
      {
        return material;
      }
    }

    return std::nullopt;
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

    const auto index = groundIndexAt(static_cast<const Terrain&>(*pair.other), pair.contact);
    pair.otherMaterial = index && *index < ground->size() ? (*ground)[*index] : nullptr;
  }
}

void ContactMaterials::reset()
{
  m_reportedMissing.clear();
}
