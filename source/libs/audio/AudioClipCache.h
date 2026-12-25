#ifndef AUDIOCLIPCACHE_H
#define AUDIOCLIPCACHE_H

#include "AudioClip.h"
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
#include <vector>
#include <uuid.h>

class AssetRegistry;

// The decoded clips of the Audio records asked for, loaded on one worker thread so that a long file does not stall a
// frame. Call every member from one thread.
class AudioClipCache {
public:
  // Runs on the worker thread; null for a file that cannot be played.
  using Loader = std::function<AudioClipHandle(const std::filesystem::path&)>;

  explicit AudioClipCache(Loader loader = {});

  // Waits for at most the file being decoded.
  ~AudioClipCache();

  AudioClipCache(const AudioClipCache&) = delete;
  AudioClipCache& operator=(const AudioClipCache&) = delete;

  // A different root resets the cache.
  void setProjectRoot(std::filesystem::path projectRoot);

  // Drops every clip, failure and queued load. A load already running is discarded when it ends.
  void reset();

  // Takes in the finished loads, then drops the entries whose record is gone or names another file.
  void update(const AssetRegistry& assets);

  // Empty for a uuid that is no Audio record; a null handle while loading and for a file that failed. The first call
  // queues the load. This is an AudioClipLookup.
  [[nodiscard]] std::optional<AudioClipHandle> get(const AssetRegistry& assets, const uuids::uuid& uuid);

  // Whether a requested clip has not been taken in by update yet.
  [[nodiscard]] bool isLoading() const;

  // Drops the queue and lets the worker end. Nothing loads afterward.
  void stop();

private:
  struct Entry {
    std::string recordPath;
    // Names the load this entry waits for, 0 for none; a result of any other load is discarded.
    std::uint64_t pending = 0;
    AudioClipHandle clip;
  };

  struct Job {
    uuids::uuid uuid;
    std::uint64_t request = 0;
    std::filesystem::path path;
  };

  struct Result {
    uuids::uuid uuid;
    std::uint64_t request = 0;
    AudioClipHandle clip;
  };

  void queueLoad(const uuids::uuid& uuid, Entry& entry);
  void run();

  Loader m_loader;
  std::filesystem::path m_projectRoot;
  std::unordered_map<uuids::uuid, Entry> m_entries;
  std::uint64_t m_lastRequest = 0;

  // Guards the three members below, which the worker shares.
  std::mutex m_mutex;
  std::condition_variable m_wake;
  std::deque<Job> m_jobs;
  std::vector<Result> m_results;
  bool m_stopping = false;

  // Last, so that everything the worker uses exists before it starts.
  std::thread m_worker;
};

#endif  // AUDIOCLIPCACHE_H
