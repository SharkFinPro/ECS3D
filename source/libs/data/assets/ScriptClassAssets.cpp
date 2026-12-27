#include "ScriptClassAssets.h"
#include "AssetRegistry.h"
#include <unordered_map>
#include <unordered_set>

namespace {
  // Fixed forever: changing it changes every derived uuid.
  const uuids::uuid scriptClassNamespace =
    uuids::uuid::from_string("5c0e6a3e-2b7f-4c1d-9a54-8d1f3b6e7a20").value();

  ScriptKind kindOf(const ScriptClassInfo& info)
  {
    return info.sceneScript ? ScriptKind::Scene : ScriptKind::Object;
  }

  // Takes the text up to the next separator off the front.
  std::string_view takeField(std::string_view& text, const char separator)
  {
    const auto end = text.find(separator);
    const auto field = text.substr(0, end);
    text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);

    return field;
  }
}

std::vector<ScriptClassInfo> parseScriptClassList(std::string_view joined)
{
  std::vector<ScriptClassInfo> classes;

  while (!joined.empty())
  {
    auto line = takeField(joined, '\n');
    const auto name = takeField(line, '\t');
    const auto kind = takeField(line, '\t');

    if (!name.empty())
    {
      classes.push_back({ std::string(name), kind == "scene", line == "preview" });
    }
  }

  return classes;
}

uuids::uuid scriptClassUuid(const std::string& className)
{
  return uuids::uuid_name_generator(scriptClassNamespace)(className);
}

bool syncScriptClassAssets(AssetRegistry& registry, const std::optional<std::vector<ScriptClassInfo>>& compiled)
{
  if (!compiled)
  {
    return false;
  }

  std::unordered_map<std::string, ScriptClassInfo> classes;
  for (const auto& info : *compiled)
  {
    if (!info.name.empty())
    {
      classes.emplace(info.name, info);
    }
  }

  bool changed = false;
  std::unordered_set<std::string> known;
  std::vector<uuids::uuid> stale;

  for (const auto& [uuid, record] : registry.getAssets())
  {
    if (record.type != AssetType::Script)
    {
      continue;
    }

    known.insert(record.className);
    if (!classes.contains(record.className) && record.path.empty())
    {
      stale.push_back(uuid);
    }
  }

  for (const auto& uuid : stale)
  {
    registry.removeAsset(uuid);
    changed = true;
  }

  std::vector<uuids::uuid> scripts;
  for (const auto& [uuid, record] : registry.getAssets())
  {
    if (record.type == AssetType::Script)
    {
      scripts.push_back(uuid);
    }
  }

  for (const auto& uuid : scripts)
  {
    const auto found = classes.find(registry.getByUUID(uuid)->className);
    changed |= found != classes.end()
      ? registry.setScriptKind(uuid, kindOf(found->second), found->second.hasPreview)
      : registry.setScriptKind(uuid, ScriptKind::Either, false);
  }

  for (const auto& [name, info] : classes)
  {
    if (known.contains(name) || registry.getByUUID(scriptClassUuid(name)))
    {
      continue;
    }

    registry.registerAsset({ .uuid = scriptClassUuid(name), .type = AssetType::Script, .className = name,
                             .scriptKind = kindOf(info), .hasPreview = info.hasPreview });
    changed = true;
  }

  return changed;
}
