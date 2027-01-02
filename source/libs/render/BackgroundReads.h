#ifndef BACKGROUNDREADS_H
#define BACKGROUNDREADS_H

#include <uuid.h>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <deque>
#include <exception>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>

// Files read on other threads and taken by the thread that asked for them, which never waits. Few reader jobs read
// them one after another, in the order asked for. A job holds no pointer to this object, so it may run or be
// destroyed after it.
template <typename File>
class BackgroundReads {
public:
  // Queues read, which keeps the file or what it threw. submit hands a reader job to a worker, and is called only
  // while fewer than maxReaders are active. A uuid already pending is ignored. May be called from takeFinished's take,
  // also for the uuid taken, and then counts as part of the current load.
  template <typename Read, typename Submit>
  void request(const uuids::uuid& uuid, std::string label, Read read, const std::size_t maxReaders, Submit&& submit)
  {
    if (!m_uuids.insert(uuid).second)
    {
      return;
    }

    if (m_pending.empty() && !m_taking)
    {
      m_total = 0;
    }

    ++m_total;

    const auto result = std::make_shared<Result>();
    m_pending.push_back({ uuid, std::move(label), result });

    if (enqueue(readInto(result, std::move(read)), std::max<std::size_t>(maxReaders, 1)))
    {
      // Outside the lock: without a pool the job runs here.
      std::forward<Submit>(submit)([queue = m_queue] { readWaiting(*queue); });
    }
  }

  [[nodiscard]] bool isPending(const uuids::uuid& uuid) const
  {
    return m_uuids.contains(uuid);
  }

  // In the order asked for, calls take(uuid, label, load) for each finished read until isSpent(). load() returns the
  // file or throws what reading it threw.
  template <typename IsSpent, typename Take>
  void takeFinished(const IsSpent& isSpent, Take&& take)
  {
    const Taking taking{ m_taking };

    for (auto it = m_pending.begin(); it != m_pending.end() && !isSpent();)
    {
      if (!it->result->finished.load(std::memory_order_acquire))
      {
        ++it;
        continue;
      }

      const Pending taken = std::move(*it);
      it = m_pending.erase(it);
      m_uuids.erase(taken.uuid);

      take(taken.uuid, taken.label, [&taken]() -> File {
        if (taken.result->failure)
        {
          std::rethrow_exception(taken.result->failure);
        }

        return std::move(*taken.result->file);
      });
    }
  }

  // Reads not started yet are never read.
  void cancel()
  {
    {
      const std::lock_guard lock(m_queue->mutex);
      m_queue->waiting.clear();
    }

    m_pending.clear();
    m_uuids.clear();
    m_total = 0;
  }

  // The reads taken, and all those asked for, since a request from outside takeFinished last found nothing pending.
  [[nodiscard]] std::size_t ready() const
  {
    return m_total - m_pending.size();
  }

  [[nodiscard]] std::size_t total() const
  {
    return m_total;
  }

private:
  // Set for as long as it lives, also when a take throws.
  struct Taking {
    explicit Taking(bool& flag) : m_flag(flag) { m_flag = true; }
    ~Taking() { m_flag = false; }
    Taking(const Taking&) = delete;
    Taking& operator=(const Taking&) = delete;

    bool& m_flag;
  };

  struct Result {
    std::optional<File> file;
    std::exception_ptr failure;
    std::atomic<bool> finished{ false };
  };

  struct Pending {
    uuids::uuid uuid;
    std::string label;
    std::shared_ptr<Result> result;
  };

  // Shared with the reader jobs.
  struct Queue {
    std::mutex mutex;
    std::deque<std::function<void()>> waiting;
    std::size_t readers = 0;
  };

  template <typename Read>
  [[nodiscard]] static std::function<void()> readInto(const std::shared_ptr<Result>& result, Read read)
  {
    return [weak = std::weak_ptr<Result>(result), read = std::move(read)]() mutable {
      // Gone once cancelled, and then the file is not read.
      const auto held = weak.lock();

      if (!held)
      {
        return;
      }

      try
      {
        held->file.emplace(read());
      }
      catch (...)
      {
        held->failure = std::current_exception();
      }

      held->finished.store(true, std::memory_order_release);
    };
  }

  // True when the caller has to start a reader for it.
  [[nodiscard]] bool enqueue(std::function<void()> read, const std::size_t maxReaders)
  {
    const std::lock_guard lock(m_queue->mutex);
    m_queue->waiting.push_back(std::move(read));

    if (m_queue->readers >= maxReaders)
    {
      return false;
    }

    ++m_queue->readers;

    return true;
  }

  static void readWaiting(Queue& queue)
  {
    while (true)
    {
      std::function<void()> next;

      {
        const std::lock_guard lock(queue.mutex);

        if (queue.waiting.empty())
        {
          // Under the same lock, so a request never counts on a reader that is leaving.
          --queue.readers;
          return;
        }

        next = std::move(queue.waiting.front());
        queue.waiting.pop_front();
      }

      next();
    }
  }

  std::shared_ptr<Queue> m_queue = std::make_shared<Queue>();
  std::list<Pending> m_pending;
  std::unordered_set<uuids::uuid> m_uuids;
  std::size_t m_total = 0;
  bool m_taking = false;
};

#endif //BACKGROUNDREADS_H
