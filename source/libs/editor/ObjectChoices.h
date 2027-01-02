#ifndef OBJECTCHOICES_H
#define OBJECTCHOICES_H

#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include <uuid.h>

// The objects a field that names one can be set to, and how its value reads.
namespace objectChoices {
  inline constexpr const char* worldLabel = "(World)";
  inline constexpr const char* noneLabel = "(None)";
  inline constexpr const char* missingLabel = "(missing)";
  inline constexpr const char* selfLabel = "(self)";

  struct Choice {
    uuids::uuid uuid;
    std::string label;
  };

  // The object's name behind each ancestor's, so two children called "Door" under different parents differ.
  [[nodiscard]] inline std::string pathLabel(const Object& object)
  {
    std::string path = object.getName();
    for (auto parent = object.getParent(); parent; parent = parent->getParent())
    {
      path = parent->getName() + " / " + path;
    }

    return path;
  }

  inline void appendTree(const std::vector<std::shared_ptr<Object>>& siblings,
                         const std::vector<uuids::uuid>& excluded, std::vector<Choice>& out)
  {
    for (const auto& object : siblings)
    {
      if (std::ranges::find(excluded, object->getUUID()) == excluded.end())
      {
        out.push_back({ object->getUUID(), pathLabel(*object) });
      }

      appendTree(object->getChildren(), excluded, out);
    }
  }

  // `firstLabel` (the nil uuid) first, then every object but those in `excluded` in the object tree's authored
  // order. Object labels that still collide after the path get a short uuid suffix.
  [[nodiscard]] inline std::vector<Choice> buildChoices(const ObjectManager* manager,
                                                        const std::vector<uuids::uuid>& excluded,
                                                        const char* firstLabel)
  {
    std::vector<Choice> choices;
    choices.push_back({ uuids::uuid{}, firstLabel });

    if (manager)
    {
      appendTree(manager->getObjects(), excluded, choices);
    }

    std::unordered_map<std::string, std::size_t> uses;
    for (const auto& choice : choices)
    {
      if (!choice.uuid.is_nil())
      {
        ++uses[choice.label];
      }
    }

    for (auto& choice : choices)
    {
      if (!choice.uuid.is_nil() && uses[choice.label] > 1)
      {
        choice.label += " (" + uuids::to_string(choice.uuid).substr(0, 8) + ")";
      }
    }

    return choices;
  }

  // The closed combo's text, resolved without building the list: the nil uuid reads `firstLabel`, `owner` reads
  // "(self)" and a uuid that names no object reads "(missing)".
  [[nodiscard]] inline std::string labelFor(const ObjectManager* manager, const uuids::uuid& owner,
                                            const uuids::uuid& connected, const char* firstLabel)
  {
    if (connected.is_nil())
    {
      return firstLabel;
    }

    if (connected == owner)
    {
      return selfLabel;
    }

    const auto object = manager ? manager->getObjectByUUID(connected) : nullptr;

    return object ? pathLabel(*object) : std::string(missingLabel);
  }

  // A script's field holds the uuid as text, "" for none. Unlike a joint it may name its own object.
  [[nodiscard]] inline std::string referenceLabel(const ObjectManager* manager, const std::string& value)
  {
    if (value.empty())
    {
      return noneLabel;
    }

    const auto uuid = uuids::uuid::from_string(value);

    return uuid ? labelFor(manager, uuids::uuid{}, *uuid, noneLabel) : std::string(missingLabel);
  }

  [[nodiscard]] inline std::string referenceValue(const uuids::uuid& uuid)
  {
    return uuid.is_nil() ? std::string() : uuids::to_string(uuid);
  }

  // The value that dropping an Objects row sets; empty for a row that is no object of `manager`.
  [[nodiscard]] inline std::optional<std::string> droppedReference(const ObjectManager* manager,
                                                                   const std::string_view payload)
  {
    const auto uuid = uuids::uuid::from_string(payload);
    if (!manager || !uuid || !manager->getObjectByUUID(*uuid))
    {
      return std::nullopt;
    }

    return uuids::to_string(*uuid);
  }
}

#endif //OBJECTCHOICES_H
