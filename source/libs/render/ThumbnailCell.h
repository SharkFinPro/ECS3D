#ifndef THUMBNAILCELL_H
#define THUMBNAILCELL_H

#include <cstddef>
#include <cstdint>
#include <vector>

namespace thumbnail
{
  constexpr std::uint32_t cellSide = 128;

  // One thumbnail on its way into an atlas: tightly packed RGBA8 rows, top row first.
  struct CellImage
  {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> pixels;
  };

  [[nodiscard]] inline bool fitsCell(const CellImage& image)
  {
    return image.width > 0 && image.height > 0 && image.width <= cellSide && image.height <= cellSide &&
           image.pixels.size() == static_cast<std::size_t>(image.width) * image.height * 4;
  }
}

#endif //THUMBNAILCELL_H
