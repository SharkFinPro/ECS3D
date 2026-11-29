#include "SettingsStore.h"
#include "TemporaryFile.h"
#include <Log.h>
#include <UserDataDirectory.h>
#include <fstream>
#include <optional>
#include <utility>

namespace {
  // rename is specified to replace an existing regular file, but on Windows it goes through the OS move
  // and can still fail when something else has the destination open - an indexer or a virus scanner
  // holding settings.json is enough. Clearing the destination and retrying costs the atomicity of that
  // one write, which is a better outcome than never being able to save again.
  bool moveOnto(const std::filesystem::path& from, const std::filesystem::path& to, std::error_code& error)
  {
    std::filesystem::rename(from, to, error);
    if (!error)
    {
      return true;
    }

    std::error_code ignored;
    std::filesystem::remove(to, ignored);

    std::filesystem::rename(from, to, error);

    return !error;
  }
}

std::filesystem::path SettingsStore::defaultFile()
{
  return userDataDirectory() / "settings.json";
}

SettingsStore::SettingsStore(std::filesystem::path file, const std::chrono::milliseconds writeDelay,
                             NowFunction now)
  : m_file(std::move(file)), m_writeDelay(writeDelay), m_now(std::move(now))
{
  load();
}

SettingsStore::~SettingsStore()
{
  try
  {
    flush();
  }
  catch (...)
  {
  }
}

void SettingsStore::load()
{
  m_values = nlohmann::json::object();
  m_changedKeys.clear();
  m_writePending = false;

  std::error_code error;
  if (!std::filesystem::is_regular_file(m_file, error) || error)
  {
    return;
  }

  std::ifstream in(m_file);
  if (!in)
  {
    Log::warn(LogCategory::editor, "Could not open settings file '" + m_file.string() + "'; using defaults.");
    return;
  }

  nlohmann::json parsed;
  try
  {
    in >> parsed;
  }
  catch (const nlohmann::json::exception& e)
  {
    Log::warn(LogCategory::editor, "Settings file '" + m_file.string() + "' is not valid JSON ("
      + e.what() + "); using defaults.");
    in.close();
    setAside();
    return;
  }
  catch (const std::exception& e)
  {
    Log::warn(LogCategory::editor, "Could not read settings file '" + m_file.string() + "': " + e.what()
      + "; using defaults.");
    return;
  }

  if (!parsed.is_object())
  {
    Log::warn(LogCategory::editor,
      "Settings file '" + m_file.string() + "' is not a JSON object; using defaults.");
    in.close();
    setAside();
    return;
  }

  m_values = std::move(parsed);
}

void SettingsStore::clear(const std::string& key)
{
  if (m_values.erase(key) == 0)
  {
    return;
  }

  m_changedKeys.insert(key);

  scheduleWrite();
}

void SettingsStore::update()
{
  if (!m_writePending)
  {
    return;
  }

  const auto now = m_now();

  if (now >= m_writeDue || now - m_writeFirstRequested >= maxWriteDelay)
  {
    write();
  }
}

void SettingsStore::flush()
{
  if (m_writePending)
  {
    write();
  }
}

const std::filesystem::path& SettingsStore::file() const
{
  return m_file;
}

bool SettingsStore::hasPendingWrite() const
{
  return m_writePending;
}

void SettingsStore::scheduleWrite()
{
  if (!m_writePending)
  {
    m_writeFirstRequested = m_now();
  }

  m_writePending = true;
  m_writeDue = m_now() + m_writeDelay;
}

// An unreadable file is moved aside like load() does, so content from a newer build is never lost silently.
void SettingsStore::mergeFromDisk()
{
  std::error_code error;
  if (!std::filesystem::is_regular_file(m_file, error) || error)
  {
    return;
  }

  std::ifstream in(m_file);
  if (!in)
  {
    return;
  }

  nlohmann::json onDisk;
  try
  {
    in >> onDisk;
  }
  catch (const nlohmann::json::exception& e)
  {
    Log::warn(LogCategory::editor, "Settings file '" + m_file.string() + "' is not valid JSON ("
      + e.what() + "); replacing it with this process's values.");
    in.close();
    setAside();
    return;
  }
  catch (const std::exception& e)
  {
    Log::warn(LogCategory::editor, "Could not read settings file '" + m_file.string() + "' to merge: " + e.what());
    return;
  }

  if (!onDisk.is_object())
  {
    Log::warn(LogCategory::editor, "Settings file '" + m_file.string()
      + "' is not a JSON object; replacing it with this process's values.");
    in.close();
    setAside();
    return;
  }

  for (const auto& key : m_changedKeys)
  {
    if (const auto it = m_values.find(key); it != m_values.end())
    {
      onDisk[key] = *it;
    }
    else
    {
      onDisk.erase(key);
    }
  }

  m_values = std::move(onDisk);
}

void SettingsStore::write()
{
  m_writePending = false;

  mergeFromDisk();

  // Only ever raise it: a file written by a newer build keeps its own version, or the migration anchor
  // this field exists to be would be destroyed by whichever build happened to write last.
  if (const auto it = m_values.find("version");
      it == m_values.end() || !it->is_number_integer() || it->get<int>() < settingsVersion)
  {
    m_values["version"] = settingsVersion;
  }

  const auto serialized = serializeValues();
  if (!serialized || !ensureDirectory() || !stageAndMove(*serialized))
  {
    scheduleWrite();
    return;
  }

  m_changedKeys.clear();
}

std::optional<std::string> SettingsStore::serializeValues() const
{
  try
  {
    // replace rather than strict: a preference holding a path in the native narrow encoding need not be
    // valid UTF-8, and losing every setting to one bad byte is worse than mangling that one string.
    return m_values.dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
  }
  catch (const std::exception& e)
  {
    Log::error(LogCategory::editor, std::string("Could not serialize settings: ") + e.what());
    return std::nullopt;
  }
}

bool SettingsStore::ensureDirectory() const
{
  const auto directory = m_file.parent_path();
  if (directory.empty())
  {
    return true;
  }

  std::error_code error;
  std::filesystem::create_directories(directory, error);
  if (error)
  {
    Log::error(LogCategory::editor,
      "Could not create settings directory '" + directory.string() + "': " + error.message());
    return false;
  }

  return true;
}

bool SettingsStore::stageAndMove(const std::string& serialized) const
{
  // Written beside the real file and moved into place, so a crash mid-write cannot leave the known-good
  // settings truncated - which matters, since the last write happens during shutdown. The name is unique
  // so another process writing this file never shares the staging file.
  const auto temporary = uniqueTemporaryPath(m_file);

  {
    std::ofstream out(temporary, std::ios::trunc);
    if (!out)
    {
      Log::error(LogCategory::editor, "Could not write settings file '" + temporary.string() + "'.");
      std::error_code ignored;
      std::filesystem::remove(temporary, ignored);
      return false;
    }

    out << serialized << std::endl;
  }

  std::error_code error;
  if (!moveOnto(temporary, m_file, error))
  {
    Log::error(LogCategory::editor,
      "Could not move settings file '" + temporary.string() + "' into place: " + error.message());

    std::error_code ignored;
    std::filesystem::remove(temporary, ignored);
    return false;
  }

  return true;
}

void SettingsStore::setAside() const
{
  auto spoiled = m_file;
  spoiled += ".bad";

  std::error_code error;
  if (!moveOnto(m_file, spoiled, error))
  {
    Log::error(LogCategory::editor,
      "Could not move settings file '" + m_file.string() + "' aside: " + error.message());
    return;
  }

  Log::warn(LogCategory::editor, "Moved the unreadable settings file to '" + spoiled.string() + "'.");
}
