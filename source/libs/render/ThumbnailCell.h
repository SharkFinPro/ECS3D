#ifndef THUMBNAILCELL_H
#define THUMBNAILCELL_H

#include "ThumbnailImage.h"
#include <cstddef>
#include <cstdint>

namespace thumbnail
{
  constexpr std::uint32_t cellSide = 128;

  [[nodiscard]] inline bool fitsCell(const RgbaImage& image)
  {
    return image.width > 0 && image.height > 0 && image.width <= cellSide && image.height <= cellSide &&
           image.pixels.size() == static_cast<std::size_t>(image.width) * image.height * 4;
  }
}

#endif //THUMBNAILCELL_H
