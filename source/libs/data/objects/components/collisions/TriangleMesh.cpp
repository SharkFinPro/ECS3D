#include "TriangleMesh.h"
#include "TriangleEdges.h"
#include "../FiniteCheck.h"
#include "../../../Base64.h"
#include <algorithm>
#include <bit>
#include <cstring>
#include <unordered_map>
#include <utility>

// Files and the wire hold the arrays as they lie in memory.
static_assert(std::endian::native == std::endian::little);
static_assert(sizeof(glm::vec3) == 3 * sizeof(float));

namespace {
  template <typename T>
  [[nodiscard]] std::span<const uint8_t> bytesOf(const std::vector<T>& values)
  {
    return { reinterpret_cast<const uint8_t*>(values.data()), values.size() * sizeof(T) };
  }

  [[nodiscard]] bool isValid(const std::vector<glm::vec3>& positions, const std::vector<uint32_t>& indices)
  {
    if (positions.empty() || positions.size() > maxTriangleMeshVertices || indices.empty() || indices.size() % 3 != 0
        || indices.size() / 3 > maxTriangleMeshTriangles)
    {
      return false;
    }

    return std::ranges::all_of(indices, [&positions](const uint32_t index) { return index < positions.size(); })
      && std::ranges::all_of(positions, [](const glm::vec3& position) { return finiteCheck::isFinite(position); });
  }

  // FNV-1a over 32-bit words.
  [[nodiscard]] uint64_t hashOf(const std::span<const uint8_t> bytes, uint64_t hash)
  {
    for (std::size_t i = 0; i + sizeof(uint32_t) <= bytes.size(); i += sizeof(uint32_t))
    {
      uint32_t word = 0;
      std::memcpy(&word, bytes.data() + i, sizeof(word));
      hash = (hash ^ word) * 1099511628211ull;
    }

    return hash;
  }

  // Every live mesh by content hash. The lock is held while one is built, so equal meshes are never built twice.
  struct Cache {
    std::mutex mutex;
    std::unordered_multimap<uint64_t, std::weak_ptr<const TriangleMesh>> meshes;
  };

  [[nodiscard]] Cache& cache()
  {
    static Cache instance;
    return instance;
  }
}

TriangleMesh::TriangleMesh(std::vector<glm::vec3> positions, std::vector<uint32_t> indices)
  : m_positions(std::move(positions)), m_indices(std::move(indices)),
    m_edgeFlags(triangleEdgeFlags(m_positions, m_indices, &m_opposite)), m_tree(m_positions, m_indices)
{
  std::vector<std::pair<uint32_t, uint32_t>> covering;
  coverOuterEdges(m_positions, m_indices, m_tree, m_edgeFlags, &covering);
  m_faces = buildMeshFaces(m_positions, m_indices, m_edgeFlags, m_opposite, covering);

  std::vector<TriangleBox> boxes(m_faces.size());
  for (std::size_t face = 0; face < boxes.size(); ++face)
  {
    for (const auto& corner : m_faces.cornersOf(face))
    {
      boxes[face].add(corner);
    }
  }
  m_faceTree = std::make_unique<const TriangleTree>(std::span<const TriangleBox>(boxes));
}

std::shared_ptr<const TriangleMesh> TriangleMesh::create(std::vector<glm::vec3> positions,
                                                         std::vector<uint32_t> indices)
{
  if (!isValid(positions, indices))
  {
    return nullptr;
  }

  const uint64_t hash = hashOf(bytesOf(indices), hashOf(bytesOf(positions), 14695981039346656037ull));

  Cache& shared = cache();
  const std::scoped_lock lock(shared.mutex);

  const auto [begin, end] = shared.meshes.equal_range(hash);
  for (auto it = begin; it != end; ++it)
  {
    // Bytes rather than values, to match the hash.
    if (const auto held = it->second.lock();
        held && std::ranges::equal(held->positionBytes(), bytesOf(positions)) && held->indices() == indices)
    {
      return held;
    }
  }

  std::erase_if(shared.meshes, [](const auto& entry) { return entry.second.expired(); });

  const std::shared_ptr<const TriangleMesh> mesh(new TriangleMesh(std::move(positions), std::move(indices)));
  shared.meshes.emplace(hash, mesh);

  return mesh;
}

std::shared_ptr<const TriangleMesh> TriangleMesh::fromBytes(const std::size_t vertexCount,
                                                            const std::size_t triangleCount,
                                                            const std::span<const uint8_t> bytes)
{
  // Bounded before the multiplication and the allocations.
  if (vertexCount == 0 || vertexCount > maxTriangleMeshVertices || triangleCount == 0
      || triangleCount > maxTriangleMeshTriangles || bytes.size() != byteSize(vertexCount, triangleCount))
  {
    return nullptr;
  }

  std::vector<glm::vec3> positions(vertexCount);
  std::vector<uint32_t> indices(triangleCount * 3);
  const std::size_t positionSize = vertexCount * sizeof(glm::vec3);
  std::memcpy(positions.data(), bytes.data(), positionSize);
  std::memcpy(indices.data(), bytes.data() + positionSize, bytes.size() - positionSize);

  return create(std::move(positions), std::move(indices));
}

std::span<const uint8_t> TriangleMesh::positionBytes() const
{
  return bytesOf(m_positions);
}

std::span<const uint8_t> TriangleMesh::indexBytes() const
{
  return bytesOf(m_indices);
}

const std::string& TriangleMesh::encoded() const
{
  std::call_once(m_encodeOnce, [this]
  {
    std::vector<uint8_t> bytes;
    bytes.reserve(byteSize(m_positions.size(), triangleCount()));
    bytes.insert(bytes.end(), positionBytes().begin(), positionBytes().end());
    bytes.insert(bytes.end(), indexBytes().begin(), indexBytes().end());
    m_encoded = base64Encode(bytes);
  });

  return m_encoded;
}
