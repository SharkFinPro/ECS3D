#include "FileSink.h"
#include "LogEntry.h"
#include "LogFileArchive.h"
#include <system_error>

FileSink::FileSink(const std::filesystem::path& file)
{
  try
  {
    if (!file.parent_path().empty())
    {
      std::error_code error;
      std::filesystem::create_directories(file.parent_path(), error);
    }

    archiveLogFile(file);
    m_stream.open(file, std::ios::out | std::ios::trunc | std::ios::binary);

    if (m_stream.is_open())
    {
      pruneLogArchives(file, keptRuns, {});
    }
  }
  catch (...)
  {
  }
}

void FileSink::write(const LogEntry& entry)
{
  try
  {
    const std::lock_guard lock(m_mutex);

    if (!m_stream.is_open())
    {
      return;
    }

    m_stream << formatLogTimestamp(entry.time) << " [" << toString(entry.level) << "]["
              << toString(entry.category) << "] " << entry.message << "\n";
    m_stream.flush();

    // A failed write must not silence every later entry: drop this one and keep trying.
    if (m_stream.fail())
    {
      m_stream.clear();
    }
  }
  catch (...)
  {
  }
}

bool FileSink::isOpen() const
{
  const std::lock_guard lock(m_mutex);

  return m_stream.is_open();
}
