#include "AudioTestHelpers.h"

#include "NewUuid.h"
#include "ProjectPaths.h"
#include "assets/AssetRegistry.h"

#include <AudioClipCache.h>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace audioFixtures;

namespace {
  constexpr auto timeout = std::chrono::seconds(30);

  // A loader that holds every load until the test lets it through. The clip of the Nth load has N frames.
  class GatedLoader {
  public:
    AudioClipHandle load(const std::filesystem::path& path)
    {
      std::unique_lock lock(m_mutex);
      m_paths.push_back(path);
      const std::size_t call = m_paths.size();
      m_changed.notify_all();
      m_changed.wait_for(lock, timeout, [this, call] { return m_allowed >= call; });

      return std::make_shared<const AudioClip>(std::vector<float>(call, 0.0f), 1, sampleRate);
    }

    [[nodiscard]] bool waitForLoads(const std::size_t count)
    {
      std::unique_lock lock(m_mutex);
      return m_changed.wait_for(lock, timeout, [this, count] { return m_paths.size() >= count; });
    }

    void allow(const std::size_t count)
    {
      const std::lock_guard lock(m_mutex);
      m_allowed += count;
      m_changed.notify_all();
    }

    [[nodiscard]] std::size_t loads()
    {
      const std::lock_guard lock(m_mutex);
      return m_paths.size();
    }

    [[nodiscard]] AudioClipCache::Loader loader()
    {
      return [this](const std::filesystem::path& path) { return load(path); };
    }

  private:
    std::mutex m_mutex;
    std::condition_variable m_changed;
    std::vector<std::filesystem::path> m_paths;
    std::size_t m_allowed = 0;
  };

  class AudioClipCacheTest : public AudioFileTest {
  protected:
    uuids::uuid record(const std::string& path)
    {
      const auto uuid = newUuid();
      m_assets.registerAsset({ .uuid = uuid, .type = AssetType::Audio, .path = path });
      return uuid;
    }

    // Updates until nothing is loading, then returns what the cache holds.
    AudioClipHandle loaded(AudioClipCache& cache, const uuids::uuid& uuid)
    {
      static_cast<void>(cache.get(m_assets, uuid));
      const auto deadline = std::chrono::steady_clock::now() + timeout;
      cache.update(m_assets);

      while (cache.isLoading() && std::chrono::steady_clock::now() < deadline)
      {
        std::this_thread::yield();
        cache.update(m_assets);
      }

      EXPECT_FALSE(cache.isLoading());
      return clipOf(cache, uuid);
    }

    // What the cache holds for a uuid that must be an Audio record.
    AudioClipHandle clipOf(AudioClipCache& cache, const uuids::uuid& uuid)
    {
      const auto clip = cache.get(m_assets, uuid);
      EXPECT_TRUE(clip.has_value());
      return clip.value_or(nullptr);
    }

    static std::string utf8(const std::filesystem::path& path)
    {
      const auto text = path.u8string();
      return { text.begin(), text.end() };
    }

    AssetRegistry m_assets;
  };
}

TEST_F(AudioClipCacheTest, AClipArrivesAfterTheFirstRequest)
{
  GatedLoader gate;
  AudioClipCache cache(gate.loader());
  const auto uuid = record("a.wav");

  EXPECT_FALSE(clipOf(cache, uuid));
  EXPECT_TRUE(cache.isLoading());
  ASSERT_TRUE(gate.waitForLoads(1));
  cache.update(m_assets);
  EXPECT_FALSE(clipOf(cache, uuid));

  gate.allow(1);
  EXPECT_TRUE(loaded(cache, uuid));
  EXPECT_EQ(gate.loads(), 1u);
}

TEST_F(AudioClipCacheTest, AFailedFileIsNotRetriedUntilReset)
{
  const auto uuid = record(utf8(m_directory / "later.wav"));
  int loads = 0;
  AudioClipCache cache([&loads](const std::filesystem::path& path) {
    ++loads;
    return loadAudioClip(path);
  });

  EXPECT_FALSE(loaded(cache, uuid));
  writeTone(m_directory / "later.wav", 0.01f);
  EXPECT_FALSE(loaded(cache, uuid));
  EXPECT_EQ(loads, 1);

  cache.reset();
  EXPECT_TRUE(loaded(cache, uuid));
  EXPECT_EQ(loads, 2);
}

TEST_F(AudioClipCacheTest, ALoadFromBeforeAResetIsDiscarded)
{
  GatedLoader gate;
  AudioClipCache cache(gate.loader());
  const auto uuid = record("a.wav");

  EXPECT_FALSE(clipOf(cache, uuid));
  ASSERT_TRUE(gate.waitForLoads(1));
  cache.reset();
  EXPECT_FALSE(clipOf(cache, uuid));

  // The second load starting means the first one's result has been handed back.
  gate.allow(1);
  ASSERT_TRUE(gate.waitForLoads(2));
  cache.update(m_assets);
  EXPECT_FALSE(clipOf(cache, uuid));
  EXPECT_TRUE(cache.isLoading());

  gate.allow(1);
  const auto clip = loaded(cache, uuid);
  ASSERT_TRUE(clip);
  EXPECT_EQ(clip->frameCount(), 2u);
}

TEST_F(AudioClipCacheTest, AResetDropsTheQueue)
{
  GatedLoader gate;
  AudioClipCache cache(gate.loader());
  EXPECT_FALSE(clipOf(cache, record("a.wav")));
  EXPECT_FALSE(clipOf(cache, record("b.wav")));
  ASSERT_TRUE(gate.waitForLoads(1));

  cache.reset();
  gate.allow(100);
  EXPECT_TRUE(loaded(cache, record("c.wav")));
  EXPECT_EQ(gate.loads(), 2u);
}

TEST_F(AudioClipCacheTest, ARemovedRecordsQueuedLoadIsDropped)
{
  GatedLoader gate;
  AudioClipCache cache(gate.loader());
  const auto running = record("a.wav");
  const auto removed = record("b.wav");
  const auto kept = record("c.wav");
  for (const auto& uuid : { running, removed, kept })
  {
    EXPECT_FALSE(clipOf(cache, uuid));
  }
  ASSERT_TRUE(gate.waitForLoads(1));

  m_assets.removeAsset(removed);
  cache.update(m_assets);
  gate.allow(100);
  EXPECT_TRUE(loaded(cache, kept));
  EXPECT_TRUE(clipOf(cache, running));
  EXPECT_EQ(gate.loads(), 2u);
}

TEST_F(AudioClipCacheTest, ALoaderThatThrowsFailsOnlyItsOwnFile)
{
  AudioClipCache cache([](const std::filesystem::path& path) -> AudioClipHandle {
    if (path.filename() == "bad.wav")
    {
      throw std::runtime_error("unreadable");
    }

    return std::make_shared<const AudioClip>(std::vector<float>(1, 0.0f), 1, sampleRate);
  });

  EXPECT_FALSE(loaded(cache, record("bad.wav")));
  EXPECT_TRUE(loaded(cache, record("good.wav")));
}

TEST_F(AudioClipCacheTest, ARecordThatChangesOrGoesDropsItsClip)
{
  GatedLoader gate;
  gate.allow(100);
  AudioClipCache cache(gate.loader());
  const auto uuid = record("a.wav");
  ASSERT_TRUE(loaded(cache, uuid));

  m_assets.clear();
  m_assets.registerAsset({ .uuid = uuid, .type = AssetType::Audio, .path = "a.wav" });
  cache.update(m_assets);
  EXPECT_TRUE(clipOf(cache, uuid));
  EXPECT_EQ(gate.loads(), 1u);

  m_assets.clear();
  m_assets.registerAsset({ .uuid = uuid, .type = AssetType::Audio, .path = "b.wav" });
  cache.update(m_assets);
  EXPECT_FALSE(clipOf(cache, uuid));
  const auto replaced = loaded(cache, uuid);
  ASSERT_TRUE(replaced);
  EXPECT_EQ(replaced->frameCount(), 2u);

  m_assets.removeAsset(uuid);
  cache.update(m_assets);
  EXPECT_FALSE(cache.get(m_assets, uuid).has_value());

  m_assets.registerAsset({ .uuid = uuid, .type = AssetType::Texture, .path = "b.wav" });
  EXPECT_FALSE(cache.get(m_assets, uuid).has_value());
  EXPECT_FALSE(cache.isLoading());
}

TEST_F(AudioClipCacheTest, TheProjectsFileWinsOverTheBuiltInOne)
{
  std::filesystem::create_directories(m_directory / "project" / "assets");
  writeTone(m_directory / "project" / "assets" / "own.wav", 0.01f);

  std::vector<std::filesystem::path> asked;
  AudioClipCache cache([&asked](const std::filesystem::path& path) {
    asked.push_back(path);
    return AudioClipHandle{};
  });
  cache.setProjectRoot(m_directory / "project");

  EXPECT_FALSE(loaded(cache, record("assets/own.wav")));
  EXPECT_FALSE(loaded(cache, record("assets/missing.wav")));
  ASSERT_EQ(asked.size(), 2u);
  EXPECT_EQ(asked[0], m_directory / "project" / "assets" / "own.wav");
  EXPECT_EQ(asked[1], std::filesystem::path("assets/missing.wav"));
}

TEST_F(AudioClipCacheTest, ChangingTheProjectRootLoadsAgain)
{
  GatedLoader gate;
  gate.allow(100);
  AudioClipCache cache(gate.loader());
  const auto uuid = record("a.wav");
  cache.setProjectRoot(m_directory);
  ASSERT_TRUE(loaded(cache, uuid));

  cache.setProjectRoot(m_directory);
  EXPECT_TRUE(clipOf(cache, uuid));

  cache.setProjectRoot(m_directory / "other");
  EXPECT_FALSE(clipOf(cache, uuid));
  EXPECT_TRUE(loaded(cache, uuid));
  EXPECT_EQ(gate.loads(), 2u);
}

TEST_F(AudioClipCacheTest, LoadsANonAsciiPath)
{
  const std::filesystem::path name = pathFromUtf8("\xc3\xa9\xe4\xb8\x96.wav");
  writeTone(m_directory / name, 0.01f);
  AudioClipCache cache;
  cache.setProjectRoot(m_directory);

  EXPECT_TRUE(loaded(cache, record(utf8(name))));
}

TEST_F(AudioClipCacheTest, RefusesAPathThatClimbsOutOfTheProject)
{
  std::filesystem::create_directories(m_directory / "project");
  writeTone(m_directory / "outside.wav", 0.01f);
  writeTone(m_directory / "project" / "inside.wav", 0.01f);
  AudioClipCache cache;
  cache.setProjectRoot(m_directory / "project");

  EXPECT_TRUE(loaded(cache, record("inside.wav")));
  const auto outside = record("../outside.wav");
  EXPECT_FALSE(clipOf(cache, outside));
  EXPECT_FALSE(cache.isLoading());
}

TEST_F(AudioClipCacheTest, StoppingDropsTheQueue)
{
  GatedLoader gate;
  std::optional<AudioClipCache> cache(std::in_place, gate.loader());
  for (const char* path : { "a.wav", "b.wav", "c.wav" })
  {
    EXPECT_TRUE(cache->get(m_assets, record(path)).has_value());
  }

  ASSERT_TRUE(gate.waitForLoads(1));
  cache->stop();
  gate.allow(3);
  cache.reset();

  EXPECT_EQ(gate.loads(), 1u);
}

TEST_F(AudioClipCacheTest, EveryQueuedClipLoadsWhenNothingStopsIt)
{
  GatedLoader gate;
  AudioClipCache cache(gate.loader());
  const std::vector<uuids::uuid> queued{ record("a.wav"), record("b.wav"), record("c.wav") };
  for (const auto& uuid : queued)
  {
    EXPECT_FALSE(clipOf(cache, uuid));
  }

  gate.allow(3);
  for (const auto& uuid : queued)
  {
    EXPECT_TRUE(loaded(cache, uuid));
  }

  EXPECT_EQ(gate.loads(), 3u);
}
