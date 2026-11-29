#ifndef MODELIMPORTCHECK_H
#define MODELIMPORTCHECK_H

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>

// A cheap look at a file picked for Import Model, so one that is plainly not the format its extension claims is
// refused before it is copied into the project. A file that passes can still fail to parse; the renderer logs that
// when it loads the model.
namespace modelImportCheck {
  // How much of a file the checks read. A .gltf can embed hundreds of megabytes of base64 buffers, so only a file
  // that fits in the head is parsed whole.
  inline constexpr std::size_t headBytes = 65536;

  // How far into the head a NUL byte counts against a text format.
  inline constexpr std::size_t nulScanBytes = 4096;

  inline constexpr std::string_view fbxBinaryMagic = "Kaydara FBX Binary  ";

  // A file that fits in the head must parse as a JSON object with an "asset" member. A larger one only has to start
  // like a JSON object, since writers do not all put "asset" first.
  [[nodiscard]] inline bool looksLikeGltf(std::string_view head, const std::uintmax_t fileSize)
  {
    if (head.size() < fileSize)
    {
      if (head.starts_with("\xEF\xBB\xBF"))
      {
        head.remove_prefix(3);
      }

      const auto first = head.find_first_not_of(" \t\r\n");
      return first != std::string_view::npos && head[first] == '{';
    }

    const auto parsed = nlohmann::json::parse(head.begin(), head.end(), nullptr, false);
    return parsed.is_object() && parsed.contains("asset");
  }

  // head is the file's leading bytes (at most headBytes) and fileSize its full length. Returns the reason the
  // file is refused, or nothing when it looks like its format. An extension with no check is accepted.
  [[nodiscard]] inline std::optional<std::string> refusalReason(std::string extension, const std::string_view head,
                                                                const std::uintmax_t fileSize)
  {
    std::ranges::transform(extension, extension.begin(), [](const unsigned char c) {
      return static_cast<char>(std::tolower(c));
    });

    const bool hasNul = head.substr(0, nulScanBytes).find('\0') != std::string_view::npos;

    if (extension == ".glb")
    {
      if (fileSize < 12 || !head.starts_with("glTF"))
      {
        return "This file is not a valid .glb model.";
      }
    }
    else if (extension == ".gltf")
    {
      if (!looksLikeGltf(head, fileSize))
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

    std::string head(headBytes, '\0');
    in.read(head.data(), static_cast<std::streamsize>(headBytes));
    head.resize(static_cast<std::size_t>(in.gcount()));

    return refusalReason(file.extension().string(), head, size);
  }
}

#endif //MODELIMPORTCHECK_H
