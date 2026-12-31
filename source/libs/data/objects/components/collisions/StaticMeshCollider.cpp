#include "StaticMeshCollider.h"
#include "ColliderPlacement.h"
#include "../ComponentFieldReader.h"
#include "../FiniteCheck.h"
#include "../Transform.h"
#include "../../../Base64.h"
#include "WireTypes.h"
#include <glm/geometric.hpp>
#include <nlohmann/json.hpp>
#include <limits>
#include <string>
#include <utility>
#include <Protocol.h>

namespace {
  [[noreturn]] void refuse(const char* reason)
  {
    throw RefusedPayload(std::string("StaticMesh: ") + reason);
  }

  [[nodiscard]] std::size_t readCount(const nlohmann::json& data, const char* key, const std::size_t limit)
  {
    const auto& value = data.at(key);
    if (!value.is_number_integer() || value.get<int64_t>() < 0 || value.get<uint64_t>() > limit)
    {
      refuse("a count is not a whole number within the limit");
    }

    return value.get<std::size_t>();
  }

  [[nodiscard]] bool holds(const std::shared_ptr<const TriangleMesh>& mesh, const std::size_t vertexCount,
                           const std::size_t triangleCount, const std::string& text)
  {
    return mesh && mesh->positions().size() == vertexCount && mesh->triangleCount() == triangleCount
        && mesh->encoded() == text;
  }

  // Null for no mesh. current is returned undecoded when the text is its own.
  [[nodiscard]] std::shared_ptr<const TriangleMesh> readMesh(const nlohmann::json& data,
                                                             const std::shared_ptr<const TriangleMesh>& current)
  {
    const std::size_t vertexCount = readCount(data, "vertexCount", maxTriangleMeshVertices);
    const std::size_t triangleCount = readCount(data, "triangleCount", maxTriangleMeshTriangles);
    const auto& text = data.at("mesh").get_ref<const std::string&>();

    if (vertexCount == 0 && triangleCount == 0 && text.empty())
    {
      return nullptr;
    }

    // Checked before the text is decoded, so nothing larger than the counts allow is allocated.
    if (text.size() != base64Length(TriangleMesh::byteSize(vertexCount, triangleCount)))
    {
      refuse("the mesh does not match its counts");
    }

    if (holds(current, vertexCount, triangleCount, text))
    {
      return current;
    }

    const auto bytes = base64Decode(text);
    auto mesh = bytes ? TriangleMesh::fromBytes(vertexCount, triangleCount, *bytes) : nullptr;
    if (!mesh)
    {
      refuse("invalid mesh");
    }

    return mesh;
  }

  [[nodiscard]] std::shared_ptr<const TriangleMesh> unpackMesh(net::MessageReader& reader)
  {
    const auto vertexCount = reader.read<uint32_t>();
    const auto triangleCount = reader.read<uint32_t>();

    if (vertexCount == 0 && triangleCount == 0)
    {
      return nullptr;
    }

    if (vertexCount > maxTriangleMeshVertices || triangleCount > maxTriangleMeshTriangles)
    {
      refuse("count over the limit");
    }

    auto mesh = TriangleMesh::fromBytes(vertexCount, triangleCount,
                                        reader.readBytes(TriangleMesh::byteSize(vertexCount, triangleCount)));
    if (!mesh)
    {
      refuse("invalid mesh");
    }

    return mesh;
  }
}

StaticMeshCollider::StaticMeshCollider()
  : Collider(ColliderType::staticMeshCollider, ComponentType::SubComponentType_staticMeshCollider)
{
  loadVariable(m_position);
  loadVariable(m_scale);
  loadVariable(m_rotation);
}

glm::vec3 StaticMeshCollider::getLocalPosition() const
{
  return m_position.get();
}

glm::vec3 StaticMeshCollider::getLocalScale() const
{
  return m_scale.get();
}

glm::vec3 StaticMeshCollider::getLocalRotation() const
{
  return m_rotation.get();
}

void StaticMeshCollider::setPosition(const glm::vec3& position)
{
  if (finiteCheck::isFinite(position))
  {
    m_position.set(position);
    invalidateBoundingBox();
  }
}

void StaticMeshCollider::setScale(const glm::vec3& scale)
{
  if (finiteCheck::isFinite(scale))
  {
    m_scale.set(scale);
    invalidateBoundingBox();
  }
}

void StaticMeshCollider::setRotation(const glm::vec3& rotation)
{
  if (finiteCheck::isFinite(rotation))
  {
    m_rotation.set(rotation);
    invalidateBoundingBox();
  }
}

const uuids::uuid& StaticMeshCollider::getSourceModel() const
{
  return m_sourceModel;
}

void StaticMeshCollider::setSourceModel(const uuids::uuid& sourceModel)
{
  m_sourceModel = sourceModel;
}

const std::shared_ptr<const TriangleMesh>& StaticMeshCollider::getMesh() const
{
  return m_mesh;
}

bool StaticMeshCollider::setMesh(std::vector<glm::vec3> positions, std::vector<uint32_t> indices)
{
  auto mesh = TriangleMesh::create(std::move(positions), std::move(indices));
  if (!mesh)
  {
    return false;
  }

  m_mesh = std::move(mesh);
  invalidateBoundingBox();

  return true;
}

void StaticMeshCollider::clearMesh()
{
  m_mesh.reset();
  invalidateBoundingBox();
}

const glm::mat4& StaticMeshCollider::getWorldMatrix()
{
  refreshWorld();

  return m_worldMatrix;
}

const glm::mat4& StaticMeshCollider::getPlacedMatrix()
{
  if (!m_worldValid)
  {
    refreshWorld();
  }

  return m_worldMatrix;
}

nlohmann::json StaticMeshCollider::serialize()
{
  nlohmann::json data = serializeWithoutMesh();
  if (m_mesh)
  {
    data["mesh"] = m_mesh->encoded();
  }

  return data;
}

nlohmann::json StaticMeshCollider::serializeWithoutMesh() const
{
  const auto position = m_position.getInitialValue();
  const auto rotation = m_rotation.getInitialValue();
  const auto scale = m_scale.getInitialValue();

  return {
    { "type", "Collider" },
    { "subType", "StaticMesh" },
    { "position", { position.x, position.y, position.z } },
    { "rotation", { rotation.x, rotation.y, rotation.z } },
    { "scale", { scale.x, scale.y, scale.z } },
    { "sourceModel", m_sourceModel.is_nil() ? "" : uuids::to_string(m_sourceModel) },
    { "vertexCount", m_mesh ? m_mesh->positions().size() : 0 },
    { "triangleCount", m_mesh ? m_mesh->triangleCount() : 0 },
    { "mesh", std::string{} },
    { "renderCollider", m_renderCollider },
    { "isTrigger", m_isTrigger },
    { "layer", m_layer },
    { "mask", m_mask },
    { "bounciness", m_bounciness },
    { "material", serializeMaterial() }
  };
}

void StaticMeshCollider::loadFromJSON(const nlohmann::json& componentData)
{
  if (componentData.value("isTrigger", false))
  {
    refuse("a static mesh cannot be a trigger");
  }

  Data data;
  using componentField::readVec3;
  data.position = readVec3(*this, componentData.at("position"), "position", m_position.get());
  data.rotation = readVec3(*this, componentData.at("rotation"), "rotation", m_rotation.get());
  data.scale = readVec3(*this, componentData.at("scale"), "scale", m_scale.get());
  data.mesh = readMesh(componentData, m_mesh);
  data.renderCollider = componentData.value("renderCollider", false);
  data.layer = componentData.value("layer", 0u);
  data.mask = componentData.value("mask", 0xFFFFFFFFu);
  data.bounciness = componentField::readOptionalFloat(*this, componentData, "bounciness", m_bounciness).value_or(0.0f);

  if (const auto it = componentData.find("sourceModel"); it != componentData.end() && it->is_string())
  {
    data.sourceModel = uuids::uuid::from_string(it->get<std::string>()).value_or(uuids::uuid{});
  }

  assign(std::move(data));
  loadMaterial(componentData);
}

glm::vec3 StaticMeshCollider::getPosition()
{
  return colliderWorldCenter(cachedTransform(), m_position.get());
}

glm::vec3 StaticMeshCollider::getScale()
{
  return m_scale.get() * cachedTransform().getScale();
}

glm::vec3 StaticMeshCollider::getRotation()
{
  return colliderWorldRotation(cachedTransform(), m_rotation.get());
}

glm::vec3 StaticMeshCollider::findFurthestPoint(const glm::vec3& direction)
{
  if (!m_mesh || m_mesh->tree().empty())
  {
    return cachedTransform().getPosition();
  }

  refreshWorld();

  float largestDot = std::numeric_limits<float>::lowest();
  glm::vec3 furthest = m_corners[0];

  for (const glm::vec3& corner : m_corners)
  {
    if (const float currentDot = glm::dot(corner, direction); currentDot > largestDot)
    {
      largestDot = currentDot;
      furthest = corner;
    }
  }

  return furthest;
}

void StaticMeshCollider::pack(net::Message& message) const
{
  message.write(ComponentType::SubComponentType_staticMeshCollider);

  message.write(m_renderCollider);
  message.write(m_position.get());
  message.write(m_scale.get());
  message.write(m_rotation.get());
  message.write(m_sourceModel);
  message.write(static_cast<uint32_t>(m_mesh ? m_mesh->positions().size() : 0));
  message.write(static_cast<uint32_t>(m_mesh ? m_mesh->triangleCount() : 0));
  if (m_mesh)
  {
    message.appendBytes(m_mesh->positionBytes());
    message.appendBytes(m_mesh->indexBytes());
  }
  message.write(m_isTrigger);
  message.write(m_layer);
  message.write(m_mask);
  message.write(m_bounciness);
  message.write(m_material);
}

void StaticMeshCollider::unpack(net::MessageReader& messageReader)
{
  Data data;
  data.renderCollider = messageReader.read<bool>();
  data.position = messageReader.read<glm::vec3>();
  data.scale = messageReader.read<glm::vec3>();
  data.rotation = messageReader.read<glm::vec3>();
  data.sourceModel = messageReader.read<uuids::uuid>();
  data.mesh = unpackMesh(messageReader);
  const bool isTrigger = messageReader.read<bool>();
  data.layer = messageReader.read<uint32_t>();
  data.mask = messageReader.read<uint32_t>();
  data.bounciness = messageReader.read<float>();
  const auto material = messageReader.read<uuids::uuid>();

  if (isTrigger)
  {
    refuse("a static mesh cannot be a trigger");
  }

  // A non-finite offset would save as json null, as the setters' refusal avoids.
  if (!finiteCheck::isFinite(data.position) || !finiteCheck::isFinite(data.rotation)
      || !finiteCheck::isFinite(data.scale))
  {
    refuse("non-finite offset");
  }
  componentField::requireFinite(data.bounciness, "StaticMesh: non-finite bounciness");

  assign(std::move(data));
  setMaterial(material);
}

void StaticMeshCollider::start()
{
  Collider::start();

  invalidateBoundingBox();
}

void StaticMeshCollider::stop()
{
  Collider::stop();

  invalidateBoundingBox();
}

void StaticMeshCollider::assign(Data data)
{
  m_mesh = std::move(data.mesh);
  m_sourceModel = data.sourceModel;
  m_position.set(data.position);
  m_rotation.set(data.rotation);
  m_scale.set(data.scale);
  m_renderCollider = data.renderCollider;
  setLayer(data.layer);
  m_mask = data.mask;
  setBounciness(data.bounciness);

  invalidateBoundingBox();
}

void StaticMeshCollider::refreshWorld()
{
  const Transform& transform = cachedTransform();
  const uint64_t updateID = transform.getWorldUpdateID();
  const uint64_t revision = getGeometryRevision();

  if (m_worldValid && m_worldUpdateID == updateID && m_worldRevision == revision)
  {
    return;
  }

  m_worldMatrix = colliderWorldMatrix(transform, m_position.get(), m_rotation.get(), m_scale.get());

  const TriangleBox box = m_mesh ? m_mesh->tree().bounds() : TriangleBox{};
  for (int corner = 0; corner < 8; ++corner)
  {
    const glm::vec3 local((corner & 1) != 0 ? box.max.x : box.min.x, (corner & 2) != 0 ? box.max.y : box.min.y,
                          (corner & 4) != 0 ? box.max.z : box.min.z);
    m_corners[corner] = glm::vec3(m_worldMatrix * glm::vec4(local, 1.0f));
  }

  m_worldUpdateID = updateID;
  m_worldRevision = revision;
  m_worldValid = true;
}
