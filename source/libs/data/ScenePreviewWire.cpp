#include "ScenePreviewWire.h"
#include "ComponentRegistry.h"
#include "WireTypes.h"
#include "objects/components/Component.h"
#include "objects/components/Script.h"
#include <cmath>
#include <exception>
#include <new>

namespace {
  // An object uuid and at least the component's type byte.
  constexpr std::size_t minChangeBytes = sizeof(uuids::uuid) + sizeof(ComponentType);

  std::string readClassName(net::MessageReader& reader)
  {
    auto className = reader.readString();

    if (className.empty() || className.size() > replication::maxPreviewClassNameBytes)
    {
      throw net::MessageError("Refused a scene preview class name of a bad length");
    }

    return className;
  }

  uuids::uuid readUUID(net::MessageReader& reader)
  {
    const auto uuid = reader.read<uuids::uuid>();

    if (uuid.is_nil())
    {
      throw net::MessageError("Refused a nil uuid in a scene preview message");
    }

    return uuid;
  }

  float readTime(net::MessageReader& reader)
  {
    const auto time = reader.read<float>();

    // A NaN fails both comparisons.
    if (!(time >= 0.0f && time <= 1.0f))
    {
      throw net::MessageError("Refused a scene preview time outside [0, 1]");
    }

    return time;
  }

  std::shared_ptr<Component> readComponent(net::MessageReader& reader, const ComponentRegistry& registry)
  {
    const auto type = reader.read<ComponentType>();
    const auto key = componentTypeToRegistryKey.find(type);
    auto component = key == componentTypeToRegistryKey.end() ? nullptr : registry.create(key->second);

    if (!component)
    {
      throw net::MessageError("Refused an unknown component type in a scene preview");
    }

    if (type == ComponentType::script)
    {
      std::static_pointer_cast<Script>(component)->setClassName(reader.readString());
    }

    try
    {
      component->unpack(reader);
    }
    catch (const std::bad_alloc&)
    {
      throw;
    }
    catch (const std::exception& e)
    {
      throw net::MessageError(std::string("Refused a component in a scene preview: ") + e.what());
    }

    return component;
  }

  void readShown(net::MessageReader& reader, const ComponentRegistry& registry, ScenePreviewAnswer& answer)
  {
    answer.time = readTime(reader);

    const auto count = reader.read<uint32_t>();
    if (count > reader.remaining() / minChangeBytes)
    {
      throw net::MessageError("Refused a scene preview with more changes than it can hold");
    }

    answer.changes.reserve(count);
    for (uint32_t i = 0; i < count; ++i)
    {
      const auto objectUUID = readUUID(reader);
      answer.changes.push_back({ objectUUID, readComponent(reader, registry) });
    }
  }

  void requireEnd(const net::MessageReader& reader)
  {
    if (reader.remaining() != 0)
    {
      throw net::MessageError("Refused a scene preview message with trailing bytes");
    }
  }
}

namespace replication {
  net::Message buildPreviewSceneScript(const ScenePreviewRequest& request)
  {
    net::Message message(net::MessageType::previewSceneScript);
    message.write(request.scene);
    message.writeString(request.className);
    message.write(request.on);
    message.write(request.time.has_value());

    if (request.time)
    {
      message.write(*request.time);
    }

    return message;
  }

  ScenePreviewRequest readPreviewSceneScript(const net::Message& message)
  {
    net::MessageReader reader(message);

    ScenePreviewRequest request;
    request.scene = readUUID(reader);
    request.className = readClassName(reader);
    request.on = reader.read<bool>();

    if (reader.read<bool>())
    {
      request.time = readTime(reader);
    }

    requireEnd(reader);

    return request;
  }

  net::Message buildScenePreview(const ScenePreviewAnswer& answer)
  {
    net::Message message(net::MessageType::scenePreview);
    message.write(answer.scene);
    message.writeString(answer.className);
    message.write(answer.result);

    if (answer.result != ScenePreviewResult::shown)
    {
      return message;
    }

    message.write(answer.time);
    message.write(static_cast<uint32_t>(answer.changes.size()));

    for (const auto& [objectUUID, component] : answer.changes)
    {
      message.write(objectUUID);
      component->pack(message);
    }

    return message;
  }

  ScenePreviewAnswer readScenePreview(const net::Message& message, const ComponentRegistry& registry)
  {
    net::MessageReader reader(message);

    ScenePreviewAnswer answer;
    answer.scene = readUUID(reader);
    answer.className = readClassName(reader);
    answer.result = reader.read<ScenePreviewResult>();

    if (answer.result > ScenePreviewResult::ended)
    {
      throw net::MessageError("Refused an unknown scene preview result");
    }

    if (answer.result == ScenePreviewResult::shown)
    {
      readShown(reader, registry, answer);
    }

    requireEnd(reader);

    return answer;
  }
}
