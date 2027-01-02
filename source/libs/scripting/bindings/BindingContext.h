#ifndef BINDINGCONTEXT_H
#define BINDINGCONTEXT_H

#include <OneShotSound.h>
#include <SceneQueryTypes.h>
#include <objects/Reparent.h>
#include <glm/vec3.hpp>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>
#include <uuid.h>

class AssetRegistry;
class Component;
class Object;
class ObjectManager;

// ScriptSystem points this at the server's current ObjectManager each tick so the (static, C-ABI)
// bindings can resolve a uuid to its object.
//
// Runtime spawn/destroy from a script can't broadcast directly (the bindings know nothing about the net
// layer), so the spawn/destroy bindings record what happened here; ServerApp drains these after the tick
// and replicates them (objectSpawned/objectDestroyed) - keeping scripting independent of net/protocol.
//
// Scene queries (raycast/overlap) live in sim, which scripting can't link, so the server app injects them
// here as function pointers at startup (see SceneQueries); the World bindings call through them. Signatures
// use only types both sides share (data + glm + uuid) and must match SceneQueries' statics.
//
// The player slot query is injected too, since the slot table belongs to the server app.
//
// The AssetRegistry is injected the same way (once, at startup - the server reassigns its contents on
// loadProject but never the object), so the spawnPrefab binding can resolve a prefab uuid to its body.
class BindingContext {
  // The clips the running scene preloads, in the order they were first asked for.
  struct Preloads {
    std::vector<uuids::uuid> clips;
    std::size_t sent = 0;
    bool capWarned = false;
  };

public:
  using RaycastFn = bool(*)(ObjectManager&, const glm::vec3&, const glm::vec3&, float, uint32_t,
                            const uuids::uuid&, uuids::uuid&, glm::vec3&, glm::vec3&, float&, bool);
  using OverlapSphereFn = void(*)(ObjectManager&, const glm::vec3&, float, uint32_t,
                                  const uuids::uuid&, std::vector<uuids::uuid>&, bool);
  struct ShapeQueryFns {
    void(*raycastAll)(ObjectManager&, const glm::vec3&, const glm::vec3&, float, const QueryFilter&,
                      std::vector<QueryHit>&) = nullptr;
    bool(*shapeCast)(ObjectManager&, const QueryShape&, const glm::vec3&, float, const QueryFilter&,
                     QueryHit&) = nullptr;
    void(*overlapShape)(ObjectManager&, const QueryShape&, const QueryFilter&, std::vector<uuids::uuid>&) = nullptr;
  };
  // The slots held by connections, ascending.
  using PlayerSlotsQuery = std::function<std::vector<int32_t>()>;

  using AttachSpawnedFn = void(*)(void* context, Object& root);

  // The component edits in the order first recorded, and what is in them.
  struct ComponentEdits {
    using Key = std::pair<uuids::uuid, const Component*>;
    struct KeyHash {
      std::size_t operator()(const Key& key) const
      {
        return std::hash<const Component*>{}(key.second) ^ std::hash<uuids::uuid>{}(key.first);
      }
    };

    std::vector<std::pair<uuids::uuid, std::shared_ptr<Component>>> list;
    std::unordered_set<Key, KeyHash> recorded;
  };

  // A scene a script asked to move to, with the objects to take along.
  struct SceneChange {
    uuids::uuid scene;
    std::vector<uuids::uuid> carried;
  };
  // The uuid of the project's scene with this name, if there is one.
  using SceneQuery = std::function<std::optional<uuids::uuid>(const std::string& name)>;

  // While alive, attachSpawned hands what a script spawned to `attach`; a null one does nothing. The previous
  // one comes back on destruction.
  class SpawnAttachScope {
  public:
    SpawnAttachScope(AttachSpawnedFn attach, void* context);
    ~SpawnAttachScope();

    SpawnAttachScope(const SpawnAttachScope&) = delete;
    SpawnAttachScope& operator=(const SpawnAttachScope&) = delete;

  private:
    AttachSpawnedFn m_previousAttach;
    void* m_previousContext;
  };

  // Points the bindings at objectManager with empty buffers and counters, and puts the previous pointer and
  // buffers back on destruction, so what runs inside it reaches nothing the app will drain.
  class PreviewScope {
  public:
    explicit PreviewScope(ObjectManager& objectManager);
    ~PreviewScope();

    PreviewScope(const PreviewScope&) = delete;
    PreviewScope& operator=(const PreviewScope&) = delete;

  private:
    ObjectManager* m_objectManager;
    std::vector<std::shared_ptr<Object>> m_spawned;
    std::vector<uuids::uuid> m_destroyed;
    ComponentEdits m_componentEdits;
    std::vector<uuids::uuid> m_structuralComponentChanges;
    std::vector<OneShotSound> m_sounds;
    ScriptMoves m_moves;
    std::size_t m_soundsThisTick;
    bool m_soundCapWarned;
    std::unordered_set<uuids::uuid> m_cursorLockWishes;
    Preloads m_preloads;
    std::optional<SceneChange> m_sceneChange;
  };

  static void setObjectManager(ObjectManager* objectManager);

  [[nodiscard]] static ObjectManager* getObjectManager();

  static void setAssetRegistry(AssetRegistry* assetRegistry);

  [[nodiscard]] static AssetRegistry* getAssetRegistry();

  static void recordSpawn(const std::shared_ptr<Object>& object);

  // Creates the script instances of a spawned subtree now, so the spawning script can reach them.
  static void attachSpawned(Object& root);

  static void recordDestroy(const uuids::uuid& objectUUID);

  // Call before a script moves an object: the spawns recorded so far are packed while their trees are still as
  // spawned, so a view builds each one before it replays the move.
  static void sealSpawns();

  // parent is null for the scene root.
  static void recordMove(const Object& object, const Object* parent);

  [[nodiscard]] static ScriptMoves takeMoves();

  // Puts back spawned objects handlers have not been told of; the next takeMoves returns them.
  static void deferSpawnEvents(const std::vector<uuids::uuid>& spawned);

  // A script mutated a component that isn't covered by the per-tick state delta (Transform only), so it
  // needs to replicate the same way the editor's own component edits do. Bindings can't reach the net
  // layer, so buffer it here; the app drains it after the tick and broadcasts it via
  // replication::buildComponentEdit.
  static void recordComponentEdit(const uuids::uuid& objectUUID, const std::shared_ptr<Component>& component);

  // Return the objects spawned / uuids destroyed / component edits made since the last call, clearing
  // the buffers. Spawned Animators are started first, so a spawn message carries their state.
  [[nodiscard]] static std::vector<std::shared_ptr<Object>> takeSpawned();

  [[nodiscard]] static std::vector<uuids::uuid> takeDestroyed();

  [[nodiscard]] static std::vector<std::pair<uuids::uuid, std::shared_ptr<Component>>> takeComponentEdits();

  // A script added/removed a component (ComponentOpsBindings) on objectUUID: unlike a value edit this
  // changes the scene graph, so there is no single component blob to rebroadcast - the app resyncs the
  // whole object instead (replication::buildObjectComponentsChanged), the same structural path the
  // editor's own sceneEdit addComponent/removeComponent ops apply through. The change itself already
  // applied to the live object by the time this is called; only the network side is deferred. Deduped so
  // several add/remove calls against one object in a tick still cost one resync.
  static void recordStructuralComponentChange(const uuids::uuid& objectUUID);

  // The distinct object uuids recordStructuralComponentChange saw since the last call, clearing the list.
  [[nodiscard]] static std::vector<uuids::uuid> takeStructuralComponentChanges();

  static constexpr std::size_t maxSoundsPerTick = 32;

  // Queues a sound for every view. False, queuing nothing, past maxSoundsPerTick since beginSoundTick; the first
  // refusal of a scene run is logged.
  static bool recordSound(const OneShotSound& sound);

  static void beginSoundTick();

  // The sounds recorded since the last call, in order.
  [[nodiscard]] static std::vector<OneShotSound> takeSounds();

  // For a stopped or changed scene: drops the queued sounds and lets the cap warn again.
  static void discardSounds();

  // The objects whose scripts want their player's cursor locked. Unlike the buffers above it persists across ticks.
  static void setCursorLockWanted(const uuids::uuid& objectUUID, bool wanted);
  [[nodiscard]] static bool isCursorLockWanted(const uuids::uuid& objectUUID);
  // Wishes of the objects in kept stay.
  static void clearCursorLocks(const std::unordered_set<uuids::uuid>& kept = {});

  // The player slots held, through a PlayerController, by an object that wants the lock. Forgets the wishes of
  // objects objectManager no longer has.
  [[nodiscard]] static std::unordered_set<int32_t> resolveCursorLockSlots(const ObjectManager& objectManager);

  // Remembers a clip for the running scene, once. False, keeping nothing, for a new one past maxPreloadedSounds; the
  // first such refusal of a scene run is logged.
  static bool recordPreload(const uuids::uuid& clip);

  // The clips added since the last call, in order.
  [[nodiscard]] static std::vector<uuids::uuid> takeNewPreloads();

  // Every clip the running scene preloads, for a view that joins.
  [[nodiscard]] static const std::vector<uuids::uuid>& getPreloads();

  // For a stopped or changed scene.
  static void discardPreloads();

  // Replaces an earlier request the app has not taken.
  static void requestSceneChange(SceneChange change);
  [[nodiscard]] static bool isSceneChangeRequested();
  [[nodiscard]] static std::optional<SceneChange> takeSceneChange();

  // The fixed step in seconds that script velocities are converted with: a velocity in meters per second is
  // stored as a displacement per tick. ScriptSystem sets it from each tick's dt; before the first tick it is the
  // server's reference step.
  static constexpr float defaultStepSeconds = 1.0f / 50.0f;

  static void setStepSeconds(float stepSeconds);
  [[nodiscard]] static float getStepSeconds();

  // The server's tick: the one being simulated, outside a fixed step the latest, and while paused the one the pause
  // began.
  static void setTick(std::uint64_t tick);
  [[nodiscard]] static std::uint64_t getTick();

  static void setRaycast(RaycastFn raycast);
  [[nodiscard]] static RaycastFn getRaycast();

  static void setOverlapSphere(OverlapSphereFn overlapSphere);
  [[nodiscard]] static OverlapSphereFn getOverlapSphere();

  static void setShapeQueries(const ShapeQueryFns& queries);
  [[nodiscard]] static const ShapeQueryFns& getShapeQueries();

  static void setPlayerSlotsQuery(PlayerSlotsQuery query);
  [[nodiscard]] static const PlayerSlotsQuery& getPlayerSlotsQuery();

  static void setSceneQuery(SceneQuery query);
  [[nodiscard]] static const SceneQuery& getSceneQuery();

private:
  static ObjectManager* s_objectManager;
  static AssetRegistry* s_assetRegistry;

  static std::vector<std::shared_ptr<Object>> s_spawned;
  static std::vector<uuids::uuid> s_destroyed;
  static ScriptMoves s_moves;
  static ComponentEdits s_componentEdits;

  static std::vector<uuids::uuid> s_structuralComponentChanges;

  static std::vector<OneShotSound> s_sounds;
  static std::size_t s_soundsThisTick;
  static bool s_soundCapWarned;

  static std::unordered_set<uuids::uuid> s_cursorLockWishes;
  static Preloads s_preloads;
  static std::optional<SceneChange> s_sceneChange;

  static float s_stepSeconds;
  static std::uint64_t s_tick;

  static AttachSpawnedFn s_attachSpawned;
  static void* s_attachContext;

  static RaycastFn s_raycast;
  static OverlapSphereFn s_overlapSphere;
  static ShapeQueryFns s_shapeQueries;
  static PlayerSlotsQuery s_playerSlotsQuery;
  static SceneQuery s_sceneQuery;
};



#endif //BINDINGCONTEXT_H
