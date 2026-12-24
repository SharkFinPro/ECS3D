#include "FileSink.h"
#include "LogEntry.h"
#include "LogFileArchive.h"
#include <string>
#include <system_error>
#include <utility>

FileSink::FileSink(const std::filesystem::path& file)
  : FileSink(file, FileSinkOptions{})
{}

FileSink::FileSink(const std::filesystem::path& file, const FileSinkOptions& options)
  : m_file(file),
    m_options(options)
{
  try
  {
    open();
  }
  catch (...)
  {
  }

  if (m_opened)
  {
    startWorker();
  }
}

FileSink::~FileSink()
{
  try
  {
    finish();
  }
  catch (...)
  {
  }
}

void FileSink::open()
{
  if (!m_file.parent_path().empty())
  {
    std::error_code error;
    std::filesystem::create_directories(m_file.parent_path(), error);
  }

  if (m_options.owner)
  {
    archiveLogFile(m_file);
  }

  openStream();
  m_opened = m_stream.is_open();

  if (m_opened && m_options.owner)
  {
    pruneLogArchives(m_file, m_options.keptRuns, {});
  }
}

// Appends, so what another process adds to a shared log is not written over. Only an owner empties it.
void FileSink::openStream()
{
  if (m_options.owner)
  {
    const std::ofstream emptied(m_file, std::ios::out | std::ios::trunc | std::ios::binary);
  }

  m_stream.open(m_file, std::ios::out | std::ios::app | std::ios::binary);
}

void FileSink::startWorker()
{
  try
  {
    m_worker = std::thread(&FileSink::work, this);
  }
  catch (...)
  {
    const std::lock_guard lock(m_queueMutex);
    m_finished = true;
  }
}

void FileSink::write(const LogEntry& entry)
{
  if (!m_opened)
  {
    return;
  }

  try
  {
    // Copied before the lock, which then only covers a move.
    LogEntry queued = entry;
    const auto size = sizeof(LogEntry) + queued.message.size();

    bool wasEmpty = false;
    bool drainHere = false;
    {
      const std::lock_guard lock(m_queueMutex);

      wasEmpty = m_queue.empty();
      m_queue.push_back(std::move(queued));
      m_queuedBytes += size;
      drainHere = m_finished || entry.level >= LogLevel::error || m_queuedBytes > m_options.maxQueuedBytes;
    }

    if (drainHere)
    {
      drain();
    }
    else if (wasEmpty)
    {
      m_wake.notify_one();
    }
  }
  catch (...)
  {
  }
}

void FileSink::flush()
{
  try
  {
    drain();
  }
  catch (...)
  {
  }
}

void FileSink::finish()
{
  const std::lock_guard finishing(m_finishMutex);

  {
    const std::lock_guard lock(m_queueMutex);
    m_finished = true;
  }
  m_wake.notify_all();

  if (m_worker.joinable())
  {
    m_worker.join();
  }

  flush();
}

void FileSink::work()
{
  try
  {
    std::unique_lock lock(m_queueMutex);

    while (!m_finished)
    {
      m_wake.wait(lock, [this] { return m_finished || !m_queue.empty(); });
      // Lets a batch gather, so a burst of lines costs one flush.
      m_wake.wait_for(lock, m_options.flushInterval, [this] { return m_finished; });

      lock.unlock();
      flush();
      lock.lock();
    }
  }
  catch (...)
  {
  }
}

void FileSink::drain()
{
  // Swapped out under the I/O lock, so two drains cannot write their batches out of order.
  const std::lock_guard io(m_ioMutex);

  m_batch.clear();
  {
    const std::lock_guard lock(m_queueMutex);
    m_batch.swap(m_queue);
    m_queuedBytes = 0;
  }

  // A rotation that could not open the new file leaves the stream closed; try again.
  if (!m_stream.is_open() && !m_batch.empty())
  {
    m_stream.open(m_file, std::ios::out | std::ios::app | std::ios::binary);
  }

  for (const auto& entry : m_batch)
  {
    writeEntry(entry);
  }
  m_stream.flush();

  // A failed write must not silence every later entry: drop this batch and keep trying.
  if (m_stream.fail())
  {
    m_stream.clear();
  }
}

void FileSink::writeEntry(const LogEntry& entry)
{
  if (m_options.owner && m_hasEntry && m_bytes >= m_options.maxFileBytes)
  {
    rotate();
  }

  if (m_runStart == std::chrono::system_clock::time_point{})
  {
    m_runStart = entry.time;
  }

  writeLine(entry.time, " [" + std::string(toString(entry.level)) + "][" + std::string(toString(entry.category)) +
                          "] " + entry.message);
  m_hasEntry = true;
}

void FileSink::writeLine(const std::chrono::system_clock::time_point& time, const std::string& text)
{
  const auto line = formatLogTimestamp(time) + text + "\n";

  m_stream << line;
  m_bytes += line.size();
}

void FileSink::rotate()
{
  m_stream.close();
  const auto part = archiveLogPart(m_file, m_part);

  // Emptied even when the file could not be moved aside, so it does not grow without limit.
  m_stream.clear();
  openStream();
  m_bytes = 0;
  m_hasEntry = false;

  std::string note = "were discarded";
  if (!part.empty())
  {
    m_part = part;
    pruneLogArchives(m_file, m_options.keptRuns, m_part);

    const auto name = part.filename().u8string();
    note = "are in " + std::string(name.begin(), name.end());
  }

  // Stamped with the run's start, which is what names this file when it is archived.
  writeLine(m_runStart, " [info][engine] Run started at this time; the lines before this one " + note);
}

bool FileSink::isOpen() const
{
  const std::lock_guard lock(m_ioMutex);

  return m_stream.is_open();
}
