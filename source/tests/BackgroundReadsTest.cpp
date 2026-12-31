#include <gtest/gtest.h>

#include <BackgroundReads.h>
#include <Log.h>
#include <RingBufferSink.h>
#include <SharedAssetLoads.h>

#include <NewUuid.h>

#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {
  class BackgroundReadsTest : public testing::Test {
  protected:
    // Jobs run when the test says so.
    void ask(const uuids::uuid& uuid, const std::string& label, std::function<int()> read)
    {
      m_reads.request(uuid, label, std::move(read),
                      [this](auto job) { m_jobs.emplace_back(std::move(job)); });
    }

    void ask(const uuids::uuid& uuid, const std::string& label, const int file)
    {
      ask(uuid, label, [this, file] {
        ++m_readCount;
        return file;
      });
    }

    // The labels taken, at most limit of them.
    std::vector<std::string> take(const std::size_t limit = 100)
    {
      std::vector<std::string> taken;

      m_reads.takeFinished([&taken, limit] { return taken.size() >= limit; },
                           [&taken](const uuids::uuid&, const std::string& label, const auto& load) {
                             static_cast<void>(load());
                             taken.push_back(label);
                           });

      return taken;
    }

    BackgroundReads<int> m_reads;
    std::vector<std::function<void()>> m_jobs;
    int m_readCount = 0;
    const uuids::uuid m_first = newUuid();
    const uuids::uuid m_second = newUuid();
    const uuids::uuid m_third = newUuid();
  };
}

TEST_F(BackgroundReadsTest, FinishedReadsAreTakenInTheOrderAskedFor)
{
  ask(m_first, "a", 1);
  ask(m_second, "b", 2);
  m_jobs[1]();
  m_jobs[0]();

  EXPECT_EQ(take(), (std::vector<std::string>{ "a", "b" }));
  EXPECT_EQ(take(), std::vector<std::string>{});
}

TEST_F(BackgroundReadsTest, AnUnfinishedReadDoesNotHoldBackLaterOnes)
{
  ask(m_first, "a", 1);
  ask(m_second, "b", 2);
  m_jobs[1]();

  EXPECT_EQ(take(), std::vector<std::string>{ "b" });
  EXPECT_TRUE(m_reads.isPending(m_first));
  EXPECT_FALSE(m_reads.isPending(m_second));
}

TEST_F(BackgroundReadsTest, StopsWhenTheBudgetIsSpentAndGoesOnLater)
{
  ask(m_first, "a", 1);
  ask(m_second, "b", 2);
  m_jobs[0]();
  m_jobs[1]();

  EXPECT_EQ(take(1), std::vector<std::string>{ "a" });
  EXPECT_TRUE(m_reads.isPending(m_second));
  EXPECT_EQ(take(1), std::vector<std::string>{ "b" });
}

TEST_F(BackgroundReadsTest, AFailedReadThrowsItsReasonOnce)
{
  ask(m_first, "a", []() -> int { throw std::runtime_error("no such file"); });
  m_jobs[0]();

  std::vector<std::string> reasons;
  const auto collect = [&reasons](const uuids::uuid&, const std::string&, const auto& load) {
    try
    {
      static_cast<void>(load());
    }
    catch (const std::exception& e)
    {
      reasons.emplace_back(e.what());
    }
  };

  m_reads.takeFinished([] { return false; }, collect);
  m_reads.takeFinished([] { return false; }, collect);

  EXPECT_EQ(reasons, std::vector<std::string>{ "no such file" });
}

TEST_F(BackgroundReadsTest, ACancelledReadIsNeverRead)
{
  ask(m_first, "a", 1);
  m_reads.cancel();
  m_jobs[0]();

  EXPECT_EQ(m_readCount, 0);
  EXPECT_FALSE(m_reads.isPending(m_first));
  EXPECT_EQ(m_reads.total(), 0u);

  // Asked again, it is read.
  ask(m_first, "a", 1);
  m_jobs[1]();

  EXPECT_EQ(m_readCount, 1);
  EXPECT_EQ(take(), std::vector<std::string>{ "a" });
}

TEST_F(BackgroundReadsTest, AJobMayOutliveTheReads)
{
  std::vector<std::function<void()>> jobs;
  int reads = 0;

  {
    BackgroundReads<int> gone;
    gone.request(m_first, "a", [&reads] { return ++reads; },
                 [&jobs](auto job) { jobs.emplace_back(std::move(job)); });
  }

  ASSERT_EQ(jobs.size(), 1u);
  jobs[0]();

  EXPECT_EQ(reads, 0);
}

TEST_F(BackgroundReadsTest, CountsTheCurrentLoadAndStartsOverOnceItIsDone)
{
  ask(m_first, "a", 1);
  ask(m_second, "b", 2);
  EXPECT_EQ(m_reads.ready(), 0u);
  EXPECT_EQ(m_reads.total(), 2u);

  m_jobs[0]();
  take();
  EXPECT_EQ(m_reads.ready(), 1u);
  EXPECT_EQ(m_reads.total(), 2u);

  m_jobs[1]();
  take();
  EXPECT_EQ(m_reads.ready(), 2u);
  EXPECT_EQ(m_reads.total(), 2u);

  ask(m_third, "c", 3);
  EXPECT_EQ(m_reads.ready(), 0u);
  EXPECT_EQ(m_reads.total(), 1u);
}

TEST_F(BackgroundReadsTest, AUuidAlreadyPendingIsReadOnce)
{
  ask(m_first, "a", 1);
  ask(m_first, "a", 1);

  EXPECT_EQ(m_jobs.size(), 1u);
  EXPECT_EQ(m_reads.total(), 1u);
}

TEST_F(BackgroundReadsTest, TakenIntoSharedLoadsAModelIsNotLoadedTwiceAndAFailureIsLoggedOnce)
{
  const auto sink = std::make_shared<RingBufferSink>(100);
  Log::addSink(sink);

  SharedAssetLoads<int> loads;
  ask(m_first, "a", 1);
  ask(m_second, "b", []() -> int { throw std::runtime_error("no such file"); });

  // Loaded directly while its read is pending.
  const auto direct = loads.get("a", [] { return std::make_shared<int>(5); });
  m_jobs[0]();
  m_jobs[1]();

  int uploads = 0;
  m_reads.takeFinished([] { return false; },
                       [&loads, &uploads](const uuids::uuid&, const std::string& label, const auto& load) {
                         static_cast<void>(loads.get(label, [&uploads, &load] {
                           auto file = std::make_shared<int>(load());
                           ++uploads;
                           return file;
                         }));
                       });
  static_cast<void>(loads.get("b", [] { return std::make_shared<int>(2); }));

  Log::removeSink(sink);

  EXPECT_EQ(uploads, 0);
  EXPECT_EQ(loads.find("a"), direct);
  EXPECT_EQ(loads.find("b"), nullptr);
  EXPECT_EQ(sink->snapshot().size(), 1u);
}

TEST_F(BackgroundReadsTest, TakesWhatOtherThreadsRead)
{
  std::vector<std::thread> threads;

  for (int file = 0; file < 16; ++file)
  {
    m_reads.request(newUuid(), std::to_string(file), [file] { return file; },
                    [&threads](auto job) { threads.emplace_back(std::move(job)); });
  }

  int sum = 0;
  const auto add = [&sum](const uuids::uuid&, const std::string&, const auto& load) { sum += load(); };

  while (m_reads.ready() < m_reads.total())
  {
    m_reads.takeFinished([] { return false; }, add);
    std::this_thread::yield();
  }

  for (auto& thread : threads)
  {
    thread.join();
  }

  EXPECT_EQ(sum, 120);
}
