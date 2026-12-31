#ifndef WORLDBINDINGS_H
#define WORLDBINDINGS_H

#include <OneShotSound.h>
#include <cstddef>
#include <cstdint>
#include <optional>

// What a shape query or an all-hit ray asks, laid out as World.Queries.cs's QueryRequest.
struct ScriptQuery
{
  const char* ignoreUuid;
  float origin[3];  // the ray's start, or the shape's center
  float direction[3];
  float maxDistance;
  float rotation[3];
  float halfExtents[3];
  float radius;
  float height;  // the capsule's full height
  uint32_t layerMask;
  int32_t shape;  // QueryShape::Kind
  int32_t includeTriggers;
};

// One hit, laid out as QueryRecord. The uuid is its 36 characters, unterminated.
struct ScriptQueryHit
{
  float distance;
  float point[3];
  float normal[3];
  char uuid[36];
};

// Scene/world queries exposed to scripts. Mirrors the TransformBindings pattern: a C-ABI struct of
// function pointers registered with the managed side through Bridge, resolved against the server's
// current ObjectManager via BindingContext (set by ScriptSystem each tick).
//
// String returns point into a thread-local buffer owned by the native side; the managed caller marshals
// them out immediately (see World.cs) and must not free them. String arguments are owned by the caller.
struct WorldBindings
{
  const char*(*findObjectByName)(const char* name);
  const char*(*getObjectName)(const char* uuid);
  bool(*objectExists)(const char* uuid);
  const char*(*getAllObjectUuids)();
  const char*(*spawnObject)(const char* name, float x, float y, float z);
  void(*destroyObject)(const char* uuid, bool keepChildren);
  const char*(*raycast)(float ox, float oy, float oz, float dx, float dy, float dz,
                        float maxDistance, uint32_t layerMask, const char* ignoreUuid, bool includeTriggers);
  const char*(*overlapSphere)(float cx, float cy, float cz, float radius, uint32_t layerMask,
                              const char* ignoreUuid, bool includeTriggers);
  const char*(*spawnPrefab)(const char* prefabUuid, float x, float y, float z);
  bool(*setObjectName)(const char* uuid, const char* name);
  const char*(*spawnEffect)(const char* effectUuid, float x, float y, float z, float rx, float ry, float rz);
  bool(*playSound)(const char* clipUuid, float x, float y, float z, float volume, uint8_t group);

  bool(*playSoundFor)(int32_t playerSlot, const char* clipUuid, float x, float y, float z, float volume,
                      uint8_t group);

  const char*(*getPlayerSlots)();

  bool(*playSoundShaped)(const char* clipUuid, float x, float y, float z, float volume, uint8_t group,
                         SoundShape shape);

  bool(*playSoundShapedFor)(int32_t playerSlot, const char* clipUuid, float x, float y, float z, float volume,
                            uint8_t group, SoundShape shape);

  bool(*preloadSound)(const char* clipUuid);
  const char*(*getParent)(const char* uuid);
  const char*(*getChildren)(const char* uuid);
  const char*(*findChild)(const char* uuid, const char* name);
  bool(*setParent)(const char* uuid, const char* parentUuid, bool keepWorldTransform);
  bool(*loadScene)(const char* name, const char* carriedUuids);

  // The results of these point into thread-local buffers, valid until the next such call on the same thread.
  int32_t(*raycastAll)(const ScriptQuery* query, const ScriptQueryHit** hits);
  bool(*shapeCast)(const ScriptQuery* query, ScriptQueryHit* hit);
  // uuids receives the returned number of uuids, 36 characters each, back to back.
  int32_t(*overlapShape)(const ScriptQuery* query, const char** uuids);
};

class WorldBindingsProvider {
public:
  [[nodiscard]] static WorldBindings getBindings();

private:
  static const char* bindFindObjectByName(const char* name);
  static const char* bindGetObjectName(const char* uuid);
  static bool bindObjectExists(const char* uuid);
  static const char* bindGetAllObjectUuids();

  // Renames a live object at once; false for an unknown or marked-for-deletion object or an empty name.
  // The change replicates as an objectComponentsChanged resync, since Object::pack carries the name.
  static bool bindSetObjectName(const char* uuid, const char* name);

  // Spawn a minimal object (a Transform at the given position); returns its new uuid. destroyObject marks
  // the object and its whole subtree for deletion, or only the object with keepChildren, which leaves the
  // deletion pass to move the children up a level.
  static const char* bindSpawnObject(const char* name, float x, float y, float z);
  static void bindDestroyObject(const char* uuid, bool keepChildren);

  // Asks every view to load a clip ahead of playing it. False for a clip that is not an Audio asset, a stopped scene
  // or more than maxPreloadedSounds clips in the scene run.
  static bool bindPreloadSound(const char* clipUuid);

  // Spawn a whole prefab (its subtree, with fresh uuids) at the given position; returns the new root's
  // uuid, or "" when the prefab uuid isn't a registered prefab or its body is malformed. The body is
  // resolved through the AssetRegistry injected into BindingContext.
  static const char* bindSpawnPrefab(const char* prefabUuid, float x, float y, float z);

  // Spawn an object that plays a particle effect once and is destroyed by the server when it finishes; returns
  // its uuid, or "" when the uuid isn't a particle effect whose body loads or the scene is not running.
  // The rotation is Euler degrees.
  static const char* bindSpawnEffect(const char* effectUuid, float x, float y, float z, float rx, float ry,
                                     float rz);

  // Queues a one-shot sound for every view; no object is made. False for a clip that is not an Audio asset, a
  // non-finite argument, an unknown group, a stopped scene or the per-tick cap. The volume is clamped to [0, 1], and
  // the shape's distances and pitch to AudioSource's limits, with the max distance raised to the min.
  static bool bindPlaySound(const char* clipUuid, float x, float y, float z, float volume, uint8_t group);

  static bool bindPlaySoundFor(int32_t playerSlot, const char* clipUuid, float x, float y, float z, float volume,
                               uint8_t group);

  // A comma-delimited list of the held player slots, ascending; "" when nothing is injected.
  static const char* bindGetPlayerSlots();

  static bool bindPlaySoundShaped(const char* clipUuid, float x, float y, float z, float volume, uint8_t group,
                                  SoundShape shape);

  static bool bindPlaySoundShapedFor(int32_t playerSlot, const char* clipUuid, float x, float y, float z,
                                     float volume, uint8_t group, SoundShape shape);

  static bool queueSound(std::optional<int32_t> playerSlot, const char* clipUuid, float x, float y, float z,
                         float volume, uint8_t group, const SoundShape& shape);

  // The parent's uuid, or "" at the scene root or for an unknown object.
  static const char* bindGetParent(const char* uuid);

  // The children's uuids in sibling order, comma separated.
  static const char* bindGetChildren(const char* uuid);

  // The first descendant with the name: an object's direct children are checked before any of their
  // descendants, then each child's subtree in turn. "" when there is none.
  static const char* bindFindChild(const char* uuid, const char* name);

  // Moves an object under parentUuid ("" = scene root). False, with a warning, for a stopped scene, an unknown or
  // marked-for-deletion object or parent, a loop, or a tree deeper than maxObjectDepth. The parent the object
  // already has is accepted and changes nothing.
  static bool bindSetParent(const char* uuid, const char* parentUuid, bool keepWorldTransform);

  // Records a scene change for the app to make after the tick, carrying the objects in carriedUuids (comma
  // separated). False, recording nothing, for a scene that is not running or a name no scene has; a carried uuid
  // that names no live object is left out with a warning.
  static bool bindLoadScene(const char* name, const char* carriedUuids);

  // Each returns nothing, and lets no exception out, when nothing is injected.
  static int32_t bindRaycastAll(const ScriptQuery* query, const ScriptQueryHit** hits);
  static bool bindShapeCast(const ScriptQuery* query, ScriptQueryHit* hit);
  static int32_t bindOverlapShape(const ScriptQuery* query, const char** uuids);

  // Ray/overlap queries delegate to the sim implementation the app injected into BindingContext. Both
  // return a comma-delimited string the managed side parses: raycast -> "uuid,dist,px,py,pz,nx,ny,nz" (or
  // "" on a miss); overlapSphere -> a comma-separated uuid list (or "").
  static const char* bindRaycast(float ox, float oy, float oz, float dx, float dy, float dz,
                                 float maxDistance, uint32_t layerMask, const char* ignoreUuid,
                                 bool includeTriggers);
  static const char* bindOverlapSphere(float cx, float cy, float cz, float radius, uint32_t layerMask,
                                       const char* ignoreUuid, bool includeTriggers);
};



#endif //WORLDBINDINGS_H
