#include "EditHistory.h"
#include "Replication.h"
#include "assets/AssetRegistry.h"
#include "objects/ObjectManager.h"
#include "scenes/SceneAsset.h"
#include <algorithm>
#include <atomic>
#include <iterator>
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

  // The verb for a group of one structural kind, or null for a kind with none.
  const char* groupVerb(const CommandKind kind)
  {
    switch (kind)
    {
      case CommandKind::removeObject: return "Delete";
      case CommandKind::duplicateObject: return "Duplicate";
      case CommandKind::pasteObject: return "Paste";
      case CommandKind::cutObject: return "Cut";
      default: return nullptr;
    }
  }

  bool isAssetGroup(const std::vector<EditCommand>& entry)
  {
    return std::ranges::all_of(entry, [](const EditCommand& command) {
      // A terrain is restored or dropped beside its message, which a group has no room for.
      const auto type = command.assetType();

      return type && *type != AssetType::Terrain;
    });
  }

  // The last command on a model, else on a skeleton, else the last one.
  const EditCommand& namingCommand(const std::vector<EditCommand>& group)
  {
    for (const auto type : { AssetType::Model, AssetType::Skeleton })
    {
      const auto found = std::find_if(group.rbegin(), group.rend(), [type](const EditCommand& command) {
        return command.assetType() == type;
      });
      if (found != group.rend())
      {
        return *found;
      }
    }

    return group.back();
  }

  std::string describeGroup(const std::vector<EditCommand>& entry, const ObjectManager& objectManager,
                            const AssetRegistry* assetRegistry)
  {
    if (entry.size() == 1)
    {
      return entry.back().describeForMenu(objectManager, assetRegistry);
    }

    if (isAssetGroup(entry))
    {
      return namingCommand(entry).describeForMenu(objectManager, assetRegistry);
    }

    const auto allOfKind = [&entry](const CommandKind kind) {
      return std::ranges::all_of(entry, [kind](const EditCommand& command) { return command.kind() == kind; });
    };

    const auto count = std::to_string(entry.size());

    if (const auto verb = groupVerb(entry.front().kind()); verb && allOfKind(entry.front().kind()))
    {
      return std::string(verb) + " " + count + " Objects";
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

  std::vector<EditTarget> entryTargets(const std::vector<EditCommand>& entry)
  {
    std::vector<EditTarget> targets;

    for (const auto& command : entry)
    {
      auto own = command.targets();
      targets.insert(targets.end(), std::make_move_iterator(own.begin()), std::make_move_iterator(own.end()));
    }

    return targets;
  }

  bool dependsOn(const std::vector<EditTarget>& targets, const std::vector<EditTarget>& dropped,
                 const std::optional<uuids::uuid>& missing)
  {
    return std::ranges::any_of(targets, [&](const EditTarget& own) {
      return (missing && own.uuid == *missing)
        || std::ranges::any_of(dropped, [&own](const EditTarget& other) { return targetsOverlap(own, other); });
    });
  }
}

EditHistory::EditHistory(const std::size_t pinnedByteBudget)
  : m_pinnedByteBudget(pinnedByteBudget)
{}

EditHistory::EditHistory(EditHistory&& other) noexcept
  : m_undoStack(std::move(other.m_undoStack)),
    m_redoStack(std::move(other.m_redoStack)),
    m_baseToken(other.m_baseToken),
    m_pinnedByteBudget(other.m_pinnedByteBudget),
    m_pinnedBytes(other.m_pinnedBytes)
{
  other.m_undoStack.clear();
  other.m_redoStack.clear();
  other.m_pinnedBytes = 0;
}

EditHistory& EditHistory::operator=(EditHistory&& other) noexcept
{
  if (this != &other)
  {
    m_undoStack = std::move(other.m_undoStack);
    m_redoStack = std::move(other.m_redoStack);
    m_baseToken = other.m_baseToken;
    m_pinnedByteBudget = other.m_pinnedByteBudget;
    m_pinnedBytes = other.m_pinnedBytes;

    other.m_undoStack.clear();
    other.m_redoStack.clear();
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
    m_pinnedBytes -= entryBytes(entry.commands);
  }

  m_redoStack.clear();
}

void EditHistory::trimOldestUndo()
{
  eraseEntry(m_undoStack, 0);
  // The oldest state still reachable by undo is no longer the one the history started from.
  m_baseToken = newToken();
}

void EditHistory::pushUndo(std::vector<EditCommand> commands)
{
  clearRedoStack();

  m_pinnedBytes += entryBytes(commands);
  const auto token = newToken();
  m_undoStack.push_back({ std::move(commands), token, token });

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
    m_pinnedBytes -= entryBytes(entry.commands);
  }

  m_undoStack.clear();
  m_baseToken = newToken();
}

void EditHistory::retoken(std::deque<Entry>& stack, const std::size_t from)
{
  for (std::size_t index = from; index < stack.size(); ++index)
  {
    stack[index].token = newToken();
  }
}

void EditHistory::eraseEntry(std::deque<Entry>& stack, const std::size_t index)
{
  m_pinnedBytes -= entryBytes(stack[index].commands);
  stack.erase(stack.begin() + static_cast<std::ptrdiff_t>(index));
}

std::size_t EditHistory::dropDependents(std::deque<Entry>& stack, const ObjectManager& objectManager,
                                        std::vector<EditTarget> seeds, const std::optional<uuids::uuid>& missing)
{
  std::size_t count = 0;

  for (std::size_t index = stack.size(); index-- > 0;)
  {
    const auto targets = entryTargets(stack[index].commands);
    auto reach = targets;

    // Redoing a creation removes nothing, so only the undo stack reaches into the live tree.
    if (&stack == &m_undoStack)
    {
      addLiveDescendants(reach, stack[index].commands, objectManager);
    }

    if (dependsOn(reach, seeds, missing))
    {
      seeds.insert(seeds.end(), targets.begin(), targets.end());
      eraseEntry(stack, index);
      ++count;
    }
  }

  return count;
}

void EditHistory::dropRefused(std::deque<Entry>& stack, const ObjectManager& objectManager,
                              const AssetRegistry* assetRegistry, const SceneAsset* scene, HistoryOutcome& outcome)
{
  outcome.refusedLabel = describeGroup(stack.back().commands, objectManager, assetRegistry);

  // A missing component reports its object, which is still there, so only a uuid that is really gone takes
  // every entry touching it along.
  std::optional<uuids::uuid> missing;
  if (outcome.result == HistoryResult::targetMissing && outcome.conflict
      && !objectManager.getObjectByUUID(*outcome.conflict)
      && !(assetRegistry && assetRegistry->getByUUID(*outcome.conflict))
      && !(scene && scene->getUUID() == *outcome.conflict))
  {
    missing = outcome.conflict;
  }

  auto seeds = entryTargets(stack.back().commands);
  eraseEntry(stack, stack.size() - 1);
  outcome.droppedDependents = dropDependents(stack, objectManager, std::move(seeds), missing);
}

void EditHistory::moveUndoToRedo()
{
  m_redoStack.push_back(std::move(m_undoStack.back()));
  m_undoStack.pop_back();
}

void EditHistory::moveRedoToUndo()
{
  m_undoStack.push_back(std::move(m_redoStack.back()));
  m_redoStack.pop_back();
}

std::uint64_t EditHistory::position() const
{
  return m_undoStack.empty() ? m_baseToken : m_undoStack.back().token;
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

  if (!allObjectSceneEdits && !isComponentGroup(commands) && !isAssetGroup(commands))
  {
    throw std::invalid_argument("EditHistory::recordBatch: the commands must all be object sceneEdits, all "
                                "component edits or all asset commands other than renames, none on a terrain");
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

  return m_undoStack.back().commands.back().kind();
}

std::optional<CommandKind> EditHistory::nextRedoKind() const
{
  if (m_redoStack.empty())
  {
    return std::nullopt;
  }

  return m_redoStack.back().commands.back().kind();
}

std::optional<uuids::uuid> EditHistory::nextUndoPrimaryUUID() const
{
  if (m_undoStack.empty())
  {
    return std::nullopt;
  }

  return m_undoStack.back().commands.back().primaryUUID();
}

std::optional<uuids::uuid> EditHistory::nextRedoPrimaryUUID() const
{
  if (m_redoStack.empty())
  {
    return std::nullopt;
  }

  return m_redoStack.back().commands.back().primaryUUID();
}

namespace {
  bool allReversible(const std::vector<EditCommand>& entry)
  {
    return std::ranges::all_of(entry, [](const EditCommand& command) { return command.isReversible(); });
  }
}

bool EditHistory::nextUndoIsReversible() const
{
  return !m_undoStack.empty() && allReversible(m_undoStack.back().commands);
}

bool EditHistory::nextRedoIsReversible() const
{
  return !m_redoStack.empty() && allReversible(m_redoStack.back().commands);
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

  // Each command names its own component or asset, so all validate against the live state with no scratch copy.
  HistoryOutcome buildMessageGroup(const std::vector<EditCommand>& entry, const ObjectManager& objectManager,
                                   const AssetRegistry* assetRegistry, const SceneAsset* scene, const bool forUndo)
  {
    for (const auto& command : entry)
    {
      const auto validation = forUndo ? command.validateForUndo(objectManager, assetRegistry, scene)
                                      : command.validateForRedo(objectManager, assetRegistry, scene);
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

namespace {
  HistoryOutcome refusal(const HistoryResult result, const uuids::uuid& conflict)
  {
    return { result, conflict };
  }

  HistoryOutcome buildSingleUndo(const EditCommand& command, const ObjectManager& objectManager,
                                 const AssetRegistry* assetRegistry, const SceneAsset* scene,
                                 const terrain::TerrainStore* terrains)
  {
    if (!command.isReversible())
    {
      return refusal(HistoryResult::notUndoable, command.primaryUUID());
    }

    const auto validation = command.validateForUndo(objectManager, assetRegistry, scene, terrains);
    if (!validation.ok())
    {
      return refusal(toHistoryResult(validation.failure), validation.conflict);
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

    return outcome;
  }

  // A grouped entry: simulate the reverse on a scratch copy so each command's validation and undo payload
  // see what the commands undone before it (later in record order, so undone first) would have left
  // behind - see EditHistory.h's undo() comment.
  HistoryOutcome buildGroupUndo(const std::vector<EditCommand>& entry, const ObjectManager& objectManager,
                                const AssetRegistry* assetRegistry, const terrain::TerrainStore* terrains)
  {
    const auto scratch = makeScratchCopy(objectManager);
    std::vector<nlohmann::json> ops;
    ops.reserve(entry.size());

    for (auto it = entry.rbegin(); it != entry.rend(); ++it)
    {
      const EditCommand& command = *it;

      // Recording refuses a group holding one, and the scratch copy has no script list to validate against.
      if (!command.isReversible() || command.targetsSceneScripts())
      {
        return refusal(HistoryResult::notUndoable, command.primaryUUID());
      }

      const auto validation = command.validateForUndo(*scratch, assetRegistry, nullptr, terrains);
      if (!validation.ok())
      {
        return refusal(toHistoryResult(validation.failure), validation.conflict);
      }

      const auto undoJSON = command.buildUndoJSON(*scratch);
      if (replication::applySceneEdit(*scratch, undoJSON, assetRegistry) != replication::SceneEditResult::applied)
      {
        return refusal(HistoryResult::targetChanged, command.primaryUUID());
      }

      ops.push_back(undoJSON);
    }

    HistoryOutcome outcome{ HistoryResult::applied };
    outcome.jsonPayload = replication::buildBatch(ops);

    return outcome;
  }

  // Every entry that reached the redo stack already passed isReversible() when it was undone, so redo
  // only needs to check whether the "before" state it expects still holds.
  HistoryOutcome buildSingleRedo(const EditCommand& command, const ObjectManager& objectManager,
                                 const AssetRegistry* assetRegistry, const SceneAsset* scene,
                                 const terrain::TerrainStore* terrains)
  {
    const auto validation = command.validateForRedo(objectManager, assetRegistry, scene, terrains);
    if (!validation.ok())
    {
      return refusal(toHistoryResult(validation.failure), validation.conflict);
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

    return outcome;
  }

  HistoryOutcome buildGroupRedo(const std::vector<EditCommand>& entry, const ObjectManager& objectManager,
                                const AssetRegistry* assetRegistry, const terrain::TerrainStore* terrains)
  {
    const auto scratch = makeScratchCopy(objectManager);
    std::vector<nlohmann::json> ops;
    ops.reserve(entry.size());

    for (const auto& command : entry)
    {
      if (command.targetsSceneScripts())
      {
        return refusal(HistoryResult::notUndoable, command.primaryUUID());
      }

      const auto validation = command.validateForRedo(*scratch, assetRegistry, nullptr, terrains);
      if (!validation.ok())
      {
        return refusal(toHistoryResult(validation.failure), validation.conflict);
      }

      const auto redoJSON = command.buildRedoJSON(*scratch);
      if (replication::applySceneEdit(*scratch, redoJSON, assetRegistry) != replication::SceneEditResult::applied)
      {
        return refusal(HistoryResult::targetChanged, command.primaryUUID());
      }

      ops.push_back(redoJSON);
    }

    HistoryOutcome outcome{ HistoryResult::applied };
    outcome.jsonPayload = replication::buildBatch(ops);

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

  const std::vector<EditCommand>& entry = m_undoStack.back().commands;
  auto outcome = entry.size() == 1
    ? buildSingleUndo(entry.front(), objectManager, assetRegistry, scene, terrains)
    : entry.front().payloadForm() == PayloadForm::networkMessage
      ? buildMessageGroup(entry, objectManager, assetRegistry, scene, true)
      : buildGroupUndo(entry, objectManager, assetRegistry, terrains);

  if (outcome.ok())
  {
    // A fresh id per request, so a late refusal of an earlier one finds nothing.
    outcome.entryId = m_undoStack.back().id = newToken();
    moveUndoToRedo();
    return outcome;
  }

  dropRefused(m_undoStack, objectManager, assetRegistry, scene, outcome);

  // The dropped steps' effects stay in the scene, so no state the remaining entries lead to was ever saved.
  retoken(m_undoStack);
  m_baseToken = newToken();

  return outcome;
}

HistoryOutcome EditHistory::redo(const ObjectManager& objectManager, const AssetRegistry* assetRegistry,
                                 const SceneAsset* scene, const terrain::TerrainStore* terrains)
{
  if (m_redoStack.empty())
  {
    return { HistoryResult::historyEmpty };
  }

  const std::vector<EditCommand>& entry = m_redoStack.back().commands;
  auto outcome = entry.size() == 1
    ? buildSingleRedo(entry.front(), objectManager, assetRegistry, scene, terrains)
    : entry.front().payloadForm() == PayloadForm::networkMessage
      ? buildMessageGroup(entry, objectManager, assetRegistry, scene, false)
      : buildGroupRedo(entry, objectManager, assetRegistry, terrains);

  if (outcome.ok())
  {
    outcome.entryId = m_redoStack.back().id = newToken();
    moveRedoToUndo();
    return outcome;
  }

  dropRefused(m_redoStack, objectManager, assetRegistry, scene, outcome);
  retoken(m_redoStack);

  return outcome;
}

std::optional<HistoryRejection> EditHistory::reportRejected(const std::uint64_t entryId,
                                                            const ObjectManager& objectManager,
                                                            const AssetRegistry* assetRegistry)
{
  const bool wasUndo = std::ranges::find(m_redoStack, entryId, &Entry::id) != m_redoStack.end();
  auto& stack = wasUndo ? m_redoStack : m_undoStack;
  const auto found = std::ranges::find(stack, entryId, &Entry::id);
  if (found == stack.end())
  {
    return std::nullopt;
  }

  const auto index = static_cast<std::size_t>(found - stack.begin());
  HistoryRejection rejection{ wasUndo, describeGroup(found->commands, objectManager, assetRegistry) };
  auto seeds = entryTargets(found->commands);
  eraseEntry(stack, index);
  // The entries past the removed one were reached with its effect, or without it; neither state exists now.
  retoken(stack, index);

  auto& other = wasUndo ? m_undoStack : m_redoStack;
  rejection.droppedDependents = dropDependents(other, objectManager, std::move(seeds), std::nullopt);
  retoken(other);

  if (wasUndo)
  {
    m_baseToken = newToken();
  }

  return rejection;
}

void EditHistory::clear()
{
  dropUndoStack();
  clearRedoStack();
}

std::optional<std::string> EditHistory::nextUndoLabel(const ObjectManager& objectManager,
                                                       const AssetRegistry* assetRegistry) const
{
  if (m_undoStack.empty())
  {
    return std::nullopt;
  }

  return describeGroup(m_undoStack.back().commands, objectManager, assetRegistry);
}

std::optional<std::string> EditHistory::nextRedoLabel(const ObjectManager& objectManager,
                                                       const AssetRegistry* assetRegistry) const
{
  if (m_redoStack.empty())
  {
    return std::nullopt;
  }

  return describeGroup(m_redoStack.back().commands, objectManager, assetRegistry);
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
