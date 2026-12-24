#include "ThumbnailAtlas.h"
#include <algorithm>
#include <cstddef>

namespace thumbnail
{
  namespace
  {
    // The top left texel of the cell, gutter included.
    std::uint32_t cellLeft(const std::uint32_t cell)
    {
      return (cell % cellsPerRow) * cellStride;
    }

    std::uint32_t cellTop(const std::uint32_t cell)
    {
      return (cell / cellsPerRow) * cellStride;
    }
  }

  UvRect uvRect(const AtlasSlot& slot)
  {
    constexpr float texel = 1.0f / pageSide;
    const std::uint32_t left = cellLeft(slot.cell) + cellGutter;
    const std::uint32_t top = cellTop(slot.cell) + cellGutter;

    return { left * texel, top * texel, (left + slot.width) * texel, (top + slot.height) * texel };
  }

  bool composeCell(std::vector<std::uint8_t>& page, const std::uint32_t cell, const CellImage& image)
  {
    if (cell >= cellsPerPage || !fitsCell(image) || page.size() != std::size_t{pageSide} * pageSide * 4)
    {
      return false;
    }

    for (std::uint32_t y = 0; y < cellStride; ++y)
    {
      std::uint8_t* out = &page[((cellTop(cell) + y) * std::size_t{pageSide} + cellLeft(cell)) * 4];
      std::fill_n(out, cellStride * 4, std::uint8_t{0});
      if (y >= image.height + 2 * cellGutter)
      {
        continue;
      }

      const std::uint32_t sourceY = std::min(y < cellGutter ? 0 : y - cellGutter, image.height - 1);
      for (std::uint32_t x = 0; x < image.width + 2 * cellGutter; ++x)
      {
        const std::uint32_t sourceX = std::min(x < cellGutter ? 0 : x - cellGutter, image.width - 1);
        std::copy_n(&image.pixels[(sourceY * std::size_t{image.width} + sourceX) * 4], 4, out + x * 4);
      }
    }

    return true;
  }

  std::optional<AtlasSlot> ThumbnailAtlas::assign(const std::string& id, const std::uint32_t width,
                                                  const std::uint32_t height)
  {
    if (width == 0 || height == 0 || width > cellSide || height > cellSide)
    {
      return std::nullopt;
    }

    auto found = m_slots.find(id);
    if (found == m_slots.end())
    {
      std::uint32_t index = m_used;
      if (m_free.empty())
      {
        ++m_used;
      }
      else
      {
        index = *m_free.begin();
        m_free.erase(m_free.begin());
      }

      found = m_slots.emplace(id, AtlasSlot{index / cellsPerPage, index % cellsPerPage}).first;
    }

    found->second.width = width;
    found->second.height = height;
    return found->second;
  }

  void ThumbnailAtlas::release(const std::string& id)
  {
    const auto found = m_slots.find(id);
    if (found == m_slots.end())
    {
      return;
    }

    m_free.insert(found->second.page * cellsPerPage + found->second.cell);
    m_slots.erase(found);
  }

  void ThumbnailAtlas::clear()
  {
    m_slots.clear();
    m_free.clear();
    m_used = 0;
  }

  std::optional<AtlasSlot> ThumbnailAtlas::find(const std::string& id) const
  {
    const auto found = m_slots.find(id);
    if (found == m_slots.end())
    {
      return std::nullopt;
    }

    return found->second;
  }
}
