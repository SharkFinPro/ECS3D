#include <gtest/gtest.h>
#include <MeshCheck.h>
#include <glm/vec3.hpp>
#include <glm/geometric.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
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

  template <typename Surface>
  Mesh surface(const int columns, const int rows, const Surface& at, Mesh mesh = {})
  {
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

  // Six outward faces of n x n quads with split vertices: front, back, right, left, top, bottom.
  void addBox(Mesh& mesh, const glm::vec3 o, const glm::vec3 size, const int n = 1)
  {
    const glm::vec3 faces[6][3] = { { { 0, 0, 1 }, { 1, 0, 0 }, { 0, 1, 0 } },
                                    { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 } },
                                    { { 1, 0, 1 }, { 0, 0, -1 }, { 0, 1, 0 } },
                                    { { 0, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 } },
                                    { { 0, 1, 1 }, { 1, 0, 0 }, { 0, 0, -1 } },
                                    { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 0, 1 } } };
    for (const auto& face : faces)
    {
      const auto at = [&](const float u, const float v) { return o + size * (face[0] + face[1] * u + face[2] * v); };
      mesh = surface(n, n, at, std::move(mesh));
    }
  }

  void addCube(Mesh& mesh, const glm::vec3 o, const float s = 1.0f)
  {
    addBox(mesh, o, glm::vec3(s));
  }

  Mesh cube()
  {
    Mesh mesh;
    addCube(mesh, { 0, 0, 0 });
    return mesh;
  }

  // Around a tilted axis, so that no axis-aligned box fits it closely.
  Mesh openTube(const float bottom, const float top, const float height)
  {
    return surface(16, 4, [=](const float u, const float v) {
      const float angle = u * 2.0f * std::numbers::pi_v<float>;
      const float radius = bottom + (top - bottom) * v;
      const float y = v * height;
      const float z = -std::sin(angle) * radius;
      return glm::vec3(std::cos(angle) * radius, y * 0.8f + z * 0.6f, y * 0.6f - z * 0.8f);
    });
  }

  // A fraction of 1 is the whole ball and 0.5 its lower half.
  Mesh ball(const float fraction = 1.0f)
  {
    return surface(24, 12, [=](const float u, const float v) {
      const float around = -u * 2.0f * std::numbers::pi_v<float>;
      const float down = v * std::numbers::pi_v<float> * fraction;
      return glm::vec3(std::sin(down) * std::cos(around), -std::cos(down), std::sin(down) * std::sin(around));
    });
  }

  Mesh flat(const int columns, const int rows)
  {
    return surface(columns, rows, [](const float u, const float v) { return glm::vec3(u, v, 0.0f); });
  }

  void expectClean(const Mesh& mesh)
  {
    const auto report = mesh.check();
    EXPECT_EQ(report.openEdges, 0u);
    EXPECT_EQ(report.reversedEdges, 0u);
    EXPECT_EQ(report.insideOutParts, 0u);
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

TEST(MeshCheckTest, ACubeMissingAFaceHasOpenEdges)
{
  Mesh mesh = cube();
  mesh.positions[0] += glm::vec3(1e-7f, -1e-7f, 1e-7f);
  expectClean(mesh);

  for (std::size_t face = 0; face < 6; ++face)
  {
    for (const float length : { 1.0f, 6.0f })
    {
      Mesh open;
      addBox(open, { 0, 0, 0 }, { 1, 1, length });
      open.remove(face * 2, 2);
      EXPECT_EQ(meshCheck::warnings(open.check()),
                std::vector<std::string>{ "4 open edges: some faces may be missing" }) << face << ' ' << length;
    }
  }
}

TEST(MeshCheckTest, ReversedFacesAreReported)
{
  Mesh one = cube();
  one.reverse(0, 2);
  EXPECT_EQ(one.check().reversedEdges, 4u);
  EXPECT_EQ(one.check().insideOutParts, 0u);
  EXPECT_EQ(meshCheck::warnings(one.check()).size(), 1u);

  Mesh all = cube();
  addCube(all, { 3, 0, 0 });
  all.reverse(12, 12);
  EXPECT_EQ(all.check().reversedEdges, 0u);
  EXPECT_EQ(meshCheck::warnings(all.check()),
            std::vector<std::string>{ "1 part is inside out: faces point inward" });

  Mesh cavity = cube();
  addCube(cavity, { 0.25f, 0.25f, 0.25f }, 0.5f);
  cavity.reverse(12, 12);
  expectClean(cavity);
}

TEST(MeshCheckTest, ManyHolesDoNotHideEachOther)
{
  for (const auto& [holes, edges] : { std::pair(1, 4u), std::pair(8, 32u), std::pair(30, 118u),
                                      std::pair(100, 362u) })
  {
    Mesh mesh;
    addBox(mesh, { 0, 0, 0 }, glm::vec3(1.0f), 8);
    std::vector<int> quads;
    for (int i = 0; i < holes; ++i)
    {
      quads.push_back(i * 37 % 384);
    }

    std::sort(quads.rbegin(), quads.rend());
    for (const int quad : quads)
    {
      mesh.remove(static_cast<std::size_t>(quad) * 2, 2);
    }

    EXPECT_EQ(mesh.check().openEdges, edges) << holes;
  }

  Mesh pinholes = ball();
  expectClean(pinholes);
  pinholes.remove(400, 1);
  pinholes.remove(150, 1);
  EXPECT_EQ(pinholes.check().openEdges, 6u);
}

TEST(MeshCheckTest, ACylinderMissingACapHasOpenEdges)
{
  for (const float height : { 1.01f, 4.0f })
  {
    // The remaining cap is a fan over the far end's rim.
    Mesh mesh = openTube(0.5f, 0.5f, height);
    for (uint32_t i = 0; i < 16; ++i)
    {
      const uint32_t rim = (3 * 16 + i) * 4;
      mesh.indices.insert(mesh.indices.end(), { static_cast<uint32_t>(mesh.positions.size()), rim + 3, rim + 2 });
    }
    mesh.positions.emplace_back(0.0f, height * 0.8f, height * 0.6f);

    EXPECT_EQ(mesh.check().openEdges, 16u) << height;
    EXPECT_EQ(mesh.check().reversedEdges, 0u) << height;
  }
}

TEST(MeshCheckTest, TouchingCubesFinsAndTJunctionsAreClean)
{
  for (const glm::vec3 other : { glm::vec3(3, 0, 0), glm::vec3(1, 1, 1), glm::vec3(1, 1, 0), glm::vec3(1, 0, 0) })
  {
    Mesh mesh = cube();
    addCube(mesh, other);
    expectClean(mesh);
  }

  Mesh fin = cube();
  fin.quad({ 0, 1, 1 }, { 1, 1, 1 }, { 1, 2, 2 }, { 0, 2, 2 });
  expectClean(fin);

  // The front face split at the middle of its top edge only.
  Mesh junction = cube();
  junction.remove(0, 2);
  const auto base = static_cast<uint32_t>(junction.positions.size());
  junction.positions.insert(junction.positions.end(),
                            { { 0, 0, 1 }, { 1, 0, 1 }, { 1, 1, 1 }, { 0, 1, 1 }, { 0.5f, 1, 1 } });
  for (const uint32_t i : { 0u, 1u, 4u, 1u, 2u, 4u, 0u, 4u, 3u })
  {
    junction.indices.push_back(base + i);
  }
  expectClean(junction);
}

TEST(MeshCheckTest, SheetsDomesAndTubesAreClean)
{
  expectClean(flat(1, 1));

  Mesh window = flat(8, 8);
  for (int row = 5; row >= 2; --row)
  {
    window.remove(static_cast<std::size_t>(row * 8 + 2) * 2, 8);
  }
  expectClean(window);

  // A long strip of cloth with folds, and a short one folded tightly.
  expectClean(surface(40, 2, [](const float u, const float v) {
    return glm::vec3(u * 8.0f, v, std::sin(u * 25.0f) * 0.3f);
  }));
  expectClean(surface(200, 2, [](const float u, const float v) {
    return glm::vec3(u, v, std::sin(u * 120.0f) * 0.4f);
  }));
  expectClean(surface(32, 32, [](const float u, const float v) {
    return glm::vec3(u * 4.0f, std::sin(u * 12.0f) * std::cos(v * 12.0f), v * 4.0f);
  }));
  expectClean(ball(0.5f));

  Mesh twoSided = flat(3, 3);
  const auto front = twoSided.indices;
  twoSided.indices.insert(twoSided.indices.end(), front.begin(), front.end());
  twoSided.reverse(front.size() / 3, front.size() / 3);
  expectClean(twoSided);

  expectClean(openTube(1.0f, 1.0f, 1.0f));
  expectClean(openTube(1.0f, 1.0f, 20.0f));
  expectClean(openTube(1.0f, 0.2f, 2.0f));
}

TEST(MeshCheckTest, UnusableMeshesAndTrianglesAreSkipped)
{
  Mesh mesh = cube();
  mesh.indices.insert(mesh.indices.end(), { 0, 0, 1, 2, 2, 2 });
  expectClean(mesh);
  expectClean({});
  expectClean(Mesh{ { { 1, 1, 1 }, { 1, 1, 1 }, { 1, 1, 1 } }, { 0, 1, 2 } });
  expectClean(Mesh{ { { 0, 0, 0 } }, { 0, 7, 9 } });

  Mesh open = cube();
  open.remove(0, 2);
  Mesh capped = open;
  capped.indices.resize((meshCheck::maxTriangles + 1) * 3, 0u);
  expectClean(capped);

  using Limits = std::numeric_limits<float>;
  for (const float bad : { Limits::quiet_NaN(), Limits::infinity(), -Limits::infinity() })
  {
    for (const std::size_t at : { std::size_t{ 0 }, open.positions.size() / 2, open.positions.size() - 1 })
    {
      for (int axis = 0; axis < 3; ++axis)
      {
        Mesh broken = open;
        broken.positions[at][axis] = bad;
        expectClean(broken);
      }
    }
  }
}

TEST(MeshCheckTest, ExtremeSizesAreHandled)
{
  Mesh far;
  addCube(far, { 1e6f, 1e6f, 1e6f });
  far.remove(0, 2);
  EXPECT_EQ(far.check().openEdges, 4u);

  Mesh tiny;
  addCube(tiny, { 0, 0, 0 }, 1e-42f);
  expectClean(tiny);

  Mesh huge;
  addCube(huge, { -1.5e38f, -1.5e38f, -1.5e38f }, 3e38f);
  expectClean(huge);
}

// Right-angled corners, each half without its slanted face (a sheet) and half without a side face (a hole).
TEST(MeshCheckTest, ManySmallOpenPartsAreEachJudged)
{
  constexpr uint32_t parts = 50000;
  Mesh mesh;
  for (uint32_t i = 0; i < parts; ++i)
  {
    const glm::vec3 o(static_cast<float>(i % 200) * 2.0f, static_cast<float>(i / 200) * 2.0f, 0.0f);
    mesh.positions.insert(mesh.positions.end(),
                          { o, o + glm::vec3(1, 0, 0), o + glm::vec3(0, 1, 0), o + glm::vec3(0, 0, 1) });
    const uint32_t b = i * 4;
    if (i % 2 == 0)
    {
      mesh.indices.insert(mesh.indices.end(), { b, b + 2, b + 1, b, b + 1, b + 3, b, b + 3, b + 2 });
    }
    else
    {
      mesh.indices.insert(mesh.indices.end(), { b, b + 1, b + 3, b, b + 3, b + 2, b + 1, b + 2, b + 3 });
    }
  }

  ASSERT_LE(mesh.indices.size() / 3, meshCheck::maxTriangles);
  EXPECT_EQ(mesh.check().openEdges, parts / 2 * 3);
}

TEST(MeshCheckTest, ACavityInTheLargestPartIsFoundAmongManyParts)
{
  Mesh mesh;
  for (int i = 0; i < 2000; ++i)
  {
    addCube(mesh, { static_cast<float>(i) * 2.0f, 100.0f, 0.0f });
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
