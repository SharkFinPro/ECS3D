#include "BindingContext.h"
#include <EditBroadcast.h>
#include <Log.h>
#include <Replication.h>
#include <SceneObjectDiff.h>
#include <SoundPreload.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Animator.h>
#include <objects/components/Component.h>
#include <objects/components/PlayerController.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

ObjectManager* BindingContext::s_objectManager = nullptr;
AssetRegistry* BindingContext::s_assetRegistry = nullptr;
std::vector<std::shared_ptr<Object>> BindingContext::s_spawned;
std::vector<uuids::uuid> BindingContext::s_destroyed;
ScriptMoves BindingContext::s_moves;
BindingContext::ComponentEdits BindingContext::s_componentEdits;
std::vector<uuids::uuid> BindingContext::s_structuralComponentChanges;
std::vector<OneShotSound> BindingContext::s_sounds;
std::size_t BindingContext::s_soundsThisTick = 0;
bool BindingContext::s_soundCapWarned = false;
std::unordered_set<uuids::uuid> BindingContext::s_cursorLockWishes;
BindingContext::Preloads BindingContext::s_preloads;
float BindingContext::s_stepSeconds = BindingContext::defaultStepSeconds;
std::uint64_t BindingContext::s_tick = 0;
BindingContext::AttachSpawnedFn BindingContext::s_attachSpawned = nullptr;
void* BindingContext::s_attachContext = nullptr;
BindingContext::RaycastFn BindingContext::s_raycast = nullptr;
BindingContext::OverlapSphereFn BindingContext::s_overlapSphere = nullptr;
BindingContext::ShapeQueryFns BindingContext::s_shapeQueries;
BindingContext::PlayerSlotsQuery BindingContext::s_playerSlotsQuery;
BindingContext::SceneQuery BindingContext::s_sceneQuery;
std::optional<BindingContext::SceneChange> BindingContext::s_sceneChange;

BindingContext::SpawnAttachScope::SpawnAttachScope(const AttachSpawnedFn attach, void* context)
  : m_previousAttach(std::exchange(s_attachSpawned, attach)),
    m_previousContext(std::exchange(s_attachContext, context))
{}

BindingContext::SpawnAttachScope::~SpawnAttachScope()
{
  s_attachSpawned = m_previousAttach;
  s_attachContext = m_previousContext;
}

void BindingContext::attachSpawned(Object& root)
{
  if (s_attachSpawned)
  {
    s_attachSpawned(s_attachContext, root);
  }
}

BindingContext::PreviewScope::PreviewScope(ObjectManager& objectManager)
  : m_objectManager(std::exchange(s_objectManager, &objectManager)),
    m_spawned(std::exchange(s_spawned, {})),
    m_destroyed(std::exchange(s_destroyed, {})),
    m_componentEdits(std::exchange(s_componentEdits, {})),
    m_structuralComponentChanges(std::exchange(s_structuralComponentChanges, {})),
    m_sounds(std::exchange(s_sounds, {})),
    m_moves(std::exchange(s_moves, {})),
    m_soundsThisTick(std::exchange(s_soundsThisTick, 0)),
    m_soundCapWarned(std::exchange(s_soundCapWarned, false)),
    m_cursorLockWishes(std::exchange(s_cursorLockWishes, {})),
    m_preloads(std::exchange(s_preloads, {})),
    m_sceneChange(std::exchange(s_sceneChange, std::nullopt))
{}

BindingContext::PreviewScope::~PreviewScope()
{
  s_objectManager = m_objectManager;
  s_spawned = std::move(m_spawned);
  s_destroyed = std::move(m_destroyed);
  s_componentEdits = std::move(m_componentEdits);
  s_structuralComponentChanges = std::move(m_structuralComponentChanges);
  s_sounds = std::move(m_sounds);
  s_moves = std::move(m_moves);
  s_soundsThisTick = m_soundsThisTick;
  s_soundCapWarned = m_soundCapWarned;
  s_cursorLockWishes = std::move(m_cursorLockWishes);
  s_preloads = std::move(m_preloads);
  s_sceneChange = std::move(m_sceneChange);
}

void BindingContext::setStepSeconds(const float stepSeconds)
{
  if (stepSeconds > 0.0f && std::isfinite(stepSeconds))
  {
    s_stepSeconds = stepSeconds;
  }
}

float BindingContext::getStepSeconds()
{
  return s_stepSeconds;
}

void BindingContext::setTick(const std::uint64_t tick)
{
  s_tick = tick;
}

std::uint64_t BindingContext::getTick()
{
  return s_tick;
}

void BindingContext::setObjectManager(ObjectManager* objectManager)
{
  s_objectManager = objectManager;
}

ObjectManager* BindingContext::getObjectManager()
{
  return s_objectManager;
}

void BindingContext::setAssetRegistry(AssetRegistry* assetRegistry)
{
  s_assetRegistry = assetRegistry;
}

AssetRegistry* BindingContext::getAssetRegistry()
{
  return s_assetRegistry;
}

void BindingContext::recordSpawn(const std::shared_ptr<Object>& object)
{
  s_spawned.push_back(object);
}

void BindingContext::recordDestroy(const uuids::uuid& objectUUID)
{
  s_destroyed.push_back(objectUUID);
}

void BindingContext::sealSpawns()
{
  const auto spawned = takeSpawned();

  const auto carried = sceneObjectDiff::flattenSubtrees(spawned);
  s_moves.spawned.insert(s_moves.spawned.end(), carried.begin(), carried.end());

  for (const auto& object : spawned)
  {
    s_moves.messages.push_back(replication::buildObjectSpawned(*object));
    // Resent whole later, with what changed after it was packed.
    recordStructuralComponentChange(object->getUUID());
  }
}

void BindingContext::recordMove(const Object& object, const Object* parent)
{
  const auto objectUUID = object.getUUID();
  const auto parentUUID = parent ? parent->getUUID() : uuids::uuid{};

  s_moves.messages.push_back(replication::buildSceneEditMessage(
    replication::buildReparentObject(objectUUID, parent ? &parentUUID : nullptr)));

  if (std::ranges::find(s_moves.moved, objectUUID) == s_moves.moved.end())
  {
    s_moves.moved.push_back(objectUUID);
  }
}

void BindingContext::deferSpawnEvents(const std::vector<uuids::uuid>& spawned)
{
  s_moves.spawned.insert(s_moves.spawned.end(), spawned.begin(), spawned.end());
}

ScriptMoves BindingContext::takeMoves()
{
  return std::exchange(s_moves, {});
}

std::vector<std::shared_ptr<Object>> BindingContext::takeSpawned()
{
  auto spawned = std::exchange(s_spawned, {});
  startAnimators(spawned, s_tick);

  return spawned;
}

std::vector<uuids::uuid> BindingContext::takeDestroyed()
{
  return std::exchange(s_destroyed, {});
}

void BindingContext::recordComponentEdit(const uuids::uuid& objectUUID, const std::shared_ptr<Component>& component)
{
  // Two setters on the same component in one tick (e.g. setModel then setTexture) would otherwise queue
  // two entries; the drain packs the component's current state either way, so the second is a byte-identical
  // broadcast.
  if (s_componentEdits.recorded.emplace(objectUUID, component.get()).second)
  {
    s_componentEdits.list.emplace_back(objectUUID, component);
  }
}

std::vector<std::pair<uuids::uuid, std::shared_ptr<Component>>> BindingContext::takeComponentEdits()
{
  return std::exchange(s_componentEdits, {}).list;
}

void BindingContext::recordStructuralComponentChange(const uuids::uuid& objectUUID)
{
  if (std::ranges::find(s_structuralComponentChanges, objectUUID) == s_structuralComponentChanges.end())
  {
    s_structuralComponentChanges.push_back(objectUUID);
  }
}

std::vector<uuids::uuid> BindingContext::takeStructuralComponentChanges()
{
  return std::exchange(s_structuralComponentChanges, {});
}

bool BindingContext::recordSound(const OneShotSound& sound)
{
  if (s_soundsThisTick >= maxSoundsPerTick)
  {
    if (!s_soundCapWarned)
    {
      Log::warn(LogCategory::script, "World.playSound/playSoundFor: more than " + std::to_string(maxSoundsPerTick)
        + " sounds in one tick; the rest are dropped.");
      s_soundCapWarned = true;
    }

    return false;
  }

  ++s_soundsThisTick;
  s_sounds.push_back(sound);
  return true;
}

void BindingContext::beginSoundTick()
{
  s_soundsThisTick = 0;
}

std::vector<OneShotSound> BindingContext::takeSounds()
{
  return std::exchange(s_sounds, {});
}

void BindingContext::discardSounds()
{
  s_sounds.clear();
  s_soundsThisTick = 0;
  s_soundCapWarned = false;
}

void BindingContext::setCursorLockWanted(const uuids::uuid& objectUUID, const bool wanted)
{
  if (wanted)
  {
    s_cursorLockWishes.insert(objectUUID);
  }
  else
  {
    s_cursorLockWishes.erase(objectUUID);
  }
}

bool BindingContext::isCursorLockWanted(const uuids::uuid& objectUUID)
{
  return s_cursorLockWishes.contains(objectUUID);
}

void BindingContext::clearCursorLocks(const std::unordered_set<uuids::uuid>& kept)
{
  std::erase_if(s_cursorLockWishes, [&kept](const uuids::uuid& uuid) { return !kept.contains(uuid); });
}

void BindingContext::requestSceneChange(SceneChange change)
{
  s_sceneChange = std::move(change);
}

bool BindingContext::isSceneChangeRequested()
{
  return s_sceneChange.has_value();
}

std::optional<BindingContext::SceneChange> BindingContext::takeSceneChange()
{
  return std::exchange(s_sceneChange, std::nullopt);
}

std::unordered_set<int32_t> BindingContext::resolveCursorLockSlots(const ObjectManager& objectManager)
{
  std::unordered_set<int32_t> slots;

  std::erase_if(s_cursorLockWishes, [&objectManager, &slots](const uuids::uuid& uuid)
  {
    const auto object = objectManager.getObjectByUUID(uuid);
    if (!object)
    {
      return true;
    }

    if (const auto controller = object->getComponent<PlayerController>(ComponentType::playerController))
    {
      slots.insert(controller->getPlayerSlot());
    }

    return false;
  });

  return slots;
}

bool BindingContext::recordPreload(const uuids::uuid& clip)
{
  if (std::ranges::find(s_preloads.clips, clip) != s_preloads.clips.end())
  {
    return true;
  }

  if (s_preloads.clips.size() >= maxPreloadedSounds)
  {
    if (!s_preloads.capWarned)
    {
      Log::warn(LogCategory::script, "World.preloadSound: more than " + std::to_string(maxPreloadedSounds)
        + " clips in one scene run; the rest are not preloaded.");
      s_preloads.capWarned = true;
    }

    return false;
  }

  s_preloads.clips.push_back(clip);
  return true;
}

std::vector<uuids::uuid> BindingContext::takeNewPreloads()
{
  std::vector<uuids::uuid> added(s_preloads.clips.begin() + static_cast<std::ptrdiff_t>(s_preloads.sent),
                                 s_preloads.clips.end());
  s_preloads.sent = s_preloads.clips.size();
  return added;
}

const std::vector<uuids::uuid>& BindingContext::getPreloads()
{
  return s_preloads.clips;
}

void BindingContext::discardPreloads()
{
  s_preloads = {};
}

void BindingContext::setRaycast(const RaycastFn raycast)
{
  s_raycast = raycast;
}

BindingContext::RaycastFn BindingContext::getRaycast()
{
  return s_raycast;
}

void BindingContext::setOverlapSphere(const OverlapSphereFn overlapSphere)
{
  s_overlapSphere = overlapSphere;
}

BindingContext::OverlapSphereFn BindingContext::getOverlapSphere()
{
  return s_overlapSphere;
}

void BindingContext::setShapeQueries(const ShapeQueryFns& queries)
{
  s_shapeQueries = queries;
}

const BindingContext::ShapeQueryFns& BindingContext::getShapeQueries()
{
  return s_shapeQueries;
}

void BindingContext::setPlayerSlotsQuery(PlayerSlotsQuery query)
{
  s_playerSlotsQuery = std::move(query);
}

const BindingContext::PlayerSlotsQuery& BindingContext::getPlayerSlotsQuery()
{
  return s_playerSlotsQuery;
}

void BindingContext::setSceneQuery(SceneQuery query)
{
  s_sceneQuery = std::move(query);
}

const BindingContext::SceneQuery& BindingContext::getSceneQuery()
{
  return s_sceneQuery;
}
