#include "LiveComponentFields.h"
#include "ComponentRegistry.h"
#include "components/Animator.h"
#include "components/AudioSource.h"
#include "components/RigidBody.h"
#include "components/Transform.h"
#include "WireTypes.h"
#include <Protocol.h>
#include <uuid.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>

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

    void report(std::string* problem, const std::string& reason)
    {
      if (problem)
      {
        *problem += (problem->empty() ? "" : "; ") + reason;
      }
    }

    // Rounds a float given for an integer, and refuses what the field's type cannot hold.
    const char* conformInteger(nlohmann::json& value, const bool isUnsigned, const bool isWide)
    {
      // A 64-bit mask holds every unsigned integer, which the check as a double would not.
      if (isWide && value.is_number_unsigned())
      {
        return nullptr;
      }

      const double number = std::round(value.get<double>());
      const double lowest = isUnsigned ? 0.0 : std::numeric_limits<std::int32_t>::min();
      // The first value past the highest one.
      const double limit = isWide ? 0x1p64 : isUnsigned ? 0x1p32 : 0x1p31;
      if (!(number >= lowest && number < limit))
      {
        return "is out of range";
      }

      if (value.is_number_float())
      {
        value = isUnsigned ? nlohmann::json(static_cast<std::uint64_t>(number))
                           : nlohmann::json(static_cast<std::int64_t>(number));
      }

      return nullptr;
    }

    const char* conformNumber(const nlohmann::json& current, nlohmann::json& value, const bool isWide)
    {
      if (!value.is_number())
      {
        return "is not a number";
      }

      if (!(std::abs(value.get<double>()) <= std::numeric_limits<float>::max()))
      {
        return "is not a finite number";
      }

      return current.is_number_integer() ? conformInteger(value, current.is_number_unsigned(), isWide) : nullptr;
    }

    // Turns `value` into one of the kind `current` has, or says why it cannot.
    const char* conform(const nlohmann::json& current, nlohmann::json& value, const bool isWide)
    {
      if (current.is_number())
      {
        return conformNumber(current, value, isWide);
      }

      if (!current.is_array())
      {
        return value.type() == current.type() ? nullptr : "is of another kind";
      }

      if (!value.is_array() || value.size() != current.size())
      {
        return "is not an array of the same length";
      }

      for (std::size_t i = 0; i < current.size(); ++i)
      {
        if (const char* reason = conform(current[i], value[i], isWide))
        {
          return reason;
        }
      }

      return nullptr;
    }

    // Why a field the component serializes still cannot be written.
    const char* unwritable(const ComponentType kind, const std::string& name)
    {
      if (kind == ComponentType::animator && (name == "clip" || name == "speed" || name == "loop"))
      {
        return "does not change what an Animator plays";
      }

      if (kind == ComponentType::animator && name == "layers")
      {
        return "is a list of layers, which is not written by name";
      }

      return nullptr;
    }

    // The values that can be written, each of the kind its field has.
    Values accepted(const ComponentType kind, const nlohmann::json& current, const Values& values,
                    std::string* problem)
    {
      Values result;

      for (const auto& [name, given] : values)
      {
        const auto field = current.find(name);
        nlohmann::json value = given;
        const char* reason = field == current.end() ? "is not a field" : unwritable(kind, name);
        if (!reason)
        {
          reason = conform(*field, value, name == "visibleToPlayers");
        }

        if (reason)
        {
          report(problem, "'" + name + "' " + reason);
          continue;
        }

        result.emplace_back(name, std::move(value));
      }

      return result;
    }

    nlohmann::json with(nlohmann::json data, const Values& changes)
    {
      for (const auto& [name, value] : changes)
      {
        data[name] = value;
      }

      return data;
    }

    // serialize() raises an AudioSource's max distance to the min, which loading would then store.
    nlohmann::json keepingStoredValues(const Component& scratch, nlohmann::json current, const Values& changes)
    {
      const auto isMax = [](const auto& change) { return change.first == "maxDistance"; };
      if (scratch.getType() == ComponentType::audioSource && std::ranges::none_of(changes, isMax))
      {
        current["maxDistance"] = static_cast<const AudioSource&>(scratch).getStoredMaxDistance();
      }

      return current;
    }

    // A reference that is not a uuid is read as no reference or as the old one, both silently.
    bool isSameString(const std::string& held, const std::string& given)
    {
      const auto uuid = uuids::uuid::from_string(given);

      return uuid ? uuids::uuid::from_string(held) == uuid : held == given;
    }

    void requireHeld(Component& scratch, const net::Message& payload, const Values& changes)
    {
      for (const auto& [name, value] : changes)
      {
        if (!value.is_string())
        {
          continue;
        }

        unpackPayload(scratch, payload);
        if (!isSameString(scratch.serialize().at(name).get<std::string>(), value.get<std::string>()))
        {
          throw RefusedPayload("is not a value the field takes");
        }
      }
    }

    // What a load starts from.
    struct LoadTarget {
      Component& scratch;
      const net::Message& before;
      bool isStarted;
    };

    // A started scratch's setters leave runtime state such as `playing` alone; a stopped one loads as a file does.
    net::Message packLoaded(const LoadTarget& target, const nlohmann::json& data)
    {
      net::Message payload;
      unpackPayload(target.scratch, target.before);

      if (target.isStarted)
      {
        target.scratch.start();
      }

      try
      {
        target.scratch.loadFromJSON(data);
        target.scratch.pack(payload);
      }
      catch (...)
      {
        target.scratch.stop();
        throw;
      }

      target.scratch.stop();

      return payload;
    }

    // Throws for data the component refuses, a string in `changes` that it does not hold afterwards included.
    net::Message loaded(const LoadTarget& target, const nlohmann::json& data, const Values& changes)
    {
      auto payload = packLoaded(target, data);
      requireHeld(target.scratch, payload, changes);

      return payload;
    }

    // Loads all at once; after a refusal one by one, so that only the refused values are left out.
    net::Message loadedWhereAccepted(const LoadTarget& target, nlohmann::json data, const Values& changes,
                                     std::string* problem)
    {
      try
      {
        return loaded(target, with(data, changes), changes);
      }
      catch (const std::exception&)
      {
        // The refused values are found and reported below.
      }

      for (const auto& change : changes)
      {
        try
        {
          static_cast<void>(loaded(target, with(data, { change }), { change }));
          data[change.first] = change.second;
        }
        catch (const std::exception& error)
        {
          report(problem, "'" + change.first + "' " + error.what());
        }
      }

      return loaded(target, data, {});
    }

    glm::vec3 toVec3(const nlohmann::json& value)
    {
      return { value[0].get<float>(), value[1].get<float>(), value[2].get<float>() };
    }

    // Through the setters, and only for what differs, so a state delta carries only the moved part.
    bool writeTransform(Transform& live, const nlohmann::json& current, const nlohmann::json& wanted)
    {
      const auto before = live.getLocalUpdateID();

      if (wanted.at("position") != current.at("position"))
      {
        live.setPosition(toVec3(wanted.at("position")));
      }

      if (wanted.at("rotation") != current.at("rotation"))
      {
        live.setRotation(toVec3(wanted.at("rotation")));
      }

      if (wanted.at("scale") != current.at("scale"))
      {
        live.setScale(toVec3(wanted.at("scale")));
      }

      return live.getLocalUpdateID() != before;
    }

    // Unpack also resets what the wire does not carry.
    void unpackKeepingRuntime(Component& live, Component& scratch, const net::Message& payload)
    {
      if (live.getType() == ComponentType::animator)
      {
        auto& bookkeeping = static_cast<Animator&>(scratch);
        bookkeeping.continueFrom(static_cast<Animator&>(live));
        unpackPayload(live, payload);
        static_cast<Animator&>(live).continueFrom(bookkeeping);
        return;
      }

      if (live.getType() == ComponentType::rigidBody)
      {
        auto& body = static_cast<RigidBody&>(live);
        const auto sweep = body.getLastSweep();
        const bool kinematic = body.isKinematic();
        unpackPayload(live, payload);

        if (sweep && body.isKinematic() == kinematic)
        {
          body.setLastSweep(*sweep);
        }

        return;
      }

      unpackPayload(live, payload);
    }

    // Why a writer for `kind` cannot write to the component at all.
    const char* cannotWrite(const Component& live, const ComponentType kind, const bool hasScratch)
    {
      if (live.getType() == ComponentType::script)
      {
        return "a Script's fields are written through its instance";
      }

      return hasScratch && live.getPackedType() == kind ? nullptr : "the writer is not for this kind of component";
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
      if (!isHidden(name) && !unwritable(component.getPackedType(), name) && isAnimatable(value))
      {
        fields.push_back({ name, value });
      }
    }

    return fields;
  }

  Writer::Writer(const Component& kind, const ComponentRegistry& registry)
    : m_kind(kind.getPackedType()), m_scratch(makeScratch(kind, registry))
  {}

  bool Writer::write(Component& live, const Values& values, std::string* problem)
  {
    if (const char* reason = cannotWrite(live, m_kind, m_scratch != nullptr))
    {
      report(problem, reason);
      return false;
    }

    try
    {
      net::Message before;
      live.pack(before);
      unpackPayload(*m_scratch, before);

      const auto current = m_scratch->serialize();
      const auto changes = accepted(m_kind, current, values, problem);

      // Loading can tidy a value nothing asked about, so equal values are not loaded at all.
      if (with(current, changes) == current)
      {
        return false;
      }

      if (m_kind == ComponentType::transform)
      {
        return writeTransform(static_cast<Transform&>(live), current, with(current, changes));
      }

      const auto data = keepingStoredValues(*m_scratch, current, changes);
      const auto after = loadedWhereAccepted({ *m_scratch, before, live.isStarted() }, data, changes, problem);
      if (std::ranges::equal(before.bytes(), after.bytes()))
      {
        return false;
      }

      unpackKeepingRuntime(live, *m_scratch, after);

      return true;
    }
    catch (const std::exception& error)
    {
      report(problem, error.what());
      return false;
    }
  }
}
