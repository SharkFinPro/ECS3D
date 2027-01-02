#include <gtest/gtest.h>

#include "ModelThumbnailFixtures.h"

namespace {
  using modelThumbnailFixtures::TestMesh;
}

TEST(ModelThumbnailLong, AMeshThatOverdrawsThePictureWithoutEndIsGivenUp)
{
  TestMesh mesh;
  mesh.positions = { { -1, -1, 0 }, { 1, -1, 0 }, { 0, 1, 0 } };
  const auto repeat = [&mesh](const int times) {
    mesh.indices.clear();
    for (int i = 0; i < times; ++i)
    {
      mesh.indices.insert(mesh.indices.end(), { 0, 1, 2 });
    }
    return mesh.draw();
  };

  EXPECT_TRUE(repeat(200));
  EXPECT_FALSE(repeat(3000));
}
