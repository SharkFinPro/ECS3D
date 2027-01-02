#include "LiveComponentFields.h"
#include "ComponentRegistry.h"
#include "components/Component.h"
#include "WireTypes.h"
#include <Protocol.h>
#include <algorithm>
#include <memory>
#include <string>

namespace liveComponentFields {
  namespace {
    std::shared_ptr<Component> makeScratch(const Component& component, const ComponentRegistry& registry)
    {
      const auto key = componentTypeToRegistryKey.find(component.getPackedType());
      if (component.getType() == ComponentType::script || key == componentTypeToRegistryKey.end()
          || !registry.isRegistered(key->second))
      {
        return nullptr;
      }

      return registry.create(key->second);
    }

    void unpackPayload(Component& component, const net::Message& payload)
    {
      net::MessageReader reader(payload);
      static_cast<void>(reader.read<ComponentType>());
      component.unpack(reader);
    }

    // A field whose value does not change what plays.
    bool isFixedByPlayback(const ComponentType kind, const std::string& name)
    {
      return kind == ComponentType::animator && (name == "clip" || name == "speed" || name == "loop");
    }

    // Identity and bookkeeping keys, and the ones that describe a collider's mesh.
    bool isHidden(const std::string& name)
    {
      return name == "type" || name == "subType" || name == "restartSequence" || name == "mesh"
        || name == "vertexCount" || name == "triangleCount";
    }

    bool isAnimatable(const nlohmann::json& value)
    {
      if (value.is_array())
      {
        return value.size() >= 2 && value.size() <= 4
          && std::ranges::all_of(value, [](const nlohmann::json& element) { return element.is_number(); });
      }

      return value.is_number() || value.is_boolean() || value.is_string();
    }
  }

  nlohmann::json values(const Component& component, const ComponentRegistry& registry)
  {
    const auto scratch = makeScratch(component, registry);
    if (!scratch)
    {
      return nlohmann::json::object();
    }

    net::Message payload;
    component.pack(payload);
    unpackPayload(*scratch, payload);

    return scratch->serialize();
  }

  std::vector<Field> list(const Component& component, const ComponentRegistry& registry)
  {
    std::vector<Field> fields;
    const auto data = values(component, registry);

    for (const auto& [name, value] : data.items())
    {
      if (!isHidden(name) && !isFixedByPlayback(component.getPackedType(), name) && isAnimatable(value))
      {
        fields.push_back({ name, value });
      }
    }

    return fields;
  }
}
