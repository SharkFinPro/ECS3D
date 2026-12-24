#ifndef FILESINK_H
#define FILESINK_H

#include "LogSink.h"
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// The default bounds one log name to (keptRuns + 1) runs x 2 files x maxFileBytes = 60 MiB, each file
// going over by at most its last line.
struct FileSinkOptions {
  // A run whose file reaches this continues in a new one, keeping one part behind it.
  std::uintmax_t maxFileBytes = 5 * 1024 * 1024;
  // How many earlier runs' logs stay beside the file (see LogFileArchive.h).
  int keptRuns = 5;
  // How long lines below error gather before the worker writes them; a hard crash loses that much.
  std::chrono::milliseconds flushInterval{ 20 };
  // Past this the logging thread writes the queue itself, so nothing is dropped.
  std::size_t maxQueuedBytes = 4 * 1024 * 1024;
  // False when another process holds the log: the sink appends and never archives, rotates or prunes, so
  // the limits above are not its to enforce.
  bool owner = true;
};

// Writes "<UTC timestamp> [level][category] message" lines to a file from a worker thread. An error, and
// everything logged before it, is in the file when write() returns. Thread-safe.
class FileSink : public LogSink {
public:
  // Creates missing parent directories. An owner archives an existing log and starts a fresh one. Never
  // throws: if the file cannot be opened, isOpen() is false and write() does nothing.
  explicit FileSink(const std::filesystem::path& file);
  FileSink(const std::filesystem::path& file, const FileSinkOptions& options);
  ~FileSink() override;

  FileSink(const FileSink&) = delete;
  FileSink& operator=(const FileSink&) = delete;

  void write(const LogEntry& entry) override;

  // Writes and flushes everything queued so far.
  void flush();

  // Stops the worker and flushes. From then on write() writes on the caller's thread.
  void finish();

  [[nodiscard]] bool isOpen() const;

private:
  void open();
  void openStream();
  void startWorker();
  void work();
  void drain();
  void writeEntry(const LogEntry& entry);
  void writeLine(const std::chrono::system_clock::time_point& time, const std::string& text);
  void rotate();

  const std::filesystem::path m_file;
  const FileSinkOptions m_options;
  bool m_opened = false;

  // Guards the queue and m_finished. Taken after m_ioMutex when both are held, never before it.
  std::mutex m_queueMutex;
  std::condition_variable m_wake;
  std::vector<LogEntry> m_queue;
  std::size_t m_queuedBytes = 0;
  bool m_finished = false;

  // Guards the stream and everything below it.
  mutable std::mutex m_ioMutex;
  std::ofstream m_stream;
  std::vector<LogEntry> m_batch;
  std::uintmax_t m_bytes = 0;
  bool m_hasEntry = false;
  std::chrono::system_clock::time_point m_runStart;
  std::filesystem::path m_part;

  std::mutex m_finishMutex;
  std::thread m_worker;
};

#endif  // FILESINK_H
