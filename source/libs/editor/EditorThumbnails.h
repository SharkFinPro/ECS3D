#ifndef EDITORTHUMBNAILS_H
#define EDITORTHUMBNAILS_H

#include <cstddef>
#include <memory>

class AssetRegistry;
class GpuAssetCache;

// Gives the editor's GpuAssetCache its TextureThumbnails, shared by the Assets panel and every asset slot, and
// drives them once a frame whichever panels are open.
class EditorThumbnails
{
public:
  EditorThumbnails(std::shared_ptr<GpuAssetCache> assetCache, const AssetRegistry* assetRegistry);

  ~EditorThumbnails();

  EditorThumbnails(const EditorThumbnails&) = delete;
  EditorThumbnails& operator=(const EditorThumbnails&) = delete;

  // Before any panel draws.
  void beginFrame();

  // After every panel has drawn: queued work for a picture nothing asked for is dropped.
  void endFrame();

private:
  std::shared_ptr<GpuAssetCache> m_assetCache;
  const AssetRegistry* m_assetRegistry;
  std::size_t m_registryVersion = 0;
};

#endif //EDITORTHUMBNAILS_H
