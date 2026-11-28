#ifndef MODELIMPORTCHECK_H
#define MODELIMPORTCHECK_H

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>

// A cheap look at a file picked for Import Model, so one that is plainly not the format its extension claims is
// refused before it is copied into the project. A file that passes can still fail to parse; the renderer logs that
// when it loads the model.
namespace modelImportCheck {
  // How much of a file the checks need, except .gltf, which is parsed whole.
  inline constexpr std::size_t headBytes = 4096;

  inline constexpr std::string_view fbxBinaryMagic = "Kaydara FBX Binary  ";

  // head is the file's leading bytes (all of them for .gltf) and fileSize its full length. Returns the reason the
  // file is refused, or nothing when it looks like its format. An extension with no check is accepted.
  [[nodiscard]] inline std::optional<std::string> refusalReason(std::string extension, const std::string_view head,
                                                                const std::uintmax_t fileSize)
  {
    std::ranges::transform(extension, extension.begin(), [](const unsigned char c) {
      return static_cast<char>(std::tolower(c));
    });

    const bool hasNul = head.substr(0, headBytes).find('\0') != std::string_view::npos;

    if (extension == ".glb")
    {
      if (fileSize < 12 || !head.starts_with("glTF"))
      {
        return "This file is not a valid .glb model.";
      }
    }
    else if (extension == ".gltf")
    {
      const auto parsed = nlohmann::json::parse(head.begin(), head.end(), nullptr, false);
      if (!parsed.is_object() || !parsed.contains("asset"))
      {
        return "This file is not a valid .gltf model.";
      }
    }
    else if (extension == ".fbx")
    {
      if (fileSize == 0 || (hasNul && !head.starts_with(fbxBinaryMagic)))
      {
        return "This file is not a valid .fbx model.";
      }
    }
    else if (extension == ".obj")
    {
      if (fileSize == 0 || hasNul)
      {
        return "This file is not a valid .obj model.";
      }
    }

    return std::nullopt;
  }

  // Reads what refusalReason needs from the file. An unreadable file is refused.
  [[nodiscard]] inline std::optional<std::string> refusalReason(const std::filesystem::path& file)
  {
    std::error_code ec;
    const auto size = std::filesystem::file_size(file, ec);
    std::ifstream in(file, std::ios::binary);
    if (ec || !in)
    {
      return "The file could not be read.";
    }

    const auto extension = file.extension().string();
    const bool whole = std::ranges::equal(extension, std::string_view(".gltf"), [](const char a, const char b) {
      return std::tolower(static_cast<unsigned char>(a)) == b;
    });

    std::string head;
    if (whole)
    {
      head.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    else
    {
      head.resize(headBytes);
      in.read(head.data(), static_cast<std::streamsize>(headBytes));
      head.resize(static_cast<std::size_t>(in.gcount()));
    }

    return refusalReason(extension, head, size);
  }
}

#endif //MODELIMPORTCHECK_H
