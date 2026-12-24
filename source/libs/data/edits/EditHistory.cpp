#include "EditHistory.h"
#include "Replication.h"
#include "objects/ObjectManager.h"
#include <algorithm>
#include <atomic>
#include <stdexcept>
#include <utility>

namespace edits {

std::uint64_t EditHistory::newToken()
{
  // Shared by every history, so a play-session history can never collide with the authored one.
  static std::atomic<std::uint64_t> counter{ 0 };
  return ++counter;
}

namespace {
  std::size_t entryBytes(const std::vector<EditCommand>& entry)
  {
    std::size_t bytes = 0;

    for (const auto& command : entry)
    {
      bytes += command.pinnedBytes();
    }

    return bytes;
  }
}

EditHistory::EditHistory(const std::size_t pinnedByteBudget)
  : m_pinnedByteBudget(pinnedByteBudget)
{}

EditHistory::EditHistory(EditHistory&& other) noexcept
  : m_undoStack(std::move(other.m_undoStack)),
    m_redoStack(std::move(other.m_redoStack)),
    m_undoIds(std::move(other.m_undoIds)),
    m_redoIds(std::move(other.m_redoIds)),
    m_baseToken(other.m_baseToken),
    m_pinnedByteBudget(other.m_pinnedByteBudget),
    m_pinnedBytes(other.m_pinnedBytes)
{
  other.m_undoStack.clear();
  other.m_redoStack.clear();
  other.m_undoIds.clear();
  other.m_redoIds.clear();
  other.m_pinnedBytes = 0;
}

EditHistory& EditHistory::operator=(EditHistory&& other) noexcept
{
  if (this != &other)
  {
    m_undoStack = std::move(other.m_undoStack);
    m_redoStack = std::move(other.m_redoStack);
    m_undoIds = std::move(other.m_undoIds);
    m_redoIds = std::move(other.m_redoIds);
    m_baseToken = other.m_baseToken;
    m_pinnedByteBudget = other.m_pinnedByteBudget;
    m_pinnedBytes = other.m_pinnedBytes;

    other.m_undoStack.clear();
    other.m_redoStack.clear();
    other.m_undoIds.clear();
    other.m_redoIds.clear();
    other.m_pinnedBytes = 0;
  }

  return *this;
}

std::size_t EditHistory::pinnedBytes() const
{
  return m_pinnedBytes;
}

void EditHistory::clearRedoStack()
{
  for (const auto& entry : m_redoStack)
  {
    m_pinnedBytes -= entryBytes(entry);
  }

  m_redoStack.clear();
  m_redoIds.clear();
}

void EditHistory::trimOldestUndo()
{
  m_pinnedBytes -= entryBytes(m_undoStack.front());
  m_undoStack.pop_front();
  m_undoIds.pop_front();
  // The oldest state still reachable by undo is no longer the one the history started from.
  m_baseToken = newToken();
}

void EditHistory::pushUndo(std::vector<EditCommand> entry)
{
  clearRedoStack();

  const auto bytes = entryBytes(entry);
  m_undoStack.push_back(std::move(entry));
  m_undoIds.push_back(newToken());
  m_pinnedBytes += bytes;

  // The entry just recorded is never trimmed, so one stroke over the budget is still undoable.
  while (m_undoStack.size() > 1 && (m_undoStack.size() > maxDepth || m_pinnedBytes > m_pinnedByteBudget))
  {
    trimOldestUndo();
  }
}

void EditHistory::dropUndoStack()
{
  if (m_undoStack.empty())
  {
    return;
  }

  for (const auto& entry : m_undoStack)
  {
    m_pinnedBytes -= entryBytes(entry);
  }

  m_undoStack.clear();
  m_undoIds.clear();
  m_baseToken = newToken();
}

void EditHistory::moveUndoToRedo()
{
  m_redoStack.push_back(std::move(m_undoStack.back()));
  m_redoIds.push_back(m_undoIds.back());
  m_undoStack.pop_back();
  m_undoIds.pop_back();
}

void EditHistory::moveRedoToUndo()
{
  m_undoStack.push_back(std::move(m_redoStack.back()));
  m_undoIds.push_back(m_redoIds.back());
  m_redoStack.pop_back();
  m_redoIds.pop_back();
}

std::uint64_t EditHistory::position() const
{
  return m_undoIds.empty() ? m_baseToken : m_undoIds.back();
}

void EditHistory::record(EditCommand command)
{
  pushUndo({ std::move(command) });
}

namespace {
  bool isComponentGroup(const std::vector<EditCommand>& entry)
  {
    return std::ranges::all_of(entry, [](const EditCommand& command) {
      return command.kind() == CommandKind::componentEdit;
    });
  }
}

void EditHistory::recordBatch(std::vector<EditCommand> commands)
{
  if (commands.empty())
  {
    return;
  }

  if (commands.size() == 1)
  {
    record(std::move(commands.front()));
    return;
  }

  const bool allObjectSceneEdits = std::ranges::all_of(commands, [](const EditCommand& command) {
    return command.payloadForm() == PayloadForm::sceneEdit && !command.targetsSceneScripts();
  });

  if (!allObjectSceneEdits && !isComponentGroup(commands))
  {
    throw std::invalid_argument(
      "EditHistory::recordBatch: the commands must all be object sceneEdits or all component edits");
  }

  pushUndo(std::move(commands));
}

bool EditHistory::canUndo() const
{
  return !m_undoStack.empty();
}

bool EditHistory::canRedo() const
{
  return !m_redoStack.empty();
}

std::optional<CommandKind> EditHistory::nextUndoKind() const
{
  if (m_undoStack.empty())
  {
    return std::nullopt;
  }

  return m_undoStack.back().back().kind();
}

std::optional<CommandKind> EditHistory::nextRedoKind() const
{
  if (m_redoStack.empty())
  {
    return std::nullopt;
  }

  return m_redoStack.back().back().kind();
}

std::optional<uuids::uuid> EditHistory::nextUndoPrimaryUUID() const
{
  if (m_undoStack.empty())
  {
    return std::nullopt;
  }

  return m_undoStack.back().back().primaryUUID();
}

std::optional<uuids::uuid> EditHistory::nextRedoPrimaryUUID() const
{
  if (m_redoStack.empty())
  {
    return std::nullopt;
  }

  return m_redoStack.back().back().primaryUUID();
}

namespace {
  bool allReversible(const std::vector<EditCommand>& entry)
  {
    return std::ranges::all_of(entry, [](const EditCommand& command) { return command.isReversible(); });
  }
}

bool EditHistory::nextUndoIsReversible() const
{
  return !m_undoStack.empty() && allReversible(m_undoStack.back());
}

bool EditHistory::nextRedoIsReversible() const
{
  return !m_redoStack.empty() && allReversible(m_redoStack.back());
}

namespace {
  HistoryResult toHistoryResult(const ValidationFailure failure)
  {
    switch (failure)
    {
      case ValidationFailure::notUndoable: return HistoryResult::notUndoable;
      case ValidationFailure::targetMissing: return HistoryResult::targetMissing;
      case ValidationFailure::targetChanged: return HistoryResult::targetChanged;
      case ValidationFailure::targetActive: return HistoryResult::targetActive;
      case ValidationFailure::none: default: return HistoryResult::applied;
    }
  }

  // Each command names its own component, so all validate against the live scene with no scratch copy.
  HistoryOutcome buildComponentGroup(const std::vector<EditCommand>& entry, const ObjectManager& objectManager,
                                     const AssetRegistry* assetRegistry, const bool forUndo)
  {
    for (const auto& command : entry)
    {
      const auto validation = forUndo ? command.validateForUndo(objectManager, assetRegistry)
                                      : command.validateForRedo(objectManager, assetRegistry);
      if (!validation.ok())
      {
        return { toHistoryResult(validation.failure), validation.conflict };
      }
    }

    HistoryOutcome outcome{ HistoryResult::applied };
    outcome.messagePayloads.reserve(entry.size());

    for (const auto& command : entry)
    {
      outcome.messagePayloads.push_back(forUndo ? command.buildUndoMessage(objectManager)
                                                : command.buildRedoMessage(objectManager));
    }

    if (forUndo)
    {
      std::ranges::reverse(outcome.messagePayloads);
    }

    return outcome;
  }
}

HistoryOutcome EditHistory::undo(const ObjectManager& objectManager, const AssetRegistry* assetRegistry,
                                 const SceneAsset* scene, const terrain::TerrainStore* terrains)
{
  if (m_undoStack.empty())
  {
    return { HistoryResult::historyEmpty };
  }

  const std::vector<EditCommand> entry = m_undoStack.back();

  if (entry.size() == 1)
  {
    const EditCommand& command = entry.front();

    if (!command.isReversible())
    {
      const auto conflict = command.primaryUUID();
      // This entry is the newest one still on the undo stack; everything remaining beneath it is older,
      // and skipping past a refusal to reach it would apply reverts out of order.
      dropUndoStack();
      return { HistoryResult::notUndoable, conflict };
    }

    const auto validation = command.validateForUndo(objectManager, assetRegistry, scene, terrains);
    if (!validation.ok())
    {
      dropUndoStack();
      return { toHistoryResult(validation.failure), validation.conflict };
    }

    HistoryOutcome outcome{ HistoryResult::applied };
    switch (command.payloadForm())
    {
      case PayloadForm::sceneEdit:
        outcome.jsonPayload = command.buildUndoJSON(objectManager);
        break;
      case PayloadForm::networkMessage:
        outcome.messagePayload = command.buildUndoMessage(objectManager);
        outcome.terrainRestore = command.terrainToRestore(true);
        outcome.terrainRemoved = command.terrainToRemove(true);
        break;
      case PayloadForm::terrainChunks:
        outcome.terrainPayload = command.buildUndoTerrainChunks();
        break;
    }

    moveUndoToRedo();

    return outcome;
  }

  if (isComponentGroup(entry))
  {
    auto outcome = buildComponentGroup(entry, objectManager, assetRegistry, true);
    if (outcome.ok())
    {
      moveUndoToRedo();
    }
    else
    {
      dropUndoStack();
    }

    return outcome;
  }

  // A grouped entry: simulate the reverse on a scratch copy so each command's validation and undo payload
  // see what the commands undone before it (later in record order, so undone first) would have left
  // behind - see EditHistory.h's undo() comment.
  const auto scratch = makeScratchCopy(objectManager);
  std::vector<nlohmann::json> ops;
  ops.reserve(entry.size());

  for (auto it = entry.rbegin(); it != entry.rend(); ++it)
  {
    const EditCommand& command = *it;

    // Recording refuses a group holding one, and the scratch copy has no script list to validate against.
    if (!command.isReversible() || command.targetsSceneScripts())
    {
      const auto conflict = command.primaryUUID();
      dropUndoStack();
      return { HistoryResult::notUndoable, conflict };
    }

    const auto validation = command.validateForUndo(*scratch, assetRegistry, nullptr, terrains);
    if (!validation.ok())
    {
      dropUndoStack();
      return { toHistoryResult(validation.failure), validation.conflict };
    }

    const auto undoJSON = command.buildUndoJSON(*scratch);
    if (replication::applySceneEdit(*scratch, undoJSON, assetRegistry) != replication::SceneEditResult::applied)
    {
      dropUndoStack();
      return { HistoryResult::targetChanged, command.primaryUUID() };
    }

    ops.push_back(undoJSON);
  }

  HistoryOutcome outcome{ HistoryResult::applied };
  outcome.jsonPayload = replication::buildBatch(ops);

  moveUndoToRedo();

  return outcome;
}

HistoryOutcome EditHistory::redo(const ObjectManager& objectManager, const AssetRegistry* assetRegistry,
                                 const SceneAsset* scene, const terrain::TerrainStore* terrains)
{
  if (m_redoStack.empty())
  {
    return { HistoryResult::historyEmpty };
  }

  const std::vector<EditCommand> entry = m_redoStack.back();

  if (entry.size() == 1)
  {
    const EditCommand& command = entry.front();

    // Every entry that reached the redo stack already passed isReversible() when it was undone, so redo
    // only needs to check whether the "before" state it expects still holds.
    const auto validation = command.validateForRedo(objectManager, assetRegistry, scene, terrains);
    if (!validation.ok())
    {
      clearRedoStack();
      return { toHistoryResult(validation.failure), validation.conflict };
    }

    HistoryOutcome outcome{ HistoryResult::applied };
    switch (command.payloadForm())
    {
      case PayloadForm::sceneEdit:
        outcome.jsonPayload = command.buildRedoJSON(objectManager);
        break;
      case PayloadForm::networkMessage:
        outcome.messagePayload = command.buildRedoMessage(objectManager);
        outcome.terrainRestore = command.terrainToRestore(false);
        outcome.terrainRemoved = command.terrainToRemove(false);
        break;
      case PayloadForm::terrainChunks:
        outcome.terrainPayload = command.buildRedoTerrainChunks();
        break;
    }

    moveRedoToUndo();

    return outcome;
  }

  if (isComponentGroup(entry))
  {
    auto outcome = buildComponentGroup(entry, objectManager, assetRegistry, false);
    if (outcome.ok())
    {
      moveRedoToUndo();
    }
    else
    {
      clearRedoStack();
    }

    return outcome;
  }

  const auto scratch = makeScratchCopy(objectManager);
  std::vector<nlohmann::json> ops;
  ops.reserve(entry.size());

  for (const auto& command : entry)
  {
    if (command.targetsSceneScripts())
    {
      clearRedoStack();
      return { HistoryResult::notUndoable, command.primaryUUID() };
    }

    const auto validation = command.validateForRedo(*scratch, assetRegistry, nullptr, terrains);
    if (!validation.ok())
    {
      clearRedoStack();
      return { toHistoryResult(validation.failure), validation.conflict };
    }

    const auto redoJSON = command.buildRedoJSON(*scratch);
    if (replication::applySceneEdit(*scratch, redoJSON, assetRegistry) != replication::SceneEditResult::applied)
    {
      clearRedoStack();
      return { HistoryResult::targetChanged, command.primaryUUID() };
    }

    ops.push_back(redoJSON);
  }

  HistoryOutcome outcome{ HistoryResult::applied };
  outcome.jsonPayload = replication::buildBatch(ops);

  moveRedoToUndo();

  return outcome;
}

void EditHistory::reportUndoRejected()
{
  if (!m_redoStack.empty())
  {
    m_pinnedBytes -= entryBytes(m_redoStack.back());
    m_redoStack.pop_back();
    m_redoIds.pop_back();
  }
}

void EditHistory::reportRedoRejected()
{
  if (!m_undoStack.empty())
  {
    m_pinnedBytes -= entryBytes(m_undoStack.back());
    m_undoStack.pop_back();
    m_undoIds.pop_back();
  }
}

void EditHistory::clear()
{
  dropUndoStack();
  clearRedoStack();
}

namespace {
  std::string describeGroup(const std::vector<EditCommand>& entry, const ObjectManager& objectManager,
                            const AssetRegistry* assetRegistry)
  {
    if (entry.size() == 1)
    {
      return entry.front().describeForMenu(objectManager, assetRegistry);
    }

    const auto allOfKind = [&entry](const CommandKind kind) {
      return std::ranges::all_of(entry, [kind](const EditCommand& command) { return command.kind() == kind; });
    };

    const auto count = std::to_string(entry.size());

    if (allOfKind(CommandKind::removeObject))
    {
      return "Delete " + count + " Objects";
    }

    if (allOfKind(CommandKind::duplicateObject))
    {
      return "Duplicate " + count + " Objects";
    }

    if (allOfKind(CommandKind::componentEdit))
    {
      const auto label = entry.front().describeForMenu(objectManager, assetRegistry);
      if (std::ranges::all_of(entry, [&](const EditCommand& command) {
            return command.describeForMenu(objectManager, assetRegistry) == label;
          }))
      {
        return label + " on " + count + " Objects";
      }
    }

    return count + " Edits";
  }
}

std::optional<std::string> EditHistory::nextUndoLabel(const ObjectManager& objectManager,
                                                       const AssetRegistry* assetRegistry) const
{
  if (m_undoStack.empty())
  {
    return std::nullopt;
  }

  return describeGroup(m_undoStack.back(), objectManager, assetRegistry);
}

std::optional<std::string> EditHistory::nextRedoLabel(const ObjectManager& objectManager,
                                                       const AssetRegistry* assetRegistry) const
{
  if (m_redoStack.empty())
  {
    return std::nullopt;
  }

  return describeGroup(m_redoStack.back(), objectManager, assetRegistry);
}

std::size_t EditHistory::undoDepth() const
{
  return m_undoStack.size();
}

std::size_t EditHistory::redoDepth() const
{
  return m_redoStack.size();
}

}
