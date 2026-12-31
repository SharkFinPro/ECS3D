#include "EditorThumbnails.h"
#include "AssetDisplay.h"
#include <AssetThumbnailDecoder.h>
#include <GpuAssetCache.h>
#include <UserDataDirectory.h>
#include <TextureThumbnails.h>
#include <ThumbnailPageLoader.h>
#include <assets/AssetRegistry.h>
#include <string>
#include <utility>
#include <uuid.h>

EditorThumbnails::EditorThumbnails(std::shared_ptr<GpuAssetCache> assetCache, const AssetRegistry* assetRegistry)
  : m_assetCache(std::move(assetCache)), m_assetRegistry(assetRegistry)
{
  m_assetCache->setThumbnails(std::make_shared<TextureThumbnails>(
    userDataDirectory() / "cache" / "thumbnails", makeThumbnailPageLoader(m_assetCache->getRenderer()),
    thumbnail::AtlasPageWriter::defaultInterval, makeAssetThumbnailDecoder()));
}

EditorThumbnails::~EditorThumbnails()
{
  m_assetCache->setThumbnails(nullptr);
}

void EditorThumbnails::beginFrame()
{
  auto* thumbnails = m_assetCache->thumbnails();
  thumbnails->sync(m_assetCache->getProjectRoot(), m_assetCache->getResetCount());

  if (m_assetRegistry->getVersion() != m_registryVersion)
  {
    m_registryVersion = m_assetRegistry->getVersion();
    thumbnails->retain([this](const std::string& id, const std::string& recordPath) {
      const auto uuid = uuids::uuid::from_string(id);
      const auto record = uuid ? m_assetRegistry->getByUUID(*uuid) : nullptr;
      return record && assetDisplay::hasThumbnail(record->type) && record->path == recordPath;
    });
  }

  thumbnails->beginFrame();
}

void EditorThumbnails::endFrame()
{
  m_assetCache->thumbnails()->endFrame();
}
