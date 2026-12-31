#ifndef MODELTHUMBNAIL_H
#define MODELTHUMBNAIL_H

#include "ThumbnailImage.h"
#include <glm/vec3.hpp>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>

namespace thumbnail
{
  // Importing takes many times a file's size in memory, and up to four files are read at once.
  constexpr std::uintmax_t maxModelFileBytes = 128ULL * 1024 * 1024;

  // Whether the file's extension, in any case, is one the model import dialog offers.
  [[nodiscard]] bool isModelFile(const std::filesystem::path& file);

  // A software-rendered picture of a triangle mesh on a transparent background, seen from the front right and
  // above. A vertex without a usable normal takes its face's. Triangles with an index out of range or a
  // non-finite corner are skipped. Nullopt when nothing can be drawn, or the mesh overdraws the picture far
  // beyond what a model does. Safe to call from any thread.
  [[nodiscard]] std::optional<RgbaImage> drawModelThumbnail(std::span<const glm::vec3> positions,
                                                            std::span<const glm::vec3> normals,
                                                            std::span<const std::uint32_t> indices);
}

#endif //MODELTHUMBNAIL_H
