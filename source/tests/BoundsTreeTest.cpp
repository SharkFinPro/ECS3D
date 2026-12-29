#include <gtest/gtest.h>

#include "queries/BoundsTree.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cstdint>
#include <map>
#include <random>
#include <utility>
#include <vector>

namespace {
  std::mt19937 engine{ 11 };

  float between(const float low, const float high)
  {
    return low + (high - low) * static_cast<float>(engine() % 100000u) / 100000.0f;
  }

  glm::vec3 point()
  {
    const float x = between(-50.0f, 50.0f);
    const float y = between(-50.0f, 50.0f);
    const float z = between(-50.0f, 50.0f);
    return { x, y, z };
  }

  Bounds cube(const glm::vec3& center, const float half = 1.0f)
  {
    return { center - glm::vec3(half), center + glm::vec3(half) };
  }

  std::vector<uint32_t> itemsOf(const std::vector<BoundsTree::Found>& found)
  {
    std::vector<uint32_t> items;
    for (const auto& [item, entry] : found)
    {
      items.push_back(item);
    }
    std::ranges::sort(items);
    return items;
  }

  // The tree's padding is small beside these boxes' spacing, so it may add a near miss but must lose nothing.
  void expectHoldsSphereHits(const BoundsTree& tree, const std::map<uint32_t, Bounds>& held,
                             const glm::vec3& center, const float radius)
  {
    std::vector<BoundsTree::Found> found;
    tree.nearSphere(center, radius, found);
    const auto items = itemsOf(found);

    for (const auto& [item, bounds] : held)
    {
      const glm::vec3 offset = center - glm::clamp(center, bounds.min, bounds.max);
      if (glm::dot(offset, offset) <= radius * radius)
      {
        ASSERT_TRUE(std::ranges::binary_search(items, item)) << "lost item " << item;
      }
    }

    for (const uint32_t item : items)
    {
      ASSERT_TRUE(held.contains(item)) << "erased item " << item;
    }
    ASSERT_EQ(std::ranges::adjacent_find(items), items.end());
  }
}

TEST(BoundsTreeTest, KeepsEveryHeldBoxReachableThroughSetsMovesErasesAndRebuilds)
{
  BoundsTree tree;
  std::map<uint32_t, Bounds> held;

  for (int step = 0; step < 4000; ++step)
  {
    const uint32_t item = engine() % 200u;
    const uint32_t kind = engine() % 8u;
    if (kind == 0)
    {
      tree.erase(item);
      held.erase(item);
    }
    else if (kind == 1 && step % 50 == 0)
    {
      tree.build(std::vector<std::pair<uint32_t, Bounds>>(held.begin(), held.end()));
    }
    else
    {
      // Small moves stay under the parent, big ones are taken out and put back.
      const bool nudge = kind < 4 && held.contains(item);
      const glm::vec3 center = nudge ? held[item].min + glm::vec3(1.01f) : point();
      held[item] = cube(center);
      tree.set(item, held[item]);
    }

    if (step % 20 == 0)
    {
      ASSERT_NO_FATAL_FAILURE(expectHoldsSphereHits(tree, held, point(), between(0.0f, 60.0f)));
    }
  }
}

TEST(BoundsTreeTest, StaysWalkableWithEveryBoxOnOneSpotOrInALine)
{
  BoundsTree tree;
  std::map<uint32_t, Bounds> held;
  for (uint32_t item = 0; item < 3000; ++item)
  {
    held[item] = cube(glm::vec3(item < 1500 ? 0.0f : static_cast<float>(item)));
    tree.set(item, held[item]);
  }

  ASSERT_NO_FATAL_FAILURE(expectHoldsSphereHits(tree, held, glm::vec3(0), 2.0f));
  ASSERT_NO_FATAL_FAILURE(expectHoldsSphereHits(tree, held, glm::vec3(2000.0f), 5.0f));
}

TEST(BoundsTreeTest, RebuildsOnlyAFewLeavesPerBoxAddedInSpatialOrder)
{
  constexpr uint32_t count = 4096;

  // One line, and rows of a grid.
  for (const uint32_t row : { count, 64u })
  {
    SCOPED_TRACE(row);
    BoundsTree tree;
    std::map<uint32_t, Bounds> held;
    for (uint32_t item = 0; item < count; ++item)
    {
      held[item] = cube({ static_cast<float>(item % row) * 3.0f, 0.0f, static_cast<float>(item / row) * 3.0f });
      tree.set(item, held[item]);
    }

    EXPECT_GT(tree.rebuiltLeaves(), 0u);
    EXPECT_LT(tree.rebuiltLeaves(), 12u * count);
    ASSERT_NO_FATAL_FAILURE(expectHoldsSphereHits(tree, held, held[count / 2].min, 20.0f));
  }
}

TEST(BoundsTreeTest, AlongRayReportsWhereABoxIsEntered)
{
  BoundsTree tree;
  tree.set(3, cube({ 10.0f, 0.0f, 0.0f }));
  tree.set(5, cube({ 0.0f, 10.0f, 0.0f }));

  std::vector<BoundsTree::Found> found;
  tree.alongRay(glm::vec3(0), { 1.0f, 0.0f, 0.0f }, 100.0f, found);
  ASSERT_EQ(itemsOf(found), std::vector<uint32_t>{ 3 });
  EXPECT_LE(found[0].entry, 9.0f);
  EXPECT_GT(found[0].entry, 8.9f);

  found.clear();
  tree.alongRay(glm::vec3(0), { 1.0f, 0.0f, 0.0f }, 8.0f, found);
  EXPECT_TRUE(found.empty());

  // Starting inside, and with two direction components zero.
  tree.alongRay({ 10.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, -1.0f }, 1.0f, found);
  ASSERT_EQ(itemsOf(found), std::vector<uint32_t>{ 3 });
  EXPECT_EQ(found[0].entry, 0.0f);
}
