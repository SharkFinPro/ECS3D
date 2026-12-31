#include <gtest/gtest.h>

#include "ComponentSnapshot.h"
#include "objects/Object.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/StaticMeshCollider.h"

#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace {
  // A flat grid of cells * cells * 2 triangles.
  bool setGrid(StaticMeshCollider& collider, const uint32_t cells, const float spacing)
  {
    std::vector<glm::vec3> positions;
    std::vector<uint32_t> indices;

    for (uint32_t z = 0; z <= cells; ++z)
    {
      for (uint32_t x = 0; x <= cells; ++x)
      {
        positions.emplace_back(static_cast<float>(x) * spacing, 0.0f, static_cast<float>(z) * spacing);
      }
    }

    for (uint32_t z = 0; z < cells; ++z)
    {
      for (uint32_t x = 0; x < cells; ++x)
      {
        const uint32_t a = z * (cells + 1) + x;
        const uint32_t b = a + cells + 1;
        indices.insert(indices.end(), { a, b, a + 1, a + 1, b, b + 1 });
      }
    }

    return collider.setMesh(std::move(positions), std::move(indices));
  }
}

TEST(ComponentSnapshot, FullIsWhatSerializeGave)
{
  StaticMeshCollider empty;
  EXPECT_EQ(ComponentSnapshot(empty).full(), empty.serialize());

  StaticMeshCollider mesh;
  ASSERT_TRUE(setGrid(mesh, 4, 1.0f));
  const ComponentSnapshot before(mesh);
  const auto serialized = mesh.serialize();

  ASSERT_TRUE(setGrid(mesh, 5, 1.0f));
  mesh.setLayer(3);

  EXPECT_EQ(before.full(), serialized);

  BoxCollider box;
  EXPECT_EQ(ComponentSnapshot(box).full(), box.serialize());
  EXPECT_EQ(ComponentSnapshot(box).comparable(), box.serialize());
}

TEST(ComponentSnapshot, ComparableDiffersExactlyWhereTheStateDoesAndHoldsNoText)
{
  StaticMeshCollider first;
  StaticMeshCollider second;
  ASSERT_TRUE(setGrid(first, 40, 1.0f));
  ASSERT_TRUE(setGrid(second, 40, 1.0f));

  const ComponentSnapshot before(first);
  EXPECT_EQ(before.comparable(), ComponentSnapshot(second).comparable());
  EXPECT_LT(before.comparable().dump().size(), 1000u);
  EXPECT_GT(before.full().dump().size(), 10000u);

  ASSERT_TRUE(setGrid(first, 40, 2.0f));
  const ComponentSnapshot after(first);

  EXPECT_NE(before.comparable().at("mesh"), after.comparable().at("mesh"));
  EXPECT_EQ(before.comparable().at("triangleCount"), after.comparable().at("triangleCount"));
}

// What the Inspector does for a selected component every frame, for a 100,000 triangle mesh.
TEST(ComponentSnapshot, DISABLED_Benchmark)
{
  StaticMeshCollider collider;
  ASSERT_TRUE(setGrid(collider, 224, 1.0f));
  static_cast<void>(collider.serialize());

  constexpr int frames = 100;
  const auto time = [](const char* name, const auto& frame) {
    std::size_t total = 0;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < frames; ++i)
    {
      total += frame();
    }
    const std::chrono::duration<double, std::milli> taken = std::chrono::steady_clock::now() - start;
    std::printf("%s: %.4f ms a frame\n", name, taken.count() / frames);
    EXPECT_GT(total, 0u);
  };

  std::printf("%zu triangles\n", collider.getMesh()->triangleCount());
  time("single, serialize().dump()", [&] { return collider.serialize().dump().size(); });
  time("single, snapshot", [&] { return ComponentSnapshot(collider).comparable().size(); });
  time("multi of 2, serialize()", [&] {
    const std::vector<nlohmann::json> forms{ collider.serialize(), collider.serialize() };
    return forms[0] == forms[1] ? forms.size() : std::size_t{ 1 };
  });
  time("multi of 2, snapshot", [&] {
    const std::vector<nlohmann::json> forms{ ComponentSnapshot(collider).comparable(),
                                             ComponentSnapshot(collider).comparable() };
    return forms[0] == forms[1] ? forms.size() : std::size_t{ 1 };
  });
}
