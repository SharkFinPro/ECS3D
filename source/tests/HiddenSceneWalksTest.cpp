#include <gtest/gtest.h>

#include <HiddenSceneWalks.h>
#include <SceneLoading.h>

namespace {
  constexpr AssetLoadStatus pending{ 1, 2, true };
  constexpr AssetLoadStatus done{ 2, 2, true };

  int walksIn(HiddenSceneWalks& walks, const int frames, const bool covered, const AssetLoadStatus& assets)
  {
    int count = 0;

    for (int frame = 0; frame < frames; ++frame)
    {
      count += walks.due(covered, assets) ? 1 : 0;
    }

    return count;
  }
}

TEST(HiddenSceneWalksTest, ACoveredSceneStillLoadingIsWalkedEveryEighthFrame)
{
  HiddenSceneWalks walks;

  for (int frame = 0; frame < 24; ++frame)
  {
    EXPECT_EQ(walks.due(true, pending), frame % 8 == 0) << "frame " << frame;
  }
}

TEST(HiddenSceneWalksTest, AnUncoveredOrIdleSceneIsWalkedEveryFrame)
{
  HiddenSceneWalks walks;

  EXPECT_EQ(walksIn(walks, 10, false, pending), 10);
  EXPECT_EQ(walksIn(walks, 10, true, done), 10);
  EXPECT_EQ(walksIn(walks, 10, true, {}), 10);
}

TEST(HiddenSceneWalksTest, TheCountStartsOverOnceItNoLongerApplies)
{
  for (const bool covered : { false, true })
  {
    HiddenSceneWalks walks;
    ASSERT_EQ(walksIn(walks, 3, true, pending), 1);

    EXPECT_TRUE(walks.due(covered, covered ? done : pending));

    EXPECT_TRUE(walks.due(true, pending));
    EXPECT_FALSE(walks.due(true, pending));
  }
}

TEST(HiddenSceneWalksTest, OnlyAFrameThatWalkedReportsSettledAssets)
{
  HiddenSceneWalks walks;

  ASSERT_TRUE(walks.due(true, pending));
  EXPECT_TRUE(walks.reported(pending).settled);
  EXPECT_FALSE(walks.reported({ 1, 2, false }).settled);

  ASSERT_FALSE(walks.due(true, pending));
  const auto skipped = walks.reported({ 1, 2, true, 5 });
  EXPECT_FALSE(skipped.settled);
  EXPECT_EQ(skipped.ready, 1u);
  EXPECT_EQ(skipped.total, 2u);
  EXPECT_EQ(skipped.completed, 5u);
}

TEST(HiddenSceneWalksTest, TheLoadingGateLiftsOnlyOnceNoLoadIsPending)
{
  HiddenSceneWalks walks;
  LoadingGate gate([] { return 0.0; });
  gate.begin();
  gate.snapshotApplied({});

  const auto frame = [&](const AssetLoadStatus& assets) {
    static_cast<void>(walks.due(gate.covering(), assets));
    return gate.update({ true, 1.0f, false, walks.reported(assets) });
  };

  // The cache has nothing left out on any of these, so only the walks hold the screen.
  for (int i = 0; i < 20; ++i)
  {
    EXPECT_EQ(frame(pending), LoadingGate::Event::none) << "frame " << i;
  }

  EXPECT_EQ(frame(done), LoadingGate::Event::none);
  EXPECT_EQ(frame(done), LoadingGate::Event::loaded);
}
