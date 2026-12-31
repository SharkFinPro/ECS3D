#ifndef TESTSCRIPT_H
#define TESTSCRIPT_H

#include <glm/vec3.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace testplayer {

enum class CommandKind {
  wait,
  press,
  release,
  tap,
  expectObject,
  expectGone,
  expectMoved,
  expectNear,
  expectSound,
  log,
  // For a player that joined as an editor.
  play,
  pause,
  shift
};

struct Command {
  CommandKind kind = CommandKind::wait;
  int line = 0;
  int key = 0;
  // An object name, or what `log` prints.
  std::string text;
  // Where `near` expects the object, or how far `shift` moves it.
  glm::vec3 position{0.0f};
  // The distance `moved` needs, or the tolerance of `near`.
  float distance = 0.0f;
  // How long `wait` lasts, or an expectation's `within`.
  double seconds = 0.0;
};

struct ParsedScript {
  std::vector<Command> commands;
  // "line N: ...", empty for a script without errors.
  std::string error;
};

// The GLFW code of a key named as in the scripts' Key enum (any case; a lone digit is its DIGIT key).
[[nodiscard]] std::optional<int> keyCode(std::string_view name);

[[nodiscard]] ParsedScript parseScript(std::string_view source);

}

#endif //TESTSCRIPT_H
