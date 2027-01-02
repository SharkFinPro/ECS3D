#ifndef MISSINGASSETFALLBACK_H
#define MISSINGASSETFALLBACK_H

#include <Log.h>
#include <memory>
#include <string>
#include <unordered_set>
#include <utility>

template <typename Model, typename Texture>
struct RenderAssets {
  std::shared_ptr<Model> model;
  std::shared_ptr<Texture> texture;
  std::shared_ptr<Texture> specularMap;

  [[nodiscard]] bool operator==(const RenderAssets&) const = default;

  [[nodiscard]] bool complete() const
  {
    return model && texture && specularMap;
  }
};

// A cached entry for the same uuids that showed no placeholder has nothing better to wait for, so it is reused
// without resolving the assets again.
[[nodiscard]] inline bool canReuseWithoutResolving(const bool sameUUIDs, const bool usedPlaceholder)
{
  return sameUUIDs && !usedPlaceholder;
}

// A placeholder entry is reused only while the uuids still resolve to what they did, so a real asset arriving
// (for example after an undone delete) rebuilds it.
template <typename Model, typename Texture>
[[nodiscard]] bool canReuseAfterResolving(const bool sameUUIDs, const RenderAssets<Model, Texture>& cachedResolved,
                                          const RenderAssets<Model, Texture>& nowResolved)
{
  return sameUUIDs && cachedResolved == nowResolved;
}

template <typename Model, typename Texture>
[[nodiscard]] RenderAssets<Model, Texture> withPlaceholderTextures(RenderAssets<Model, Texture> assets,
                                                                   const std::shared_ptr<Texture>& placeholderTexture)
{
  if (!assets.texture)
  {
    assets.texture = placeholderTexture;
  }

  if (!assets.specularMap)
  {
    assets.specularMap = placeholderTexture;
  }

  return assets;
}

// Fills each missing slot with a placeholder. A missing model draws the placeholder model wearing the placeholder
// texture, so it reads as missing whatever its own texture is. A placeholder that is itself null leaves its slot null.
template <typename Model, typename Texture>
[[nodiscard]] RenderAssets<Model, Texture> withPlaceholders(RenderAssets<Model, Texture> assets,
                                                            const std::shared_ptr<Model>& placeholderModel,
                                                            const std::shared_ptr<Texture>& placeholderTexture)
{
  if (!assets.model)
  {
    assets.model = placeholderModel;
    assets.texture = placeholderTexture;
  }

  return withPlaceholderTextures(std::move(assets), placeholderTexture);
}

// Logs each missing asset once per key, so a placeholder drawn every frame does not flood the log.
class MissingAssetLog {
public:
  void report(const std::string& key, const std::string& label)
  {
    if (m_reported.insert(key).second)
    {
      Log::warn(LogCategory::assets, "Missing asset " + label + "; drawing the placeholder instead");
    }
  }

  void clear()
  {
    m_reported.clear();
  }

private:
  std::unordered_set<std::string> m_reported;
};

#endif //MISSINGASSETFALLBACK_H
