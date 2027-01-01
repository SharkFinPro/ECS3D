#ifndef SCRIPTRUNNER_H
#define SCRIPTRUNNER_H

#include "TestScript.h"
#include <KeyEvent.h>
#include <glm/vec3.hpp>
#include <cstddef>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <uuid.h>
#include <vector>

class AssetRegistry;
class ObjectManager;

namespace testplayer {

// What the player sees at one moment. objects is null without a scene.
struct View {
  const ObjectManager* objects = nullptr;
  int soundsHeard = 0;
  const AssetRegistry* assets = nullptr;
};

// Plays a parsed script against successive views of the world.
class ScriptRunner {
public:
  // Seconds from any fixed point, never going back.
  using Clock = std::function<double()>;

  enum class Status {
    running,
    passed,
    failed
  };

  ScriptRunner(std::vector<Command> commands, Clock clock);

  // Runs commands until one has to wait, or has changed the keys, which is then sent before the next runs.
  Status update(const View& view);

  // "line N: ..." after update() returned failed.
  [[nodiscard]] const std::string& failure() const { return m_failure; }

  [[nodiscard]] const std::set<int>& heldKeys() const { return m_held; }

  // The editor commands since the last take, oldest first.
  [[nodiscard]] std::vector<Command> takeEditorCommands();

  // The presses and releases since the last take, oldest first.
  [[nodiscard]] std::vector<KeyEvent> takeKeyEvents();

private:
  std::vector<Command> m_commands;
  Clock m_clock;
  std::size_t m_next = 0;
  std::optional<double> m_startedAt;
  std::string m_failure;
  std::set<int> m_held;
  std::vector<KeyEvent> m_events;
  std::vector<Command> m_editorCommands;
  int m_soundsExpected = 0;
  // Where each object `expect moved` names was when first seen.
  std::unordered_map<uuids::uuid, glm::vec3> m_firstPositions;

  void recordFirstPositions(const View& view);
  // False while the command has to wait, or once it has failed and set m_failure.
  [[nodiscard]] bool complete(const Command& command, const View& view, double waited);
  void changeKeys(const Command& command);
  // Why the expectation does not hold, empty once it does.
  [[nodiscard]] std::string unmet(const Command& command, const View& view) const;
  [[nodiscard]] static std::string unmetAsset(const Command& command, const View& view);
  [[nodiscard]] std::string unmetPosition(const Command& command, const View& view) const;
};

}

#endif //SCRIPTRUNNER_H
