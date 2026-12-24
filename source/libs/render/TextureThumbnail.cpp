#include "TextureThumbnail.h"
#include <climits>
#include <memory>

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_NO_STDIO
#include <stb_image.h>

namespace thumbnail
{
  bool isDecodableSize(const std::uint32_t width, const std::uint32_t height, const std::uint32_t bytesPerPixel)
  {
    if (width == 0 || height == 0 || width > maxTextureSide || height > maxTextureSide)
    {
      return false;
    }

    return static_cast<std::uint64_t>(width) * height * bytesPerPixel <= maxDecodedBytes;
  }

  namespace
  {
    bool headerAllowsDecoding(const stbi_uc* data, const int size)
    {
      int width = 0;
      int height = 0;
      int channels = 0;
      if (stbi_info_from_memory(data, size, &width, &height, &channels) == 0 || width <= 0 || height <= 0)
      {
        return false;
      }

      // stb_image holds a 16-bit or float image at its own depth before reducing it to 8 bits.
      std::uint32_t bytesPerPixel = 4;
      if (stbi_is_hdr_from_memory(data, size) != 0)
      {
        bytesPerPixel = 16;
      }
      else if (stbi_is_16_bit_from_memory(data, size) != 0)
      {
        bytesPerPixel = 8;
      }

      return isDecodableSize(static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), bytesPerPixel);
    }
  }

  std::optional<RgbaImage> decodeThumbnail(const std::span<const std::uint8_t> fileBytes)
  {
    if (fileBytes.empty() || fileBytes.size() > static_cast<std::size_t>(INT_MAX))
    {
      return std::nullopt;
    }

    const auto* data = fileBytes.data();
    const int size = static_cast<int>(fileBytes.size());
    if (!headerAllowsDecoding(data, size))
    {
      return std::nullopt;
    }

    int width = 0;
    int height = 0;
    int channels = 0;
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
      stbi_load_from_memory(data, size, &width, &height, &channels, 4), &stbi_image_free);
    if (!pixels)
    {
      return std::nullopt;
    }

    const auto decodedWidth = static_cast<std::uint32_t>(width);
    const auto decodedHeight = static_cast<std::uint32_t>(height);
    const std::size_t decodedBytes = static_cast<std::size_t>(decodedWidth) * decodedHeight * 4;

    return shrinkToFit({pixels.get(), decodedBytes}, decodedWidth, decodedHeight, textureThumbnailSide);
  }
}
