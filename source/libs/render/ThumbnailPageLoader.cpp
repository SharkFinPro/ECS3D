#include "ThumbnailPageLoader.h"
#include <Log.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/assets/AssetManager.h>
#include <VulkanEngine/components/assets/textures/Texture2D.h>
#include <cstdint>
#include <exception>
#include <string>
#include <unordered_map>
#include <utility>

TextureThumbnails::PageLoader makeThumbnailPageLoader(std::shared_ptr<vke::VulkanEngine> renderer)
{
  const auto textures = std::make_shared<std::unordered_map<std::uint64_t, std::shared_ptr<vke::Texture2D>>>();

  TextureThumbnails::PageLoader loader;
  loader.load = [renderer, textures, next = std::uint64_t{ 0 }](const std::filesystem::path& file) mutable {
    auto texture = renderer->getAssetManager()->loadTexture(file.string().c_str(), false);
    // A page's file is deleted once it is loaded, so mip levels the engine took away could not be read back.
    renderer->getAssetManager()->pinTexture(texture);
    textures->emplace(++next, std::move(texture));
    return next;
  };
  loader.release = [renderer, textures](const std::uint64_t id) {
    if (const auto found = textures->find(id); found != textures->end())
    {
      // Deferred by the engine until no frame in flight can still draw it.
      renderer->getAssetManager()->release(std::move(found->second));
      textures->erase(found);
    }
  };

  loader.drawnId = [textures, logged = false](const std::uint64_t id) mutable -> std::uint64_t {
    const auto found = textures->find(id);
    if (found == textures->end())
    {
      return 0;
    }

    try
    {
      return static_cast<std::uint64_t>(found->second->getImGuiTexture());
    }
    catch (const std::exception& e)
    {
      // An icon stands in. The next frame asks again.
      if (!logged)
      {
        logged = true;
        Log::warn(LogCategory::editor, std::string("Could not draw a thumbnail page or preview: ") + e.what());
      }
      return 0;
    }
  };

  return loader;
}
