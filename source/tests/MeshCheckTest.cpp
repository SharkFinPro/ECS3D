#include <gtest/gtest.h>
#include <MeshCheck.h>
#include <glm/vec3.hpp>
#include <glm/geometric.hpp>
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace {
  struct Mesh {
    std::vector<glm::vec3> positions;
    std::vector<uint32_t> indices;

    // A quad with its own four vertices, corners counter-clockwise seen from the front.
    void quad(const glm::vec3 a, const glm::vec3 b, const glm::vec3 c, const glm::vec3 d)
    {
      const auto base = static_cast<uint32_t>(positions.size());
      positions.insert(positions.end(), { a, b, c, d });
      for (const uint32_t i : { 0u, 1u, 2u, 0u, 2u, 3u })
      {
        indices.push_back(base + i);
      }
    }

    void reverse(const std::size_t firstTriangle, const std::size_t count)
    {
      for (std::size_t t = firstTriangle; t < firstTriangle + count; ++t)
      {
        std::swap(indices[t * 3 + 1], indices[t * 3 + 2]);
      }
    }

    void remove(const std::size_t firstTriangle, const std::size_t count)
    {
      const auto first = indices.begin() + static_cast<std::ptrdiff_t>(firstTriangle * 3);
      indices.erase(first, first + static_cast<std::ptrdiff_t>(count * 3));
    }

    [[nodiscard]] meshCheck::Report check() const
    {
      return meshCheck::check(positions, indices);
    }
  };

  // Six outward faces with split vertices, so 12 triangles and 24 vertices, two triangles per face.
  void addCube(Mesh& mesh, const glm::vec3 o, const float s)
  {
    const auto p = [&](const float x, const float y, const float z) { return o + glm::vec3(x, y, z) * s; };
    mesh.quad(p(0, 0, 1), p(1, 0, 1), p(1, 1, 1), p(0, 1, 1));
    mesh.quad(p(1, 0, 0), p(0, 0, 0), p(0, 1, 0), p(1, 1, 0));
    mesh.quad(p(1, 0, 1), p(1, 0, 0), p(1, 1, 0), p(1, 1, 1));
    mesh.quad(p(0, 0, 0), p(0, 0, 1), p(0, 1, 1), p(0, 1, 0));
    mesh.quad(p(0, 1, 1), p(1, 1, 1), p(1, 1, 0), p(0, 1, 0));
    mesh.quad(p(0, 0, 0), p(1, 0, 0), p(1, 0, 1), p(0, 0, 1));
  }

  Mesh cube()
  {
    Mesh mesh;
    addCube(mesh, { 0, 0, 0 }, 1.0f);
    return mesh;
  }

  // The faces of a right-angled corner tetrahedron, all but one of them.
  void addCorner(Mesh& mesh, const glm::vec3 o, const std::size_t missing)
  {
    const auto base = static_cast<uint32_t>(mesh.positions.size());
    mesh.positions.insert(mesh.positions.end(),
                          { o, o + glm::vec3(1, 0, 0), o + glm::vec3(0, 1, 0), o + glm::vec3(0, 0, 1) });
    const uint32_t faces[4][3] = { { 0, 2, 1 }, { 0, 1, 3 }, { 0, 3, 2 }, { 1, 2, 3 } };
    for (std::size_t f = 0; f < 4; ++f)
    {
      if (f != missing)
      {
        for (const uint32_t corner : faces[f])
        {
          mesh.indices.push_back(base + corner);
        }
      }
    }
  }

  template <typename Surface>
  Mesh surface(const int columns, const int rows, const Surface& at)
  {
    Mesh mesh;
    const auto u = [&](const int c) { return static_cast<float>(c) / static_cast<float>(columns); };
    const auto v = [&](const int r) { return static_cast<float>(r) / static_cast<float>(rows); };

    for (int r = 0; r < rows; ++r)
    {
      for (int c = 0; c < columns; ++c)
      {
        mesh.quad(at(u(c), v(r)), at(u(c + 1), v(r)), at(u(c + 1), v(r + 1)), at(u(c), v(r + 1)));
      }
    }

    return mesh;
  }

  Mesh openTube(const float height)
  {
    return surface(16, 4, [height](const float u, const float v) {
      const float angle = u * 2.0f * std::numbers::pi_v<float>;
      // Tilted, so that no axis-aligned box fits it closely.
      const float y = v * height;
      return glm::vec3(std::cos(angle), y * 0.8f - std::sin(angle) * 0.6f, y * 0.6f + std::sin(angle) * 0.8f);
    });
  }

  Mesh ball()
  {
    return surface(24, 12, [](const float u, const float v) {
      const float around = -u * 2.0f * std::numbers::pi_v<float>;
      const float down = v * std::numbers::pi_v<float>;
      return glm::vec3(std::sin(down) * std::cos(around), -std::cos(down), std::sin(down) * std::sin(around));
    });
  }

  void expectClean(const Mesh& mesh)
  {
    const auto report = mesh.check();
    EXPECT_EQ(report.openEdges, 0u);
    EXPECT_EQ(report.reversedEdges, 0u);
    EXPECT_EQ(report.insideOutParts, 0u);
    EXPECT_TRUE(meshCheck::warnings(report).empty());
  }

  std::vector<Mesh> readGlb(const std::filesystem::path& file)
  {
    std::ifstream in(file, std::ios::binary);
    const std::string bytes{ std::istreambuf_iterator<char>(in), {} };

    uint32_t jsonLength = 0;
    std::memcpy(&jsonLength, bytes.data() + 12, 4);
    const auto gltf = nlohmann::json::parse(bytes.substr(20, jsonLength));
    const char* binary = bytes.data() + 20 + jsonLength + 8;

    const auto view = [&](const int accessorIndex) {
      const auto& accessor = gltf["accessors"][accessorIndex];
      const auto& bufferView = gltf["bufferViews"][accessor["bufferView"].get<int>()];
      return std::pair(binary + bufferView.value("byteOffset", 0) + accessor.value("byteOffset", 0), accessor);
    };

    std::vector<Mesh> meshes;
    for (const auto& entry : gltf["meshes"])
    {
      for (const auto& primitive : entry["primitives"])
      {
        Mesh mesh;
        const auto [points, pointAccessor] = view(primitive["attributes"]["POSITION"].get<int>());
        mesh.positions.resize(pointAccessor["count"].get<std::size_t>());
        std::memcpy(mesh.positions.data(), points, mesh.positions.size() * sizeof(glm::vec3));

        const auto [data, indexAccessor] = view(primitive["indices"].get<int>());
        const bool wide = indexAccessor["componentType"].get<int>() == 5125;
        for (std::size_t i = 0; i < indexAccessor["count"].get<std::size_t>(); ++i)
        {
          uint32_t index = 0;
          std::memcpy(&index, data + i * (wide ? 4 : 2), wide ? 4 : 2);
          mesh.indices.push_back(index);
        }

        meshes.push_back(std::move(mesh));
      }
    }

    return meshes;
  }
}

TEST(MeshCheckTest, ClosedCubeWithSplitVerticesIsCleanWithinTheWeldTolerance)
{
  Mesh mesh = cube();
  expectClean(mesh);

  mesh.positions[0] += glm::vec3(1e-7f, -1e-7f, 1e-7f);
  expectClean(mesh);
}

TEST(MeshCheckTest, CubeMissingAFaceHasOpenEdges)
{
  Mesh mesh = cube();
  mesh.remove(0, 2);

  const auto report = mesh.check();
  EXPECT_EQ(report.openEdges, 4u);
  EXPECT_EQ(report.reversedEdges, 0u);
  EXPECT_EQ(meshCheck::warnings(report), std::vector<std::string>{ "4 open edges: some faces may be missing" });
}

TEST(MeshCheckTest, CubeWithAReversedFaceHasReversedEdges)
{
  Mesh mesh = cube();
  mesh.reverse(0, 2);

  const auto report = mesh.check();
  EXPECT_EQ(report.reversedEdges, 4u);
  EXPECT_EQ(report.openEdges, 0u);
  EXPECT_EQ(report.insideOutParts, 0u);
  EXPECT_EQ(meshCheck::warnings(report).size(), 1u);
}

TEST(MeshCheckTest, CubeWithEveryFaceReversedIsInsideOut)
{
  Mesh mesh = cube();
  mesh.reverse(0, 12);

  const auto report = mesh.check();
  EXPECT_EQ(report.insideOutParts, 1u);
  EXPECT_EQ(report.reversedEdges, 0u);
  EXPECT_EQ(meshCheck::warnings(report), std::vector<std::string>{ "1 part is inside out: faces point inward" });
}

TEST(MeshCheckTest, TheInwardWallOfACavityIsNotInsideOut)
{
  Mesh mesh = cube();
  addCube(mesh, { 0.25f, 0.25f, 0.25f }, 0.5f);
  mesh.reverse(12, 12);
  expectClean(mesh);
}

TEST(MeshCheckTest, OnlyTheBadOneOfTwoSeparateCubesIsCounted)
{
  Mesh mesh = cube();
  addCube(mesh, { 3, 0, 0 }, 1.0f);
  expectClean(mesh);

  mesh.remove(12, 2);
  EXPECT_EQ(mesh.check().openEdges, 4u);

  Mesh inverted = cube();
  addCube(inverted, { 3, 0, 0 }, 1.0f);
  inverted.reverse(12, 12);
  EXPECT_EQ(inverted.check().insideOutParts, 1u);
}

TEST(MeshCheckTest, FlatAndBentSheetsAreClean)
{
  Mesh plane;
  plane.quad({ 0, 0, 0 }, { 1, 0, 0 }, { 1, 1, 0 }, { 0, 1, 0 });
  expectClean(plane);

  expectClean(surface(10, 10, [](const float u, const float v) { return glm::vec3(u, v, 0.0f); }));

  // A long, narrow strip of cloth with folds.
  expectClean(surface(40, 2, [](const float u, const float v) {
    return glm::vec3(u * 8.0f, v, std::sin(u * 25.0f) * 0.3f);
  }));
}

TEST(MeshCheckTest, AnOpenTubeOfAnyLengthIsClean)
{
  expectClean(openTube(1.0f));
  expectClean(openTube(20.0f));
}

TEST(MeshCheckTest, TwoSmallHolesInABallAreReported)
{
  Mesh mesh = ball();
  expectClean(mesh);

  mesh.remove(400, 1);
  mesh.remove(150, 1);
  EXPECT_EQ(mesh.check().openEdges, 6u);
}

TEST(MeshCheckTest, ATwoSidedSheetIsClean)
{
  Mesh mesh = surface(3, 3, [](const float u, const float v) { return glm::vec3(u, v, 0.0f); });
  const auto front = mesh.indices;
  mesh.indices.insert(mesh.indices.end(), front.begin(), front.end());
  mesh.reverse(front.size() / 3, front.size() / 3);
  expectClean(mesh);
}

TEST(MeshCheckTest, CollapsedTrianglesAreSkipped)
{
  Mesh mesh = cube();
  mesh.indices.insert(mesh.indices.end(), { 0, 0, 1, 2, 2, 2 });
  expectClean(mesh);
}

TEST(MeshCheckTest, EmptyAndUnusableMeshesReportNothing)
{
  expectClean({});
  expectClean(Mesh{ { { 1, 1, 1 }, { 1, 1, 1 }, { 1, 1, 1 } }, { 0, 1, 2 } });
  expectClean(Mesh{ { { 0, 0, 0 } }, { 0, 7, 9 } });
}

TEST(MeshCheckTest, AMeshOverTheCapIsNotChecked)
{
  Mesh mesh = cube();
  mesh.remove(0, 2);
  ASSERT_GT(mesh.check().openEdges, 0u);

  mesh.indices.resize((meshCheck::maxTriangles + 1) * 3, 0u);
  expectClean(mesh);
}

// Half the corners lack the slanted face, which the ratio settles, and half a side face, which needs loops.
TEST(MeshCheckTest, ManySmallOpenPartsAreEachJudged)
{
  constexpr std::size_t parts = 50000;
  Mesh mesh;
  for (std::size_t i = 0; i < parts; ++i)
  {
    const glm::vec3 at(static_cast<float>(i % 200) * 2.0f, static_cast<float>(i / 200) * 2.0f, 0.0f);
    addCorner(mesh, at, i % 2 == 0 ? 3 : 0);
  }

  ASSERT_LE(mesh.indices.size() / 3, meshCheck::maxTriangles);
  EXPECT_EQ(mesh.check().openEdges, parts / 2 * 3);
}

TEST(MeshCheckTest, AMeshWithANonFinitePositionIsNotChecked)
{
  Mesh open = cube();
  open.remove(0, 2);
  ASSERT_GT(open.check().openEdges, 0u);

  for (const float bad : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                           -std::numeric_limits<float>::infinity() })
  {
    for (const std::size_t at : { std::size_t{ 0 }, open.positions.size() / 2, open.positions.size() - 1 })
    {
      for (int axis = 0; axis < 3; ++axis)
      {
        Mesh mesh = open;
        mesh.positions[at][axis] = bad;
        expectClean(mesh);
      }
    }
  }
}

TEST(MeshCheckTest, ExtremeSizesAreHandled)
{
  Mesh far;
  addCube(far, { 1e6f, 1e6f, 1e6f }, 1.0f);
  far.remove(0, 2);
  EXPECT_EQ(far.check().openEdges, 4u);

  Mesh tiny;
  addCube(tiny, { 0, 0, 0 }, 1e-42f);
  expectClean(tiny);

  Mesh huge;
  addCube(huge, { -2e38f, -2e38f, -2e38f }, 4e38f);
  expectClean(huge);
}

TEST(MeshCheckTest, ACavityInTheLargestPartIsFoundAmongManyParts)
{
  Mesh mesh;
  for (int i = 0; i < 2000; ++i)
  {
    addCube(mesh, { static_cast<float>(i) * 2.0f, 100.0f, 0.0f }, 1.0f);
  }

  addCube(mesh, { 0, 0, 0 }, 10.0f);
  const std::size_t wall = mesh.indices.size() / 3;
  addCube(mesh, { 2, 2, 2 }, 5.0f);
  mesh.reverse(wall, 12);
  expectClean(mesh);
}

TEST(MeshCheckTest, EveryShippedDefaultModelIsClean)
{
  const auto models = std::filesystem::path(ECS3D_SOURCE_DIR) / "source" / "apps" / "server" / "defaultAssets" /
                      "models";

  int checked = 0;
  for (const auto& entry : std::filesystem::directory_iterator(models))
  {
    SCOPED_TRACE(entry.path().filename().string());
    for (const auto& mesh : readGlb(entry.path()))
    {
      ASSERT_FALSE(mesh.indices.empty());
      expectClean(mesh);
      ++checked;
    }
  }

  EXPECT_GT(checked, 0);
}
