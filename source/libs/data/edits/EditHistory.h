#ifndef EDITHISTORY_H
#define EDITHISTORY_H

#include "EditCommand.h"
#include "TerrainSetChunks.h"
#include <nlohmann/json.hpp>
#include <Protocol.h>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <vector>

class ObjectManager;
class AssetRegistry;
class SceneAsset;

namespace terrain {
  class TerrainStore;
}

// The editor's undo/redo stacks. Deliberately headless: no ImGui, no networking, no EditorApp. A caller
// (the editor, wiring this up in a later change) hands undo()/redo() the live ObjectManager/AssetRegistry
// to validate against, gets back either a payload to send or a refusal naming what conflicted, and sends
// the payload itself - this library never touches the network.
//
// Undo is a new edit: the payload undo() hands back is an ordinary reverse edit, sent and applied through
// the normal replication path like anything else the editor does. Validation happens here, at the moment
// of undo/redo, against the live state - not on every snapshot, which would invalidate the whole stack on
// every structural edit even in single-user editing (see EditCommand.h's validateForUndo/validateForRedo).
//
// Exception contract: undo()/redo() do not catch anything thrown by validation or by the build* calls -
// notably nlohmann::json::parse on a stored before/after blob. A stored blob only becomes unparseable
// through data corruption (a hand-edited save, a truncated write, a bug elsewhere), which is a defect to
// surface loudly, not a routine refusal like a missing uuid - swallowing it here would hide the bug behind
// a generic "not undoable" the next person has no way to diagnose. It is the caller's (the editor's)
// responsibility to keep such a throw from reaching its frame loop.
namespace edits {

// Why undo()/redo() did not hand back a payload to send, in the same spirit as Replication.h's
// SceneEditResult/ComponentEditResult: the caller needs to say something different to the user for each.
enum class HistoryResult {
  applied,       // a payload was built; send it
  historyEmpty,  // nothing to undo/redo - not an error
  notUndoable,   // this command's kind has no faithful reverse with the builders that exist
  targetMissing, // the object/asset/component this command targets is gone
  targetChanged, // it exists, but has drifted from what this command expects
  targetActive   // it targets the loaded scene, which cannot be removed; load another scene first
};

struct HistoryOutcome {
  HistoryResult result = HistoryResult::historyEmpty;
  std::optional<uuids::uuid> conflict; // set for every result but applied/historyEmpty

  // Names this request, for reportRejected. The next undo or redo of the entry renames it; set when result == applied.
  std::uint64_t entryId = 0;

  // Set on a refusal: what nextUndoLabel/nextRedoLabel said of the refused step, and how many further steps that
  // depend on it were dropped with it.
  std::string refusedLabel;
  std::size_t droppedDependents = 0;

  // Exactly one is set when result == applied, matching the command's payloadForm(). A group of component edits or of
  // asset commands fills messagePayloads instead, one message per command in the order to send them.
  std::optional<nlohmann::json> jsonPayload;
  std::optional<net::Message> messagePayload;
  std::vector<net::Message> messagePayloads;
  std::optional<TerrainSetChunks> terrainPayload;

  // Beside messagePayload when it is a terrain asset op: the terrain an addAsset payload brings back, which the caller
  // applies to its own registry and store and uploads (the payload carries only the description), or the terrain a
  // removeAsset payload removes, whose pending upload the caller drops.
  std::optional<TerrainRestore> terrainRestore;
  std::optional<uuids::uuid> terrainRemoved;

  [[nodiscard]] bool ok() const
  {
    return result == HistoryResult::applied;
  }
};

// What reportRejected removed. wasUndo is whether the refused request was an undo.
struct HistoryRejection {
  bool wasUndo = false;
  std::string label;
  std::size_t droppedDependents = 0;
};

class EditHistory {
public:
  // Bounds memory for a long editing session. 100 is generous for the back-and-forth a single session
  // realistically produces while still being a hard, named limit instead of unbounded growth.
  static constexpr std::size_t maxDepth = 100;

  // A terrain stroke entry pins every chunk it touched, before and after, so the depth limit alone does not bound
  // memory. Past this many pinned bytes over both stacks the oldest undo entries are trimmed.
  static constexpr std::size_t maxPinnedBytes = 512ull * 1024 * 1024;

  EditHistory() = default;
  explicit EditHistory(const std::size_t pinnedByteBudget);

  // Entry ids identify states (see position()), so a copy would duplicate them. A moved-from history is empty.
  EditHistory(const EditHistory&) = delete;
  EditHistory& operator=(const EditHistory&) = delete;
  EditHistory(EditHistory&& other) noexcept;
  EditHistory& operator=(EditHistory&& other) noexcept;

  // Pushes onto the undo stack and clears the redo stack - any new command invalidates whatever redo
  // path existed, since redoing it now would apply on top of a scene that has since moved on. Drops the
  // oldest entry (front) rather than refusing to record, once the stack exceeds maxDepth or its pinned
  // terrain bytes exceed the byte budget (the entry just recorded is always kept).
  void record(EditCommand command);

  // Groups several commands into one undo/redo entry (a multi-object delete, duplicate or Inspector change, or
  // several asset changes): one Ctrl+Z reverses the whole group. Empty is ignored; one command behaves exactly
  // like record(); otherwise the commands must all be componentEdit (each on its own component, sent as one
  // editComponent each), all addAsset, replaceAsset, removeAsset or setModelSkeleton, none on a terrain (one asset
  // message each) or all have
  // payloadForm() == PayloadForm::sceneEdit (sent as one batch sceneEdit) with none targeting scene scripts (a batch
  // refuses those ops), or this throws std::invalid_argument. Same maxDepth/redo-clearing semantics as record(),
  // counting entries rather than commands.
  void recordBatch(std::vector<EditCommand> commands);

  [[nodiscard]] bool canUndo() const;
  [[nodiscard]] bool canRedo() const;

  // The kind of command undo()/redo() would act on next, without popping either stack - lets a caller
  // that only knows how to handle some kinds (see EditorApp::undo()/redo()) decide whether to attempt it
  // at all, and leave an entry it does not yet handle sitting on top rather than have undo()/redo() treat
  // it as a validation conflict and drop it. nullopt when that stack is empty. For a grouped entry
  // (recordBatch), this is the kind of the group's last command.
  [[nodiscard]] std::optional<CommandKind> nextUndoKind() const;
  [[nodiscard]] std::optional<CommandKind> nextRedoKind() const;

  // The primaryUUID() of the command nextUndoKind()/nextRedoKind() names; nullopt when that stack is empty.
  [[nodiscard]] std::optional<uuids::uuid> nextUndoPrimaryUUID() const;
  [[nodiscard]] std::optional<uuids::uuid> nextRedoPrimaryUUID() const;

  // Whether undo()/redo() would actually produce a payload for the top of that stack, without popping
  // either stack - false for an empty stack as well as for a non-reversible entry (every command in a
  // grouped entry, for a group), so a caller can gate an attempt on this alone rather than also checking
  // canUndo()/canRedo().
  [[nodiscard]] bool nextUndoIsReversible() const;
  [[nodiscard]] bool nextRedoIsReversible() const;

  // Validates the top of the undo stack against the live scene/registry and, on success, moves it to the
  // redo stack and returns the reverse payload to send. On refusal, drops that entry and the entries still on the
  // undo stack that depend on it (EditCommand::targets; a targetMissing uuid drops every entry touching it), keeps
  // the rest, leaves the redo stack alone and reports which uuid conflicted.
  //
  // A grouped entry (recordBatch) is validated and reversed as one unit. A group of component edits or of asset
  // commands validates every command against the live state before any message is built. For a structural group, a
  // scratch copy of objectManager simulates the group's commands in reverse order (each one's validateForUndo, then its
  // buildUndoJSON applied to the scratch so the next command's validation sees what the one before it would have
  // undone), and the payload sent is one replication::buildBatch of the collected per-command undo ops - so one Ctrl+Z
  // reverses the whole group in one sceneEdit. A single-command entry skips the scratch copy and batch wrapping
  // entirely, so its payload is unchanged from before grouping existed.
  //
  // scene is read only to validate the scene script kinds (EditCommand::validateForUndo); one on top of the
  // stack with no scene passed is refused as targetMissing, like any other refusal. terrains
  // is read only to validate a terrainStroke, the same way.
  [[nodiscard]] HistoryOutcome undo(const ObjectManager& objectManager,
                                    const AssetRegistry* assetRegistry = nullptr,
                                    const SceneAsset* scene = nullptr,
                                    const terrain::TerrainStore* terrains = nullptr);

  // Symmetric with undo(): validates the top of the redo stack, moves it back to the undo stack on
  // success, or drops it and its dependents from the redo stack on refusal, as undo() does. A grouped entry replays
  // its commands forward (validateForRedo/buildRedoJSON) the same way undo() replays them in reverse.
  [[nodiscard]] HistoryOutcome redo(const ObjectManager& objectManager,
                                    const AssetRegistry* assetRegistry = nullptr,
                                    const SceneAsset* scene = nullptr,
                                    const terrain::TerrainStore* terrains = nullptr);

  // The server refused an edit of the step undo()/redo() handed out as entryId. The entry sits on the opposite
  // stack from the one it came from: found on the redo stack its undo was refused, so its effect is still in the
  // scene and its dependents go from the undo stack; found on the undo stack its redo was refused, and they go
  // from the redo stack. The step is removed, not put back, or one the server keeps refusing would block every older
  // one. nullopt, changing nothing, for an entry no longer held.
  [[nodiscard]] std::optional<HistoryRejection> reportRejected(std::uint64_t entryId,
                                                               const ObjectManager& objectManager,
                                                               const AssetRegistry* assetRegistry = nullptr);

  // Loading a project, switching scenes, or reconnecting invalidate both directions at once (see
  // EditCommand.h's module comment). Play does not: stopping rebuilds the authored scene with its uuids, so
  // a history recorded before the run stays valid for it.
  void clear();

  // Human-readable description of the command undo()/redo() would act on next ("Rename Cube"), for an
  // Edit menu that names the next action instead of showing a bare "Undo"/"Redo" - see
  // EditCommand::describeForMenu. nullopt when that stack is empty. A grouped entry (recordBatch) is
  // "Delete N Objects"/"Duplicate N Objects" when every command in it shares that kind, "Edit Transform on N Objects"
  // when every command edits the same component, for a group of asset commands the label of its last command on a
  // model, else on a skeleton, else its last, and otherwise "N Edits".
  [[nodiscard]] std::optional<std::string> nextUndoLabel(const ObjectManager& objectManager,
                                                         const AssetRegistry* assetRegistry = nullptr) const;
  [[nodiscard]] std::optional<std::string> nextRedoLabel(const ObjectManager& objectManager,
                                                         const AssetRegistry* assetRegistry = nullptr) const;

  // Stack sizes, for a caller that needs to detect whether undo()/redo() actually popped an entry (sent a
  // request) without reading their bodies - see EditorApp's in-flight gate on repeated undo/redo requests.
  [[nodiscard]] std::size_t undoDepth() const;
  [[nodiscard]] std::size_t redoDepth() const;

  // Identifies the state the undo stack leads to: the token of the entry on top, or one for the history's
  // base state when the stack is empty. Tokens come from one process-wide counter and are never reused, and an
  // entry keeps its token across undo and redo, so equal positions mean the same state (undo then a new edit
  // never matches the position it left). Trimming, or dropping entries after a refusal, gives new tokens to the
  // states that can no longer be reached, so they never compare equal to a later one. Undo and redo move the
  // position as soon as the request is built, before the server confirms it.
  [[nodiscard]] std::uint64_t position() const;

  // The bytes the entries on both stacks pin (EditCommand::pinnedBytes), kept exact on every path.
  [[nodiscard]] std::size_t pinnedBytes() const;

private:
  // One undo/redo step: one command for an ordinary edit, several for a group recorded through recordBatch (a
  // multi-object delete, duplicate or Inspector change), reversed as one unit. id names the latest request for the
  // step; token names the state the step leads to, and changes when that state can no longer be reached.
  struct Entry {
    std::vector<EditCommand> commands;
    std::uint64_t id = 0;
    std::uint64_t token = 0;
  };

  [[nodiscard]] static std::uint64_t newToken();
  static void retoken(std::deque<Entry>& stack, std::size_t from = 0);
  void eraseEntry(std::deque<Entry>& stack, std::size_t index);
  // Erases the entries of stack that depend on the seed targets, walking from the top; returns how many.
  std::size_t dropDependents(std::deque<Entry>& stack, const ObjectManager& objectManager,
                             std::vector<EditTarget> seeds,
                             const std::optional<uuids::uuid>& missing);
  // Fills the outcome's label and count and drops the refused top entry of stack with its dependents.
  void dropRefused(std::deque<Entry>& stack, const ObjectManager& objectManager, const AssetRegistry* assetRegistry,
                   const SceneAsset* scene, HistoryOutcome& outcome);
  void pushUndo(std::vector<EditCommand> commands);
  void dropUndoStack();
  void clearRedoStack();
  void trimOldestUndo();
  void moveUndoToRedo();
  void moveRedoToUndo();

  std::deque<Entry> m_undoStack;
  std::deque<Entry> m_redoStack;
  std::uint64_t m_baseToken = newToken();
  std::size_t m_pinnedByteBudget = maxPinnedBytes;
  std::size_t m_pinnedBytes = 0;
};

}

#endif //EDITHISTORY_H
