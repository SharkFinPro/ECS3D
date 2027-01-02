#ifndef REPLICATION_H
#define REPLICATION_H

#include "KeyEvent.h"
#include <nlohmann/json_fwd.hpp>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <uuid.h>
#include <glm/vec3.hpp>
#include <vector>

class ConstantMotionRunner;
class Object;
class ObjectManager;
class Component;
class AssetRegistry;
class RefusalLog;
class SceneManager;
class ComponentRegistry;

namespace terrain {
  class TerrainStore;
  struct TerrainDescription;
}

enum class LogCategory;

namespace net {
  class Message;
  class MessageReader;
}

// Per-tick state replication. The full Snapshot (on join) is the packed project blob (ProjectPacker);
// the StateDelta is the lighter per-tick stream: the short id (ObjectIds.h) and the changed parts of the local
// transform of each object it names, packed as binary straight into the message (count-prefixed entries encoded by
// TransformWire.h) rather than JSON. The server packs it
// from its authoritative scene, the client unpacks it into its replicated view. This lives in ECS3DData (it
// reads/writes the scene data); the net layer only carries the resulting bytes.
enum class SceneStatus : uint8_t;
class ServerObjectIds;
class ViewObjectIds;

namespace replication {

// The server's fixed-step counter when a delta was packed; tick * tickSeconds is its server time.
struct StateDeltaClock {
  uint64_t tick = 0;
  float tickSeconds = 1.0f / 60.0f;
};

// Refused beyond these, so the server time stays a finite, precise number of seconds.
inline constexpr uint64_t maxStateDeltaTick = 1ull << 48;
inline constexpr float maxStateDeltaTickSeconds = 1.0f;

struct StateDeltaEntry {
  uuids::uuid uuid;
  // nullopt: unchanged.
  std::optional<glm::vec3> position;
  std::optional<glm::vec3> rotation;
  std::optional<glm::vec3> scale;
};

// Writes an entry for each object whose Transform::getLocalUpdateID is above changedAfter (0: every object),
// leaving out the poses motion says views compute, and returns how many it wrote. An entry carries the parts
// written since changedAfter, rounded; every part exactly when changedAfter is 0 or the transform was marked since.
// An object without an id is given one in ids, which the receiver needs first.
uint32_t packStateDelta(net::Message& message, const ObjectManager& objectManager, ServerObjectIds& ids,
                        uint64_t changedAfter = 0, const StateDeltaClock& clock = {},
                        const ConstantMotionRunner* motion = nullptr);

// Calls visit for each whole entry whose id is in ids and returns the delta's clock. Throws on a bad clock,
// before any entry, and on a truncated payload, after the entries read whole.
StateDeltaClock readStateDelta(const net::Message& message, const ViewObjectIds& ids,
                               const std::function<void(const StateDeltaEntry&, const StateDeltaClock&)>& visit);

// Not transactional: entries read whole before a truncation point are applied, then the read throws.
StateDeltaClock unpackStateDelta(const ObjectManager& objectManager, const net::Message& message,
                                 const ViewObjectIds& ids);

// The editor's return path: a single component edit, carried as { object, type, [className], data },
// where data is the component's own serialize() blob. The server applies it to its authoritative scene
// (reusing each component's loadFromJSON) and re-broadcasts so every view converges. Reuses the
// existing serialize()/loadFromJSON boundary - the net layer never names a component type.
[[nodiscard]] net::Message buildComponentEdit(const uuids::uuid& objectUUID,
                                              const std::shared_ptr<Component>& component);

// How an edit ended. The failures mean different things: a payload that will not parse is always a bug -
// corruption, a truncated read, a protocol mismatch - while a missing target is routine, since the server
// rebroadcasts every edit and a view can receive one for an object it has not been sent yet or has
// already dropped. Collapsing them into one silent return hid the serious case behind the benign one.
//
// partiallyApplied is the ugly middle: a component unpacks field by field as it reads, so a payload that
// runs out mid-body leaves it half written. The authority recovers by re-snapshotting.
//
// Not [[nodiscard]]: a replicated view legitimately ignores every failure here. The authority does not.
enum class ComponentEditResult {
  applied,
  malformedPayload,
  partiallyApplied,
  unknownObject,
  unknownComponent
};

ComponentEditResult applyComponentEdit(const ObjectManager& objectManager, const net::Message& edit);

// The authority's apply of an editor's edit. An Animator keeps its playback state, since the editor's copy can be old.
// Once applied, broadcast holds what the views are to be sent.
ComponentEditResult applyEditorComponentEdit(const ObjectManager& objectManager, const net::Message& edit,
                                             std::optional<net::Message>& broadcast);

// Human-readable reason a component edit was not applied. Shared by every app (server, client, editor)
// so the wording stays one table instead of three.
[[nodiscard]] std::string_view describe(ComponentEditResult result);

// Logs a component edit a replicated view could not apply. A missing object or component is the
// ordinary case for a view that is a round trip behind the authority, so it goes out at debug; a
// payload that did not parse or ran out mid-component is a real divergence and goes out at error.
// No-op for applied.
void logMissedComponentEdit(ComponentEditResult result, const net::Message& edit, LogCategory category);

// Structural edits (add/remove object or component). The server applies one, then either broadcasts it for
// views to replay, broadcasts its result, or sends a full Snapshot (EditBroadcast.h). Each is carried as { op, ... }.
//
// The three ops that create an object (addObject, duplicateObject, instantiatePrefab) take an optional
// uuid for the object they create, carried as "uuid". Without it the authority picks one and the sender
// never learns which object its edit produced, which is what the undo history needs to record the edit
// (see edits/EditCommand.h). A uuid that does not parse is a malformed edit; the nil uuid, or one the
// scene already holds, is refused rather than merged into or quietly replaced. The uuids of a named object's
// descendants are derived from it (see ObjectManager::instantiateUnder).
[[nodiscard]] nlohmann::json buildAddObject(const std::string& name,
                                            const uuids::uuid* parentUUID = nullptr,
                                            const uuids::uuid* objectUUID = nullptr);

[[nodiscard]] nlohmann::json buildRemoveObject(const uuids::uuid& objectUUID);

// data, when given, is the component's own serialize() blob (loadFromJSON'd onto the freshly created
// component before it is attached) - what undo of a removeComponent needs to put the exact removed
// component back in one op, rather than a blank default the way a fresh addComponent normally creates.
[[nodiscard]] nlohmann::json buildAddComponent(const uuids::uuid& objectUUID,
                                               const std::string& componentKey,
                                               const nlohmann::json* data = nullptr);

[[nodiscard]] nlohmann::json buildRemoveComponent(const uuids::uuid& objectUUID,
                                                  const std::shared_ptr<Component>& component);

[[nodiscard]] nlohmann::json buildDuplicateObject(const uuids::uuid& objectUUID,
                                                  const uuids::uuid* duplicateUUID = nullptr);

[[nodiscard]] nlohmann::json buildReparentObject(const uuids::uuid& objectUUID,
                                                 const uuids::uuid* parentUUID = nullptr);

// Place objectUUID at sibling index within parent's child list (absent parent = scene root), whether
// that parent is the one it already has (a plain reorder) or a different one (reparentObject only ever
// appends - this is the drop-BETWEEN-siblings counterpart). index is read against the target list AFTER
// objectUUID is removed from wherever it sits now; applySceneEdit refuses rather than clamps an index
// past that list's end, and preserves world placement across a parent change the same way reparentObject
// does.
[[nodiscard]] nlohmann::json buildReorderObject(const uuids::uuid& objectUUID,
                                                const uuids::uuid* parentUUID,
                                                std::size_t index);

[[nodiscard]] nlohmann::json buildRenameObject(const uuids::uuid& objectUUID,
                                               const std::string& name);

[[nodiscard]] nlohmann::json buildAddScript(const uuids::uuid& objectUUID,
                                            const std::string& className);

// Instantiate a prefab asset into the scene at the transform stored in its body. Unlike every other op
// this one names an asset rather than an existing object, so applySceneEdit needs the AssetRegistry to
// resolve the prefab's uuid to its body - pass it whenever prefab ops are possible (the authoritative
// server always does). An absent parentUUID instantiates at the scene root (the original behavior);
// passing one instantiates as a child of that object instead, e.g. dropping the prefab onto it in the tree.
[[nodiscard]] nlohmann::json buildInstantiatePrefab(const uuids::uuid& prefabUUID,
                                                    const uuids::uuid* parentUUID = nullptr,
                                                    const uuids::uuid* instanceUUID = nullptr);

// Rebuild a subtree from an inline serialized body (not an asset uuid, unlike instantiatePrefab) under
// parent (absent = scene root) at sibling index. Undo of a deletion: unlike every other creating op this
// one carries the body's own uuids, which applySceneEdit preserves rather than reassigning - see
// ObjectManager::restoreSubtree for why.
//
// adopt, when given, is the { "object", "index", "transform" } list for undoing a removeObject
// specifically: deleteObjectsMarkedForDeletion promotes the removed object's direct children up to its
// own parent rather than deleting them, so undoing the removal has to both recreate the removed object
// AND reclaim those still-live children back under it, in the same atomic op - restoreObject's own body
// cannot carry them (their uuids are already live, which the body-walk collision check would refuse). Each
// entry names a still-live child by uuid, the sibling index it held under the removed object, and that
// object's own recorded local Transform blob (the exact pre-removal values - deleteObjectsMarkedForDeletion
// rewrote the live ones via WorldPlacement math when it promoted the child). See applySceneEdit's
// restoreObject handling for the validation and apply order.
[[nodiscard]] nlohmann::json buildRestoreObject(const nlohmann::json& body,
                                                const uuids::uuid* parentUUID,
                                                std::size_t index,
                                                const nlohmann::json* adopt = nullptr);

// Delete objectUUID and its whole subtree immediately, unlike removeObject (which promotes the removed
// object's own children to its parent instead) - see ObjectManager::removeSubtree.
[[nodiscard]] nlohmann::json buildRemoveSubtree(const uuids::uuid& objectUUID);

// Several ops applied as one atomic edit: applySceneEdit dry-runs every op in ops, in order, against a
// scratch copy of the scene first, and only applies them for real if every one of them would have. Used
// to make a multi-object action (deleting or duplicating a whole editor selection) one sceneEdit, one
// broadcast or snapshot, and one undo/redo entry. Not nestable - an op in ops that is itself "batch" is malformedEdit.
[[nodiscard]] nlohmann::json buildBatch(const std::vector<nlohmann::json>& ops);

// Why a structural edit did not take. Same reasoning as ComponentEditResult: the authority has to tell a
// payload it could not parse apart from an op it understood and refused, because only the first says the
// sender and the authority disagree about the wire, and only the second is a normal thing for an editor
// to send.
//
// There is no partially-applied result, because in practice an op either changes the graph or it does
// not: the one that builds as it goes (instantiatePrefab) unwinds its own subtree before it throws. The
// exception is a reparent, which detaches before it reattaches - an allocation failure between the two
// would strand the object. failed covers what is reachable; a bad_alloc there is rethrown.
//
// A batch is all-or-nothing only because every op is deterministic in the manager's own state: it dry-runs
// on a scratch copy, then replays the same ops on the real manager, so an op whose outcome could differ
// between the two runs would let the replay stop part way and return failed with earlier ops applied.
//
// Not [[nodiscard]], for the same reason: an editor applying an edit to its own scratch scene has
// nothing to do with the answer. The authority does.
enum class SceneEditResult {
  applied,
  malformedEdit,     // no op, an op nothing handles, or a field the op needs missing or unparseable
  unknownObject,     // names an object this scene does not have
  unknownComponent,  // names a component type that does not exist, or one the object is not carrying
  unknownAsset,      // instantiatePrefab named an asset with no usable body
  rejected,          // well formed and refused: a reparent or reorder that would cycle or that changes
                     // nothing, a reorder whose index is out of range for its target list, a restoreObject
                     // whose body names a uuid already live or the nil uuid, or would exceed maxObjectDepth, a restoreObject
                     // whose adopt list names a uuid twice (or one the body also names) or a uuid living
                     // under a different parent than the one it is being restored under, or a creating
                     // op naming the nil uuid or one the scene is already using
  failed             // threw part way through, e.g. a prefab body naming a component this build lacks
};

[[nodiscard]] std::string_view describe(SceneEditResult result);

SceneEditResult applySceneEdit(ObjectManager& objectManager, const nlohmann::json& edit,
                               const AssetRegistry* assetRegistry = nullptr);

// The sceneEdit message body is the edit as JSON text. nullopt when it does not parse (a truncated payload
// never does); a valid document of any shape is returned for applySceneEdit to judge.
[[nodiscard]] std::optional<nlohmann::json> parseSceneEditMessage(const net::Message& message);

// An "index" field of a sceneEdit: any non-negative integer json number that fits std::size_t, however it
// was built (unsigned or signed). nullopt for a missing, non-integer, negative or out-of-range value.
[[nodiscard]] std::optional<std::size_t> parseIndexField(const nlohmann::json& indexField);

// Runtime spawn/destroy replication. Unlike the editor's structural edits (see EditBroadcast.h), a script
// spawning or destroying an object at runtime replicates incrementally: the server broadcasts one packed
// object (spawn) or a uuid (destroy), and each view splices it into / out of its replicated scene. Keeps
// frequent runtime spawning off the full-snapshot path.
[[nodiscard]] net::Message buildObjectSpawned(const Object& object);

[[nodiscard]] net::Message buildObjectDestroyed(const uuids::uuid& objectUUID);

void applyObjectSpawned(ObjectManager& objectManager, const net::Message& message);

void applyObjectDestroyed(ObjectManager& objectManager, const net::Message& message);

// A script added/removed a component on an already-live object (ComponentOpsBindings): unlike spawn/
// destroy the object itself isn't new or gone, so its whole current subtree is re-packed (Object::pack
// recurses through children) and the receiver unpacks it into the existing object it already has by uuid -
// Object::unpack reconciles both a component set and children against what was packed, at every level of
// the subtree, so an add, a remove, or several of either in one tick all converge to the same state a
// fresh unpack of that subtree would produce. Ignored (no-op) if the uuid names no object the receiver currently has - routine for a view that
// has not been sent it yet or has already dropped it, the same as an objectDestroyed for an object never
// spliced in.
[[nodiscard]] net::Message buildObjectComponentsChanged(const Object& object);

void applyObjectComponentsChanged(ObjectManager& objectManager, const net::Message& message);

// Register an imported/created asset ({ assetType, uuid, path|name, [className], [body], [displayName],
// [skeleton] (models only) }).
// Shared by the server (authoritative) and the editor (instant local feedback). Models/textures/audio/scripts/
// prefabs go into the AssetRegistry; a scene also gets a SceneAsset in the SceneManager - empty, or rebuilt
// from `body` (a SceneAsset::serialize() blob) when one is given, which is how undo of a scene removal
// restores its objects and scripts under their own uuids. A scene add whose uuid is already a scene, or
// whose body does not load, adds nothing. A prefab carries its serialized-object `body` inline (there is
// no file on disk). `displayName`, when present, restores a rename override on the record - undo of a
// removeAsset carries the removed record's own displayName this way, so the asset comes back under
// whatever name it was renamed to.
// Returns false when the add was refused: a record refuseAddedAssetReason rejects (nil uuid, a name over 256
// bytes, a file asset with an empty, absolute or climbing path, a prefab body that is not an object an Object
// can load), an unparseable uuid, an unknown assetType, a scene body that does
// not load, or a prefab/model/texture/audio/script whose key already belongs to a record of another type (logged
// as a warning), a prefab under a new name whose body is not a JSON object, or a uuid already registered
// under another path. A scene add for a uuid already loaded is a no-op that returns true, as is re-adding a
// file asset of the same type or updating a prefab's body.
// Why something was refused or skipped is logged, or added to `refusals` when one is given.
bool applyAddAsset(AssetRegistry& assetRegistry,
                   SceneManager& sceneManager,
                   const std::shared_ptr<ComponentRegistry>& componentRegistry,
                   const nlohmann::json& asset,
                   RefusalLog* refusals = nullptr);

// applyAddAsset, then, for a terrain addAsset that carries a description body (terrain/TerrainAddition.h), the
// terrain's empty volume in the store; expectUpload also records the upload expectation, which only the server does.
// Everything is checked first, so a refusal leaves registry and store untouched: an unusable description, a uuid the
// store holds a terrain for (unless it is a palette replacement), or a uuid the registry holds as any other type. The
// store step runs only when the registry really holds a Terrain record under the uuid afterwards. *created, when
// given, receives the description of a terrain that was created. A body over a uuid the registry holds as a Terrain
// record and the store holds replaces only that terrain's palette: it is refused when the voxel size differs, the
// volume and chunks are untouched, nothing is expected from an upload and *created stays unset. A terrain addAsset
// without a body behaves as applyAddAsset does. A re-sent create body for a terrain both sides already hold is the
// same replacement: only the palette changes, whatever its chunk count says.
bool applyAddAssetWithTerrain(AssetRegistry& assetRegistry,
                              SceneManager& sceneManager,
                              const std::shared_ptr<ComponentRegistry>& componentRegistry,
                              terrain::TerrainStore& terrainStore,
                              const nlohmann::json& asset,
                              bool expectUpload,
                              std::optional<terrain::TerrainDescription>* created = nullptr,
                              RefusalLog* refusals = nullptr);

// Wire (de)serialization for an addAsset blob. The schema is open-ended per asset type, but only a fixed
// set of string fields is ever consumed (see applyAddAsset), so each is packed length-prefixed (empty
// when absent) instead of as JSON. The pairing unpack rebuilds the blob applyAddAsset expects. displayName
// is appended after the original six fields so a message packed before it existed still unpacks (see
// unpackAddAsset).
[[nodiscard]] net::Message packAddAsset(const nlohmann::json& asset);

[[nodiscard]] nlohmann::json unpackAddAsset(const net::Message& message);

// Asset mutation ({ uuid, [displayName] }). Rename is a display-name override for a file asset or prefab; for
// a scene, displayName is the scene's new name (see applyRenameAsset). Remove drops the record and lets
// references dangle, except a scene, which leaves the SceneManager too. Both mirror addAsset's
// local-apply-then-send shape: the editor applies locally for instant feedback and sends the op; the server
// applies it authoritatively and re-snapshots. The build* helpers assemble the blob; pack*/unpack* carry it on the wire.
[[nodiscard]] nlohmann::json buildRenameAsset(const uuids::uuid& assetUUID, const std::string& displayName);

[[nodiscard]] nlohmann::json buildRemoveAsset(const uuids::uuid& assetUUID);

// { uuid, skeleton } of the model; a nil skeleton asks for the one derived from the model.
[[nodiscard]] nlohmann::json buildSetModelSkeleton(const uuids::uuid& model, const uuids::uuid& skeleton);

// False, with nothing changed, unless the uuid is a Model's and the skeleton is nil or a Skeleton record's.
bool applySetModelSkeleton(AssetRegistry& assetRegistry, const nlohmann::json& op);

[[nodiscard]] net::Message packSetModelSkeleton(const nlohmann::json& op);

[[nodiscard]] nlohmann::json unpackSetModelSkeleton(const net::Message& message);

// Whether `name` can become scene `self`'s name: not blank, no registry record other than `self` owns that path
// key (a model or prefab path, another scene), and no other scene in `sceneManager` (when given) has it.
// The editor passes null, since every scene has a registry record keyed by its name.
[[nodiscard]] bool isSceneNameAvailable(const AssetRegistry& assetRegistry, const SceneManager* sceneManager,
                                        const uuids::uuid& self, const std::string& name);

// Returns true when the op applied; an unknown uuid is refused (false). A scene rename sets the SceneAsset's
// name and re-keys its registry record; it is refused (false, nothing changed) for an unknown scene or a name
// isSceneNameAvailable rejects. Renaming a scene to its current name succeeds without change.
bool applyRenameAsset(AssetRegistry& assetRegistry, SceneManager& sceneManager, const nlohmann::json& op);

// True when a record was removed. A scene is refused (false, nothing changed) when it is the current scene,
// the only one left, or the scene status is not stopped - see SceneManager::removeScene.
bool applyRemoveAsset(AssetRegistry& assetRegistry, SceneManager& sceneManager, const nlohmann::json& op);

[[nodiscard]] net::Message packRenameAsset(const nlohmann::json& op);

[[nodiscard]] nlohmann::json unpackRenameAsset(const net::Message& message);

[[nodiscard]] net::Message packRemoveAsset(const nlohmann::json& op);

[[nodiscard]] nlohmann::json unpackRemoveAsset(const net::Message& message);

// The client/editor's per-frame local input, sent so the headless server (no GLFW window of its own) can
// feed the scripts through InputState. focused/keysPressed/mouse/view are captured client-side; hasMouse
// and view are absent only when the parsed payload predates those blocks (see parseInputState).
//
// The view block says what the cursor points at: the scene camera object the sender renders through
// (empty = none, as in free-fly), the cursor relative to the top-left of the scene view, and that view's
// size, all in pixels. The server builds the cursor ray from its own copy of the camera.
// A uuid string is 36 bytes; a longer camera string is not one.
inline constexpr std::size_t maxViewCameraBytes = 64;

// Key presses and releases one message carries; the held key list settles whatever is left out.
inline constexpr std::size_t maxKeyEvents = 64;

// Mouse magnitudes a parsed message is clamped to, in pixels and scroll steps.
inline constexpr float maxMousePosition = 1.0e6f;
inline constexpr float maxMouseDelta = 1.0e5f;
inline constexpr float maxMouseScroll = 1.0e3f;

struct InputView {
  std::string camera;
  float cursorX = 0.0f;
  float cursorY = 0.0f;
  float width = 0.0f;
  float height = 0.0f;

  [[nodiscard]] bool operator==(const InputView&) const = default;
};

struct InputStatePayload {
  bool focused = false;
  std::vector<int> keysPressed;
  // Presses and releases since the last message, oldest first, so a tap between two messages is not lost.
  std::vector<KeyEvent> keyEvents;

  bool hasMouse = false;
  float mouseX = 0.0f;
  float mouseY = 0.0f;
  float mouseDeltaX = 0.0f;
  float mouseDeltaY = 0.0f;
  float scrollY = 0.0f;
  uint8_t buttons = 0;

  std::optional<InputView> view;
};

// Always writes the mouse block (hasMouse is only the parser's) and at most maxKeyEvents events.
[[nodiscard]] net::Message buildInputState(const InputStatePayload& input);

// nullopt only for a key or key event count that claims more than the payload has bytes left to hold - every
// other malformed shape (a truncated bool/count, or a reader run off the end) throws std::runtime_error
// the same way every other wire read here does. The mouse block is optional on the wire (an older client
// may predate it): fewer bytes than the block needs leaves hasMouse false rather than throwing, so those
// bytes (if any) are simply left unread. The view block follows the mouse block and is optional the same
// way: a block cut short, or naming a camera longer than maxViewCameraBytes, leaves `view` empty.
// Every parsed float is finite: a non-finite mouse value reads as 0 and the rest are clamped to the limits above,
// and a view block with a non-finite float is consumed but leaves `view` empty.
[[nodiscard]] std::optional<InputStatePayload> parseInputState(const net::Message& message);

// editor -> server: bind this connection's input to a player slot (MessageType::possessSlot).
[[nodiscard]] net::Message buildPossessSlot(int32_t slot);

// nullopt for a payload too short to hold the slot.
[[nodiscard]] std::optional<int32_t> parsePossessSlot(const net::Message& message);

// The answer to a join or possessSlot: the slot bound to the connection whose join carried the nonce.
struct PlayerSlotPayload {
  uint64_t nonce = 0;
  int32_t slot = -1;
};

[[nodiscard]] net::Message buildPlayerSlot(uint64_t nonce, int32_t slot);

// nullopt for a payload too short to hold the nonce and slot.
[[nodiscard]] std::optional<PlayerSlotPayload> parsePlayerSlot(const net::Message& message);

// The join carries an optional per-session nonce; the server echoes it back in the playerSlot reply so only
// the sender keeps the slot.
[[nodiscard]] net::Message buildJoin(std::optional<uint64_t> nonce);

// nullopt when the payload holds no complete nonce.
[[nodiscard]] std::optional<uint64_t> parseJoinNonce(const net::Message& message);

// Ends a loadProject message with the opened project's root as one UTF-8 string, empty for no root. The server
// compiles that root's scripts.
void appendProjectScriptRoot(net::Message& message, const std::filesystem::path& root);

// A projectRoot message whose whole payload is the root, as appendProjectScriptRoot packs it.
[[nodiscard]] net::Message buildProjectRoot(const std::filesystem::path& root);

// nullopt when nothing follows the packed project (an editor attached with --host sends no root). Throws on a
// malformed string.
[[nodiscard]] std::optional<std::filesystem::path> readProjectScriptRoot(net::MessageReader& reader);

// Like readProjectScriptRoot, but a malformed string reads as absent; never throws.
[[nodiscard]] std::optional<std::filesystem::path> readProjectScriptRootOrIgnore(net::MessageReader& reader) noexcept;

[[nodiscard]] net::Message buildSceneStatus(SceneStatus status);

// nullopt for a truncated payload or a value that is not a SceneStatus; never throws.
[[nodiscard]] std::optional<SceneStatus> parseSceneStatus(const net::Message& message);

[[nodiscard]] net::Message buildEditStatus(bool editable);

// nullopt for a truncated payload; never throws.
[[nodiscard]] std::optional<bool> parseEditStatus(const net::Message& message);

}



#endif //REPLICATION_H
