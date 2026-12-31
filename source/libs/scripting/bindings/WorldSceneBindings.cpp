#include "WorldBindings.h"
#include "BindingContext.h"
#include <Log.h>
#include <PrintableText.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <uuid.h>

namespace {
  // The uuids of the listed objects that can be carried; the rest are warned about.
  std::vector<uuids::uuid> carriedObjects(const ObjectManager& objectManager, const std::string_view list)
  {
    std::vector<uuids::uuid> carried;

    for (std::size_t start = 0; start < list.size();)
    {
      const auto comma = list.find(',', start);
      const auto end = comma == std::string_view::npos ? list.size() : comma;
      const std::string text(list.substr(start, end - start));
      start = end + 1;

      const auto uuid = uuids::uuid::from_string(text);
      const auto object = uuid ? objectManager.getObjectByUUID(*uuid) : nullptr;

      if (object && !objectManager.isMarkedForDeletion(object))
      {
        carried.push_back(*uuid);
      }
      else
      {
        Log::warn(LogCategory::script, "World.loadScene: '" + printableText(text)
          + "' is not a live object, so it is not carried.");
      }
    }

    return carried;
  }
}

bool WorldBindingsProvider::bindLoadScene(const char* name, const char* carriedUuids)
{
  const auto objectManager = BindingContext::getObjectManager();

  if (!objectManager || !objectManager->isStarted())
  {
    Log::warn(LogCategory::script, "World.loadScene refused: the scene is not running.");
    return false;
  }

  const std::string sceneName = name ? name : "";
  const auto& query = BindingContext::getSceneQuery();
  const auto scene = query ? query(sceneName) : std::nullopt;

  if (!scene)
  {
    Log::error(LogCategory::script, "World.loadScene: no scene is named '" + printableText(sceneName) + "'.");
    return false;
  }

  BindingContext::requestSceneChange({ *scene, carriedObjects(*objectManager, carriedUuids ? carriedUuids : "") });

  return true;
}
