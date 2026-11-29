#ifndef SETTINGSSTORE_H
#define SETTINGSSTORE_H

#include <nlohmann/json.hpp>
#include <chrono>
#include <exception>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>

// Per-user, per-machine editor and client preferences, held outside project data on purpose: project state is
// authoritative and replicated to every connected client as a snapshot, so a preference stored there
// would travel on the wire and be shared between users.
//
// Every key is read independently against a compiled-in default, and keys this build does not know are
// carried through untouched, so a file written by a newer build survives an older one. "version" is
// reserved by the store itself.
//
// Several processes may share one file. A write re-reads the file and overlays only the keys this process
// set or cleared since it last loaded or wrote, so keys another process changed survive and are adopted;
// for a key both changed, the later writer wins. The read-merge-write is not atomic across processes, so
// writes landing within a few milliseconds of each other can still lose a key. A key's value is replaced whole,
// so an object or array another process changed is not merged member by member. The merged disk state is adopted
// even if moving the file into place then fails; the changed keys are kept for the retry. A file that is
// unreadable at write time is moved aside to <name>.bad, as at load, and replaced.
//
// Not thread safe: it belongs to the app loop that calls update().
class SettingsStore {
public:
  // settings.json in the directory userDataDirectory() resolves (see ECS3DLog's UserDataDirectory.h).
  [[nodiscard]] static std::filesystem::path defaultFile();

  // The clock drives the debounce and is injectable so tests need no real waiting.
  using NowFunction = std::function<std::chrono::steady_clock::time_point()>;

  // Reads the file if it is there, so a store is never half-initialized: writing without having read
  // first would drop every key this build does not set. A file that fails to parse is renamed aside
  // rather than overwritten, and the defaults are used, so the editor always starts.
  explicit SettingsStore(std::filesystem::path file,
                         std::chrono::milliseconds writeDelay = std::chrono::milliseconds(1000),
                         NowFunction now = &std::chrono::steady_clock::now);

  ~SettingsStore();

  SettingsStore(const SettingsStore&) = delete;
  SettingsStore& operator=(const SettingsStore&) = delete;

  template <typename T>
  [[nodiscard]] T get(const std::string& key, const T& fallback) const
  {
    const auto it = m_values.find(key);

    if (it == m_values.end())
    {
      return fallback;
    }

    // A key of the wrong type is treated like an absent one rather than throwing into the caller.
    try
    {
      return it->get<T>();
    }
    catch (const std::exception&)
    {
      return fallback;
    }
  }

  template <typename T>
  void set(const std::string& key, const T& value)
  {
    if (const auto it = m_values.find(key); it != m_values.end() && *it == nlohmann::json(value))
    {
      return;
    }

    m_values[key] = value;
    m_changedKeys.insert(key);

    scheduleWrite();
  }

  // Forgets a key, so the compiled-in default applies again. Distinct from setting the default value:
  // an absent key follows the default if a later build changes it, a written one does not.
  void clear(const std::string& key);

  // Drives the debounce; call once per frame. Rapid edits collapse into a single write.
  void update();

  // Writes immediately if anything is pending.
  void flush();

  [[nodiscard]] const std::filesystem::path& file() const;

  [[nodiscard]] bool hasPendingWrite() const;

private:
  static constexpr int settingsVersion = 1;

  // A resetting debounce alone would never write while something changes every frame, so a pending
  // write is forced through once it has been waiting this long however busy the caller is.
  static constexpr std::chrono::milliseconds maxWriteDelay{ 5000 };

  std::filesystem::path m_file;

  std::chrono::milliseconds m_writeDelay;

  NowFunction m_now;

  nlohmann::json m_values = nlohmann::json::object();

  std::set<std::string> m_changedKeys;

  bool m_writePending = false;
  std::chrono::steady_clock::time_point m_writeDue;
  std::chrono::steady_clock::time_point m_writeFirstRequested;

  void load();

  void scheduleWrite();

  void write();

  // Replaces m_values with the file's current contents overlaid with this process's changed keys.
  void mergeFromDisk();

  [[nodiscard]] std::optional<std::string> serializeValues() const;

  [[nodiscard]] bool ensureDirectory() const;

  [[nodiscard]] bool stageAndMove(const std::string& serialized) const;

  // Moves an unparseable file to <name>.bad so it is never silently overwritten.
  void setAside() const;
};



#endif //SETTINGSSTORE_H
