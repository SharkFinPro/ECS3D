#include "ThumbnailDecoder.h"
#include "TextureThumbnail.h"
#include <ModelFileReferences.h>
#include <ProjectPaths.h>
#include <cctype>
#include <string>
#include <system_error>
#include <utility>

namespace thumbnail
{
  namespace
  {
    constexpr std::uintmax_t mebibyte = 1024 * 1024;

    std::string lowerExtension(const std::filesystem::path& file)
    {
      std::string lower;
      for (const char8_t c : file.extension().u8string())
      {
        lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      }

      return lower;
    }

    // Whether a glTF file and the files it names stay within the limit. A missing one counts nothing. A list
    // that cannot be made, as for a file named outside the model's folder, cannot be measured.
    bool fitsWithReferences(const std::filesystem::path& file, std::uintmax_t bytes, const std::uintmax_t limit)
    {
      const auto references = findModelFileReferences(file);
      if (!references.error.empty())
      {
        return false;
      }

      for (const auto& reference : references.files)
      {
        std::error_code error;
        const auto size = std::filesystem::file_size(file.parent_path() / pathFromUtf8(reference.c_str()), error);
        bytes += error ? 0 : size;
      }

      return bytes <= limit;
    }
  }

  std::optional<std::uintmax_t> maxModelFileBytes(const std::filesystem::path& file)
  {
    const auto extension = lowerExtension(file);
    if (extension == ".glb" || extension == ".gltf")
    {
      return 64 * mebibyte;
    }

    if (extension == ".obj" || extension == ".fbx")
    {
      return 32 * mebibyte;
    }

    return std::nullopt;
  }

  ThumbnailStore::Decoder makeThumbnailDecoder(ModelDrawer drawModel)
  {
    return [drawModel = std::move(drawModel)](const std::filesystem::path& source,
                                              const std::span<const std::uint8_t> bytes) -> std::optional<RgbaImage> {
      const auto limit = maxModelFileBytes(source);
      if (!limit)
      {
        return decodeThumbnail(bytes);
      }

      const auto extension = lowerExtension(source);
      const bool gltf = extension == ".glb" || extension == ".gltf";
      if (bytes.size() > *limit || (gltf && !fitsWithReferences(source, bytes.size(), *limit)))
      {
        return std::nullopt;
      }

      return drawModel(source);
    };
  }
}
