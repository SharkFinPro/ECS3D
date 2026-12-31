#include <gtest/gtest.h>

#include "ModelThumbnail.h"
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <map>
#include <optional>
#include <utility>
#include <vector>

using thumbnail::drawModelThumbnail;
using thumbnail::RgbaImage;

namespace
{
  struct TestMesh
  {
    std::vector<glm::vec3> positions;
    std::vector<glm::vec3> normals;
    std::vector<std::uint32_t> indices;

    void quad(const std::array<glm::vec3, 4>& corners, const glm::vec3& normal)
    {
      const auto first = static_cast<std::uint32_t>(positions.size());
      positions.insert(positions.end(), corners.begin(), corners.end());
      normals.insert(normals.end(), 4, normal);
      for (const std::uint32_t offset : { 0u, 1u, 2u, 0u, 2u, 3u })
      {
        indices.push_back(first + offset);
      }
    }

    [[nodiscard]] std::optional<RgbaImage> draw() const
    {
      return drawModelThumbnail(positions, normals, indices);
    }
  };

  TestMesh cube(const float side = 1.0f, const glm::vec3 offset = glm::vec3(0.0f))
  {
    TestMesh mesh;
    for (int axis = 0; axis < 3; ++axis)
    {
      for (const float sign : { -1.0f, 1.0f })
      {
        glm::vec3 normal(0.0f);
        normal[axis] = sign;
        glm::vec3 across(0.0f);
        across[(axis + 1) % 3] = 1.0f;
        const glm::vec3 along = glm::cross(normal, across);
        const auto at = [&](const float a, const float b) {
          return offset + (normal + a * across + b * along) * side;
        };
        mesh.quad({ at(-1, -1), at(1, -1), at(1, 1), at(-1, 1) }, normal);
      }
    }
    return mesh;
  }

  int alphaAt(const RgbaImage& image, const std::uint32_t x, const std::uint32_t y)
  {
    return image.pixels[(static_cast<std::size_t>(y) * image.width + x) * 4 + 3];
  }

  int shadeAt(const RgbaImage& image, const std::uint32_t x, const std::uint32_t y)
  {
    return image.pixels[(static_cast<std::size_t>(y) * image.width + x) * 4];
  }

  std::size_t opaquePixels(const RgbaImage& image)
  {
    std::size_t count = 0;
    for (std::size_t i = 3; i < image.pixels.size(); i += 4)
    {
      count += image.pixels[i] > 127 ? 1 : 0;
    }
    return count;
  }

  double meanDifference(const RgbaImage& a, const RgbaImage& b)
  {
    double total = 0.0;
    for (std::size_t i = 0; i < a.pixels.size(); ++i)
    {
      total += std::abs(a.pixels[i] - b.pixels[i]);
    }
    return total / static_cast<double>(a.pixels.size());
  }

  // Quads that face the default view, at a depth toward the camera.
  void facingQuad(TestMesh& mesh, const float half, const float depth, const glm::vec3& normal)
  {
    const glm::vec3 toCamera = glm::normalize(glm::vec3(0.6409f, 0.4226f, 0.6409f));
    const glm::vec3 right = glm::normalize(glm::cross(-toCamera, glm::vec3(0, 1, 0)));
    const glm::vec3 up = glm::cross(right, -toCamera);
    const auto at = [&](const float a, const float b) { return (a * right + b * up) * half + toCamera * depth; };
    mesh.quad({ at(-1, -1), at(1, -1), at(1, 1), at(-1, 1) }, normal);
  }
}

TEST(ModelThumbnail, ACubeIsCenteredOnATransparentBackgroundWithThreeShades)
{
  const auto image = cube().draw();

  ASSERT_TRUE(image);
  ASSERT_EQ(image->width, 128u);
  ASSERT_EQ(image->height, 128u);
  EXPECT_EQ(alphaAt(*image, 0, 0), 0);
  EXPECT_EQ(alphaAt(*image, 127, 0), 0);
  EXPECT_EQ(alphaAt(*image, 0, 127), 0);
  EXPECT_EQ(alphaAt(*image, 127, 127), 0);
  EXPECT_EQ(alphaAt(*image, 64, 64), 255);

  std::uint32_t low = 128;
  std::uint32_t high = 0;
  std::uint32_t left = 128;
  std::uint32_t right = 0;
  std::map<int, int> shades;
  for (std::uint32_t y = 0; y < 128; ++y)
  {
    for (std::uint32_t x = 0; x < 128; ++x)
    {
      if (alphaAt(*image, x, y) == 255)
      {
        ++shades[shadeAt(*image, x, y)];
      }
      if (alphaAt(*image, x, y) > 0)
      {
        low = std::min(low, y);
        high = std::max(high, y);
        left = std::min(left, x);
        right = std::max(right, x);
      }
    }
  }
  EXPECT_NEAR(static_cast<double>(low), 127.0 - high, 1.0);
  EXPECT_NEAR(static_cast<double>(left), 127.0 - right, 1.0);
  EXPECT_LT(low, 10u);

  std::vector<int> faces;
  for (const auto& [shade, count] : shades)
  {
    if (count > 500 && (faces.empty() || shade - faces.back() > 25))
    {
      faces.push_back(shade);
    }
  }
  EXPECT_GE(faces.size(), 3u);
}

TEST(ModelThumbnail, NearerGeometryHidesFartherInEitherOrder)
{
  const glm::vec3 farNormal(0.0f, 1.0f, 0.0f);
  const glm::vec3 nearNormal(1.0f, 0.0f, 0.0f);
  TestMesh farFirst;
  facingQuad(farFirst, 2.0f, 0.0f, farNormal);
  facingQuad(farFirst, 1.0f, 1.0f, nearNormal);
  TestMesh nearFirst;
  facingQuad(nearFirst, 1.0f, 1.0f, nearNormal);
  facingQuad(nearFirst, 2.0f, 0.0f, farNormal);

  const auto a = farFirst.draw();
  const auto b = nearFirst.draw();

  ASSERT_TRUE(a);
  ASSERT_TRUE(b);
  EXPECT_EQ(a->pixels, b->pixels);
  // The corner of the big quad shows the far shade, the middle the near one.
  EXPECT_GT(std::abs(shadeAt(*a, 64, 64) - shadeAt(*a, 10, 10)), 40);
}

TEST(ModelThumbnail, PositionAndScaleDoNotChangeThePicture)
{
  const auto base = cube().draw();
  ASSERT_TRUE(base);

  for (const auto& mesh : { cube(1.0f, { 40.0f, -25.0f, 13.0f }), cube(1e30f), cube(1e-30f) })
  {
    const auto other = mesh.draw();
    ASSERT_TRUE(other);
    EXPECT_LT(meanDifference(*base, *other), 1.0);
  }
}

TEST(ModelThumbnail, BothSidesAreLit)
{
  TestMesh mesh = cube();
  const auto base = mesh.draw();
  for (std::size_t i = 0; i < mesh.indices.size(); i += 3)
  {
    std::swap(mesh.indices[i + 1], mesh.indices[i + 2]);
  }
  for (auto& normal : mesh.normals)
  {
    normal = -normal;
  }
  const auto reversed = mesh.draw();
  mesh.normals.clear();
  const auto reversedFaces = mesh.draw();

  ASSERT_TRUE(base);
  ASSERT_TRUE(reversed);
  ASSERT_TRUE(reversedFaces);
  EXPECT_GT(shadeAt(*base, 64, 100), 50);
  EXPECT_LT(meanDifference(*base, *reversed), 1.0);
  EXPECT_LT(meanDifference(*base, *reversedFaces), 1.0);
}

TEST(ModelThumbnail, BadTrianglesAreSkipped)
{
  TestMesh mesh = cube();
  const auto base = mesh.draw();
  const auto count = static_cast<std::uint32_t>(mesh.positions.size());
  mesh.positions.emplace_back(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f);
  mesh.positions.emplace_back(0.0f, std::numeric_limits<float>::infinity(), 0.0f);
  // In general position, so the infinity gives an infinite area and not a NaN one.
  mesh.positions.emplace_back(1.0f, 2.0f, 3.0f);
  mesh.positions.emplace_back(4.0f, 5.0f, 7.0f);
  mesh.indices.insert(mesh.indices.end(), { 0, 1, count });
  mesh.indices.insert(mesh.indices.end(), { count + 2, count + 3, count + 1 });
  mesh.indices.insert(mesh.indices.end(), { 100000, 1, 2 });
  // Two left over make no triangle.
  mesh.indices.insert(mesh.indices.end(), { 1, 2 });

  const auto with = mesh.draw();

  ASSERT_TRUE(base);
  ASSERT_TRUE(with);
  EXPECT_EQ(with->pixels, base->pixels);
}

TEST(ModelThumbnail, NothingToDrawGivesNothing)
{
  EXPECT_TRUE(cube().draw());

  const std::vector<glm::vec3> line{ { 0, 0, 0 }, { 1, 1, 1 }, { 2, 2, 2 } };
  const std::vector<glm::vec3> point(3, glm::vec3(1.0f));
  const std::vector<glm::vec3> broken(3, glm::vec3(std::numeric_limits<float>::quiet_NaN()));
  const std::vector<std::uint32_t> triangle{ 0, 1, 2 };

  EXPECT_FALSE(drawModelThumbnail({}, {}, {}));
  EXPECT_FALSE(drawModelThumbnail({}, {}, triangle));
  EXPECT_FALSE(drawModelThumbnail(line, {}, triangle));
  EXPECT_FALSE(drawModelThumbnail(point, {}, triangle));
  EXPECT_FALSE(drawModelThumbnail(broken, {}, triangle));
}

TEST(ModelThumbnail, AVertexWithoutAUsableNormalTakesItsFaces)
{
  TestMesh mesh = cube();
  const auto base = mesh.draw();
  ASSERT_TRUE(base);

  const auto same = [&](const std::vector<glm::vec3>& normals) {
    const auto other = drawModelThumbnail(mesh.positions, normals, mesh.indices);
    ASSERT_TRUE(other);
    EXPECT_LT(meanDifference(*base, *other), 0.5);
  };
  same({});
  same(std::vector<glm::vec3>(mesh.positions.size(), glm::vec3(0.0f)));
  same(std::vector<glm::vec3>(mesh.positions.size(), glm::vec3(std::numeric_limits<float>::quiet_NaN())));
  same({ mesh.normals.begin(), mesh.normals.begin() + 5 });

  // The control: usable normals are what shades the picture.
  const auto other = drawModelThumbnail(mesh.positions,
                                        std::vector<glm::vec3>(mesh.positions.size(), { 0.0f, 1.0f, 0.0f }),
                                        mesh.indices);
  ASSERT_TRUE(other);
  EXPECT_GT(meanDifference(*base, *other), 5.0);
}

TEST(ModelThumbnail, AFlatCardSeenEdgeOnFromTheFrontRightIsStillShown)
{
  TestMesh card;
  card.quad({ glm::vec3(0, 0, 0), glm::vec3(1, 0, 1), glm::vec3(1, 1, 1), glm::vec3(0, 1, 0) }, { 1, 0, -1 });
  TestMesh ground;
  ground.quad({ glm::vec3(0, 0, 0), glm::vec3(0, 0, 1), glm::vec3(1, 0, 1), glm::vec3(1, 0, 0) }, { 0, 1, 0 });

  for (const auto& mesh : { card, ground })
  {
    const auto image = mesh.draw();
    ASSERT_TRUE(image);
    EXPECT_GT(opaquePixels(*image), 2000u);
  }
}

TEST(ModelThumbnail, AMeshThatOverdrawsThePictureWithoutEndIsGivenUp)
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

TEST(ModelThumbnail, ModelFilesAreKnownByExtensionInAnyCase)
{
  for (const auto* name : { "a.glb", "a.GLTF", "dir.png/a.Obj", "a.fbx" })
  {
    EXPECT_TRUE(thumbnail::isModelFile(name)) << name;
  }
  for (const auto* name : { "a.png", "a.tga", "glb", "a.glb.png" })
  {
    EXPECT_FALSE(thumbnail::isModelFile(name)) << name;
  }
}
