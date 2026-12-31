#ifndef BACKGROUNDREADS_H
#define BACKGROUNDREADS_H

#include <uuid.h>
#include <atomic>
#include <cstddef>
#include <exception>
#include <list>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>

// Files read on other threads and taken by the thread that asked for them, which never waits. A job holds no pointer
// to this object, so it may run or be destroyed after it.
template <typename File>
class BackgroundReads {
public:
  // submit hands the job to a worker; the job runs read and keeps the file or what it threw. A uuid already pending
  // is ignored.
  template <typename Read, typename Submit>
  void request(const uuids::uuid& uuid, std::string label, Read read, Submit&& submit)
  {
    if (!m_uuids.insert(uuid).second)
    {
      return;
    }

    if (m_pending.empty())
    {
      m_total = 0;
    }

    ++m_total;

    const auto result = std::make_shared<Result>();
    m_pending.push_back({ uuid, std::move(label), result });

    std::forward<Submit>(submit)([weak = std::weak_ptr<Result>(result), read = std::move(read)]() mutable {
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
    });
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

  void cancel()
  {
    m_pending.clear();
    m_uuids.clear();
    m_total = 0;
  }

  // The reads taken, and all those asked for, since a request last found nothing pending.
  [[nodiscard]] std::size_t ready() const
  {
    return m_total - m_pending.size();
  }

  [[nodiscard]] std::size_t total() const
  {
    return m_total;
  }

private:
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

  std::list<Pending> m_pending;
  std::unordered_set<uuids::uuid> m_uuids;
  std::size_t m_total = 0;
};

#endif //BACKGROUNDREADS_H
