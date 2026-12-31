#ifndef THUMBNAILDECODER_H
#define THUMBNAILDECODER_H

#include "ThumbnailStore.h"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>

namespace thumbnail
{
  // The most bytes a model file may hold to be drawn, or nullopt for a file that is no model (by extension, in
  // any case). Importing takes many times that in memory, and closing the editor waits for running imports, so
  // the text formats, which are slow to import, get less.
  [[nodiscard]] std::optional<std::uintmax_t> maxModelFileBytes(const std::filesystem::path& file);

  // Reads and draws a model file.
  using ModelDrawer = std::function<std::optional<RgbaImage>(const std::filesystem::path&)>;

  // A ThumbnailStore decoder: model files within their limit go to drawModel, and files that are no model are
  // decoded as images. A glTF file's size includes the files it names.
  [[nodiscard]] ThumbnailStore::Decoder makeThumbnailDecoder(ModelDrawer drawModel);
}

#endif //THUMBNAILDECODER_H
