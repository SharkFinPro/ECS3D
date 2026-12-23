#include "ThumbnailPageLoader.h"
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/assets/AssetManager.h>
#include <VulkanEngine/components/assets/textures/Texture2D.h>
#include <string>
#include <unordered_map>
#include <utility>

TextureThumbnails::PageLoader makeThumbnailPageLoader(std::shared_ptr<vke::VulkanEngine> renderer)
{
  const auto textures = std::make_shared<std::unordered_map<std::uint64_t, std::shared_ptr<vke::Texture2D>>>();

  TextureThumbnails::PageLoader loader;
  loader.load = [renderer, textures](const std::filesystem::path& file) {
    auto texture = renderer->getAssetManager()->loadTexture(file.string().c_str(), false);
    const auto id = static_cast<std::uint64_t>(texture->getImGuiTexture());
    textures->emplace(id, std::move(texture));
    return id;
  };
  loader.release = [renderer, textures](const std::uint64_t id) {
    if (const auto found = textures->find(id); found != textures->end())
    {
      // Deferred by the engine until no frame in flight can still draw it.
      renderer->getAssetManager()->release(std::move(found->second));
      textures->erase(found);
    }
  };

  return loader;
}
