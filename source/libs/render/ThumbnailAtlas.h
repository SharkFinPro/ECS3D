#ifndef THUMBNAILATLAS_H
#define THUMBNAILATLAS_H

#include "ThumbnailCell.h"
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace thumbnail
{
  constexpr std::uint32_t pageSide = 1024;
  constexpr std::uint32_t cellGutter = 2;
  constexpr std::uint32_t cellStride = cellSide + 2 * cellGutter;
  constexpr std::uint32_t cellsPerRow = pageSide / cellStride;
  constexpr std::uint32_t cellsPerPage = cellsPerRow * cellsPerRow;

  struct AtlasSlot
  {
    std::uint32_t page = 0;
    std::uint32_t cell = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
  };

  struct UvRect
  {
    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 0.0f;
    float v1 = 0.0f;
  };

  // The texels the slot's image covers, without the gutter, so the tile keeps the image's aspect.
  [[nodiscard]] UvRect uvRect(const AtlasSlot& slot);

  // Draws the image into its cell of a pageSide x pageSide RGBA8 page, repeating its edge texels into the
  // gutter so that filtering never reaches a neighbor. False, leaving the page alone, for a bad size or cell.
  bool composeCell(std::vector<std::uint8_t>& page, std::uint32_t cell, const RgbaImage& image);

  // Which cell of which page each asset has. Not thread-safe.
  class ThumbnailAtlas
  {
  public:
    // An id keeps its cell until released. Nullopt for a size no cell holds.
    std::optional<AtlasSlot> assign(const std::string& id, std::uint32_t width, std::uint32_t height);

    void release(const std::string& id);
    void clear();

    [[nodiscard]] std::optional<AtlasSlot> find(const std::string& id) const;

  private:
    std::unordered_map<std::string, AtlasSlot> m_slots;
    std::set<std::uint32_t> m_free;
    std::uint32_t m_used = 0;
  };
}

#endif //THUMBNAILATLAS_H
