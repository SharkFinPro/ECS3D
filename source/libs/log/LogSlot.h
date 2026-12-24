#ifndef LOGSLOT_H
#define LOGSLOT_H

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

// One running instance of an app owns one log slot, so two instances on one user profile write
// different files. Slot 1 keeps the plain name (editor.log); slot k > 1 is editor-k.log. A slot is
// taken by holding an exclusive operating system lock on a companion <file>.lock for the life of the
// LogSlot, so a crashed process never leaks one and a leftover log file never blocks one.
class LogSlot {
public:
  // The most slots probed before falling back to slot 1's name.
  static constexpr int maxSlots = 16;

  LogSlot() = default;
  LogSlot(std::filesystem::path file, int slot, std::shared_ptr<void> lock);

  LogSlot(const LogSlot&) = delete;
  LogSlot& operator=(const LogSlot&) = delete;
  LogSlot(LogSlot&&) noexcept = default;
  LogSlot& operator=(LogSlot&&) noexcept = default;

  [[nodiscard]] const std::filesystem::path& file() const { return m_file; }

  [[nodiscard]] int slot() const { return m_slot; }

  // False for the fallback, where every slot was held or locking failed and slot 1's name is shared.
  [[nodiscard]] bool holdsLock() const { return m_lock != nullptr; }

private:
  std::filesystem::path m_file;
  int m_slot = 1;
  // Type-erased handle so no platform header leaks out of the implementation; destroying it unlocks.
  std::shared_ptr<void> m_lock;
};

// "app" for slot 1, "app-k" for slot k.
[[nodiscard]] std::string logSlotName(std::string_view appName, int slot);

// Takes <file>.lock, the lock a slot holds, until the result is destroyed. Null when it cannot be taken;
// heldElsewhere says whether that is because someone holds it. Never throws.
[[nodiscard]] std::shared_ptr<void> lockLogFile(const std::filesystem::path& file, bool& heldElsewhere);

// Picks the lowest free slot for appName in directory (created if missing). Never throws.
[[nodiscard]] LogSlot acquireLogSlot(const std::filesystem::path& directory, std::string_view appName);

#endif  // LOGSLOT_H
