#include <gtest/gtest.h>

#include <BackgroundReads.h>
#include <Log.h>
#include <RingBufferSink.h>
#include <SharedAssetLoads.h>

#include <NewUuid.h>

#include <atomic>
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
    // Reader jobs run when the test says so.
    void ask(const uuids::uuid& uuid, const std::string& label, std::function<int()> read)
    {
      m_reads.request(uuid, label, std::move(read), m_maxReaders,
                      [this](auto job) { m_jobs.emplace_back(std::move(job)); });
    }

    void ask(const uuids::uuid& uuid, const std::string& label, const int file)
    {
      ask(uuid, label, [this, file] {
        m_filesRead.push_back(file);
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
    std::vector<int> m_filesRead;
    std::size_t m_maxReaders = 1;
    const uuids::uuid m_first = newUuid();
    const uuids::uuid m_second = newUuid();
    const uuids::uuid m_third = newUuid();
  };
}

TEST_F(BackgroundReadsTest, FinishedReadsAreTakenInOrderAndAnUnfinishedOneHoldsNoneBack)
{
  m_maxReaders = 2;
  std::vector<std::string> meanwhile;

  // While the first reader is at a, the second reads b and c.
  ask(m_first, "a", [this, &meanwhile] {
    m_jobs[1]();
    meanwhile = take(1);
    return 1;
  });
  ask(m_second, "b", 2);
  ask(m_third, "c", 3);
  m_jobs[0]();

  EXPECT_EQ(meanwhile, std::vector<std::string>{ "b" });
  EXPECT_EQ(take(), (std::vector<std::string>{ "a", "c" }));
  EXPECT_EQ(take(), std::vector<std::string>{});
}

TEST_F(BackgroundReadsTest, FewReadersReadEverythingInTheOrderAskedFor)
{
  m_maxReaders = 2;

  for (int file = 0; file < 5; ++file)
  {
    ask(newUuid(), std::to_string(file), file);
  }

  ASSERT_EQ(m_jobs.size(), 2u);
  m_jobs[0]();
  m_jobs[1]();
  EXPECT_EQ(m_filesRead, (std::vector<int>{ 0, 1, 2, 3, 4 }));

  // Both have ended, so the next request starts one.
  ask(newUuid(), "5", 5);
  ASSERT_EQ(m_jobs.size(), 3u);
  m_jobs[2]();
  EXPECT_EQ(m_filesRead.back(), 5);
}

TEST_F(BackgroundReadsTest, StopsWhenTheBudgetIsSpentAndGoesOnLater)
{
  ask(m_first, "a", 1);
  ask(m_second, "b", 2);
  m_jobs[0]();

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

TEST_F(BackgroundReadsTest, ACancelledReadIsNeverReadAndTheNextLoadIsRead)
{
  ask(m_first, "a", 1);
  m_reads.cancel();
  m_jobs[0]();

  EXPECT_TRUE(m_filesRead.empty());
  EXPECT_FALSE(m_reads.isPending(m_first));
  EXPECT_EQ(m_reads.total(), 0u);

  // Asked again, it is read.
  ask(m_first, "a", 1);
  ASSERT_EQ(m_jobs.size(), 2u);
  m_jobs[1]();

  EXPECT_EQ(take(), std::vector<std::string>{ "a" });
}

TEST_F(BackgroundReadsTest, AReaderBusyAtACancelReadsTheNextLoad)
{
  ask(m_first, "a", [this] {
    m_reads.cancel();
    ask(m_third, "c", 3);
    return 1;
  });
  ask(m_second, "b", 2);
  m_jobs[0]();

  EXPECT_EQ(m_jobs.size(), 1u);
  EXPECT_EQ(m_filesRead, std::vector<int>{ 3 });
  EXPECT_EQ(take(), std::vector<std::string>{ "c" });
}

TEST_F(BackgroundReadsTest, AJobThatRunsAtOnceReadsBeforeTheRequestReturns)
{
  m_reads.request(m_first, "a", [] { return 1; }, 1, [](auto job) { job(); });

  EXPECT_EQ(take(), std::vector<std::string>{ "a" });
}

TEST_F(BackgroundReadsTest, AJobMayOutliveTheReads)
{
  std::vector<std::function<void()>> jobs;
  int reads = 0;

  {
    BackgroundReads<int> gone;
    gone.request(m_first, "a", [&reads] { return ++reads; }, 1,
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
  take(1);
  EXPECT_EQ(m_reads.ready(), 1u);
  EXPECT_EQ(m_reads.total(), 2u);

  take();
  EXPECT_EQ(m_reads.ready(), 2u);
  EXPECT_EQ(m_reads.total(), 2u);

  ask(m_third, "c", 3);
  EXPECT_EQ(m_reads.ready(), 0u);
  EXPECT_EQ(m_reads.total(), 1u);
}

TEST_F(BackgroundReadsTest, ATakeMayAskForTheSameUuidAgain)
{
  ask(m_first, "a", 1);
  m_jobs[0]();

  std::vector<std::string> taken;
  m_reads.takeFinished([] { return false; },
                       [this, &taken](const uuids::uuid& uuid, const std::string& label, const auto& load) {
                         static_cast<void>(load());
                         taken.push_back(label);
                         ask(uuid, "again", 2);
                       });

  // The only read was taken, yet the new one goes on with the same load.
  EXPECT_EQ(taken, std::vector<std::string>{ "a" });
  EXPECT_TRUE(m_reads.isPending(m_first));
  EXPECT_EQ(m_reads.ready(), 1u);
  EXPECT_EQ(m_reads.total(), 2u);

  ASSERT_EQ(m_jobs.size(), 2u);
  m_jobs[1]();

  EXPECT_EQ(take(), std::vector<std::string>{ "again" });
  EXPECT_EQ(m_filesRead, (std::vector<int>{ 1, 2 }));

  // Outside a take, an empty queue starts a new load.
  ask(m_second, "b", 3);
  EXPECT_EQ(m_reads.total(), 1u);
}

TEST_F(BackgroundReadsTest, AfterATakeThatThrewAnEmptyQueueStartsANewLoad)
{
  ask(m_first, "a", 1);
  m_jobs[0]();

  EXPECT_THROW(m_reads.takeFinished([] { return false; },
                                    [](const uuids::uuid&, const std::string&, const auto&) {
                                      throw std::runtime_error("no room");
                                    }),
               std::runtime_error);

  ask(m_second, "b", 2);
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

TEST_F(BackgroundReadsTest, WithRealThreadsEveryRequestIsReadOnceByAtMostTheReadersAllowed)
{
  constexpr int count = 2000;
  constexpr int maxReaders = 4;
  std::vector<std::atomic<int>> timesRead(count);
  std::atomic<int> reading{ 0 };
  std::atomic<int> mostReading{ 0 };
  std::vector<std::thread> threads;

  int sum = 0;
  const auto add = [&sum](const uuids::uuid&, const std::string&, const auto& load) { sum += load(); };

  for (int file = 0; file < count; ++file)
  {
    m_reads.request(newUuid(), std::to_string(file), [&timesRead, &reading, &mostReading, file] {
      const int now = ++reading;
      int most = mostReading.load();

      while (now > most && !mostReading.compare_exchange_weak(most, now))
      {
      }

      ++timesRead[file];
      --reading;
      return file;
    }, maxReaders, [&threads](auto job) { threads.emplace_back(std::move(job)); });

    // Lets the readers run dry now and then, so requests meet readers that are ending.
    if (file % 7 == 0)
    {
      std::this_thread::yield();
      m_reads.takeFinished([] { return false; }, add);
    }
  }

  for (auto& thread : threads)
  {
    thread.join();
  }

  m_reads.takeFinished([] { return false; }, add);

  EXPECT_EQ(m_reads.ready(), m_reads.total());
  EXPECT_EQ(sum, count * (count - 1) / 2);
  EXPECT_LE(mostReading.load(), maxReaders);

  for (const auto& times : timesRead)
  {
    EXPECT_EQ(times.load(), 1);
  }
}
