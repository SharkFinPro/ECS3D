#ifndef THUMBNAILPAGELOADER_H
#define THUMBNAILPAGELOADER_H

#include "TextureThumbnails.h"
#include <memory>

namespace vke {
  class VulkanEngine;
}

// Loads thumbnail pages as engine textures whose ids ImGui can draw.
[[nodiscard]] TextureThumbnails::PageLoader makeThumbnailPageLoader(std::shared_ptr<vke::VulkanEngine> renderer);

#endif //THUMBNAILPAGELOADER_H
