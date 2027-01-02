#include "EditorApp.h"
#include <assets/AssetRegistry.h>
#include <edits/AssetWireType.h>
#include <Log.h>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <string>

void EditorApp::onUpdateAssetBody(const AssetType type, const uuids::uuid& assetUUID, const std::string& name,
                                  const std::string& body)
{
  if (!m_assetRegistry->getByUUID(assetUUID))
  {
    Log::info(LogCategory::editor, "An asset edit was dropped: the asset no longer exists.");
    return;
  }

  onAddAsset({ { "assetType", edits::assetTypeToWireString(type) },
               { "uuid", uuids::to_string(assetUUID) },
               { "name", name },
               { "body", body } });
}
