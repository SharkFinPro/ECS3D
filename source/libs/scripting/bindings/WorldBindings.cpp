#include "WorldBindings.h"
#include "BindingContext.h"
#include <Log.h>
#include <PlayerSlots.h>
#include <assets/AssetRegistry.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/ParticleEmitter.h>
#include <objects/components/Transform.h>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <exception>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
  // Returned strings point into this buffer, valid until the next WorldBindings call on the same
  // thread. Scripts run synchronously on the server loop thread, so the managed caller marshals the
  // result to a C# string immediately (see World.cs) before the next binding call overwrites it.
  thread_local std::string s_returnBuffer;

  // The values an AudioSource would hold after being given these, which must be finite.
  [[nodiscard]] SoundShape withinLimits(const SoundShape& shape)
  {
    const float minDistance = std::clamp(shape.minDistance, AudioSource::shortestDistance,
                                         AudioSource::longestDistance);

    return { .minDistance = minDistance,
             .maxDistance = std::clamp(shape.maxDistance, minDistance, AudioSource::longestDistance),
             .pitch = std::clamp(shape.pitch, AudioSource::minPitch, AudioSource::maxPitch) };
  }

  const char* store(std::string value)
  {
    s_returnBuffer = std::move(value);
    return s_returnBuffer.c_str();
  }

  // Parse an optional uuid argument; an empty/invalid string becomes the nil uuid, which the query
  // treats as "ignore nothing" (real object uuids are never nil).
  uuids::uuid parseIgnore(const char* uuid)
  {
    if (!uuid)
    {
      return {};
    }

    return uuids::uuid::from_string(std::string(uuid)).value_or(uuids::uuid{});
  }

  // Records only a new mark, so an object destroyed twice in one tick is still broadcast once.
  void markForDestroy(ObjectManager& objectManager, const std::shared_ptr<Object>& object)
  {
    if (objectManager.removeObject(object))
    {
      BindingContext::recordDestroy(object->getUUID());
    }
  }

  // Children go first: the server's deletion pass and each client walk the destroys in order and move the
  // children of whatever they remove up a level, so those must already be gone.
  void markSubtreeForDestroy(ObjectManager& objectManager, const std::shared_ptr<Object>& object)
  {
    for (const auto& child : object->getChildren())
    {
      markSubtreeForDestroy(objectManager, child);
    }

    markForDestroy(objectManager, object);
  }
}

WorldBindings WorldBindingsProvider::getBindings()
{
  return WorldBindings {
    .findObjectByName = &bindFindObjectByName,
    .getObjectName = &bindGetObjectName,
    .objectExists = &bindObjectExists,
    .getAllObjectUuids = &bindGetAllObjectUuids,
    .spawnObject = &bindSpawnObject,
    .destroyObject = &bindDestroyObject,
    .raycast = &bindRaycast,
    .overlapSphere = &bindOverlapSphere,
    .spawnPrefab = &bindSpawnPrefab,
    .setObjectName = &bindSetObjectName,
    .spawnEffect = &bindSpawnEffect,
    .playSound = &bindPlaySound,
    .playSoundFor = &bindPlaySoundFor,
    .getPlayerSlots = &bindGetPlayerSlots,
    .playSoundShaped = &bindPlaySoundShaped,
    .playSoundShapedFor = &bindPlaySoundShapedFor,
    .preloadSound = &bindPreloadSound
  };
}

const char* WorldBindingsProvider::bindFindObjectByName(const char* name)
{
  const auto objectManager = BindingContext::getObjectManager();
  if (!objectManager || !name)
  {
    return store("");
  }

  const std::string target(name);
  for (const auto& object : objectManager->getAllObjects())
  {
    if (object->getName() == target)
    {
      return store(uuids::to_string(object->getUUID()));
    }
  }

  // An object a script spawned earlier in this same pass is still only pending (see ObjectManager::
  // addObject / ScriptPassGuard) - objectExists/getObjectName/destroyObject already see it through
  // getObjectByUUID, so a name lookup has to as well, or the world it describes is inconsistent.
  for (const auto& object : objectManager->getPendingAdditions())
  {
    if (object->getName() == target)
    {
      return store(uuids::to_string(object->getUUID()));
    }
  }

  return store("");
}

const char* WorldBindingsProvider::bindGetObjectName(const char* uuid)
{
  const auto objectManager = BindingContext::getObjectManager();
  if (!objectManager || !uuid)
  {
    return store("");
  }

  const auto parsed = uuids::uuid::from_string(std::string(uuid));
  if (!parsed.has_value())
  {
    return store("");
  }

  const auto object = objectManager->getObjectByUUID(parsed.value());
  if (!object)
  {
    return store("");
  }

  return store(object->getName());
}

bool WorldBindingsProvider::bindSetObjectName(const char* uuid, const char* name)
{
  const auto objectManager = BindingContext::getObjectManager();
  if (!objectManager || !uuid || !name || name[0] == '\0')
  {
    return false;
  }

  const auto parsed = uuids::uuid::from_string(std::string(uuid));
  if (!parsed.has_value())
  {
    return false;
  }

  const auto object = objectManager->getObjectByUUID(parsed.value());
  if (!object)
  {
    return false;
  }

  // Due to leave the scene in this tick's deletion pass, after the structural broadcast that would carry
  // the rename.
  if (objectManager->isMarkedForDeletion(object))
  {
    return false;
  }

  object->setName(name);
  BindingContext::recordStructuralComponentChange(object->getUUID());

  return true;
}

bool WorldBindingsProvider::bindObjectExists(const char* uuid)
{
  const auto objectManager = BindingContext::getObjectManager();
  if (!objectManager || !uuid)
  {
    return false;
  }

  const auto parsed = uuids::uuid::from_string(std::string(uuid));
  if (!parsed.has_value())
  {
    return false;
  }

  return objectManager->getObjectByUUID(parsed.value()) != nullptr;
}

const char* WorldBindingsProvider::bindGetAllObjectUuids()
{
  const auto objectManager = BindingContext::getObjectManager();
  if (!objectManager)
  {
    return store("");
  }

  // UUIDs never contain commas, so a comma-delimited list marshals back cleanly (see World.cs).
  std::string result;
  for (const auto& object : objectManager->getAllObjects())
  {
    if (!result.empty())
    {
      result += ',';
    }
    result += uuids::to_string(object->getUUID());
  }

  // Include what a script spawned earlier in this same pass but is still only pending (see
  // ObjectManager::addObject / ScriptPassGuard) - otherwise this list would disagree with objectExists,
  // which already resolves a pending object through getObjectByUUID.
  for (const auto& object : objectManager->getPendingAdditions())
  {
    if (!result.empty())
    {
      result += ',';
    }
    result += uuids::to_string(object->getUUID());
  }

  return store(result);
}

const char* WorldBindingsProvider::bindSpawnObject(const char* name, const float x, const float y, const float z)
{
  const auto objectManager = BindingContext::getObjectManager();
  if (!objectManager)
  {
    return store("");
  }

  // A stopped scene's tree is the authored one, so a spawn from a constructor or stop() there would be saved.
  if (!objectManager->isStarted())
  {
    Log::warn(LogCategory::script, "World.spawnObject ignored: the scene is not running.");
    return store("");
  }

  // The default Object ctor already attaches a Transform. addObject assigns the manager + a fresh uuid,
  // and starts the newborn - a script only runs while the scene is running, so its transform is
  // positioned below with live component state rather than the stopped values physics would read.
  auto object = std::make_shared<Object>(name ? std::string(name) : std::string("Object"));
  objectManager->addObject(object);

  if (const auto transform = object->getComponent<Transform>(ComponentType::transform))
  {
    transform->setPosition({ x, y, z });
  }

  // Record it so ServerApp can broadcast the spawn after the tick (scripting can't reach the net layer).
  BindingContext::recordSpawn(object);

  return store(uuids::to_string(object->getUUID()));
}

const char* WorldBindingsProvider::bindSpawnPrefab(const char* prefabUuid, const float x, const float y, const float z)
{
  const auto objectManager = BindingContext::getObjectManager();
  const auto assetRegistry = BindingContext::getAssetRegistry();
  if (!objectManager || !assetRegistry || !prefabUuid)
  {
    return store("");
  }

  // A stopped scene's tree is the authored one, so a spawn from a constructor or stop() there would be saved.
  if (!objectManager->isStarted())
  {
    Log::warn(LogCategory::script, "World.spawnPrefab ignored: the scene is not running.");
    return store("");
  }

  const auto parsed = uuids::uuid::from_string(std::string(prefabUuid));
  if (!parsed.has_value())
  {
    return store("");
  }

  // The body is carried inline on the asset record; null when the uuid isn't a prefab or the blob is bad.
  const auto body = assetRegistry->getPrefabBody(parsed.value());
  if (!body.is_object())
  {
    Log::warn(LogCategory::script, std::string("No prefab body for ") + prefabUuid);
    return store("");
  }

  // instantiate registers every node of the subtree through addObject, which starts what it registers
  // while the scene is running - so the instance already has live component state by the time its root
  // is positioned below, rather than the stopped values physics and replication would otherwise read.
  std::shared_ptr<Object> object;
  try
  {
    object = objectManager->instantiate(body);
  }
  catch (const std::exception& e)
  {
    // instantiate throws on a malformed body (e.g. a component type this build doesn't know). A bad prefab
    // must degrade to "no spawn", never take down the tick loop.
    Log::error(LogCategory::script,
               std::string("Failed to instantiate prefab ") + prefabUuid + ": " + e.what());
    return store("");
  }

  if (const auto transform = object->getComponent<Transform>(ComponentType::transform))
  {
    transform->setPosition({ x, y, z });
  }

  // One recorded spawn: Object::pack carries the whole subtree, so the client splices in the same tree.
  BindingContext::recordSpawn(object);

  return store(uuids::to_string(object->getUUID()));
}

const char* WorldBindingsProvider::bindSpawnEffect(const char* effectUuid, const float x, const float y, const float z,
                                                   const float rx, const float ry, const float rz)
{
  const auto objectManager = BindingContext::getObjectManager();
  const auto assetRegistry = BindingContext::getAssetRegistry();
  if (!objectManager || !assetRegistry || !effectUuid)
  {
    return store("");
  }

  if (!objectManager->isStarted())
  {
    Log::warn(LogCategory::script, "World.spawnEffect ignored: the scene is not running.");
    return store("");
  }

  const auto parsed = uuids::uuid::from_string(std::string(effectUuid));
  if (!parsed.has_value())
  {
    return store("");
  }

  const auto* record = assetRegistry->getByUUIDOfType(parsed.value(), AssetType::ParticleEffect);
  if (!record || !assetRegistry->particleEffect(parsed.value()))
  {
    Log::warn(LogCategory::script, std::string("No particle effect for ") + effectUuid);
    return store("");
  }

  // A component added before addObject is seeded by the object's start, so the emitter is live and playing at once.
  auto object = std::make_shared<Object>(record->displayName.empty() ? record->path : record->displayName);

  const auto emitter = std::make_shared<ParticleEmitter>();
  emitter->setEffect(parsed.value());
  emitter->setDestroyWhenFinished(true);
  object->addComponent(emitter);

  objectManager->addObject(object);

  if (const auto transform = object->getComponent<Transform>(ComponentType::transform))
  {
    transform->setPosition({ x, y, z });
    transform->setRotation({ rx, ry, rz });
  }

  BindingContext::recordSpawn(object);

  return store(uuids::to_string(object->getUUID()));
}

bool WorldBindingsProvider::bindPlaySound(const char* clipUuid, const float x, const float y, const float z,
                                          const float volume, const uint8_t group)
{
  return queueSound(std::nullopt, clipUuid, x, y, z, volume, group, {});
}

bool WorldBindingsProvider::bindPlaySoundFor(const int32_t playerSlot, const char* clipUuid, const float x,
                                             const float y, const float z, const float volume, const uint8_t group)
{
  return bindPlaySoundShapedFor(playerSlot, clipUuid, x, y, z, volume, group, {});
}

bool WorldBindingsProvider::bindPlaySoundShaped(const char* clipUuid, const float x, const float y, const float z,
                                                const float volume, const uint8_t group, const SoundShape shape)
{
  return queueSound(std::nullopt, clipUuid, x, y, z, volume, group, shape);
}

bool WorldBindingsProvider::bindPlaySoundShapedFor(const int32_t playerSlot, const char* clipUuid, const float x,
                                                   const float y, const float z, const float volume,
                                                   const uint8_t group, const SoundShape shape)
{
  // No connection can hold such a slot, so there is nobody to send to.
  if (playerSlot < 0 || playerSlot > maxPlayerSlot)
  {
    return false;
  }

  return queueSound(playerSlot, clipUuid, x, y, z, volume, group, shape);
}

bool WorldBindingsProvider::queueSound(const std::optional<int32_t> playerSlot, const char* clipUuid, const float x,
                                       const float y, const float z, const float volume, const uint8_t group,
                                       const SoundShape& shape)
{
  const auto objectManager = BindingContext::getObjectManager();
  const auto assetRegistry = BindingContext::getAssetRegistry();
  if (!objectManager || !assetRegistry || !clipUuid)
  {
    return false;
  }

  if (!objectManager->isStarted())
  {
    Log::warn(LogCategory::script, "World.playSound/playSoundFor ignored: the scene is not running.");
    return false;
  }

  const auto parsed = uuids::uuid::from_string(std::string(clipUuid));
  if (!parsed.has_value() || !assetRegistry->getByUUIDOfType(parsed.value(), AssetType::Audio))
  {
    Log::warn(LogCategory::script, std::string("No audio asset for ") + clipUuid);
    return false;
  }

  const bool finite = std::isfinite(x) && std::isfinite(y) && std::isfinite(z) && std::isfinite(volume)
    && std::isfinite(shape.minDistance) && std::isfinite(shape.maxDistance) && std::isfinite(shape.pitch);
  if (!finite || !isAudioGroup(static_cast<AudioGroup>(group)))
  {
    Log::warn(LogCategory::script, "World.playSound/playSoundFor ignored: a non-finite value or an unknown group.");
    return false;
  }

  return BindingContext::recordSound({ .clip = parsed.value(), .position = { x, y, z },
                                       .volume = std::clamp(volume, 0.0f, 1.0f),
                                       .group = static_cast<AudioGroup>(group), .shape = withinLimits(shape),
                                       .playerSlot = playerSlot });
}

void WorldBindingsProvider::bindDestroyObject(const char* uuid, const bool keepChildren)
{
  const auto objectManager = BindingContext::getObjectManager();
  if (!objectManager || !uuid)
  {
    return;
  }

  const auto parsed = uuids::uuid::from_string(std::string(uuid));
  if (!parsed.has_value())
  {
    return;
  }

  const auto object = objectManager->getObjectByUUID(parsed.value());
  if (!object)
  {
    return;
  }

  // Mark for deletion (never mutate the object list mid script iteration); ServerApp broadcasts the
  // destroys and calls deleteObjectsMarkedForDeletion after the tick.
  if (keepChildren)
  {
    markForDestroy(*objectManager, object);
  }
  else
  {
    markSubtreeForDestroy(*objectManager, object);
  }
}

const char* WorldBindingsProvider::bindGetPlayerSlots()
{
  const auto& query = BindingContext::getPlayerSlotsQuery();
  if (!query)
  {
    return store("");
  }

  std::string result;
  for (const auto slot : query())
  {
    if (!result.empty())
    {
      result += ',';
    }

    result += std::to_string(slot);
  }

  return store(std::move(result));
}

bool WorldBindingsProvider::bindPreloadSound(const char* clipUuid)
{
  const auto objectManager = BindingContext::getObjectManager();
  const auto assetRegistry = BindingContext::getAssetRegistry();
  if (!objectManager || !assetRegistry || !clipUuid)
  {
    return false;
  }

  if (!objectManager->isStarted())
  {
    Log::warn(LogCategory::script, "World.preloadSound ignored: the scene is not running.");
    return false;
  }

  const auto parsed = uuids::uuid::from_string(std::string(clipUuid));
  if (!parsed.has_value() || !assetRegistry->getByUUIDOfType(parsed.value(), AssetType::Audio))
  {
    Log::warn(LogCategory::script, std::string("No audio asset for ") + clipUuid);
    return false;
  }

  return BindingContext::recordPreload(parsed.value());
}

const char* WorldBindingsProvider::bindRaycast(const float ox, const float oy, const float oz,
                                               const float dx, const float dy, const float dz,
                                               const float maxDistance, const uint32_t layerMask,
                                               const char* ignoreUuid, const bool includeTriggers)
{
  const auto objectManager = BindingContext::getObjectManager();
  const auto raycast = BindingContext::getRaycast();
  if (!objectManager || !raycast)
  {
    return store("");
  }

  uuids::uuid hitObject;
  glm::vec3 hitPoint(0.0f);
  glm::vec3 hitNormal(0.0f);
  float hitDistance = 0.0f;

  if (!raycast(*objectManager, { ox, oy, oz }, { dx, dy, dz }, maxDistance, layerMask,
               parseIgnore(ignoreUuid), hitObject, hitPoint, hitNormal, hitDistance, includeTriggers))
  {
    return store("");
  }

  // "uuid,dist,px,py,pz,nx,ny,nz" - uuids have no commas, so this parses cleanly on the managed side.
  std::string result = uuids::to_string(hitObject);
  for (const float value : { hitDistance, hitPoint.x, hitPoint.y, hitPoint.z,
                             hitNormal.x, hitNormal.y, hitNormal.z })
  {
    result += ',';
    result += std::to_string(value);
  }

  return store(result);
}

const char* WorldBindingsProvider::bindOverlapSphere(const float cx, const float cy, const float cz,
                                                     const float radius, const uint32_t layerMask,
                                                     const char* ignoreUuid, const bool includeTriggers)
{
  const auto objectManager = BindingContext::getObjectManager();
  const auto overlapSphere = BindingContext::getOverlapSphere();
  if (!objectManager || !overlapSphere)
  {
    return store("");
  }

  std::vector<uuids::uuid> results;
  overlapSphere(*objectManager, { cx, cy, cz }, radius, layerMask, parseIgnore(ignoreUuid), results, includeTriggers);

  std::string out;
  for (const auto& uuid : results)
  {
    if (!out.empty())
    {
      out += ',';
    }
    out += uuids::to_string(uuid);
  }

  return store(out);
}
