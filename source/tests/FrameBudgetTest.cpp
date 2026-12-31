#include <gtest/gtest.h>

#include <FrameBudget.h>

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
  m_budget.beginFrame();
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
  EXPECT_THROW(m_budget.run([this] {
    m_now += 2.0;
    throw std::runtime_error("bad file");
  }), std::runtime_error);

  EXPECT_TRUE(m_budget.spent());
}

TEST_F(FrameBudgetTest, ANewFrameStartsOver)
{
  spend(2.0);
  ASSERT_TRUE(m_budget.spent());

  m_budget.beginFrame();

  EXPECT_FALSE(m_budget.spent());
}
