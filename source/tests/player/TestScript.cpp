#include "TestScript.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <set>
#include <utility>

namespace testplayer {

namespace {
  struct NamedKey {
    std::string_view name;
    int code;
  };

  // Mirrors the Key enum in ScriptBridge; letters and digits are their ASCII codes.
  constexpr NamedKey namedKeys[] = {
    { "RIGHT", 262 }, { "LEFT", 263 }, { "DOWN", 264 }, { "UP", 265 }, { "SPACE", 32 },
    { "LEFTSHIFT", 340 }, { "RIGHTSHIFT", 344 }, { "LEFTCONTROL", 341 }, { "RIGHTCONTROL", 345 },
    { "LEFTALT", 342 }, { "RIGHTALT", 346 }, { "ESCAPE", 256 }, { "ENTER", 257 }, { "TAB", 258 },
    { "BACKSPACE", 259 }, { "F1", 290 }, { "F4", 293 }, { "F5", 294 }, { "F6", 295 }, { "F7", 296 },
    { "F8", 297 }, { "F9", 298 }, { "F12", 301 }
  };

  struct Token {
    std::string text;
    bool quoted = false;
  };

  [[nodiscard]] bool isSpace(const char c)
  {
    return std::isspace(static_cast<unsigned char>(c)) != 0;
  }

  // Ends at a # that starts a word outside quotes.
  [[nodiscard]] std::string_view withoutComment(const std::string_view line)
  {
    bool quoted = false;
    for (std::size_t i = 0; i < line.size(); ++i)
    {
      quoted = line[i] == '"' ? !quoted : quoted;
      if (line[i] == '#' && !quoted && (i == 0 || isSpace(line[i - 1])))
      {
        return line.substr(0, i);
      }
    }

    return line;
  }

  // The words of one line, taken in order. The first thing wrong is kept in error.
  class LineReader {
  public:
    explicit LineReader(const std::string_view line) : m_rest(line) {}

    std::string error;

    [[nodiscard]] bool atEnd()
    {
      skipSpace();
      return m_rest.empty();
    }

    [[nodiscard]] std::string word(const std::string& what)
    {
      const Token token = nextToken(what);
      if (token.quoted)
      {
        fail(what + " must not be quoted");
      }

      return token.text;
    }

    [[nodiscard]] std::string objectName()
    {
      const Token token = nextToken("an object name");
      if (!token.quoted || token.text.empty())
      {
        fail("an object name goes in double quotes");
      }

      return token.text;
    }

    [[nodiscard]] double number(const std::string& what)
    {
      const std::string text = word(what);
      char* end = nullptr;
      const double value = std::strtod(text.c_str(), &end);
      if (text.empty() || *end != '\0' || !std::isfinite(value))
      {
        fail(what + " must be a number, got \"" + text + "\"");
      }

      return value;
    }

    [[nodiscard]] double atLeastZero(const std::string& what)
    {
      const double value = number(what);
      if (value < 0.0)
      {
        fail(what + " must not be negative");
      }

      return value;
    }

    [[nodiscard]] std::string remainder()
    {
      skipSpace();
      std::string text(m_rest);
      while (!text.empty() && isSpace(text.back()))
      {
        text.pop_back();
      }

      m_rest = {};
      return text;
    }

    void fail(const std::string& reason)
    {
      if (error.empty())
      {
        error = reason;
      }
    }

  private:
    std::string_view m_rest;

    void skipSpace()
    {
      while (!m_rest.empty() && isSpace(m_rest.front()))
      {
        m_rest.remove_prefix(1);
      }
    }

    [[nodiscard]] Token nextToken(const std::string& what)
    {
      if (atEnd())
      {
        fail("missing " + what);
        return {};
      }

      if (m_rest.front() == '"')
      {
        return quotedToken();
      }

      const auto end = static_cast<std::size_t>(std::ranges::find_if(m_rest, isSpace) - m_rest.begin());
      Token token { std::string(m_rest.substr(0, end)), false };
      m_rest.remove_prefix(end);
      return token;
    }

    [[nodiscard]] Token quotedToken()
    {
      const auto close = m_rest.find('"', 1);
      if (close == std::string_view::npos || (close + 1 < m_rest.size() && !isSpace(m_rest[close + 1])))
      {
        fail("a quoted name must end with a quote followed by a space");
        m_rest = {};
        return {};
      }

      Token token { std::string(m_rest.substr(1, close - 1)), true };
      m_rest.remove_prefix(close + 1);
      return token;
    }
  };

  void readKey(LineReader& reader, Command& command, std::set<int>& held)
  {
    const std::string name = reader.word("a key");
    const auto code = keyCode(name);
    if (!code)
    {
      reader.fail("unknown key \"" + name + "\"");
      return;
    }

    command.key = *code;
    if (command.kind == CommandKind::release)
    {
      if (held.erase(*code) == 0)
      {
        reader.fail(name + " is not pressed");
      }
    }
    else if (held.contains(*code))
    {
      reader.fail(name + " is already pressed");
    }
    else if (command.kind == CommandKind::press)
    {
      held.insert(*code);
    }
  }

  [[nodiscard]] uuids::uuid readUuid(LineReader& reader, const std::string& what)
  {
    const std::string text = reader.word(what);
    const auto uuid = uuids::uuid::from_string(text);
    if (!uuid)
    {
      reader.fail(what + " must be a uuid, got \"" + text + "\"");
    }

    return uuid.value_or(uuids::uuid{});
  }

  void readAssetExpectation(LineReader& reader, Command& command, const std::string& what)
  {
    if (what == "asset")
    {
      command.kind = CommandKind::expectAsset;
      command.asset = readUuid(reader, "the asset");
    }
    else if (what == "skeleton")
    {
      command.kind = CommandKind::expectSkeleton;
      command.asset = readUuid(reader, "the model");
      command.skeleton = readUuid(reader, "the skeleton");
    }
    else if (what == "animation")
    {
      command.kind = CommandKind::expectAnimation;
      command.text = reader.objectName();
      command.asset = readUuid(reader, "the clip");
    }
    else
    {
      reader.fail("unknown expectation \"" + what + "\"");
    }
  }

  void readWithin(LineReader& reader, Command& command)
  {
    if (reader.atEnd())
    {
      return;
    }

    if (reader.word("\"within\"") != "within")
    {
      reader.fail("only \"within <seconds>\" may follow an expectation");
    }

    command.seconds = reader.atLeastZero("the within time");
  }

  void readExpectation(LineReader& reader, Command& command)
  {
    const std::string what = reader.word("what to expect");
    if (what == "sound")
    {
      command.kind = CommandKind::expectSound;
    }
    else if (what == "object" || what == "gone")
    {
      command.kind = what == "object" ? CommandKind::expectObject : CommandKind::expectGone;
      command.text = reader.objectName();
    }
    else if (what == "moved")
    {
      command.kind = CommandKind::expectMoved;
      command.text = reader.objectName();
      command.distance = static_cast<float>(reader.atLeastZero("the distance"));
    }
    else if (what == "near")
    {
      command.kind = CommandKind::expectNear;
      command.text = reader.objectName();
      for (int axis = 0; axis < 3; ++axis)
      {
        command.position[axis] = static_cast<float>(reader.number("a coordinate"));
      }
      command.distance = static_cast<float>(reader.atLeastZero("the tolerance"));
    }
    else
    {
      readAssetExpectation(reader, command, what);
    }

    readWithin(reader, command);
  }

  [[nodiscard]] std::optional<CommandKind> keyCommandKind(const std::string& verb)
  {
    if (verb == "press")
    {
      return CommandKind::press;
    }
    if (verb == "release")
    {
      return CommandKind::release;
    }
    if (verb == "tap")
    {
      return CommandKind::tap;
    }

    return std::nullopt;
  }

  void readShift(LineReader& reader, Command& command)
  {
    command.kind = CommandKind::shift;
    command.text = reader.objectName();
    for (int axis = 0; axis < 3; ++axis)
    {
      command.position[axis] = static_cast<float>(reader.number("a distance"));
    }
  }

  void readLog(LineReader& reader, Command& command)
  {
    command.kind = CommandKind::log;
    command.text = reader.remainder();
    if (command.text.empty())
    {
      reader.fail("missing the text to log");
    }
  }

  void readCommand(LineReader& reader, Command& command, std::set<int>& held)
  {
    const std::string verb = reader.word("a command");
    if (const auto kind = keyCommandKind(verb))
    {
      command.kind = *kind;
      readKey(reader, command, held);
    }
    else if (verb == "wait")
    {
      command.seconds = reader.atLeastZero("the wait time");
    }
    else if (verb == "expect")
    {
      readExpectation(reader, command);
    }
    else if (verb == "play" || verb == "pause")
    {
      command.kind = verb == "play" ? CommandKind::play : CommandKind::pause;
    }
    else if (verb == "shift")
    {
      readShift(reader, command);
    }
    else if (verb == "skeleton")
    {
      command.kind = CommandKind::setSkeleton;
      command.asset = readUuid(reader, "the model");
      command.skeleton = readUuid(reader, "the skeleton");
    }
    else if (verb == "log")
    {
      readLog(reader, command);
    }
    else
    {
      reader.fail("unknown command \"" + verb + "\"");
    }
  }
}

std::optional<int> keyCode(const std::string_view name)
{
  std::string upper(name);
  std::ranges::transform(upper, upper.begin(), [](const unsigned char c) { return std::toupper(c); });

  if (upper.starts_with("DIGIT") && upper.size() == 6)
  {
    upper.erase(0, 5);
    if (std::isdigit(static_cast<unsigned char>(upper.front())) == 0)
    {
      return std::nullopt;
    }
  }

  if (upper.size() == 1 && std::isalnum(static_cast<unsigned char>(upper.front())) != 0)
  {
    return upper.front();
  }

  const auto found = std::ranges::find(namedKeys, std::string_view(upper), &NamedKey::name);
  return found == std::end(namedKeys) ? std::nullopt : std::optional(found->code);
}

ParsedScript parseScript(std::string_view source)
{
  // Windows editors may save UTF-8 with a byte order mark.
  if (source.starts_with("\xEF\xBB\xBF"))
  {
    source.remove_prefix(3);
  }

  ParsedScript script;
  std::set<int> held;
  int number = 0;

  for (std::size_t start = 0; start < source.size();)
  {
    const auto end = std::min(source.find('\n', start), source.size());
    LineReader reader(withoutComment(source.substr(start, end - start)));
    start = end + 1;
    ++number;

    if (reader.atEnd())
    {
      continue;
    }

    Command command { .line = number };
    readCommand(reader, command, held);
    if (!reader.atEnd())
    {
      reader.fail("unexpected \"" + reader.remainder() + "\"");
    }

    if (!reader.error.empty())
    {
      return { {}, "line " + std::to_string(number) + ": " + reader.error };
    }

    script.commands.push_back(std::move(command));
  }

  return script;
}

}
