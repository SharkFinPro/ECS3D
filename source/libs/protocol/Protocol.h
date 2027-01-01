#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace net {

// The default port the server listens on and the client/editor connect to (singleplayer, local-MP, and
// remote all share the same wire). Apps use this unless overridden, so they find each other out of the
// box instead of defaulting to port 0.
inline constexpr int defaultPort = 3000;

// Ahead of any MessageType, a connection opens with a handshake the C# transport owns: type byte 0xFF carrying
// [protocol version, uint16 big-endian][role byte][token UTF-8] (TransportBackend.ProtocolVersion; raise it with
// any incompatible wire change). The server answers with 0xFE [net::ConnectResult byte]. A connected
// client sends an empty 0xFD heartbeat by itself. The type bytes from 0xFC up are reserved for the transport.
inline constexpr uint8_t firstReservedTypeByte = 0xFC;

enum class MessageType : uint8_t {
  undefined,
  join,         // client -> server: request the initial Snapshot (carries role + auth at handshake)
  snapshot,     // server -> client: full project/scene state (ProjectPacker::pack())
  stateDelta,   // server -> client: (tick uint64, tickSeconds float, uint32 count, entries), the transform parts
                // changed since the last one (replication::packStateDelta, entries as in data/TransformWire.h)
  inputState,    // client -> server: local input for the scripts to read. Payload: focused (bool),
                 // key count (uint32) + that many held key codes (int32), then a key event count (uint32) + that
                 // many events (key code int32, down uint8), oldest first, then the mouse block: mouseX, mouseY,
                 // mouseDeltaX, mouseDeltaY, scrollY (5x float), buttons (uint8 bitmask L/R/M), then
                 // an optional view block: the scene camera object's uuid (string, empty = none), the cursor
                 // relative to the scene view (2x float) and that view's size (2x float), all pixels. The
                 // widths are fixed so a 32-bit peer and a 64-bit one agree; byte order is still the
                 // host's, so peers of differing endianness would not.
  editComponent, // editor -> server -> all: a single component value edit (replication::buildComponentEdit)
  sceneEdit,     // editor -> server: a structural edit (add/remove object/component); the server sends it back to
                 // every view to replay, or what it created (replication::planSceneEdit), or re-snapshots
  sceneControl,  // editor -> server: scene lifecycle (SceneControlOp + optional scene uuid); server re-snapshots
  loadProject,   // editor -> server: replace the project with this packed blob, then optionally the project root
                 // (one string, see appendProjectScriptRoot) the server compiles scripts from; server re-snapshots
  addAsset,      // editor -> server -> all: register an asset; the server sends back the record it kept (terrain: snapshot)
  editStatus,    // server -> client: whether this server accepts edits ({ editable: bool }); sent on join
  sceneStatus,   // server -> client: current scene lifecycle state ({ status: "running"|"paused"|"stopped" })
  objectSpawned, // server -> client: one object created at runtime (Object::pack); spliced into the scene
  objectDestroyed, // server -> client: uuid of an object removed at runtime; the client drops it from the scene
  playerSlot,    // server -> client: (nonce uint64, slot int32) - the player slot bound to the client whose
                 // join carried this nonce; also the answer to a possessSlot. Sent to that connection
                 // alone; the nonce lets the client match it to its request.
  renameAsset,   // editor -> server: set an asset's display-name override, or a scene's name (replication::packRenameAsset); sent back like addAsset
  removeAsset,   // editor -> server: drop an asset by uuid (replication::packRemoveAsset); sent back like addAsset.
                 // A scene is refused while it is active, the only one, or the scene is not stopped.
  serverLog,     // server -> editor connections only: a batch of the server's own log entries
                 // (net::packServerLog / net::unpackServerLog), so the editor's Console shows what the
                 // server (and the scripts running on it) printed - locally spawned or remote alike. Never
                 // sent to a Role::player connection: NetServer::sendToEditors, not broadcast().
  objectComponentsChanged, // server -> client: a script added/removed a component on an existing object
                 // (Object::pack of its whole current subtree - pack recurses through children); the
                 // receiver finds the root by uuid and unpacks in place
                 // (replication::applyObjectComponentsChanged), which reconciles the component set and the
                 // children at every level of the subtree to match what was packed. Ignored if the uuid is
                 // unknown - routine for a view that has not been sent the object yet or already dropped
                 // it. Appended last, like every enumerator here: this is the wire discriminator, so
                 // existing values must keep their number.
  possessSlot,   // editor -> server: (slot int32) - bind this connection's input to that player slot;
                 // answered with playerSlot. Changes no project data, so it is not a mutation message, but the
                 // server honors it only on an edit-mode server, from the authorized editor connection.
  statsSubscribe, // editor -> server: (subscribe bool) - start or stop receiving serverStats (net::packStatsSubscribe).
                 // Not a mutation message: statistics carry no project content.
  serverStats,   // server -> editor: the server's profiling samples, per-tick durations, traffic and snapshot
                 // records since its previous serverStats to that connection (net::packServerStats /
                 // net::unpackServerStats).
  terrainChunks, // server -> views: terrain chunk data (terrain::packTerrainChunks /
                 // terrain::unpackTerrainChunks). editor -> server: an opened project's terrain upload, or a request
                 // for chunks in full (every entry hash-only, see terrain::makeChunkRequest), a mutation the server
                 // honors only from the authorized editor.
  terrainEdit,   // editor -> server: one terrain edit operation (terrain::packBrushEdit / packRedistanceEdit /
                 // packSetChunksEdit, terrain::unpackTerrainEdit), a mutation the server honors only from the
                 // authorized editor.
  terrainPaletteAnswer, // server -> editor: whether the terrain palette edit (an addAsset replacement or a
                 // remapMaterials edit) that connection sent was accepted (terrain::packPaletteAnswer /
                 // unpackPaletteAnswer). Sent to that connection alone, once per such edit. It follows the snapshot
                 // the edit caused, unless the server held that snapshot back after many refused edits.
  projectRoot,   // editor -> server: the folder a spawned server compiles the project's scripts from (one string,
                 // see appendProjectScriptRoot), sent when the editor's project root changes without a project
                 // load (Save As). A mutation message: it makes the server compile a folder.
  projectChecksum, // server -> views: (scope uint8, hash uint64), a checksum of the project the server holds
                 // (replication::buildProjectChecksum), sent after edits go quiet so a view can notice it drifted.
  snapshotRequest, // view -> server: empty; asks for a snapshot after the view's checksum mismatched. Changes no
                 // project data, so it is not a mutation message.
  historyStep,   // editor -> server: one message of an undo or redo step, wrapped with its request id
                 // (edits::packHistoryStep). A mutation message.
  historyRefused, // server -> editor: (request id, reason) - the edit a historyStep wrapped was refused
                 // (edits::packHistoryRefusal). Sent to the sending connection alone.
  playSound,     // server -> joined views: a script's one-shot sound (replication::buildPlaySound). A view that does
                 // not know the type ignores it.
  previewSceneScript, // editor -> server: start, change or stop a scene script's preview
                 // (replication::buildPreviewSceneScript). Changes no project data, so it is not a mutation message,
                 // but the server honors it only on an edit-mode server, from a joined authorized editor.
  scenePreview,  // server -> editor: what a previewed scene script changed, or that the preview failed or ended
                 // (replication::buildScenePreview). Sent to the requesting connection alone.
  cursorLock,    // server -> view: (locked uint8), whether scripts want the cursor of this connection's player
                 // locked (replication::buildCursorLock). Sent to that connection alone, when it changes.
  preloadSounds, // server -> joined views: clips to load before a one-shot needs them
                 // (replication::buildPreloadSounds).
  scriptFaults,  // server -> joined views: every script stopped by an exception (replication::buildScriptFaults), on
                 // change and to a joiner after its snapshot. Only an authorized editor of an edit-mode server is
                 // sent the method and message.
  objectIds,     // server -> joined views: (uint32 count, then per entry a uint32 id and a 16 byte uuid, nil to
                 // retire the id), the short ids stateDelta names objects by (ObjectIds.h). Sent before the first
                 // delta that uses them, and the whole table after a snapshot sent to one connection alone.
  motionSegments, // server -> joined views: how ConstantMotion objects move (MotionSegments.h). Sent on change, and
                 // every current one after a snapshot and its id table.
  setModelSkeleton // editor -> server: the skeleton a model uses (replication::packSetModelSkeleton); sent back
                 // like addAsset
  // editComponent/sceneEdit/sceneControl/loadProject/addAsset/renameAsset/removeAsset/terrainChunks/terrainEdit/
  // projectRoot/historyStep/setModelSkeleton are the editor's mutation path; the server only honors them from a connection it
  // authorized as Role::editor at the transport handshake (which carries version + role + token out of band, ahead of
  // any message here), and only on an edit-mode server. An editor connecting to a non-edit server is admitted
  // read-only (it views but cannot mutate).
};

// One past the last enumerator. The assert only pins this to the enumerator it names, so it cannot notice a newly
// appended type: appending a MessageType means updating messageTypeCount, the assert's last enumerator and
// messageTypeName together. A type left out is counted in bucket 0 and named "unknown".
inline constexpr std::size_t messageTypeCount = 39;
static_assert(messageTypeCount == static_cast<std::size_t>(MessageType::setModelSkeleton) + 1,
              "messageTypeCount must be one past the last MessageType");
static_assert(messageTypeCount <= firstReservedTypeByte, "a MessageType must not use a reserved type byte");

[[nodiscard]] constexpr std::string_view messageTypeName(const MessageType type) noexcept
{
  switch (type)
  {
    case MessageType::undefined: return "undefined";
    case MessageType::join: return "join";
    case MessageType::snapshot: return "snapshot";
    case MessageType::stateDelta: return "stateDelta";
    case MessageType::inputState: return "inputState";
    case MessageType::editComponent: return "editComponent";
    case MessageType::sceneEdit: return "sceneEdit";
    case MessageType::sceneControl: return "sceneControl";
    case MessageType::loadProject: return "loadProject";
    case MessageType::addAsset: return "addAsset";
    case MessageType::editStatus: return "editStatus";
    case MessageType::sceneStatus: return "sceneStatus";
    case MessageType::objectSpawned: return "objectSpawned";
    case MessageType::objectDestroyed: return "objectDestroyed";
    case MessageType::playerSlot: return "playerSlot";
    case MessageType::renameAsset: return "renameAsset";
    case MessageType::removeAsset: return "removeAsset";
    case MessageType::serverLog: return "serverLog";
    case MessageType::objectComponentsChanged: return "objectComponentsChanged";
    case MessageType::possessSlot: return "possessSlot";
    case MessageType::statsSubscribe: return "statsSubscribe";
    case MessageType::serverStats: return "serverStats";
    case MessageType::terrainChunks: return "terrainChunks";
    case MessageType::terrainEdit: return "terrainEdit";
    case MessageType::terrainPaletteAnswer: return "terrainPaletteAnswer";
    case MessageType::projectRoot: return "projectRoot";
    case MessageType::projectChecksum: return "projectChecksum";
    case MessageType::snapshotRequest: return "snapshotRequest";
    case MessageType::historyStep: return "historyStep";
    case MessageType::historyRefused: return "historyRefused";
    case MessageType::playSound: return "playSound";
    case MessageType::previewSceneScript: return "previewSceneScript";
    case MessageType::scenePreview: return "scenePreview";
    case MessageType::cursorLock: return "cursorLock";
    case MessageType::preloadSounds: return "preloadSounds";
    case MessageType::scriptFaults: return "scriptFaults";
    case MessageType::objectIds: return "objectIds";
    case MessageType::motionSegments: return "motionSegments";
    case MessageType::setModelSkeleton: return "setModelSkeleton";
  }

  return "unknown";
}

// The editor's mutation path, called out as its own function so the transport-side enforcement and any
// other caller read the same list the comment above documents, rather than a second one that can drift.
[[nodiscard]] constexpr bool isMutationMessage(const MessageType type) noexcept
{
  switch (type)
  {
    case MessageType::editComponent:
    case MessageType::sceneEdit:
    case MessageType::sceneControl:
    case MessageType::loadProject:
    case MessageType::addAsset:
    case MessageType::renameAsset:
    case MessageType::removeAsset:
    case MessageType::terrainChunks:
    case MessageType::terrainEdit:
    case MessageType::projectRoot:
    case MessageType::historyStep:
    case MessageType::setModelSkeleton:
      return true;
    default:
      return false;
  }
}

// Messages a sender may discard for newer ones while the peer is behind, as each carries the whole current state.
// Lost with them: mouse movement, scroll, and any key tap or click that starts and ends inside discarded ones.
[[nodiscard]] constexpr bool isDroppableWhenBehind(const MessageType type) noexcept
{
  return type == MessageType::inputState;
}

enum class Role : uint8_t {
  player,
  editor
};

// The scene lifecycle ops carried by a sceneControl message. Packed as a leading uint8; loadScene is
// followed by a length-prefixed scene uuid string (the others carry no payload).
enum class SceneControlOp : uint8_t {
  start,
  pause,
  stop,
  loadScene
};

// Types that may be bit_cast onto the wire whole. The general trivially copyable type is not safe to
// send: a struct with padding would put its indeterminate bytes - whatever the stack or heap last held
// there - in front of every connected peer, and a struct holding a pointer would send a process address
// out and reconstitute a foreign one on the way back. So the list is integers, enums and the two
// floating-point types that have no padding; long double is deliberately absent, being 16 bytes of which
// only 10 carry value on the x86-64 System V ABI.
//
// An aggregate opts in by specializing this, which is the claim that it has neither padding nor a
// pointer - assert the layout where you specialize. The specializations live in data/WireTypes.h, which
// any translation unit that reasons about wirePackable (rather than just calling write/read) has to
// include, or it would evaluate the primary template and disagree with the rest of the program.
//
// Widths are still the caller's problem: size_t and long satisfy this and differ between a 32-bit and a
// 64-bit peer, so pack fixed-width types. Byte order is the host's throughout.
template <typename T>
inline constexpr bool wirePackable =
  std::is_integral_v<T> || std::is_enum_v<T> ||
  std::is_same_v<std::remove_cv_t<T>, float> || std::is_same_v<std::remove_cv_t<T>, double>;

template <typename T>
concept WireValue = std::is_trivially_copyable_v<T> && wirePackable<T>;

// The frame length NetServer::broadcast and NetClient::send hand across the native/managed boundary is
// int32_t; a message size that does not fit would narrow to a negative or truncated length on the wire.
// Both sites guard against it before the cast and share this predicate so the two behave identically.
[[nodiscard]] inline bool fitsInWireFrameLength(const std::size_t size) noexcept {
  return size <= static_cast<std::size_t>(std::numeric_limits<int32_t>::max());
}

class Message {
public:
  explicit Message(const MessageType type) noexcept : m_type(type) {}
  Message() = default;

  // The inbound path from the transport: the socket thread has a received buffer and a type byte, and
  // the payload is taken in one copy rather than a field (or a byte) at a time.
  Message(const MessageType type, const std::span<const uint8_t> payload)
    : m_type(type), m_payload(payload.begin(), payload.end()) {}

  template <WireValue T>
  Message& write(const T& value) {
    // bool goes across as an explicit 0/1 byte rather than whatever sizeof(bool) is here, so the pairing
    // read never has to trust a foreign byte to be a valid bool.
    if constexpr (std::is_same_v<std::remove_cv_t<T>, bool>) {
      return write(static_cast<uint8_t>(value ? 1 : 0));
    } else {
      const auto raw = std::bit_cast<std::array<uint8_t, sizeof(T)>>(value);
      m_payload.insert(m_payload.end(), raw.begin(), raw.end());
      return *this;
    }
  }

  // Length-prefixed string (uint32 size + bytes). The pairing read is MessageReader::readString.
  Message& writeString(std::string_view value) {
    // Checked before anything is written: a size that does not fit the uint32 prefix would wrap, and a
    // wrapped prefix desyncs every field the pairing readString and every read after it expect to find.
    if (value.size() > std::numeric_limits<uint32_t>::max())
      throw std::runtime_error("String too large to length-prefix in a wire message");

    write(static_cast<uint32_t>(value.size()));
    m_payload.insert(m_payload.end(), value.begin(), value.end());
    return *this;
  }

  // Raw bytes the caller has already framed - a dumped json string, a buffer received off the wire -
  // appended as they are. Not a substitute for write<T>: that is what keeps padding and pointers off the
  // wire, and anything with a layout belongs there instead.
  Message& appendBytes(const std::span<const uint8_t> bytes) {
    m_payload.insert(m_payload.end(), bytes.begin(), bytes.end());
    return *this;
  }

  // A builder that knows its payload size up front reserves it, so the writes after it never regrow the buffer.
  Message& reserve(const std::size_t bytes) {
    m_payload.reserve(bytes);
    return *this;
  }

  [[nodiscard]] std::size_t size() const noexcept { return m_payload.size(); }
  [[nodiscard]] std::size_t capacity() const noexcept { return m_payload.capacity(); }
  [[nodiscard]] std::span<const uint8_t> bytes() const noexcept { return m_payload; }

  [[nodiscard]] MessageType getType() const noexcept { return m_type; }

private:
  MessageType m_type = MessageType::undefined;
  std::vector<uint8_t> m_payload;
};

// The payload does not hold what was read from it, which is the sender's fault.
class MessageError : public std::runtime_error {
public:
  using std::runtime_error::runtime_error;
};

class MessageReader {
public:
  explicit MessageReader(const Message& message) noexcept : m_data(message.bytes()) {}

  template <WireValue T>
  [[nodiscard]] T read() {
    // A byte off the network is not a bool: any value but 0 or 1 has no bool to bit_cast to, and gcc and
    // clang genuinely miscompile such a bool into taking both branches. Narrow it here instead.
    if constexpr (std::is_same_v<std::remove_cv_t<T>, bool>) {
      return read<uint8_t>() != 0;
    } else {
      const T value = peek<T>();
      m_offset += sizeof(T);
      return value;
    }
  }

  // Reads a length-prefixed string written by Message::writeString. Both the length prefix and the size
  // it names are checked before m_offset moves at all, so a throw here leaves the reader exactly where it
  // was - a caller that catches and retries (or reads the same bytes as something else) sees no partial
  // advance.
  [[nodiscard]] std::string readString() {
    const auto size = peek<uint32_t>();

    if (size > m_data.size() - m_offset - sizeof(uint32_t))
      throw MessageError("Message underflow");

    m_offset += sizeof(uint32_t);
    std::string value(reinterpret_cast<const char*>(m_data.data() + m_offset), size);
    m_offset += size;
    return value;
  }

  // Both the size and the bytes it names are checked before m_offset moves. The span views the message's own
  // buffer, so it is valid only while that message lives.
  [[nodiscard]] std::span<const uint8_t> readBytes(const std::size_t size) {
    if (size > m_data.size() - m_offset)
      throw MessageError("Message underflow");

    const auto bytes = m_data.subspan(m_offset, size);
    m_offset += size;
    return bytes;
  }

  [[nodiscard]] std::size_t remaining() const noexcept { return m_data.size() - m_offset; }

private:
  // The raw bounds-checked read that read<T>() and readString() both need, without advancing m_offset -
  // readString() must validate the length prefix before deciding whether the payload it names even fits.
  template <WireValue T>
  [[nodiscard]] T peek() const {
    if (sizeof(T) > m_data.size() - m_offset)  // offset_ <= size() invariant; no overflow
      throw MessageError("Message underflow");

    std::array<uint8_t, sizeof(T)> raw{};
    std::memcpy(raw.data(), m_data.data() + m_offset, sizeof(T));
    return std::bit_cast<T>(raw);
  }

  std::span<const uint8_t> m_data;
  std::size_t m_offset = 0;
};

}



#endif //PROTOCOL_H
