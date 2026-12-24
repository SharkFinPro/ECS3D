#ifndef THUMBNAILWORKER_H
#define THUMBNAILWORKER_H

#include "ThumbnailCell.h"
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace thumbnail
{
  // Makes thumbnails on a small thread pool, newest request first. The public calls belong to one thread (the
  // UI's) and only ever take a lock that no running maker holds.
  class ThumbnailWorker
  {
  public:
    // Runs on the pool, several at once. Nullopt or any exception is a failure.
    using Maker = std::function<std::optional<CellImage>(const std::filesystem::path&)>;

    struct Result
    {
      std::string id;
      std::optional<CellImage> image;  // empty when making it failed
    };

    [[nodiscard]] static unsigned int defaultThreadCount();

    explicit ThumbnailWorker(Maker maker, unsigned int threadCount = defaultThreadCount());

    // Drops the queued work and waits for the makers already running.
    ~ThumbnailWorker();

    ThumbnailWorker(const ThumbnailWorker&) = delete;
    ThumbnailWorker& operator=(const ThumbnailWorker&) = delete;

    // Drops the queued work and starts no more, without waiting.
    void beginStop();

    // Moves a queued id to the front. Ignored while the id is running or has an uncollected result, and after
    // a failure until the file's size or modification time changes.
    void request(const std::string& id, const std::filesystem::path& file);

    // Forgets the id: its queued work, running work's result, uncollected result and failure.
    void cancel(const std::string& id);
    void cancelAll();

    // Drops the queued work of every other id. Work already running still delivers.
    void keepOnly(const std::unordered_set<std::string>& ids);

    [[nodiscard]] std::vector<Result> collect();

    // Blocks until nothing is queued or running.
    void waitUntilIdle();

  private:
    struct Job
    {
      std::string id;
      std::filesystem::path file;
    };

    struct Stamp
    {
      std::uintmax_t size = 0;
      std::int64_t modified = 0;

      bool operator==(const Stamp&) const = default;
    };

    [[nodiscard]] static Stamp stampOf(const std::filesystem::path& file);

    [[nodiscard]] bool hasFailed(const std::string& id, const std::filesystem::path& file);

    void run();
    void makeOne(const Job& job, std::uint64_t serial);
    void publish(const Job& job, std::uint64_t serial, const Stamp& stamp, std::optional<CellImage> image);
    void join();

    Maker m_maker;

    std::mutex m_mutex;
    std::condition_variable m_work;
    std::condition_variable m_idle;
    std::deque<Job> m_queue;  // the newest at the back
    std::unordered_map<std::string, std::uint64_t> m_running;  // id -> serial of the run whose result counts
    std::unordered_map<std::string, Stamp> m_failed;
    std::vector<Result> m_done;
    std::uint64_t m_serial = 0;
    unsigned int m_busy = 0;
    bool m_stopping = false;

    std::vector<std::thread> m_threads;
  };
}

#endif //THUMBNAILWORKER_H
