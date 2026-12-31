#include "SceneLoading.h"
#include "TerrainSurfaceSampling.h"
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Transform.h>
#include <objects/components/collisions/Terrain.h>
#include <terrain/TerrainStore.h>
#include <terrain/TerrainStreamFocus.h>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/vector_relational.hpp>
#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace
{
  // The bar's share for the snapshot; the rest follows the terrains.
  constexpr float snapshotProgress = 0.1f;

  // How far one terrain is, each share in [0, 1].
  struct TerrainProgress
  {
    float arrived = 1.0f;
    float shown = 1.0f;

    [[nodiscard]] bool ready() const
    {
      return arrived >= 1.0f && shown >= 1.0f;
    }
  };

  struct TerrainView
  {
    glm::vec3 camera;  // in the terrain's local space
    glm::vec3 focus;
  };

  TerrainProgress terrainProgress(const uuids::uuid& uuid, const terrain::TerrainStore& store,
                                  const TerrainView& view, const SurfacePendingQuery& surfacePending)
  {
    const auto volume = store.find(uuid);
    const auto* description = store.description(uuid);

    if (!volume || !description)
    {
      return {};
    }

    if (!store.holdsWholeTerrain(uuid) && !nearChunksArrived(*volume, view.focus, view.camera, loadingRadius))
    {
      const auto held = static_cast<float>(volume->chunks().size());

      // Not whole, so chunkCount is above the held count and never 0.
      return { std::min(held / static_cast<float>(description->chunkCount), 0.99f), 0.0f };
    }

    const auto near = nearChunkBounds(*volume, view.camera, loadingRadius);

    if (near.empty())
    {
      return {};
    }

    return { 1.0f, 1.0f - std::clamp(surfacePending(uuid, near, view.camera, loadingRadius), 0.0f, 1.0f) };
  }

  bool isFinite(const glm::vec3& point)
  {
    return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
  }
}

std::string loadingText(const AssetLoadStatus& assets)
{
  if (assets.ready >= assets.total)
  {
    return "Loading...";
  }

  return "Loading models " + std::to_string(assets.ready) + " of " + std::to_string(assets.total);
}

bool nearChunksArrived(const terrain::TerrainVolume& volume, const glm::vec3 focus, const glm::vec3 camera,
                       const float radius)
{
  const float side = static_cast<float>(terrain::chunkSize) * volume.voxelSize();
  const float halfDiagonal = side * std::sqrt(3.0f) * 0.5f;
  const float farthestNear = radius + glm::distance(focus, camera) + halfDiagonal;

  return std::ranges::any_of(volume.chunks(), [&](const auto& entry) {
    const glm::vec3 center = (glm::vec3(terrain::chunkOrigin(entry.first)) * volume.voxelSize()) + (side * 0.5f);

    return glm::distance(center, focus) > farthestNear;
  });
}

terrain::SampleBox nearChunkBounds(const terrain::TerrainVolume& volume, const glm::vec3 localPoint,
                                   const float radius)
{
  const float side = static_cast<float>(terrain::chunkSize) * volume.voxelSize();
  std::vector<terrain::ChunkCoord> near;

  for (const auto& entry : volume.chunks())
  {
    const glm::vec3 low = glm::vec3(terrain::chunkOrigin(entry.first)) * volume.voxelSize();

    if (glm::distance(glm::clamp(localPoint, low, low + side), localPoint) <= radius)
    {
      near.push_back(entry.first);
    }
  }

  return terrain::chunkSampleBounds(near);
}

StreamFocuses streamFocuses(const ObjectManager& objects, const terrain::TerrainStore& store,
                            const glm::vec3 worldPoint)
{
  StreamFocuses focuses;

  for (const auto& uuid : store.terrains())
  {
    if (const auto* description = store.description(uuid))
    {
      focuses.emplace(uuid, terrain::streamFocus(objects, uuid, worldPoint, description->voxelSize)
                              * description->voxelSize);
    }
  }

  return focuses;
}

SceneLoadingStatus sceneLoadingStatus(const ObjectManager& objects, const terrain::TerrainStore& store,
                                      const glm::vec3 camera, const StreamFocuses& focuses,
                                      const SurfacePendingQuery& surfacePending)
{
  bool ready = true;
  float total = 0.0f;
  int terrains = 0;

  for (const auto& object : objects.getAllObjects())
  {
    const auto component = object->getComponent<Terrain>(ComponentType::collider);
    const auto transform = object->getComponent<Transform>(ComponentType::transform);

    if (!component || !transform)
    {
      continue;
    }

    const auto uuid = component->getTerrainUUID();
    if (!store.description(uuid))
    {
      continue;
    }

    TerrainView view{ glm::inverse(transform->getOrientation()) * (camera - transform->getPosition()),
                      glm::vec3(0.0f) };

    if (const auto found = focuses.find(uuid); found != focuses.end())
    {
      view.focus = found->second;
    }

    // A camera or terrain placed at infinity has nothing to show, and the engine refuses such a point.
    if (!isFinite(view.camera) || !isFinite(view.focus))
    {
      continue;
    }

    const auto progress = terrainProgress(uuid, store, view, surfacePending);
    ready = ready && progress.ready();
    total += 0.5f * (progress.arrived + progress.shown);
    ++terrains;
  }

  return { ready, terrains == 0 ? 1.0f : total / static_cast<float>(terrains) };
}

LoadingGate::LoadingGate(std::function<double()> clock)
  : m_clock(std::move(clock))
{}

void LoadingGate::begin()
{
  m_state = State::awaitingSnapshot;
  m_beganAt = m_clock();
  m_waitingSince = m_beganAt;
  m_assetsCompleted = 0;
  m_assetsChangedAt = m_beganAt;
  m_progress = 0.0f;
  m_readyLastFrame = false;
  m_focuses.clear();
}

void LoadingGate::snapshotApplied(StreamFocuses focuses)
{
  if (m_state != State::awaitingSnapshot)
  {
    return;
  }

  m_state = State::loading;
  m_waitingSince = m_clock();
  m_progress = snapshotProgress;
  m_focuses = std::move(focuses);
}

bool LoadingGate::changeScene(const std::optional<uuids::uuid>& held, const std::optional<uuids::uuid>& shown)
{
  if (!held || !shown || *held == *shown)
  {
    return false;
  }

  // The server's streams go on in their order, so their focuses still hold.
  auto focuses = std::move(m_focuses);
  begin();
  snapshotApplied(std::move(focuses));

  return true;
}

void LoadingGate::cancel()
{
  m_state = State::idle;
}

LoadingGate::Event LoadingGate::update(const SceneLoadingStatus& status)
{
  if (!covering())
  {
    return Event::none;
  }

  const double now = m_clock();

  // The count never restarts, so the first update after begin may take an old one for progress, once.
  if (status.assets.completed != m_assetsCompleted)
  {
    m_assetsCompleted = status.assets.completed;
    m_assetsChangedAt = now;
  }

  const bool awaitingPlayer = status.playerCameraMissing && now - m_waitingSince < playerCameraGraceSeconds;
  const bool ready = m_state == State::loading && status.ready && status.assets.settled && !awaitingPlayer;

  if (ready && m_readyLastFrame)
  {
    m_state = State::loaded;
    m_progress = 1.0f;
    return Event::loaded;
  }

  m_readyLastFrame = ready;

  if (m_state == State::loading)
  {
    const float models = status.assets.total == 0
      ? 1.0f : static_cast<float>(status.assets.ready) / static_cast<float>(status.assets.total);
    const float share = std::clamp(std::min(status.progress, models), 0.0f, 1.0f);
    const float reached = snapshotProgress + ((1.0f - snapshotProgress) * share);
    m_progress = std::max(m_progress, reached);
  }

  if (now - std::max(m_waitingSince, m_assetsChangedAt) >= loadingTimeLimitSeconds)
  {
    m_state = State::idle;
    return Event::timedOut;
  }

  return Event::none;
}

bool LoadingGate::covering() const
{
  return m_state == State::awaitingSnapshot || m_state == State::loading;
}

bool LoadingGate::awaitingSnapshot() const
{
  return m_state == State::awaitingSnapshot;
}

bool LoadingGate::loaded() const
{
  return m_state == State::loaded;
}

float LoadingGate::progress() const
{
  return m_progress;
}

double LoadingGate::elapsedSeconds() const
{
  return m_clock() - m_beganAt;
}

const StreamFocuses& LoadingGate::focuses() const
{
  return m_focuses;
}
