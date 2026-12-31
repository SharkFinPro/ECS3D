#ifndef BOUNDSTREE_H
#define BOUNDSTREE_H

#include <glm/common.hpp>
#include <glm/vec3.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>
#include <vector>

// An axis-aligned box. The default one is empty, for growing around points.
struct Bounds {
  glm::vec3 min{ std::numeric_limits<float>::infinity() };
  glm::vec3 max{ -std::numeric_limits<float>::infinity() };
};

// A binary tree over boxes that come, move and go one at a time, each under a small number the caller picks.
// Boxes must be finite and not empty. Its ray and sphere tests pad every box, more with distance, so an exact
// shape test that rounds a near miss into a hit still gets its candidate.
class BoundsTree {
public:
  struct Found {
    uint32_t item;
    // How far along the ray the item can first be met; 0 for a sphere query.
    float entry;
  };

  // Replaces the contents with a balanced tree, much cheaper than setting the items one by one.
  void build(std::span<const std::pair<uint32_t, Bounds>> items);

  // Adds the item, or moves it.
  void set(uint32_t item, const Bounds& bounds);

  // Does nothing for an item that is not held.
  void erase(uint32_t item);

  // dir must be unit length and maxDistance not negative. Appends in no particular order.
  void alongRay(const glm::vec3& origin, const glm::vec3& dir, float maxDistance, std::vector<Found>& out) const;

  // alongRay for a box of these half extents whose center travels the ray.
  void alongBox(const glm::vec3& center, const glm::vec3& halfExtents, const glm::vec3& dir, float maxDistance,
                std::vector<Found>& out) const;

  void nearSphere(const glm::vec3& center, float radius, std::vector<Found>& out) const;

  // How many leaves inserts have had to build again to keep the tree shallow.
  [[nodiscard]] size_t rebuiltLeaves() const;

private:
  static constexpr uint32_t none = std::numeric_limits<uint32_t>::max();

  // A leaf holds one item and has no children.
  struct Node {
    Bounds bounds;
    uint32_t parent = none;
    std::array<uint32_t, 2> children{ none, none };
    uint32_t item = none;
    uint32_t leaves = 1;
  };

  std::vector<Node> m_nodes;
  std::vector<uint32_t> m_freeNodes;
  std::vector<uint32_t> m_leafOf;
  uint32_t m_root = none;
  size_t m_rebuiltLeaves = 0;

  [[nodiscard]] uint32_t allocate();
  [[nodiscard]] uint32_t makeLeaf(uint32_t item, const Bounds& bounds);
  [[nodiscard]] uint32_t split(std::span<uint32_t> leaves);

  void attach(uint32_t leaf);
  void detach(uint32_t leaf);
  void replaceChild(uint32_t parent, uint32_t child, uint32_t replacement);
  void refit(uint32_t node);
  void shorten(uint32_t leaf);
  void rebuild(uint32_t node);

  template <typename Test>
  void walk(const Test& test, const glm::vec3& from, std::vector<Found>& out) const;
};

#endif //BOUNDSTREE_H
