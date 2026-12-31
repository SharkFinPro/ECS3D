#ifndef CONVEXMESHCOLLIDER_H
#define CONVEXMESHCOLLIDER_H

#include "Collider.h"
#include "ConvexHull.h"
#include "ConvexHullValidation.h"
#include "WorldFace.h"
#include <glm/mat3x3.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <uuid.h>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

// A convex hull collider. The hull lives inline in the component (local-space vertices and triangle
// indices) so the server never needs the model file it was built from; the source model is only a reference
// for display and for rebuilding. The default hull is the unit cube, so a fresh collider behaves like a
// default BoxCollider until a model is picked.
class ConvexMeshCollider final : public Collider {
public:
  // The hull's mass distribution in its own local space, filled by the sim and cleared with the hull. Derived
  // state: never serialized or packed.
  struct MassCache {
    float volume = 0.0f;
    glm::vec3 centroid{ 0.0f };
    glm::mat3 covariance{ 0.0f };
  };

  // The face outlines of the hull as hull vertex ids, filled by the sim. Derived state, cleared with the hull.
  using FaceOutlines = std::vector<std::vector<uint32_t>>;

  // The hull's world-space unit face normals, filled by the sim. Derived state, current while generation matches.
  struct FaceNormalCache {
    uint64_t generation = 0;
    std::vector<glm::vec3> normals;
  };

  // The hull's planar faces in world space, and the edges between them, each once, filled by the sim. Derived
  // state, current while generation matches.
  struct WorldFaceCache {
    uint64_t generation = 0;
    std::vector<WorldFace> faces;
    std::vector<std::pair<glm::vec3, glm::vec3>> edges;
  };

  // Whether the box of the hull's vertices holds all the exact tests can hit at that world scale, filled by the
  // sim. Derived state, cleared with the hull.
  struct Enclosure {
    glm::vec3 scale{ 1.0f };
    bool holds = false;
  };

  ConvexMeshCollider();

  // Local (collider-offset) accessors for the editor; getPosition/getScale/getRotation below are the
  // world values, composed the way BoxCollider's are.
  [[nodiscard]] glm::vec3 getLocalPosition() const;
  [[nodiscard]] glm::vec3 getLocalScale() const;
  [[nodiscard]] glm::vec3 getLocalRotation() const;

  void setPosition(const glm::vec3& position);
  void setScale(const glm::vec3& scale);
  void setRotation(const glm::vec3& rotation);

  [[nodiscard]] const uuids::uuid& getSourceModel() const;
  void setSourceModel(const uuids::uuid& sourceModel);

  [[nodiscard]] const ConvexHull& getHull() const;

  // Refuses (returns false, hull unchanged) a hull that is not isValidConvexHull.
  [[nodiscard]] bool setHull(ConvexHull hull);

  // The hull's vertices under the collider's current world placement, refreshed when the transform moved.
  [[nodiscard]] const std::vector<glm::vec3>& getWorldVertices();

  // The map from the hull's local space to the world that the world vertices were built with, refreshed first.
  [[nodiscard]] const glm::mat4& getWorldMatrix();

  // Counts the times the world vertices were rebuilt; a cache keyed on it is current only while it matches.
  [[nodiscard]] uint64_t getWorldVerticesGeneration() const;

  [[nodiscard]] const std::optional<MassCache>& getMassCache() const;

  void setMassCache(const MassCache& cache);

  [[nodiscard]] const std::optional<FaceOutlines>& getFaceOutlines() const;

  void setFaceOutlines(FaceOutlines outlines);

  [[nodiscard]] const std::optional<FaceNormalCache>& getFaceNormalCache() const;

  void setFaceNormalCache(FaceNormalCache cache);

  // Moves the cache out, leaving none, so the sim can refill its storage rather than allocate anew.
  [[nodiscard]] std::optional<FaceNormalCache> takeFaceNormalCache();

  [[nodiscard]] const std::optional<WorldFaceCache>& getWorldFaceCache() const;

  void setWorldFaceCache(WorldFaceCache cache);

  // Moves the cache out, leaving none, so the sim can refill its storage rather than allocate anew.
  [[nodiscard]] std::optional<WorldFaceCache> takeWorldFaceCache();

  [[nodiscard]] const std::optional<Enclosure>& getEnclosure() const;

  void setEnclosure(const Enclosure& enclosure);

  // The vertex furthest along direction, the first of equals winning; the origin when there are none.
  [[nodiscard]] static glm::vec3 furthestOf(std::span<const glm::vec3> vertices, const glm::vec3& direction);

  [[nodiscard]] nlohmann::json serialize() override;

  void loadFromJSON(const nlohmann::json& componentData) override;

  [[nodiscard]] glm::vec3 getPosition() override;
  [[nodiscard]] glm::vec3 getScale() override;
  [[nodiscard]] glm::vec3 getRotation() override;

  glm::vec3 findFurthestPoint(const glm::vec3& direction) override;

  void pack(net::Message& message) const override;

  void unpack(net::MessageReader& messageReader) override;

  // The live and authored offsets differ, so switching between them changes the cached world vertices.
  void start() override;

  void stop() override;

private:
  ConvexHull m_hull;
  uuids::uuid m_sourceModel;

  std::vector<glm::vec3> m_worldVertices;

  glm::mat4 m_worldMatrix{ 1.0f };

  uint64_t m_currentTransformUpdateID = 255;

  uint64_t m_worldVerticesGeneration = 0;

  std::optional<MassCache> m_massCache;

  std::optional<FaceOutlines> m_faceOutlines;

  std::optional<FaceNormalCache> m_faceNormalCache;

  std::optional<WorldFaceCache> m_worldFaceCache;

  std::optional<Enclosure> m_enclosure;

  // Editing the collider's own offset or hull doesn't bump the transform's update id, so force a rebuild.
  bool m_meshDirty = true;

  ComponentVariable<glm::vec3> m_position = ComponentVariable(glm::vec3(0));
  ComponentVariable<glm::vec3> m_scale = ComponentVariable(glm::vec3(1));
  ComponentVariable<glm::vec3> m_rotation = ComponentVariable(glm::vec3(0));

  // Every persisted field, read and checked as a whole before any of it is assigned.
  struct Data {
    glm::vec3 position{ 0.0f };
    glm::vec3 scale{ 1.0f };
    glm::vec3 rotation{ 0.0f };
    uuids::uuid sourceModel;
    ConvexHull hull;
    bool renderCollider = false;
    bool isTrigger = false;
    uint32_t layer = 0;
    uint32_t mask = 0xFFFFFFFFu;
    float bounciness = 0.0f;
  };

  void generateWorldVertices(const Transform& transform);

  [[nodiscard]] std::shared_ptr<Transform> ownerTransform();

  void assign(Data data);

  void invalidateGeometry();
};

#endif //CONVEXMESHCOLLIDER_H
