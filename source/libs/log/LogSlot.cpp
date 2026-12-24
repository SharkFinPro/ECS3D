#include "LogSlot.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

#include <cerrno>
#include <cstdint>
#include <string>
#include <system_error>
#include <utility>

namespace {
  // Returns an object whose destruction releases the lock, or null when it is held elsewhere or cannot
  // be taken. Share mode 0 and flock both conflict within one process as well as across processes.
  // heldElsewhere is cleared when the failure is anything but a lock that someone else holds, so the
  // caller stops probing instead of creating a lock file per slot in a directory it cannot lock.
  std::shared_ptr<void> tryLock(const std::filesystem::path& lockFile, bool& heldElsewhere)
  {
    heldElsewhere = true;
#ifdef _WIN32
    HANDLE handle = CreateFileW(lockFile.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
    {
      heldElsewhere = GetLastError() == ERROR_SHARING_VIOLATION;
      return nullptr;
    }

    return std::shared_ptr<void>(handle, [](void* h) { CloseHandle(h); });
#else
    const int descriptor = ::open(lockFile.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (descriptor < 0)
    {
      heldElsewhere = false;
      return nullptr;
    }

    if (::flock(descriptor, LOCK_EX | LOCK_NB) != 0)
    {
      heldElsewhere = errno == EWOULDBLOCK;
      ::close(descriptor);
      return nullptr;
    }

    // The descriptor is stored in the pointer value itself, offset by one so descriptor 0 is not null.
    return std::shared_ptr<void>(reinterpret_cast<void*>(static_cast<std::intptr_t>(descriptor) + 1),
                                 [](void* p) { ::close(static_cast<int>(reinterpret_cast<std::intptr_t>(p) - 1)); });
#endif
  }

  std::filesystem::path slotFile(const std::filesystem::path& directory, const std::string_view appName,
                                 const int slot)
  {
    return directory / (logSlotName(appName, slot) + ".log");
  }
}

LogSlot::LogSlot(std::filesystem::path file, const int slot, std::shared_ptr<void> lock)
  : m_file(std::move(file)),
    m_slot(slot),
    m_lock(std::move(lock))
{}

std::string logSlotName(const std::string_view appName, const int slot)
{
  std::string name(appName);

  if (slot > 1)
  {
    name += "-" + std::to_string(slot);
  }

  return name;
}

std::shared_ptr<void> lockLogFile(const std::filesystem::path& file, bool& heldElsewhere)
{
  heldElsewhere = false;

  try
  {
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);

    auto lockFile = file;
    lockFile += ".lock";

    auto lock = tryLock(lockFile, heldElsewhere);
    heldElsewhere = !lock && heldElsewhere;

    return lock;
  }
  catch (...)
  {
    return nullptr;
  }
}

LogSlot acquireLogSlot(const std::filesystem::path& directory, const std::string_view appName)
{
  try
  {
    std::error_code error;
    std::filesystem::create_directories(directory, error);

    for (int slot = 1; slot <= LogSlot::maxSlots; ++slot)
    {
      auto file = slotFile(directory, appName, slot);
      auto lockFile = file;
      lockFile += ".lock";

      bool heldElsewhere = true;
      if (auto lock = tryLock(lockFile, heldElsewhere))
      {
        return LogSlot(std::move(file), slot, std::move(lock));
      }

      if (!heldElsewhere)
      {
        break;
      }
    }
  }
  catch (...)
  {
  }

  return LogSlot(slotFile(directory, appName, 1), 1, nullptr);
}
