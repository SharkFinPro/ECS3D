#include "ScriptSystem.h"
#include "ScriptDirectories.h"
#include "ScriptFieldEdit.h"
#include <RefusalLog.h>
#include <ScriptObjectReferences.h>
#include "bindings/BindingContext.h"
#include "bindings/ScriptFaultBindings.h"
#include <Log.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/Script.h>
#include <scenes/SceneAsset.h>
#include <scenes/SceneCarry.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <system_error>
#include <utility>

namespace {
  // Exit and trigger events carry no contact.
  std::optional<TickNeed> contactNeedOf(const CollisionEvent event)
  {
    switch (event)
    {
      case CollisionEvent::enter:
        return TickNeed::enterContact;
      case CollisionEvent::stay:
        return TickNeed::stayContact;
      default:
        return std::nullopt;
    }
  }

  // The Script the pair names right now, pending objects included; nullptr when there is none.
  const Component* liveScript(const ObjectManager& objectManager,
                              const uuids::uuid& uuid,
                              const std::string& className)
  {
    const auto object = objectManager.getObjectByUUID(uuid);
    if (!object)
    {
      return nullptr;
    }

    for (const auto& component : object->getScripts())
    {
      if (const auto* script = dynamic_cast<const Script*>(component.get()); script && script->hasClassName(className))
      {
        return script;
      }
    }

    return nullptr;
  }

  // Objects spawned this pass already have instances, but join getAllObjects only when the tick ends.
  template <typename Visit>
  void forEachObjectWithPending(const ObjectManager& objectManager, const Visit& visit)
  {
    for (const auto& object : objectManager.getAllObjects())
    {
      visit(object);
    }

    for (const auto& object : objectManager.getPendingAdditions())
    {
      visit(object);
    }
  }
}

ScriptSystem::ScriptSystem(RuntimeFactory makeRuntime, std::vector<std::filesystem::path> scriptDirectories)
  : m_makeRuntime(std::move(makeRuntime)),
    m_scriptDirectories(std::move(scriptDirectories))
{}

ScriptSystem::ScriptSystem(RuntimeFactory makeRuntime, std::filesystem::path scriptDirectory)
  : ScriptSystem(std::move(makeRuntime), std::vector{ std::move(scriptDirectory) })
{}

ScriptSystem::~ScriptSystem() = default;

void ScriptSystem::useTimes(std::shared_ptr<ScriptTimes> times)
{
  m_times = std::move(times);
}

void ScriptSystem::warmUp()
{
  ensureEngine();
}

std::optional<std::vector<ScriptClassInfo>> ScriptSystem::scriptClassNames() const
{
  return m_engine ? m_engine->scriptClassNames() : std::nullopt;
}

void ScriptSystem::ensureEngine()
{
  if (m_engine)
  {
    return;
  }

  // Built once on first use (compiling the user scripts is heavy); a throw leaves m_engine null so the
  // next call retries.
  m_engine = m_makeRuntime();

  m_scriptsSnapshot = takeSnapshot();
}

const std::vector<ScriptFault>& ScriptSystem::currentFaults()
{
  collectFaults();
  return m_faults;
}

void ScriptSystem::collectFaults()
{
  for (auto& report : ScriptFaultBindingsProvider::take())
  {
    const auto [held, added] = m_faultIndex.try_emplace(cacheKey(report.owner, report.className), m_faults.size());
    if (added)
    {
      m_faults.push_back(std::move(report));
    }
    else
    {
      m_faults[held->second] = std::move(report);
    }
  }
}

void ScriptSystem::dropFault(const uuids::uuid& owner, const std::string& className)
{
  collectFaults();
  if (m_faults.empty())
  {
    return;
  }

  const auto held = m_faultIndex.find(cacheKey(owner, className));
  if (held == m_faultIndex.end())
  {
    return;
  }

  const auto index = held->second;
  m_faultIndex.erase(held);

  // The last entry takes the gap, so nothing else moves.
  if (index + 1 != m_faults.size())
  {
    m_faults[index] = std::move(m_faults.back());
    m_faultIndex[cacheKey(m_faults[index].owner, m_faults[index].className)] = index;
  }

  m_faults.pop_back();
}

void ScriptSystem::forgetFailures(const std::unordered_set<uuids::uuid>& kept)
{
  collectFaults();
  std::erase_if(m_faults, [&kept](const ScriptFault& fault) { return !kept.contains(fault.owner); });
  m_faultIndex.clear();
  for (std::size_t index = 0; index < m_faults.size(); ++index)
  {
    m_faultIndex.emplace(cacheKey(m_faults[index].owner, m_faults[index].className), index);
  }
  m_unresolved.clear();
  m_unresolvedSceneScripts.clear();
}

void ScriptSystem::start(ObjectManager& objectManager)
{
  ensureEngine();

  BindingContext::setObjectManager(&objectManager);

  startObjects(objectManager);
}

void ScriptSystem::start(SceneAsset& scene)
{
  ensureEngine();

  const auto objectManager = scene.getObjectManager();
  BindingContext::setObjectManager(objectManager.get());

  const ObjectManager::ScriptPassGuard scriptPassGuard(*objectManager);
  const BindingContext::SpawnAttachScope spawnAttachScope(&attachSpawnedScripts, this);

  // Scene scripts start before every object script. Iterates a copy of the list, since a script's start()
  // could reach code that edits it.
  for (const auto& script : std::vector(scene.getScripts()))
  {
    attachSceneScript(scene, script);
    if (isSceneScriptAttached(scene.getUUID(), script->getClassName()))
    {
      startSceneScriptIfNeeded(scene.getUUID(), script->getClassName());
    }
  }

  startObjects(*objectManager);

  dispatchSceneEvent(scene, SceneEvent::loaded);
}

void ScriptSystem::startObjects(ObjectManager& objectManager)
{
  // Spawns from a script callback are deferred while this loop runs; see fixedUpdate.
  const ObjectManager::ScriptPassGuard scriptPassGuard(objectManager);
  const BindingContext::SpawnAttachScope spawnAttachScope(&attachSpawnedScripts, this);

  for (const auto& object : objectManager.getAllObjects())
  {
    for (const auto& scriptComponent : object->getScripts())
    {
      const auto script = std::dynamic_pointer_cast<Script>(scriptComponent);
      if (!script)
      {
        continue;
      }

      attach(*object, script);
      if (isAttached(object->getUUID(), script->getClassName()))
      {
        startIfNeeded(object->getUUID(), script->getClassName());
      }
    }
  }
}

void ScriptSystem::stop(ObjectManager& objectManager)
{
  if (!m_engine)
  {
    return;
  }

  BindingContext::setObjectManager(&objectManager);

  stopObjects(objectManager);
  forgetFailures();
}

std::unordered_set<uuids::uuid> ScriptSystem::stop(SceneAsset& scene, const std::vector<uuids::uuid>& carriedRoots)
{
  if (!m_engine)
  {
    return subtreeUUIDs(*scene.getObjectManager(), carriedRoots);
  }

  const auto objectManager = scene.getObjectManager();
  BindingContext::setObjectManager(objectManager.get());

  // Before any stop(), so the handler still sees a fully running scene.
  dispatchSceneEvent(scene, SceneEvent::unloading);

  // Object scripts first, then the scene's, so a scene script outlives everything it coordinates.
  stopLeftBehind(*objectManager, carriedRoots);
  stopSceneScripts(scene);

  // Again, for what a scene script's stop() moved or destroyed.
  auto carried = stopLeftBehind(*objectManager, carriedRoots);
  forgetFailures(carried);

  return carried;
}

std::unordered_set<uuids::uuid> ScriptSystem::stopLeftBehind(ObjectManager& objectManager,
                                                             const std::vector<uuids::uuid>& carriedRoots)
{
  auto carried = subtreeUUIDs(objectManager, carriedRoots);

  while (true)
  {
    stopObjects(objectManager, carried);

    auto next = subtreeUUIDs(objectManager, carriedRoots);
    if (next == carried)
    {
      return carried;
    }

    carried = std::move(next);
  }
}

void ScriptSystem::stopSceneScripts(const SceneAsset& scene)
{
  for (const auto& script : std::vector(scene.getScripts()))
  {
    const auto& className = script->getClassName();
    if (!isSceneScriptAttached(scene.getUUID(), className))
    {
      continue;
    }

    if (m_startedSceneScripts.contains(cacheKey(scene.getUUID(), className)))
    {
      m_engine->stop(uuids::to_string(scene.getUUID()).c_str(), className.c_str());
    }

    detachSceneScript(scene.getUUID(), className);
  }

  detachSceneScriptOrphans(scene);
}

void ScriptSystem::stopObjects(ObjectManager& objectManager, const std::unordered_set<uuids::uuid>& carried)
{
  // Spawns from a script callback are deferred while this loop runs; see fixedUpdate.
  const ObjectManager::ScriptPassGuard scriptPassGuard(objectManager);

  // Copied, since a stop() that spawns grows the pending list.
  auto objects = objectManager.getPendingAdditions();
  objects.insert(objects.begin(), objectManager.getAllObjects().begin(), objectManager.getAllObjects().end());

  for (const auto& object : objects)
  {
    if (carried.contains(object->getUUID()))
    {
      continue;
    }

    for (const auto& scriptComponent : object->getScripts())
    {
      const auto script = std::dynamic_pointer_cast<Script>(scriptComponent);
      if (!script)
      {
        continue;
      }

      const auto uuid = object->getUUID();
      const auto className = script->getClassName();

      if (!isAttached(uuid, className))
      {
        continue;
      }

      if (m_started.contains(cacheKey(uuid, className)))
      {
        m_engine->stop(uuids::to_string(uuid).c_str(), className.c_str());
      }

      detach(uuid, className);
    }
  }

  // Anything still attached belongs to a Script component or an object that left the scene during the
  // run; the loop above cannot reach it, so the sweep is what leaves only carried instances in m_attached.
  detachOrphans(objectManager);
}

void ScriptSystem::fixedUpdate(ObjectManager& objectManager, const float dt)
{
  ensureEngine();

  // Point the C-ABI bindings at the scene so script callbacks (applyForce, move, ...) can resolve a
  // uuid to its object while they run.
  BindingContext::setObjectManager(&objectManager);
  BindingContext::setStepSeconds(dt);

  checkForScriptChanges([&] { syncFieldsToData(objectManager); }, dt);

  // After the reload, whose stop() calls run while the runtime is iterating its instances.
  const BindingContext::SpawnAttachScope spawnAttachScope(&attachSpawnedScripts, this);

  // Before the attach loop, so an instance orphaned since the last sweep is gone by the time attach
  // looks at the component that replaced it.
  detachOrphans(objectManager);

  // World.spawnObject/spawnPrefab, called from a script running inside this loop, must not append
  // straight to objectManager's live m_allObjects/m_objects: this range-for holds iterators into that
  // vector, and a reallocation mid-loop is undefined behavior. The guard makes addObject defer the new
  // object instead - it is still immediately usable (getObjectByUUID finds it, its transform can be set),
  // it just doesn't join getAllObjects() until flushPendingAdditions runs after the tick.
  const ObjectManager::ScriptPassGuard scriptPassGuard(objectManager);

  fixedUpdateObjects(objectManager, dt);
}

void ScriptSystem::fixedUpdate(SceneAsset& scene, const float dt)
{
  ensureEngine();

  const auto objectManager = scene.getObjectManager();
  BindingContext::setObjectManager(objectManager.get());
  BindingContext::setStepSeconds(dt);

  checkForScriptChanges([&] { syncFieldsToData(scene); }, dt);

  // After the reload, whose stop() calls run while the runtime is iterating its instances.
  const BindingContext::SpawnAttachScope spawnAttachScope(&attachSpawnedScripts, this);

  detachOrphans(*objectManager);
  detachSceneScriptOrphans(scene);

  // Held across the scene scripts too: one of them can spawn objects through the World bindings.
  const ObjectManager::ScriptPassGuard scriptPassGuard(*objectManager);

  for (const auto& script : std::vector(scene.getScripts()))
  {
    const auto& className = script->getClassName();
    if (!isSceneScriptAttached(scene.getUUID(), className))
    {
      attachSceneScript(scene, script);
    }

    if (!isSceneScriptAttached(scene.getUUID(), className))
    {
      continue;
    }

    startSceneScriptIfNeeded(scene.getUUID(), className);

    const auto handle = m_attachedSceneScripts.at(cacheKey(scene.getUUID(), className)).handle;
    if (m_engine->needsTick(handle, TickNeed::fixedUpdate))
    {
      const auto timing = m_times->measure(className);
      m_engine->fixedUpdate(handle, dt);
    }
  }

  fixedUpdateObjects(*objectManager, dt);
}

void ScriptSystem::fixedUpdateObjects(ObjectManager& objectManager, const float dt)
{
  for (const auto& object : objectManager.getAllObjects())
  {
    for (const auto& scriptComponent : object->getScripts())
    {
      const auto script = std::dynamic_pointer_cast<Script>(scriptComponent);
      if (!script)
      {
        continue;
      }

      // Lazily (re)create the instance if needed - restores instances after a hot reload, and covers a
      // script added to a running scene (new component, or an object spawned by World.spawnObject/
      // spawnPrefab).
      const auto uuid = object->getUUID();
      const auto className = script->getClassName();
      const auto* instance = m_attachedIndex.instanceOf(uuid, className);
      if (!instance)
      {
        attach(*object, script);
        instance = m_attachedIndex.instanceOf(uuid, className);
      }

      if (!instance)
      {
        continue;
      }

      // The scene is running here (fixedUpdate is only called while it is), so any instance that isn't
      // started yet - whether just attached above or attached earlier by attachAll while the snapshot
      // was built - gets its one start() before this first tick.
      if (!instance->started)
      {
        startIfNeeded(uuid, className);
      }

      if (m_engine->needsTick(instance->handle, TickNeed::fixedUpdate))
      {
        const auto timing = m_times->measure(className);
        m_engine->fixedUpdate(instance->handle, dt);
      }
    }
  }
}

void ScriptSystem::variableUpdate(ObjectManager& objectManager)
{
  if (!m_engine)
  {
    return;
  }

  BindingContext::setObjectManager(&objectManager);

  // Same reasoning as fixedUpdate's guard: a script below can spawn an object through World bindings while
  // this range-for holds iterators into objectManager's live list, so additions must defer until the pass
  // ends.
  const ObjectManager::ScriptPassGuard scriptPassGuard(objectManager);
  const BindingContext::SpawnAttachScope spawnAttachScope(&attachSpawnedScripts, this);

  variableUpdateObjects(objectManager);
}

void ScriptSystem::variableUpdate(SceneAsset& scene)
{
  if (!m_engine)
  {
    return;
  }

  const auto objectManager = scene.getObjectManager();
  BindingContext::setObjectManager(objectManager.get());

  const ObjectManager::ScriptPassGuard scriptPassGuard(*objectManager);
  const BindingContext::SpawnAttachScope spawnAttachScope(&attachSpawnedScripts, this);

  for (const auto& script : std::vector(scene.getScripts()))
  {
    const auto& className = script->getClassName();

    // Like object scripts, only an instance fixedUpdate or start already attached runs here.
    if (!isSceneScriptAttached(scene.getUUID(), className))
    {
      continue;
    }

    startSceneScriptIfNeeded(scene.getUUID(), className);

    const auto handle = m_attachedSceneScripts.at(cacheKey(scene.getUUID(), className)).handle;
    if (m_engine->needsTick(handle, TickNeed::variableUpdate))
    {
      const auto timing = m_times->measure(className);
      m_engine->variableUpdate(handle);
    }
  }

  variableUpdateObjects(*objectManager);
}

void ScriptSystem::variableUpdateObjects(ObjectManager& objectManager)
{
  for (const auto& object : objectManager.getAllObjects())
  {
    for (const auto& scriptComponent : object->getScripts())
    {
      const auto script = std::dynamic_pointer_cast<Script>(scriptComponent);
      if (!script)
      {
        continue;
      }

      // Only run instances that have already been attached (fixedUpdate owns lazy attachment); a script
      // added this same tick waits for fixedUpdate to attach it and runs variableUpdate from next tick on.
      const auto uuid = object->getUUID();
      const auto className = script->getClassName();
      const auto* instance = m_attachedIndex.instanceOf(uuid, className);
      if (!instance)
      {
        continue;
      }

      // attachAll (run from broadcastSnapshot, running or not) can attach an instance before the scene's
      // tick loop ever reaches it; start it here, before its first variableUpdate, since the scene is
      // running whenever this runs.
      if (!instance->started)
      {
        startIfNeeded(uuid, className);
      }

      if (m_engine->needsTick(instance->handle, TickNeed::variableUpdate))
      {
        const auto timing = m_times->measure(className);
        m_engine->variableUpdate(instance->handle);
      }
    }
  }
}

void ScriptSystem::dispatchCollisionEvent(ObjectManager& objectManager,
                                          const uuids::uuid& objectA,
                                          const uuids::uuid& objectB,
                                          const CollisionEvent event,
                                          const CollisionContact* contact)
{
  if (!m_engine)
  {
    return;
  }

  // Point the bindings at the scene so a script's collision handler can resolve uuids (move, applyForce,
  // World queries) while it runs, just like fixedUpdate does.
  BindingContext::setObjectManager(&objectManager);
  const BindingContext::SpawnAttachScope spawnAttachScope(&attachSpawnedScripts, this);

  dispatchCollisionTo(objectManager, objectA, objectB, event, contact);

  std::optional<CollisionContact> mirrored;
  if (contact)
  {
    mirrored = *contact;
    mirrored->normal = -mirrored->normal;
    mirrored->impulse = -mirrored->impulse;
  }

  dispatchCollisionTo(objectManager, objectB, objectA, event, mirrored ? &*mirrored : nullptr);
}

void ScriptSystem::dispatchAnimationFinished(ObjectManager& objectManager,
                                             const uuids::uuid& object,
                                             const std::string& clipName)
{
  if (!m_engine || !m_attachedIndex.hasAnyAttached(object))
  {
    return;
  }

  const auto target = objectManager.getObjectByUUID(object);
  if (!target)
  {
    return;
  }

  BindingContext::setObjectManager(&objectManager);
  const BindingContext::SpawnAttachScope spawnAttachScope(&attachSpawnedScripts, this);

  const auto uuid = uuids::to_string(object);

  for (const auto& scriptComponent : target->getScripts())
  {
    const auto script = std::dynamic_pointer_cast<Script>(scriptComponent);
    if (!script || !m_attachedIndex.instanceOf(object, script->getClassName()))
    {
      continue;
    }

    const auto className = script->getClassName();
    const auto timing = m_times->measure(className);
    m_engine->onAnimationFinished(uuid.c_str(), className.c_str(), clipName.c_str());
  }
}

bool ScriptSystem::hasScripts(const uuids::uuid& objectA, const uuids::uuid& objectB) const
{
  return m_engine && (m_attachedIndex.hasAnyAttached(objectA) || m_attachedIndex.hasAnyAttached(objectB));
}

bool ScriptSystem::needsContact(const uuids::uuid& objectA,
                                const uuids::uuid& objectB,
                                const CollisionEvent event) const
{
  const auto need = contactNeedOf(event);
  if (!m_engine || !need)
  {
    return false;
  }

  const auto reads = [this, &need](const AttachedScripts::Instance& instance)
  {
    return m_engine->needsTick(instance.handle, *need);
  };

  return m_attachedIndex.anyInstanceOf(objectA, reads) || m_attachedIndex.anyInstanceOf(objectB, reads);
}

void ScriptSystem::dispatchCollisionTo(ObjectManager& objectManager,
                                       const uuids::uuid& target,
                                       const uuids::uuid& other,
                                       const CollisionEvent event,
                                       const CollisionContact* contact) const
{
  if (!m_attachedIndex.hasAnyAttached(target))
  {
    return;
  }

  const auto object = objectManager.getObjectByUUID(target);
  if (!object)
  {
    // The object was destroyed (e.g. this is the exit event for a contact that ended because it was
    // removed). Nothing to notify on this side.
    return;
  }

  const auto targetStr = uuids::to_string(target);
  const auto otherStr = uuids::to_string(other);
  const auto eventCode = static_cast<int>(event);
  const auto need = contactNeedOf(event);

  for (const auto& scriptComponent : object->getScripts())
  {
    const auto script = std::dynamic_pointer_cast<Script>(scriptComponent);
    if (!script)
    {
      continue;
    }

    // Only notify instances that have been attached + started (mirrors variableUpdate's guard).
    const auto className = script->getClassName();
    const auto* instance = m_attachedIndex.instanceOf(target, className);
    if (!instance)
    {
      continue;
    }

    const bool reads = contact && need && m_engine->needsTick(instance->handle, *need);
    const auto timing = m_times->measure(className);
    m_engine->onCollision(targetStr.c_str(), className.c_str(), otherStr.c_str(), eventCode,
                          reads ? contact : nullptr);
  }
}

void ScriptSystem::dispatchSceneEvent(SceneAsset& scene,
                                      const SceneEvent event,
                                      const uuids::uuid* object,
                                      const int slot)
{
  if (!m_engine || m_startedSceneScripts.empty())
  {
    return;
  }

  const auto sceneUUID = scene.getUUID();
  const auto sceneStr = uuids::to_string(sceneUUID);
  const auto objectStr = object ? uuids::to_string(*object) : std::string();

  // Held for every event kind: a handler that spawns lands in the pending list rather than the live one, so
  // the app's next structural flush replicates it once instead of a snapshot and an objectSpawned both
  // carrying it.
  const ObjectManager::ScriptPassGuard scriptPassGuard(*scene.getObjectManager());

  // An unloading scene is being torn down, so nothing new gets an instance.
  const BindingContext::SpawnAttachScope spawnAttachScope(
    event == SceneEvent::unloading ? nullptr : &attachSpawnedScripts, this);

  bool pointedBindings = false;

  // Iterates a copy of the list, since a handler could reach code that edits it.
  for (const auto& script : std::vector(scene.getScripts()))
  {
    const auto& className = script->getClassName();
    if (!isSceneScriptAttached(sceneUUID, className) ||
        !m_startedSceneScripts.contains(cacheKey(sceneUUID, className)))
    {
      continue;
    }

    if (!pointedBindings)
    {
      BindingContext::setObjectManager(scene.getObjectManager().get());
      pointedBindings = true;
    }

    const auto timing = m_times->measure(className);
    m_engine->onSceneEvent(sceneStr.c_str(), className.c_str(), static_cast<int>(event), objectStr.c_str(), slot);
  }
}

void ScriptSystem::attachAll(ObjectManager& objectManager)
{
  ensureEngine();

  BindingContext::setObjectManager(&objectManager);

  // Before the sweep, whose stop() calls can spawn.
  const BindingContext::SpawnAttachScope spawnAttachScope(&attachSpawnedScripts, this);

  // A script removed while the scene is stopped must not keep its instance either. This runs on every
  // scene edit, so an orphan is usually already gone before the next tick sees it.
  detachOrphans(objectManager);

  attachAllObjects(objectManager);
}

void ScriptSystem::attachAll(SceneAsset& scene)
{
  ensureEngine();

  const auto objectManager = scene.getObjectManager();
  BindingContext::setObjectManager(objectManager.get());

  // Before the sweeps, whose stop() calls can spawn.
  const BindingContext::SpawnAttachScope spawnAttachScope(&attachSpawnedScripts, this);

  detachOrphans(*objectManager);
  detachSceneScriptOrphans(scene);

  for (const auto& script : scene.getScripts())
  {
    if (!isSceneScriptAttached(scene.getUUID(), script->getClassName()))
    {
      attachSceneScript(scene, script);
    }
  }

  attachAllObjects(*objectManager);
}

void ScriptSystem::attachAllObjects(ObjectManager& objectManager)
{
  // Spawns from a script constructor are deferred while this loop runs; see fixedUpdate.
  const ObjectManager::ScriptPassGuard scriptPassGuard(objectManager);

  for (const auto& object : objectManager.getAllObjects())
  {
    for (const auto& scriptComponent : object->getScripts())
    {
      const auto script = std::dynamic_pointer_cast<Script>(scriptComponent);
      if (!script)
      {
        continue;
      }

      if (!isAttached(object->getUUID(), script->getClassName()))
      {
        attach(*object, script);
      }
    }
  }
}

void ScriptSystem::syncFieldsToData(const ObjectManager& objectManager) const
{
  if (!m_engine)
  {
    return;
  }

  forEachObjectWithPending(objectManager, [this](const std::shared_ptr<Object>& object)
  {
    for (const auto& scriptComponent : object->getScripts())
    {
      const auto script = std::dynamic_pointer_cast<Script>(scriptComponent);
      if (!script)
      {
        continue;
      }

      if (isAttached(object->getUUID(), script->getClassName()))
      {
        syncScriptBlob(object->getUUID(), script);
      }
    }
  });
}

void ScriptSystem::syncFieldsToData(const SceneAsset& scene) const
{
  if (!m_engine)
  {
    return;
  }

  for (const auto& script : scene.getScripts())
  {
    if (isSceneScriptAttached(scene.getUUID(), script->getClassName()))
    {
      syncScriptBlob(scene.getUUID(), script);
    }
  }

  syncFieldsToData(*scene.getObjectManager());
}

void ScriptSystem::syncScriptBlob(const uuids::uuid& ownerUUID, const std::shared_ptr<Script>& script) const
{
  const auto className = script->getClassName();
  const auto ownerStr = uuids::to_string(ownerUUID);

  // A missing or faulted instance reads back defaults, which would overwrite the saved values.
  if (!m_engine->isHealthy(ownerStr.c_str(), className.c_str()))
  {
    return;
  }

  auto fields = readFieldsFromInstance(ownerUUID, className);

  // A getter that throws mid-read faults the instance and the rest read back as defaults.
  if (!m_engine->isHealthy(ownerStr.c_str(), className.c_str()))
  {
    return;
  }

  script->setFields(fields);
}

void ScriptSystem::applyScriptFieldEdit(const uuids::uuid& objectUUID,
                                        const std::string& className,
                                        const nlohmann::json& fields,
                                        RefusalLog* refusals) const
{
  if (!m_engine || !isAttached(objectUUID, className))
  {
    return;
  }

  writeFieldsToInstance(objectUUID, className, fields, refusals);
}

void ScriptSystem::applySceneScriptFieldEdit(const uuids::uuid& sceneUUID,
                                             const std::string& className,
                                             const nlohmann::json& fields,
                                             RefusalLog* refusals) const
{
  if (!m_engine || !isSceneScriptAttached(sceneUUID, className))
  {
    return;
  }

  writeFieldsToInstance(sceneUUID, className, fields, refusals);
}

bool ScriptSystem::pollScriptChanges(SceneAsset& scene, const float dt)
{
  // Never builds the engine: a runtime that keeps failing to initialize must not be retried on every loop
  // pass. The snapshot, start and tick paths own that retry.
  if (!m_engine)
  {
    return false;
  }

  const auto objectManager = scene.getObjectManager();
  BindingContext::setObjectManager(objectManager.get());

  if (!checkForScriptChanges([&] { syncFieldsToData(scene); }, dt))
  {
    return false;
  }

  // Attached but not started, so a class that just compiled exposes its fields to the next snapshot while
  // the scene stays stopped.
  attachAll(scene);
  syncFieldsToData(scene);

  return true;
}

bool ScriptSystem::checkForScriptChanges(const std::function<void()>& syncFields, const float dt)
{
  constexpr float minimumSnapshotInterval = 1.0f / 2.0f; // 2 checks every second

  // Capped so one long stall (a blocking reload) cannot bank more than a single interval.
  m_timeSinceLastSnapshot += std::min(dt, minimumSnapshotInterval);

  if (m_timeSinceLastSnapshot < minimumSnapshotInterval)
  {
    return false;
  }

  m_timeSinceLastSnapshot = 0.0f;

  try
  {
    auto now = takeSnapshot();
    if (now == m_scriptsSnapshot)
    {
      return false;
    }

    Log::info(LogCategory::script, "Change detected - reloading scripts...");
    // Preserve live field values across the reload: read them back into each Script's data blob, then
    // recompile. New instances are attached lazily (the next fixedUpdate, or pollScriptChanges for a
    // stopped scene), which pushes the refreshed blob back in.
    syncFields();

    const bool replaced = m_engine->reloadScripts();

    // Recorded even on a failed compile so the same broken sources wait for the next edit; the catch below
    // keeps the old snapshot, since a thrown reload says nothing about the sources and is worth retrying.
    m_scriptsSnapshot = std::move(now);

    if (!replaced)
    {
      return false;
    }

    m_attached.clear();
    m_attachedIndex.clear();
    m_fieldCache.clear();
    m_started.clear();
    m_attachedSceneScripts.clear();
    m_startedSceneScripts.clear();
    forgetFailures();

    Log::info(LogCategory::script, "Reload successful.");

    return true;
  }
  catch (const std::exception& ex)
  {
    Log::error(LogCategory::script,
               std::string("Script hot-reload failed: ") + ex.what() + " - continuing with previous scripts.");
  }

  return false;
}

void ScriptSystem::attachSpawnedScripts(void* context, Object& root)
{
  // A constructor that spawns its own prefab would recurse without end; deeper ones attach on their next pass.
  constexpr int maxSpawnAttachDepth = 8;

  auto& system = *static_cast<ScriptSystem*>(context);
  if (system.m_spawnAttachDepth >= maxSpawnAttachDepth)
  {
    return;
  }

  ++system.m_spawnAttachDepth;

  // The caller is a managed callback, which an exception must not cross.
  try
  {
    system.attachSubtree(root);
  }
  catch (const std::exception& ex)
  {
    Log::error(LogCategory::script, std::string("Attaching a spawned object's scripts failed: ") + ex.what());
  }

  --system.m_spawnAttachDepth;
}

void ScriptSystem::attachSubtree(Object& object)
{
  // Both lists are copied, since a constructor can change them.
  const auto scripts = object.getScripts();
  for (const auto& scriptComponent : scripts)
  {
    if (const auto script = std::dynamic_pointer_cast<Script>(scriptComponent))
    {
      attach(object, script);
    }
  }

  const auto children = object.getChildren();
  for (const auto& child : children)
  {
    attachSubtree(*child);
  }
}

void ScriptSystem::attach(const Object& object, const std::shared_ptr<Script>& script)
{
  const auto uuid = object.getUUID();
  const auto className = script->getClassName();
  const auto key = cacheKey(uuid, className);

  if (m_attached.contains(key) || m_unresolved.isUnresolved(uuid, className, script.get()))
  {
    return;
  }

  const auto uuidStr = uuids::to_string(uuid);
  dropFault(uuid, className);

  const auto handle = m_engine->attachScript(uuidStr.c_str(), className.c_str());
  if (!handle)
  {
    if (m_unresolved.add(uuid, className, script))
    {
      Log::warn(LogCategory::script,
                "Script '" + printableText(className) + "' on object " + uuidStr +
                " could not be instantiated (missing class, failed compile, or throwing constructor); "
                "its saved field values are kept.");
    }

    return;
  }

  m_attached.emplace(key, AttachedScript{ uuid, className, script });
  m_attachedIndex.attach(uuid, className, handle);

  // Cache the instance's exposed fields (name/type) so we can read them back later for snapshots.
  m_fieldCache[key] = parseExposedFields(m_engine->getExposedFields(uuidStr.c_str(), className.c_str()));

  writeFieldsToInstance(uuid, className, script->getFields(), nullptr, true);
}

void ScriptSystem::detach(const uuids::uuid& uuid, const std::string& className)
{
  m_engine->detachScript(uuids::to_string(uuid).c_str(), className.c_str());

  const auto key = cacheKey(uuid, className);
  m_attached.erase(key);
  m_attachedIndex.detach(uuid, className);
  m_fieldCache.erase(key);
  m_started.erase(key);
  dropFault(uuid, className);
}

void ScriptSystem::detachOrphans(const ObjectManager& objectManager)
{
  if (m_attached.empty() && m_unresolved.empty())
  {
    return;
  }

  // An instance is only orphaned by a change that moves the revision. Read before the sweep, so what a stop()
  // below changes is swept next time.
  const auto revision = ObjectManager::structureRevision();
  if (m_sweptManager == &objectManager && m_sweptRevision == revision)
  {
    return;
  }

  m_unresolved.prune([&objectManager](const uuids::uuid& uuid, const std::string& className)
  {
    return liveScript(objectManager, uuid, className);
  }, [this](const uuids::uuid& uuid, const std::string& className) { dropFault(uuid, className); });

  // Collected first because detach() erases from m_attached.
  std::vector<std::pair<std::string, AttachedScript>> orphans;
  for (const auto& [key, attached] : m_attached)
  {
    // A different component under the same key is a replacement, not a survivor: the instance belongs
    // to the Script that is gone, so it is stopped and the new component attaches its own.
    const auto* live = liveScript(objectManager, attached.uuid, attached.className);
    if (!live || live != attached.component.lock().get())
    {
      orphans.emplace_back(key, attached);
    }
  }

  for (const auto& [key, orphan] : orphans)
  {
    if (m_started.contains(key))
    {
      m_engine->stop(uuids::to_string(orphan.uuid).c_str(), orphan.className.c_str());
    }

    detach(orphan.uuid, orphan.className);
  }

  m_sweptManager = &objectManager;
  m_sweptRevision = revision;
}

void ScriptSystem::startIfNeeded(const uuids::uuid& uuid, const std::string& className)
{
  // The flag spares the running tick loop building the key.
  auto* instance = m_attachedIndex.instanceOf(uuid, className);
  if ((instance && instance->started) || !m_started.insert(cacheKey(uuid, className)).second)
  {
    // Already started - m_started.insert only returns true the first time a key is added.
    return;
  }

  if (instance)
  {
    instance->started = true;
  }

  const auto timing = m_times->measure(className);
  m_engine->start(uuids::to_string(uuid).c_str(), className.c_str());
}

void ScriptSystem::attachSceneScript(const SceneAsset& scene, const std::shared_ptr<Script>& script)
{
  const auto uuid = scene.getUUID();
  const auto className = script->getClassName();
  const auto key = cacheKey(uuid, className);

  if (m_attachedSceneScripts.contains(key) || m_unresolvedSceneScripts.isUnresolved(uuid, className, script.get()))
  {
    return;
  }

  const auto uuidStr = uuids::to_string(uuid);
  dropFault(uuid, className);

  const auto handle = m_engine->attachSceneScript(uuidStr.c_str(), className.c_str());
  if (!handle)
  {
    if (m_unresolvedSceneScripts.add(uuid, className, script))
    {
      Log::warn(LogCategory::script,
                "Scene script '" + printableText(className) + "' in scene '" + printableText(scene.getName()) +
                "' could not be instantiated (missing class, not a SceneScript, failed compile, or throwing "
                "constructor); its saved field values are kept.");
    }

    return;
  }

  m_attachedSceneScripts.emplace(key, AttachedSceneScript{ uuid, className, script, handle });

  m_fieldCache[key] = parseExposedFields(m_engine->getExposedFields(uuidStr.c_str(), className.c_str()));

  writeFieldsToInstance(uuid, className, script->getFields(), nullptr, true);
}

void ScriptSystem::detachSceneScript(const uuids::uuid& sceneUUID, const std::string& className)
{
  m_engine->detachScript(uuids::to_string(sceneUUID).c_str(), className.c_str());

  const auto key = cacheKey(sceneUUID, className);
  m_attachedSceneScripts.erase(key);
  m_fieldCache.erase(key);
  m_startedSceneScripts.erase(key);
  dropFault(sceneUUID, className);
}

void ScriptSystem::detachSceneScriptOrphans(const SceneAsset& scene)
{
  if (m_attachedSceneScripts.empty() && m_unresolvedSceneScripts.empty())
  {
    return;
  }

  std::unordered_map<std::string, const Component*> liveScripts;
  for (const auto& script : scene.getScripts())
  {
    liveScripts.emplace(cacheKey(scene.getUUID(), script->getClassName()), script.get());
  }

  // A key under another scene's uuid is never live here, so a scene switch orphans the old scene's scripts.
  m_unresolvedSceneScripts.prune([&liveScripts](const uuids::uuid& uuid, const std::string& className)
    -> const Component*
  {
    const auto live = liveScripts.find(cacheKey(uuid, className));
    return live == liveScripts.end() ? nullptr : live->second;
  }, [this](const uuids::uuid& uuid, const std::string& className) { dropFault(uuid, className); });

  // Collected first because detachSceneScript() erases from m_attachedSceneScripts.
  std::vector<std::pair<std::string, AttachedSceneScript>> orphans;
  for (const auto& [key, attached] : m_attachedSceneScripts)
  {
    const auto live = liveScripts.find(key);
    if (live == liveScripts.end() || live->second != attached.component.lock().get())
    {
      orphans.emplace_back(key, attached);
    }
  }

  for (const auto& [key, orphan] : orphans)
  {
    if (m_startedSceneScripts.contains(key))
    {
      m_engine->stop(uuids::to_string(orphan.sceneUUID).c_str(), orphan.className.c_str());
    }

    detachSceneScript(orphan.sceneUUID, orphan.className);
  }
}

void ScriptSystem::startSceneScriptIfNeeded(const uuids::uuid& sceneUUID, const std::string& className)
{
  if (!m_startedSceneScripts.insert(cacheKey(sceneUUID, className)).second)
  {
    return;
  }

  const auto timing = m_times->measure(className);
  m_engine->start(uuids::to_string(sceneUUID).c_str(), className.c_str());
}

bool ScriptSystem::isSceneScriptAttached(const uuids::uuid& sceneUUID, const std::string& className) const
{
  return m_attachedSceneScripts.contains(cacheKey(sceneUUID, className));
}

namespace {
  // Drops what is not worth saving from a description and those inside it: former names, which the runtime applies
  // itself, and a label that only repeats the name.
  void trimDescription(nlohmann::json& description)
  {
    description.erase("formerNames");

    const auto displayName = description.find("displayName");
    if (displayName != description.end() && (*displayName == "" || *displayName == description.value("name", "")))
    {
      description.erase("displayName");
    }

    if (const auto members = description.find("fields"); members != description.end())
    {
      for (auto& member : *members)
      {
        trimDescription(member);
      }
    }

    if (const auto element = description.find("element"); element != description.end())
    {
      trimDescription(*element);
    }
  }
}

namespace {
  std::string rejectionOf(const nlohmann::json& field, const std::string* cachedType,
                          const nlohmann::json* description, const bool saved)
  {
    return saved ? scripting::rejectSavedField(field, cachedType)
                 : scripting::rejectFieldEdit(field, cachedType, description);
  }

  struct FieldAddress {
    const char* uuid;
    const char* className;
    const char* fieldName;
  };

  void writeJsonField(const ScriptRuntime& engine, const bool saved, const FieldAddress& to, const char* json)
  {
    const auto write = saved ? &ScriptRuntime::setSavedFieldJson : &ScriptRuntime::setFieldJson;
    (engine.*write)(to.uuid, to.className, to.fieldName, json);
  }
}

std::vector<ScriptSystem::ExposedField> ScriptSystem::parseExposedFields(const std::string& json)
{
  std::vector<ExposedField> fields;

  for (const auto& entry : nlohmann::json::parse(json))
  {
    ExposedField field{ entry.at("name").get<std::string>(), entry.at("type").get<std::string>(), {}, entry };
    field.formerNames = entry.value("formerNames", std::vector<std::string>{});
    trimDescription(field.description);

    fields.push_back(std::move(field));
  }

  return fields;
}

void ScriptSystem::writeFieldsToInstance(const uuids::uuid& uuid,
                                         const std::string& className,
                                         const nlohmann::json& fields,
                                         RefusalLog* refusals,
                                         const bool saved) const
{
  if (!fields.is_array())
  {
    return;
  }

  const auto cached = m_fieldCache.find(cacheKey(uuid, className));
  if (cached == m_fieldCache.end())
  {
    return;
  }

  const auto uuidStr = uuids::to_string(uuid);

  std::vector<scripting::FieldNames> names;
  for (const auto& exposed : cached->second)
  {
    names.push_back({ exposed.name, exposed.formerNames });
  }

  for (const auto& field : scripting::renameFormerFields(fields, names))
  {
    const std::string* cachedType = nullptr;
    const nlohmann::json* description = nullptr;
    if (field.contains("name") && field.at("name").is_string())
    {
      const auto editedName = field.at("name").get<std::string>();
      for (const auto& exposed : cached->second)
      {
        if (exposed.name == editedName)
        {
          cachedType = &exposed.type;
          description = &exposed.description;
          break;
        }
      }
    }

    // An editor's field list can be stale, or hostile: a tag that disagrees with what the instance
    // really exposes would otherwise reach a setter and either throw here or fault the script.
    if (const auto reason = rejectionOf(field, cachedType, description, saved); !reason.empty())
    {
      refuseOrWarn(refusals, LogCategory::script,
                   "Refused a field edit on " + uuidStr + " (" + printableText(className) + "): " + reason);
      continue;
    }

    const std::string name = field.at("name");
    const std::string type = field.at("type");
    const auto fieldName = name.c_str();

    if (type == "float" && !scriptValueIsNonFinite(type, field.at("value")))
    {
      m_engine->setFieldFloat(uuidStr.c_str(), className.c_str(), fieldName, field.at("value").get<float>());
    }
    else if (type == "int")
    {
      m_engine->setFieldInt(uuidStr.c_str(), className.c_str(), fieldName, field.at("value").get<int>());
    }
    else if (type == "bool")
    {
      m_engine->setFieldBool(uuidStr.c_str(), className.c_str(), fieldName, field.at("value").get<bool>());
    }
    else if (type == "string")
    {
      const auto value = field.at("value").get<std::string>();
      m_engine->setFieldString(uuidStr.c_str(), className.c_str(), fieldName, value.c_str());
    }
    else if (type == "vector3" && !scriptValueIsNonFinite(type, field.at("value")))
    {
      // Stored as a [x, y, z] JSON array (see readFieldsFromInstance / ScriptEditor).
      const auto& value = field.at("value");
      if (value.is_array() && value.size() == 3)
      {
        m_engine->setFieldVector3(uuidStr.c_str(), className.c_str(), fieldName,
          value.at(0).get<float>(), value.at(1).get<float>(), value.at(2).get<float>());
      }
    }
    else
    {
      const auto json = field.at("value").dump();
      writeJsonField(*m_engine, saved, { uuidStr.c_str(), className.c_str(), fieldName }, json.c_str());
    }
  }
}

nlohmann::json ScriptSystem::readFieldsFromInstance(const uuids::uuid& uuid,
                                                    const std::string& className) const
{
  auto fields = nlohmann::json::array();

  const auto it = m_fieldCache.find(cacheKey(uuid, className));
  if (it == m_fieldCache.end())
  {
    return fields;
  }

  const auto uuidStr = uuids::to_string(uuid);

  for (const auto& field : it->second)
  {
    const auto fieldName = field.name.c_str();

    nlohmann::json entry = field.description;
    entry["value"] = "";

    if (field.type == "float")
    {
      entry["value"] = m_engine->getFieldFloat(uuidStr.c_str(), className.c_str(), fieldName);
    }
    else if (field.type == "int")
    {
      entry["value"] = m_engine->getFieldInt(uuidStr.c_str(), className.c_str(), fieldName);
    }
    else if (field.type == "bool")
    {
      entry["value"] = m_engine->getFieldBool(uuidStr.c_str(), className.c_str(), fieldName);
    }
    else if (field.type == "string")
    {
      entry["value"] = m_engine->getFieldString(uuidStr.c_str(), className.c_str(), fieldName);
    }
    else if (field.type == "vector3")
    {
      float x = 0.0f, y = 0.0f, z = 0.0f;
      m_engine->getFieldVector3(uuidStr.c_str(), className.c_str(), fieldName, x, y, z);
      entry["value"] = { x, y, z };
    }
    else
    {
      const auto text = m_engine->getFieldJson(uuidStr.c_str(), className.c_str(), fieldName);
      const auto value = nlohmann::json::parse(text, nullptr, false);
      if (!value.is_discarded())
      {
        entry["value"] = value;
      }
    }

    fields.push_back(std::move(entry));
  }

  return fields;
}

bool ScriptSystem::isAttached(const uuids::uuid& uuid, const std::string& className) const
{
  return m_attachedIndex.isAttached(uuid, className);
}

std::string ScriptSystem::cacheKey(const uuids::uuid& uuid, const std::string& className)
{
  return uuids::to_string(uuid) + "_" + className;
}

ScriptSystem::ScriptsSnapshot ScriptSystem::takeSnapshot() const
{
  ScriptsSnapshot times;
  std::error_code ec;
  for (const auto& directory : m_scriptDirectories)
  {
    std::filesystem::recursive_directory_iterator it(
      directory, std::filesystem::directory_options::skip_permission_denied, ec);
    for (; !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec))
    {
      std::error_code entryEc;
      if (it->is_directory(entryEc))
      {
        if (scripting::isIgnoredScriptFolder(it->path().filename().string()))
        {
          it.disable_recursion_pending();
        }
      }
      else if (it->is_regular_file(entryEc))
      {
        const auto time = it->last_write_time(entryEc);
        if (!entryEc)
        {
          times[it->path().string()] = time;
        }
      }
    }

    ec.clear();
  }

  return times;
}
