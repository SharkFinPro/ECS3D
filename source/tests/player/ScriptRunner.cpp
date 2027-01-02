#include "ScriptRunner.h"
#include <Log.h>
#include <assets/AssetRegistry.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Animator.h>
#include <objects/components/Transform.h>
#include <glm/geometric.hpp>
#include <sstream>
#include <utility>

namespace testplayer {

namespace {
  [[nodiscard]] std::shared_ptr<Object> named(const View& view, const std::string& name)
  {
    return view.objects ? view.objects->findObjectByName(name) : nullptr;
  }

  [[nodiscard]] std::optional<glm::vec3> positionOf(const std::shared_ptr<Object>& object)
  {
    const auto transform = object ? object->getComponent<Transform>(ComponentType::transform) : nullptr;
    return transform ? std::optional(transform->getPosition()) : std::nullopt;
  }

  [[nodiscard]] std::string unmetAnimation(const Command& command, const View& view)
  {
    const auto object = named(view, command.text);
    const auto animator = object ? object->getComponent<Animator>(ComponentType::animator) : nullptr;
    if (!animator)
    {
      return "there is no object \"" + command.text + "\" with an Animator";
    }

    const auto clip = animator->getState().clip;

    return clip == command.asset ? ""
      : "\"" + command.text + "\" did not play clip " + uuids::to_string(command.asset) + " (it plays "
        + uuids::to_string(clip) + ")";
  }

  [[nodiscard]] std::string numberText(const double value)
  {
    std::ostringstream stream;
    stream << value;
    return stream.str();
  }

  [[nodiscard]] bool isKeyCommand(const CommandKind kind)
  {
    return kind == CommandKind::press || kind == CommandKind::release || kind == CommandKind::tap;
  }

  [[nodiscard]] bool isEditorCommand(const CommandKind kind)
  {
    return kind == CommandKind::play || kind == CommandKind::pause || kind == CommandKind::shift
      || kind == CommandKind::setSkeleton;
  }
}

ScriptRunner::ScriptRunner(std::vector<Command> commands, Clock clock)
  : m_commands(std::move(commands)),
    m_clock(std::move(clock))
{}

ScriptRunner::Status ScriptRunner::update(const View& view)
{
  if (!m_failure.empty())
  {
    return Status::failed;
  }

  recordFirstPositions(view);

  while (m_next < m_commands.size())
  {
    const Command& command = m_commands[m_next];
    const double now = m_clock();
    const double waited = now - m_startedAt.value_or(now);
    m_startedAt = m_startedAt.value_or(now);

    if (!complete(command, view, waited))
    {
      return m_failure.empty() ? Status::running : Status::failed;
    }

    m_soundsExpected += command.kind == CommandKind::expectSound ? 1 : 0;
    m_startedAt.reset();
    ++m_next;

    if (isKeyCommand(command.kind) || isEditorCommand(command.kind))
    {
      break;
    }
  }

  return m_next < m_commands.size() ? Status::running : Status::passed;
}

bool ScriptRunner::complete(const Command& command, const View& view, const double waited)
{
  if (command.kind == CommandKind::wait)
  {
    return waited >= command.seconds;
  }

  if (command.kind == CommandKind::log)
  {
    Log::info(LogCategory::client, command.text);
    return true;
  }

  if (isKeyCommand(command.kind))
  {
    changeKeys(command);
    return true;
  }

  if (isEditorCommand(command.kind))
  {
    m_editorCommands.push_back(command);
    return true;
  }

  const std::string reason = unmet(command, view);
  if (!reason.empty() && waited >= command.seconds)
  {
    m_failure = "line " + std::to_string(command.line) + ": " + reason + " within " + numberText(command.seconds)
      + " s";
  }

  return reason.empty();
}

std::vector<Command> ScriptRunner::takeEditorCommands()
{
  return std::exchange(m_editorCommands, {});
}

std::vector<KeyEvent> ScriptRunner::takeKeyEvents()
{
  return std::exchange(m_events, {});
}

void ScriptRunner::recordFirstPositions(const View& view)
{
  for (const auto& command : m_commands)
  {
    if (command.kind != CommandKind::expectMoved)
    {
      continue;
    }

    const auto object = named(view, command.text);
    if (const auto position = positionOf(object))
    {
      m_firstPositions.try_emplace(object->getUUID(), *position);
    }
  }
}

void ScriptRunner::changeKeys(const Command& command)
{
  if (command.kind != CommandKind::release)
  {
    m_events.push_back({ command.key, true });
  }

  if (command.kind != CommandKind::press)
  {
    m_events.push_back({ command.key, false });
    m_held.erase(command.key);
  }
  else
  {
    m_held.insert(command.key);
  }
}

std::string ScriptRunner::unmet(const Command& command, const View& view) const
{
  const std::string quoted = "\"" + command.text + "\"";
  switch (command.kind)
  {
    case CommandKind::expectObject:
      return named(view, command.text) ? "" : "object " + quoted + " did not appear";
    case CommandKind::expectGone:
      return named(view, command.text) ? "object " + quoted + " did not go away" : "";
    case CommandKind::expectSound:
      return view.soundsHeard > m_soundsExpected ? "" : "no sound was heard";
    case CommandKind::expectAsset:
    case CommandKind::expectSkeleton:
      return unmetAsset(command, view);
    case CommandKind::expectAnimation:
      return unmetAnimation(command, view);
    default:
      return unmetPosition(command, view);
  }
}

std::string ScriptRunner::unmetAsset(const Command& command, const View& view)
{
  const auto* record = view.assets ? view.assets->getByUUID(command.asset) : nullptr;
  const std::string quoted = uuids::to_string(command.asset);
  if (!record)
  {
    return "asset " + quoted + " did not appear";
  }

  if (command.kind == CommandKind::expectAsset || record->skeleton == command.skeleton)
  {
    return "";
  }

  return "model " + quoted + " did not get skeleton " + uuids::to_string(command.skeleton) + " (it has "
    + uuids::to_string(record->skeleton) + ")";
}

std::string ScriptRunner::unmetPosition(const Command& command, const View& view) const
{
  const auto object = named(view, command.text);
  const auto position = positionOf(object);
  if (!position)
  {
    return "there is no object \"" + command.text + "\" with a position";
  }

  if (command.kind == CommandKind::expectMoved)
  {
    const float moved = glm::distance(*position, m_firstPositions.at(object->getUUID()));
    return moved > command.distance ? ""
      : "\"" + command.text + "\" did not move more than " + numberText(command.distance) + " (moved "
        + numberText(moved) + ")";
  }

  const float away = glm::distance(*position, command.position);
  return away <= command.distance ? ""
    : "\"" + command.text + "\" did not come within " + numberText(command.distance) + " of the point (it is "
      + numberText(away) + " away)";
}

}
