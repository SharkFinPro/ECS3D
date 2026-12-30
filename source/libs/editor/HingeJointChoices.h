#ifndef HINGEJOINTCHOICES_H
#define HINGEJOINTCHOICES_H

#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <algorithm>
#include <cstddef>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include <uuid.h>

namespace hingeJointChoices {
  inline constexpr const char* worldLabel = "(World)";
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

  // "(World)" (the nil uuid) first, then every object but those in `excluded` (the selected objects, so a
  // joint cannot be pointed at its own body) in the object tree's authored order. Object labels that still
  // collide after the path get a short uuid suffix.
  [[nodiscard]] inline std::vector<Choice> buildChoices(const ObjectManager* manager,
                                                        const std::vector<uuids::uuid>& excluded)
  {
    std::vector<Choice> choices;
    choices.push_back({ uuids::uuid{}, worldLabel });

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

  // The closed combo's text, resolved without building the list: the joint's own uuid reads "(self)" and a
  // uuid that names no object reads "(missing)".
  [[nodiscard]] inline std::string labelFor(const ObjectManager* manager, const uuids::uuid& owner,
                                            const uuids::uuid& connected)
  {
    if (connected.is_nil())
    {
      return worldLabel;
    }

    if (connected == owner)
    {
      return selfLabel;
    }

    const auto object = manager ? manager->getObjectByUUID(connected) : nullptr;

    return object ? pathLabel(*object) : std::string(missingLabel);
  }
}

#endif //HINGEJOINTCHOICES_H
