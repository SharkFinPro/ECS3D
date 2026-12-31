#include <gtest/gtest.h>

#include <FrameBudget.h>

#include <algorithm>
#include <stdexcept>

namespace {
  class FrameBudgetTest : public testing::Test {
  protected:
    double m_now = 100.0;
    FrameBudget m_budget{ 1.0, [this] { return m_now; } };

    void spend(const double seconds)
    {
      m_budget.run([this, seconds] { m_now += seconds; });
    }
  };
}

TEST_F(FrameBudgetTest, IsSpentOnceTheRunsOfAFrameHaveUsedItsTime)
{
  m_budget.beginFrame(1.0);
  EXPECT_FALSE(m_budget.spent());

  spend(0.75);
  EXPECT_FALSE(m_budget.spent());

  // Time between the runs is not counted.
  m_now += 5.0;
  EXPECT_FALSE(m_budget.spent());

  spend(0.25);
  EXPECT_TRUE(m_budget.spent());
}

TEST_F(FrameBudgetTest, ReturnsWhatTheWorkReturns)
{
  EXPECT_EQ(m_budget.run([] { return 7; }), 7);
}

TEST_F(FrameBudgetTest, CountsWorkThatThrows)
{
  spend(0.5);

  EXPECT_THROW(m_budget.run([this] {
    m_now += 2.0;
    throw std::runtime_error("bad file");
  }), std::runtime_error);

  EXPECT_TRUE(m_budget.spent());

  // Completed runs outlast the frame.
  m_budget.beginFrame(1.0);
  EXPECT_EQ(m_budget.completed(), 2u);
}

TEST_F(FrameBudgetTest, ANewFrameStartsOverWithItsOwnTime)
{
  spend(2.0);
  ASSERT_TRUE(m_budget.spent());
  EXPECT_DOUBLE_EQ(m_budget.used(), 2.0);

  m_budget.beginFrame(3.0);
  EXPECT_DOUBLE_EQ(m_budget.used(), 0.0);

  spend(2.0);
  EXPECT_FALSE(m_budget.spent());
}

TEST(LoadBudgetTest, FillsWhatTheLastFrameLeftWithoutItsLoadingWithinBounds)
{
  // 18 ms of which 8 were loading.
  EXPECT_NEAR(loadBudgetSeconds(0.018, 0.008, 0.0, minLoadBudgetSeconds), 0.020, 1e-9);
  // A slow frame still loads some, a fast one not without end.
  EXPECT_DOUBLE_EQ(loadBudgetSeconds(0.100, 0.008, 0.0, minLoadBudgetSeconds), minLoadBudgetSeconds);
  EXPECT_DOUBLE_EQ(loadBudgetSeconds(0.002, 0.0, 0.0, minLoadBudgetSeconds), maxLoadBudgetSeconds);
}

TEST(LoadBudgetTest, ACoveredSceneHasAHigherFloor)
{
  EXPECT_DOUBLE_EQ(loadBudgetSeconds(0.100, 0.008, 0.0, coveredMinLoadBudgetSeconds), 0.015);
  EXPECT_DOUBLE_EQ(loadBudgetSeconds(0.002, 0.0, 0.0, coveredMinLoadBudgetSeconds), maxLoadBudgetSeconds);
}

TEST(LoadBudgetTest, AFrameLimitsWaitDoesNotHoldTheBudgetAtItsFloor)
{
  constexpr double period = 1.0 / 30.0;
  constexpr double work = 0.005;
  double budget = minLoadBudgetSeconds;

  for (int frame = 0; frame < 20; ++frame)
  {
    budget = loadBudgetSeconds(std::max(period, work + budget), budget, period, minLoadBudgetSeconds);
  }

  EXPECT_DOUBLE_EQ(budget, maxLoadBudgetSeconds);
}
