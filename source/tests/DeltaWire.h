#ifndef DELTAWIRE_H
#define DELTAWIRE_H

#include "ObjectIds.h"
#include "Replication.h"
#include "StateDeltaStream.h"
#include "TestScene.h"
#include "WireTypes.h"
#include "objects/ObjectManager.h"

#include <Protocol.h>
#include <glm/vec3.hpp>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include <uuid.h>

// A server's id table and a view's, kept in step the way the objectIds messages keep them.
struct DeltaWire {
  ServerObjectIds ids;
  ViewObjectIds view;

  net::Message pack(const ObjectManager& objectManager, const replication::StateDeltaClock& clock = {})
  {
    net::Message message(net::MessageType::stateDelta);
    replication::packStateDelta(message, objectManager, ids, 0, clock);
    deliverIds(ids.takeUnsent());

    return message;
  }

  uint32_t assign(const uuids::uuid& uuid)
  {
    const auto id = ids.idFor(uuid).value();
    deliverIds(ids.takeUnsent());

    return id;
  }

  void deliverIds(const std::optional<net::Message>& message)
  {
    if (message)
    {
      view.receive(*message);
    }
  }

  void deliver(StateDeltaStream& stream, const std::optional<net::Message>& delta, const fixtures::Scene& target)
  {
    deliverIds(stream.takeObjectIds());

    if (delta)
    {
      replication::unpackStateDelta(*target.objectManager, *delta, view);
    }
  }

  // The uuid strings a delta carries, in the order it carries them.
  [[nodiscard]] std::vector<std::string> entryUuids(const net::Message& message) const
  {
    net::MessageReader reader(message);
    static_cast<void>(reader.read<uint64_t>());
    static_cast<void>(reader.read<float>());

    std::vector<std::string> uuidStrings;
    const auto count = reader.read<uint32_t>();
    for (uint32_t i = 0; i < count; ++i)
    {
      const auto uuid = view.uuidOf(reader.read<uint32_t>());
      uuidStrings.push_back(uuid ? uuids::to_string(*uuid) : "unknown id");
      static_cast<void>(reader.read<glm::vec3>());
      static_cast<void>(reader.read<glm::vec3>());
      static_cast<void>(reader.read<glm::vec3>());
    }

    return uuidStrings;
  }

  [[nodiscard]] std::set<std::string> sentUuids(StateDeltaStream& stream, const std::optional<net::Message>& delta)
  {
    deliverIds(stream.takeObjectIds());

    if (!delta)
    {
      return {};
    }

    const auto listed = entryUuids(*delta);

    return { listed.begin(), listed.end() };
  }
};

#endif //DELTAWIRE_H
