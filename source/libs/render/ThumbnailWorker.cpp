#include "ThumbnailWorker.h"
#include <algorithm>
#include <system_error>
#include <utility>

namespace thumbnail
{
  unsigned int ThumbnailWorker::defaultThreadCount()
  {
    return std::clamp(std::thread::hardware_concurrency() / 2, 2u, 4u);
  }

  ThumbnailWorker::ThumbnailWorker(Maker maker, const unsigned int threadCount)
    : m_maker(std::move(maker))
  {
    try
    {
      for (unsigned int i = 0; i < std::max(threadCount, 1u); ++i)
      {
        m_threads.emplace_back([this] { run(); });
      }
    }
    catch (...)
    {
      join();
      throw;
    }
  }

  ThumbnailWorker::~ThumbnailWorker()
  {
    join();
  }

  void ThumbnailWorker::beginStop()
  {
    {
      const std::lock_guard lock(m_mutex);
      m_stopping = true;
      m_queue.clear();
    }
    m_work.notify_all();
    m_idle.notify_all();
  }

  void ThumbnailWorker::join()
  {
    beginStop();

    for (auto& thread : m_threads)
    {
      thread.join();
    }
    m_threads.clear();
  }

  ThumbnailWorker::Stamp ThumbnailWorker::stampOf(const std::filesystem::path& file)
  {
    std::error_code sizeError;
    std::error_code timeError;
    const auto size = std::filesystem::file_size(file, sizeError);
    const auto modified = std::filesystem::last_write_time(file, timeError);

    return { sizeError ? 0 : size,
             timeError ? 0 : static_cast<std::int64_t>(modified.time_since_epoch().count()) };
  }

  bool ThumbnailWorker::hasFailed(const std::string& id, const std::filesystem::path& file)
  {
    Stamp failedAt;
    {
      const std::lock_guard lock(m_mutex);
      const auto found = m_failed.find(id);
      if (found == m_failed.end())
      {
        return false;
      }
      failedAt = found->second;
    }

    if (stampOf(file) == failedAt)
    {
      return true;
    }

    const std::lock_guard lock(m_mutex);
    m_failed.erase(id);
    return false;
  }

  void ThumbnailWorker::request(const std::string& id, const std::filesystem::path& file)
  {
    if (hasFailed(id, file))
    {
      return;
    }

    {
      const std::lock_guard lock(m_mutex);
      const auto isDone = [&id](const Result& result) { return result.id == id; };
      if (m_stopping || m_running.contains(id) || std::any_of(m_done.begin(), m_done.end(), isDone))
      {
        return;
      }

      std::erase_if(m_queue, [&id](const Job& job) { return job.id == id; });
      m_queue.push_back({ id, file });
    }
    m_work.notify_one();
  }

  void ThumbnailWorker::cancel(const std::string& id)
  {
    const std::lock_guard lock(m_mutex);
    std::erase_if(m_queue, [&id](const Job& job) { return job.id == id; });
    std::erase_if(m_done, [&id](const Result& result) { return result.id == id; });
    m_running.erase(id);
    m_failed.erase(id);
    m_idle.notify_all();
  }

  void ThumbnailWorker::cancelAll()
  {
    const std::lock_guard lock(m_mutex);
    m_queue.clear();
    m_done.clear();
    m_running.clear();
    m_failed.clear();
    m_idle.notify_all();
  }

  void ThumbnailWorker::keepOnly(const std::unordered_set<std::string>& ids)
  {
    const std::lock_guard lock(m_mutex);
    std::erase_if(m_queue, [&ids](const Job& job) { return !ids.contains(job.id); });
    m_idle.notify_all();
  }

  std::vector<ThumbnailWorker::Result> ThumbnailWorker::collect()
  {
    const std::lock_guard lock(m_mutex);
    return std::exchange(m_done, {});
  }

  void ThumbnailWorker::waitUntilIdle()
  {
    std::unique_lock lock(m_mutex);
    m_idle.wait(lock, [this] { return m_queue.empty() && m_busy == 0; });
  }

  void ThumbnailWorker::run()
  {
    std::unique_lock lock(m_mutex);
    while (true)
    {
      m_work.wait(lock, [this] { return m_stopping || !m_queue.empty(); });
      if (m_stopping)
      {
        return;
      }

      const Job job = std::move(m_queue.back());
      m_queue.pop_back();
      const std::uint64_t serial = ++m_serial;
      ++m_busy;

      try
      {
        m_running[job.id] = serial;
        lock.unlock();
        makeOne(job, serial);
      }
      catch (...)
      {
        // Out of memory outside the maker: the id is dropped, so a later request makes it again.
        if (!lock.owns_lock())
        {
          lock.lock();
        }
        const auto found = m_running.find(job.id);
        if (found != m_running.end() && found->second == serial)
        {
          m_running.erase(found);
        }
        lock.unlock();
      }

      lock.lock();
      --m_busy;
      m_idle.notify_all();
    }
  }

  void ThumbnailWorker::makeOne(const Job& job, const std::uint64_t serial)
  {
    // Taken first, so a file that changes while it is being read is tried again.
    const Stamp stamp = stampOf(job.file);

    std::optional<CellImage> image;
    try
    {
      image = m_maker(job.file);
    }
    catch (...)
    {
      image.reset();
    }

    if (image && !fitsCell(*image))
    {
      image.reset();
    }

    publish(job, serial, stamp, std::move(image));
  }

  void ThumbnailWorker::publish(const Job& job, const std::uint64_t serial, const Stamp& stamp,
                                std::optional<CellImage> image)
  {
    const std::lock_guard lock(m_mutex);
    const auto found = m_running.find(job.id);
    if (found == m_running.end() || found->second != serial)
    {
      return;
    }

    if (!image)
    {
      m_failed[job.id] = stamp;
    }
    m_done.push_back({ job.id, std::move(image) });
    m_running.erase(job.id);
  }
}
