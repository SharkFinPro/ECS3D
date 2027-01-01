#include "ProjectChecksum.h"
#include "DriftDetector.h"
#include "ProjectFingerprint.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Component.h"
#include "objects/components/Script.h"
#include "scenes/SceneAsset.h"
#include <nlohmann/json.hpp>
#include <Protocol.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {
  enum class JsonTag : uint8_t {
    null,
    boolean,
    number,
    wideInteger,
    string,
    array,
    object
  };

  void writeCanonical(net::Message& out, const nlohmann::json& value);

  // An integer a double cannot hold, such as a player mask, is written exactly.
  [[nodiscard]] bool writeWideInteger(net::Message& out, const nlohmann::json& value)
  {
    constexpr int64_t exactLimit = int64_t{1} << std::numeric_limits<double>::digits;

    const bool wide = value.is_number_unsigned()
      ? value.get<uint64_t>() > static_cast<uint64_t>(exactLimit)
      : value.is_number_integer() && (value.get<int64_t>() > exactLimit || value.get<int64_t>() < -exactLimit);
    if (!wide)
    {
      return false;
    }

    out.write(JsonTag::wideInteger);
    out.write(value.is_number_unsigned() || value.get<int64_t>() >= 0);
    out.write(value.get<uint64_t>());

    return true;
  }

  // Numbers are read at float precision and integers as the same kind, since a field read back from a C# instance
  // can spell the value an editor sent differently. -0 is 0, and a non-finite number is the null it crosses as.
  void writeCanonicalNumber(net::Message& out, const nlohmann::json& value)
  {
    if (writeWideInteger(out, value))
    {
      return;
    }

    double number = value.get<double>();
    if (!std::isfinite(number))
    {
      out.write(JsonTag::null);
      return;
    }

    if (value.is_number_float() && std::abs(number) <= std::numeric_limits<float>::max())
    {
      number = static_cast<float>(number);
    }

    out.write(JsonTag::number);
    out.write(number == 0.0 ? 0.0 : number);
  }

  void writeCanonicalContainer(net::Message& out, const nlohmann::json& value)
  {
    out.write(value.is_array() ? JsonTag::array : JsonTag::object);
    out.write(static_cast<uint32_t>(value.size()));

    if (value.is_array())
    {
      for (const auto& item : value)
      {
        writeCanonical(out, item);
      }

      return;
    }

    for (const auto& [key, item] : value.items())
    {
      out.writeString(key);
      writeCanonical(out, item);
    }
  }

  void writeCanonical(net::Message& out, const nlohmann::json& value)
  {
    if (value.is_boolean())
    {
      out.write(JsonTag::boolean);
      out.write(value.get<bool>());
    }
    else if (value.is_number())
    {
      writeCanonicalNumber(out, value);
    }
    else if (value.is_string())
    {
      out.write(JsonTag::string);
      out.writeString(value.get_ref<const std::string&>());
    }
    else if (value.is_array() || value.is_object())
    {
      writeCanonicalContainer(out, value);
    }
    else
    {
      out.write(JsonTag::null);
    }
  }

  [[nodiscard]] std::string fieldName(const nlohmann::json& field)
  {
    const bool named = field.is_object() && field.contains("name") && field.at("name").is_string();
    return named ? field.at("name").get<std::string>() : std::string();
  }

  // A script's field list is looked up by name, so its order is not part of the value.
  void writeScriptFields(net::Message& out, const nlohmann::json& fields)
  {
    if (!fields.is_array())
    {
      writeCanonical(out, fields);
      return;
    }

    auto sorted = fields.get<std::vector<nlohmann::json>>();
    std::ranges::stable_sort(sorted, {}, fieldName);

    out.write(static_cast<uint32_t>(sorted.size()));
    for (const auto& field : sorted)
    {
      writeCanonical(out, field);
    }
  }

  template <typename Scripts>
  void writeScripts(net::Message& out, const Scripts& scripts, const ChecksumScope scope)
  {
    out.write(static_cast<uint32_t>(scripts.size()));
    for (const auto& component : scripts)
    {
      const auto script = std::static_pointer_cast<Script>(component);
      out.writeString(script->getClassName());

      if (scope == ChecksumScope::values)
      {
        writeScriptFields(out, script->getFields());
      }
    }
  }

  void writeComponents(net::Message& out, const Object& object, const ChecksumScope scope)
  {
    std::vector<const Component*> components;
    for (const auto& [type, component] : object.getComponents())
    {
      components.push_back(component.get());
    }

    std::ranges::sort(components, {}, &Component::getPackedType);

    out.write(static_cast<uint32_t>(components.size()));
    for (const auto* component : components)
    {
      if (scope == ChecksumScope::values)
      {
        component->pack(out);
      }
      else
      {
        out.write(component->getPackedType());
      }
    }
  }

  void writeObject(net::Message& out, const Object& object, const ChecksumScope scope)
  {
    out.writeString(object.getUUIDString());

    // Object::pack cuts a name at its first NUL, so a view never holds what follows it.
    const auto name = object.getName();
    out.writeString(std::string_view(name).substr(0, name.find('\0')));

    writeComponents(out, object, scope);
    writeScripts(out, object.getScripts(), scope);

    out.write(static_cast<uint32_t>(object.getChildren().size()));
    for (const auto& child : object.getChildren())
    {
      writeObject(out, *child, scope);
    }
  }

  void writeScene(net::Message& out, const SceneAsset& scene, const ChecksumScope scope)
  {
    out.writeString(uuids::to_string(scene.getUUID()));
    out.writeString(scene.getName());
    writeScripts(out, scene.getScripts(), scope);

    const auto objectManager = scene.getObjectManager();
    out.write(static_cast<uint32_t>(objectManager->getObjects().size()));
    for (const auto& object : objectManager->getObjects())
    {
      writeObject(out, *object, scope);
    }
  }

  // The records and fields AssetRegistry::pack sends. Scene records belong to the SceneManager.
  void writeAssets(net::Message& out, const AssetRegistry& assetRegistry)
  {
    std::vector<const AssetRecord*> records;
    for (const auto& [uuid, record] : assetRegistry.getAssets())
    {
      if (record.type != AssetType::Scene && record.type != AssetType::Unknown)
      {
        records.push_back(&record);
      }
    }

    // uuid has no full ordering, which ranges::less asks for.
    std::ranges::sort(records, std::less<>{}, [](const AssetRecord* record) { return record->uuid; });

    out.write(static_cast<uint32_t>(records.size()));
    for (const auto* record : records)
    {
      out.write(record->type);
      out.writeString(uuids::to_string(record->uuid));
      out.writeString(record->path);
      out.writeString(record->className);
      out.writeString(record->body);
      out.writeString(record->displayName);
      out.write(record->scriptKind);
      out.write(record->hasPreview);
      out.writeString(uuids::to_string(record->skeleton));
    }
  }

  void writeScenes(net::Message& out, const SceneManager& sceneManager, const ChecksumScope scope)
  {
    std::vector<const SceneAsset*> scenes;
    for (const auto& [uuid, scene] : sceneManager.getScenes())
    {
      scenes.push_back(scene.get());
    }

    std::ranges::sort(scenes, std::less<>{}, &SceneAsset::getUUID);

    out.write(static_cast<uint32_t>(scenes.size()));
    for (const auto* scene : scenes)
    {
      writeScene(out, *scene, scope);
    }

    const auto current = sceneManager.getCurrentScene();
    out.writeString(current ? uuids::to_string(current->getUUID()) : std::string());
  }
}

uint64_t projectChecksum(const AssetRegistry& assetRegistry, const SceneManager& sceneManager,
                         const ChecksumScope scope)
{
  // Never sent: a Message is the length-prefixed buffer the components already pack into.
  net::Message bytes;
  writeAssets(bytes, assetRegistry);
  writeScenes(bytes, sceneManager, scope);

  const auto view = bytes.bytes();
  return fingerprintBytes({ reinterpret_cast<const char*>(view.data()), view.size() });
}

namespace replication {

net::Message buildProjectChecksum(const ChecksumScope scope, const uint64_t hash)
{
  net::Message message(net::MessageType::projectChecksum);
  message.write(scope);
  message.write(hash);
  return message;
}

std::optional<ProjectChecksumPayload> parseProjectChecksum(const net::Message& message)
{
  net::MessageReader reader(message);
  if (reader.remaining() < sizeof(ChecksumScope) + sizeof(uint64_t))
  {
    return std::nullopt;
  }

  const auto scope = reader.read<ChecksumScope>();
  if (scope != ChecksumScope::structure && scope != ChecksumScope::values)
  {
    return std::nullopt;
  }

  return ProjectChecksumPayload{ scope, reader.read<uint64_t>() };
}

net::Message buildSnapshotRequest()
{
  return net::Message(net::MessageType::snapshotRequest);
}

bool observeProjectChecksum(DriftDetector& detector, const net::Message& message,
                            const AssetRegistry& assetRegistry, const SceneManager& sceneManager)
{
  const auto payload = parseProjectChecksum(message);
  return payload && detector.observe(payload->hash, projectChecksum(assetRegistry, sceneManager, payload->scope));
}

}
