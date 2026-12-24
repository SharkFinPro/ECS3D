#include <gtest/gtest.h>

#include "ThumbnailTestHelpers.h"
#include "ThumbnailWorker.h"
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace thumbnail;
using namespace thumbnailTest;

namespace
{
  // Records the order of the makes. "gate" blocks, "throw" and "memory" throw, "nothing" fails.
  struct FakeMaker
  {
    Gate gate;
    std::mutex mutex;
    std::vector<std::string> made;

    std::optional<CellImage> operator()(const std::filesystem::path& file)
    {
      const std::string name = file.filename().string();
      {
        const std::lock_guard lock(mutex);
        made.push_back(name);
      }

      if (name == "gate")
      {
        gate.pass();
      }
      if (name == "throw")
      {
        throw std::runtime_error("broken");
      }
      if (name == "memory")
      {
        throw std::bad_alloc();
      }
      if (name == "nothing")
      {
        return std::nullopt;
      }

      return solidCell(1);
    }

    ThumbnailWorker::Maker function()
    {
      return [this](const std::filesystem::path& file) { return (*this)(file); };
    }
  };

  class ThumbnailWorkerFileTest : public TempFolderTest
  {
  };
}

TEST(ThumbnailWorker, MakesTheNewestRequestFirstAndEachIdOnce)
{
  FakeMaker maker;
  ThumbnailWorker worker(maker.function(), 1);
  worker.request("gate", "gate");
  maker.gate.waitForArrivals(1);

  worker.request("a", "a");
  worker.request("b", "b");
  worker.request("c", "c");
  worker.request("a", "a");
  worker.request("gate", "gate");

  // Collecting does not wait for the maker that is running.
  EXPECT_TRUE(worker.collect().empty());

  maker.gate.open();
  worker.waitUntilIdle();

  EXPECT_EQ(maker.made, (std::vector<std::string>{ "gate", "a", "c", "b" }));
  EXPECT_EQ(worker.collect().size(), 4u);
  EXPECT_TRUE(worker.collect().empty());
}

TEST(ThumbnailWorker, DropsWhatIsNoLongerWanted)
{
  FakeMaker maker;
  ThumbnailWorker worker(maker.function(), 1);
  worker.request("gate", "gate");
  maker.gate.waitForArrivals(1);

  worker.request("kept", "kept");
  worker.request("scrolled", "scrolled");
  worker.request("removed", "removed");
  worker.cancel("removed");
  worker.keepOnly({ "kept" });
  worker.cancel("gate");

  maker.gate.open();
  worker.waitUntilIdle();

  EXPECT_EQ(maker.made, (std::vector<std::string>{ "gate", "kept" }));
  const auto results = worker.collect();
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results[0].id, "kept");
}

TEST_F(ThumbnailWorkerFileTest, AFailureIsNotRetriedUntilTheFileChanges)
{
  FakeMaker maker;
  ThumbnailWorker worker(maker.function(), 1);
  for (const std::string name : { "throw", "memory", "nothing", "good" })
  {
    std::ofstream(root / name) << "x";
    worker.request(name, root / name);
  }
  worker.waitUntilIdle();

  const auto results = worker.collect();
  ASSERT_EQ(results.size(), 4u);
  EXPECT_EQ(std::count_if(results.begin(), results.end(), [](const auto& result) { return !result.image; }), 3);

  worker.request("memory", root / "memory");
  worker.waitUntilIdle();
  EXPECT_EQ(maker.made.size(), 4u);

  std::ofstream(root / "memory") << "longer";
  worker.request("memory", root / "memory");
  worker.waitUntilIdle();
  EXPECT_EQ(maker.made.size(), 5u);
}

TEST(ThumbnailWorker, StoppingDropsTheQueue)
{
  FakeMaker maker;
  {
    ThumbnailWorker worker(maker.function(), 1);
    worker.request("queued", "queued");
    worker.waitUntilIdle();
    worker.request("gate", "gate");
    maker.gate.waitForArrivals(1);
    for (int i = 0; i < 100; ++i)
    {
      worker.request(std::to_string(i), std::to_string(i));
    }

    worker.beginStop();
    maker.gate.open();
  }

  EXPECT_EQ(maker.made, (std::vector<std::string>{ "queued", "gate" }));
}
