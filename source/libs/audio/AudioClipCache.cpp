#include "AudioClipCache.h"
#include <Log.h>
#include <ProjectPaths.h>
#include <assets/AssetRegistry.h>
#include <algorithm>
#include <exception>
#include <optional>
#include <utility>

AudioClipCache::AudioClipCache(Loader loader)
  : m_loader(loader ? std::move(loader) : Loader([](const std::filesystem::path& path) { return loadAudioClip(path); }))
{
  m_worker = std::thread([this] { run(); });
}

AudioClipCache::~AudioClipCache()
{
  stop();
  m_worker.join();
}

void AudioClipCache::stop()
{
  {
    const std::lock_guard lock(m_mutex);
    m_stopping = true;
    m_jobs.clear();
  }

  m_wake.notify_all();
}

void AudioClipCache::setProjectRoot(std::filesystem::path projectRoot)
{
  if (projectRoot != m_projectRoot)
  {
    m_projectRoot = std::move(projectRoot);
    reset();
  }
}

void AudioClipCache::reset()
{
  m_entries.clear();

  const std::lock_guard lock(m_mutex);
  m_jobs.clear();
  m_results.clear();
}

void AudioClipCache::update(const AssetRegistry& assets)
{
  std::vector<Result> results;
  {
    const std::lock_guard lock(m_mutex);
    results.swap(m_results);
  }

  for (auto& result : results)
  {
    const auto found = m_entries.find(result.uuid);
    if (found != m_entries.end() && found->second.pending == result.request)
    {
      found->second.clip = std::move(result.clip);
      found->second.pending = 0;
    }
  }

  const auto dropped = std::erase_if(m_entries, [&assets](const auto& entry) {
    const AssetRecord* record = assets.getByUUIDOfType(entry.first, AssetType::Audio);
    return !record || record->path != entry.second.recordPath;
  });

  if (dropped > 0)
  {
    const std::lock_guard lock(m_mutex);
    std::erase_if(m_jobs, [this](const Job& job) { return !m_entries.contains(job.uuid); });
  }
}

std::optional<AudioClipHandle> AudioClipCache::get(const AssetRegistry& assets, const uuids::uuid& uuid)
{
  const AssetRecord* record = assets.getByUUIDOfType(uuid, AssetType::Audio);
  if (!record)
  {
    return std::nullopt;
  }

  const auto [found, added] = m_entries.try_emplace(uuid);
  if (added)
  {
    found->second.recordPath = record->path;
    queueLoad(uuid, found->second);
  }

  return found->second.clip;
}

bool AudioClipCache::isLoading() const
{
  return std::ranges::any_of(m_entries, [](const auto& entry) { return entry.second.pending != 0; });
}

void AudioClipCache::queueLoad(const uuids::uuid& uuid, Entry& entry)
{
  std::optional<std::filesystem::path> path;
  try
  {
    path = resolveAssetPath(m_projectRoot, entry.recordPath);
  }
  catch (const std::exception& e)
  {
    Log::error(LogCategory::assets, std::string("Could not read an audio file path: ") + e.what());
    return;
  }

  if (!path)
  {
    Log::error(LogCategory::assets,
               "Could not load the audio file '" + entry.recordPath + "': it leaves the project folder");
    return;
  }

  entry.pending = ++m_lastRequest;
  {
    const std::lock_guard lock(m_mutex);
    m_jobs.push_back({ uuid, entry.pending, std::move(*path) });
  }

  m_wake.notify_all();
}

void AudioClipCache::run()
{
  std::unique_lock lock(m_mutex);

  while (true)
  {
    m_wake.wait(lock, [this] { return m_stopping || !m_jobs.empty(); });
    if (m_stopping)
    {
      return;
    }

    const Job job = std::move(m_jobs.front());
    m_jobs.pop_front();
    lock.unlock();

    AudioClipHandle clip;
    try
    {
      clip = m_loader(job.path);
    }
    catch (const std::exception& e)
    {
      Log::error(LogCategory::assets, std::string("Could not load an audio file: ") + e.what());
    }

    lock.lock();
    m_results.push_back({ job.uuid, job.request, std::move(clip) });
  }
}
