#include "EditorApp.h"
#include <assets/AssetRegistry.h>
#include <Log.h>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <string>

void EditorApp::onUpdatePhysicsMaterial(const uuids::uuid& assetUUID, const std::string& name, const std::string& body)
{
  if (!m_assetRegistry->getByUUID(assetUUID))
  {
    Log::info(LogCategory::editor, "A physics material edit was dropped: the material no longer exists.");
    return;
  }

  onAddAsset({ { "assetType", "physicsMaterial" },
               { "uuid", uuids::to_string(assetUUID) },
               { "name", name },
               { "body", body } });
}
