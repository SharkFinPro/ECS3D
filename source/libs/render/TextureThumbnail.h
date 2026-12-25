#ifndef TEXTURETHUMBNAIL_H
#define TEXTURETHUMBNAIL_H

#include "ThumbnailCell.h"
#include "ThumbnailImage.h"
#include <cstdint>
#include <optional>
#include <span>

namespace thumbnail
{
  constexpr std::uint32_t textureThumbnailSide = cellSide;
  constexpr std::uint32_t maxTextureSide = 16384;
  constexpr std::uint64_t maxDecodedBytes = 512ULL * 1024 * 1024;

  // Whether an image with this header is small enough to decode.
  [[nodiscard]] bool isDecodableSize(std::uint32_t width, std::uint32_t height, std::uint32_t bytesPerPixel);

  // Decodes an image file's bytes and shrinks them to fit textureThumbnailSide. Nullopt for anything stb_image
  // cannot decode or whose header asks for more than isDecodableSize allows. Safe to call from any thread.
  [[nodiscard]] std::optional<RgbaImage> decodeThumbnail(std::span<const std::uint8_t> fileBytes);
}

#endif //TEXTURETHUMBNAIL_H
