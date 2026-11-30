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

  inline void appendTree(const std::vector<std::shared_ptr<Object>>& siblings, const uuids::uuid& owner,
                         std::vector<Choice>& out)
  {
    for (const auto& object : siblings)
    {
      if (object->getUUID() != owner)
      {
        out.push_back({ object->getUUID(), pathLabel(*object) });
      }

      appendTree(object->getChildren(), owner, out);
    }
  }

  // "(World)" (the nil uuid) first, then every object but `owner` in the object tree's authored order. Labels
  // that still collide after the path get a short uuid suffix.
  [[nodiscard]] inline std::vector<Choice> buildChoices(const ObjectManager* manager, const uuids::uuid& owner)
  {
    std::vector<Choice> choices;
    choices.push_back({ uuids::uuid{}, worldLabel });

    if (manager)
    {
      appendTree(manager->getObjects(), owner, choices);
    }

    std::unordered_map<std::string, std::size_t> uses;
    for (const auto& choice : choices)
    {
      ++uses[choice.label];
    }

    for (auto& choice : choices)
    {
      if (uses[choice.label] > 1)
      {
        choice.label += " (" + uuids::to_string(choice.uuid).substr(0, 8) + ")";
      }
    }

    return choices;
  }

  // A uuid that no choice carries, a deleted object or the joint's own, reads as missing.
  [[nodiscard]] inline std::string labelFor(const std::vector<Choice>& choices, const uuids::uuid& connected)
  {
    const auto it = std::ranges::find(choices, connected, &Choice::uuid);

    return it == choices.end() ? std::string(missingLabel) : it->label;
  }
}

#endif //HINGEJOINTCHOICES_H
