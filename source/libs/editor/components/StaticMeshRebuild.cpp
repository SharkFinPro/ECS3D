#include "StaticMeshRebuild.h"
#include <Log.h>
#include <Replication.h>
#include <objects/Object.h>
#include <objects/components/ModelRenderer.h>
#include <objects/components/collisions/StaticMeshCollider.h>
#include <objects/components/collisions/TriangleEdges.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <unordered_map>
#include <utility>

namespace {
  [[nodiscard]] uuids::uuid modelOf(const Object& object)
  {
    const auto& components = object.getComponents();
    const auto found = components.find(ComponentType::modelRenderer);

    return found == components.end() ? uuids::uuid{}
                                     : static_cast<const ModelRenderer&>(*found->second).getModelUUID();
  }

  struct PositionHash {
    std::size_t operator()(const std::array<uint32_t, 3>& bits) const
    {
      return weldHash(bits);
    }
  };
}

ModelSize modelSizeOf(const ModelShape& shape)
{
  return { shape.positions.size(), shape.indices.size() / 3 };
}

ModelShape weldModelShape(ModelShape shape)
{
  if (std::ranges::any_of(shape.indices, [&shape](const uint32_t index) { return index >= shape.positions.size(); }))
  {
    return shape;
  }

  std::unordered_map<std::array<uint32_t, 3>, uint32_t, PositionHash> ids;
  std::vector<glm::vec3> positions;

  for (uint32_t& index : shape.indices)
  {
    // Adding zero makes -0 and +0 one position.
    const glm::vec3 p = shape.positions[index] + glm::vec3(0.0f);
    const std::array key{ std::bit_cast<uint32_t>(p.x), std::bit_cast<uint32_t>(p.y), std::bit_cast<uint32_t>(p.z) };
    const auto [found, added] = ids.try_emplace(key, static_cast<uint32_t>(positions.size()));
    if (added)
    {
      positions.push_back(p);
    }

    index = found->second;
  }

  shape.positions = std::move(positions);

  return shape;
}

std::string staticMeshProblem(const std::optional<ModelSize>& size)
{
  if (!size)
  {
    return "The model is not loaded.";
  }

  if (size->vertices > maxTriangleMeshVertices || size->triangles > maxTriangleMeshTriangles)
  {
    return "The model is over the limit: " + std::to_string(size->vertices) + " vertices and "
         + std::to_string(size->triangles) + " triangles, at most " + std::to_string(maxTriangleMeshVertices)
         + " and " + std::to_string(maxTriangleMeshTriangles) + ".";
  }

  return {};
}

void RebuildRefusal::drawn(const uuids::uuid& object, const unsigned int scope, const int frame)
{
  if (object != m_object || scope != m_scope || frame > m_frame + 1)
  {
    m_problem.clear();
  }

  m_object = object;
  m_scope = scope;
  m_frame = frame;
}

void RebuildRefusal::set(const uuids::uuid& model, std::string problem)
{
  m_model = model;
  m_problem = std::move(problem);
}

std::string RebuildRefusal::text(const std::string& modelName) const
{
  return "Could not use " + modelName + ". " + m_problem;
}

StaticMeshBuild rebuildStaticMesh(StaticMeshCollider& collider, std::optional<ModelShape> shape,
                                  const uuids::uuid& sourceModel, const bool reportUnchanged)
{
  std::optional<ModelSize> size;
  if (shape)
  {
    shape = weldModelShape(std::move(*shape));
    size = modelSizeOf(*shape);
  }

  StaticMeshBuild build{ false, staticMeshProblem(size) };
  const auto before = collider.getMesh();

  if (build.problem.empty() && !collider.setMesh(std::move(shape->positions), std::move(shape->indices)))
  {
    build.problem = "The model has no triangles a mesh collider can use.";
  }

  if (!build.problem.empty())
  {
    Log::warn(LogCategory::editor, "Static mesh: " + build.problem);
    return build;
  }

  // Equal geometry is one mesh object.
  build.changed = reportUnchanged || collider.getMesh() != before || collider.getSourceModel() != sourceModel;
  collider.setSourceModel(sourceModel);

  return build;
}

nlohmann::json buildAddComponentEdit(const Object& object, const std::string& key, const ModelShapeReader& read)
{
  const uuids::uuid model = key == "StaticMesh" && read ? modelOf(object) : uuids::uuid{};
  if (model.is_nil())
  {
    return replication::buildAddComponent(object.getUUID(), key);
  }

  StaticMeshCollider collider;
  collider.setSourceModel(model);
  static_cast<void>(rebuildStaticMesh(collider, read(model), model));
  const nlohmann::json data = collider.serialize();

  return replication::buildAddComponent(object.getUUID(), key, &data);
}
