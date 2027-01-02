#include "ComponentFieldDelta.h"
#include "Object.h"
#include "components/Component.h"
#include "components/Script.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <iterator>
#include <utility>

namespace componentFieldDelta {
  std::string componentSignature(const std::shared_ptr<Component>& component)
  {
    auto signature = componentTypeToString.at(
      component->getSubType() != ComponentType::SubComponentType_none ? component->getSubType() : component->getType());

    if (component->getType() == ComponentType::script)
    {
      if (const auto script = std::dynamic_pointer_cast<Script>(component))
      {
        signature += ":" + script->getClassName();
      }
    }

    return signature;
  }

  namespace {
    // Every signature on `object`, in the order getComponents()/getScripts() offers them.
    std::vector<std::string> signaturesOf(const std::shared_ptr<Object>& object)
    {
      std::vector<std::string> signatures;

      for (const auto& [type, component] : object->getComponents())
      {
        signatures.push_back(componentSignature(component));
      }
      for (const auto& script : object->getScripts())
      {
        signatures.push_back(componentSignature(script));
      }

      return signatures;
    }

    // Whether `value` looks like Script::m_fields: an array of json objects each carrying a "name" - a
    // shape check rather than naming the Script component type, so this stays generic to whatever else
    // might serialize a named-entry list the same way. An empty array has no entries to disagree about, so
    // it is treated as an ordinary value instead (falls through to the whole-value path).
    bool isNamedEntryArray(const nlohmann::json& value)
    {
      if (!value.is_array() || value.empty())
      {
        return false;
      }

      return std::ranges::all_of(value, [](const nlohmann::json& entry) {
        return entry.is_object() && entry.contains("name");
      });
    }

    // An array of bools, such as a body's axis locks: each element is its own checkbox, keyed "<key>.<index>".
    bool isFlagArray(const nlohmann::json& value)
    {
      return value.is_array() && !value.empty() &&
             std::ranges::all_of(value, [](const nlohmann::json& element) { return element.is_boolean(); });
    }

    // The keys of the elements `value` holds that `other` does not.
    void appendChangedFlags(std::vector<std::string>& keys, const std::string& key, const nlohmann::json& value,
                            const nlohmann::json& other)
    {
      for (std::size_t i = 0; i < value.size(); ++i)
      {
        if (!other.is_array() || i >= other.size() || other.at(i) != value.at(i))
        {
          keys.push_back(key + "." + std::to_string(i));
        }
      }
    }

    // Copies element `index` of `source` into `target`, when `index` names one both hold.
    void copyFlag(nlohmann::json& target, const nlohmann::json& source, const std::string& index)
    {
      const auto i = static_cast<std::size_t>(std::stoul(index));
      if (i < target.size() && i < source.size())
      {
        target[i] = source.at(i);
      }
    }

    const nlohmann::json* findEntryByName(const nlohmann::json& entries, const std::string& name)
    {
      for (const auto& entry : entries)
      {
        if (entry.contains("name") && entry.at("name") == name)
        {
          return &entry;
        }
      }

      return nullptr;
    }

    // Entry names in `after` whose "value" differs from the same-named entry in `before` (including one
    // `before` has no matching entry for at all).
    std::vector<std::string> changedEntryNames(const nlohmann::json& before, const nlohmann::json& after)
    {
      std::vector<std::string> changed;

      for (const auto& entry : after)
      {
        if (!entry.contains("name"))
        {
          continue;
        }

        const std::string name = entry.at("name");
        const auto* beforeEntry = findEntryByName(before, name);
        const auto afterValue = entry.contains("value") ? entry.at("value") : nlohmann::json();
        const auto beforeValue = beforeEntry && beforeEntry->contains("value")
          ? beforeEntry->at("value") : nlohmann::json();

        if (!beforeEntry || beforeValue != afterValue)
        {
          changed.push_back(name);
        }
      }

      return changed;
    }

    // "fields.speed" is the "speed" entry of "fields"; a plain key has no entry name.
    std::pair<std::string, std::string> splitKey(const std::string& key)
    {
      const auto dot = key.find('.');
      if (dot == std::string::npos)
      {
        return { key, std::string{} };
      }

      return { key.substr(0, dot), key.substr(dot + 1) };
    }

    void appendUnique(std::vector<std::string>& keys, const std::string& key)
    {
      if (std::ranges::find(keys, key) == keys.end())
      {
        keys.push_back(key);
      }
    }

    // A script's null is a number that is not finite, which one object does not take from another: each keeps its
    // own part there, or 0 where it has none.
    nlohmann::json keepOwnParts(const nlohmann::json* own, const nlohmann::json& source);

    nlohmann::json keepOwnElements(const nlohmann::json* own, const nlohmann::json& source)
    {
      auto result = source;
      for (std::size_t i = 0; i < source.size(); ++i)
      {
        const bool has = own && own->is_array() && i < own->size();
        result[i] = keepOwnParts(has ? &own->at(i) : nullptr, source.at(i));
      }

      return result;
    }

    nlohmann::json keepOwnMembers(const nlohmann::json* own, const nlohmann::json& source)
    {
      auto result = source;
      for (const auto& [key, part] : source.items())
      {
        const bool has = own && own->is_object() && own->contains(key);
        result[key] = keepOwnParts(has ? &own->at(key) : nullptr, part);
      }

      return result;
    }

    nlohmann::json keepOwnParts(const nlohmann::json* own, const nlohmann::json& source)
    {
      if (source.is_null())
      {
        return own ? *own : nlohmann::json(0.0);
      }

      if (source.is_array())
      {
        return keepOwnElements(own, source);
      }

      return source.is_object() ? keepOwnMembers(own, source) : source;
    }

    // Only the value crosses over; an entry `target` doesn't have is left alone rather than added.
    void copyEntries(nlohmann::json& target, const nlohmann::json& source, const std::vector<std::string>& names)
    {
      for (auto& targetEntry : target)
      {
        if (!targetEntry.contains("name"))
        {
          continue;
        }

        const std::string name = targetEntry.at("name");
        if (std::ranges::find(names, name) == names.end())
        {
          continue;
        }

        if (const auto* sourceEntry = findEntryByName(source, name); sourceEntry && sourceEntry->contains("value"))
        {
          const bool has = targetEntry.contains("value");
          auto value = keepOwnParts(has ? &targetEntry.at("value") : nullptr, sourceEntry->at("value"));
          targetEntry["value"] = std::move(value);
        }
      }
    }
  }

  std::vector<std::string> commonComponentSignatures(const std::vector<std::shared_ptr<Object>>& objects)
  {
    if (objects.empty())
    {
      return {};
    }

    const auto first = signaturesOf(objects[0]);

    std::vector<std::string> common;
    for (const auto& signature : first)
    {
      // Skip a duplicate already accepted (an object with two same-class scripts would otherwise offer
      // the signature twice).
      if (std::ranges::find(common, signature) != common.end())
      {
        continue;
      }

      const bool onEveryObject = std::ranges::all_of(objects, [&](const std::shared_ptr<Object>& object) {
        if (object == objects[0])
        {
          return true;
        }
        const auto theirs = signaturesOf(object);
        return std::ranges::find(theirs, signature) != theirs.end();
      });

      if (onEveryObject)
      {
        common.push_back(signature);
      }
    }

    return common;
  }

  std::vector<std::string> allComponentSignatures(const std::vector<std::shared_ptr<Object>>& objects)
  {
    std::vector<std::string> all;

    for (const auto& object : objects)
    {
      for (const auto& signature : signaturesOf(object))
      {
        if (std::ranges::find(all, signature) == all.end())
        {
          all.push_back(signature);
        }
      }
    }

    return all;
  }

  std::shared_ptr<Component> findComponentBySignature(const std::shared_ptr<Object>& object,
                                                       const std::string& signature)
  {
    for (const auto& [type, component] : object->getComponents())
    {
      if (componentSignature(component) == signature)
      {
        return component;
      }
    }
    for (const auto& script : object->getScripts())
    {
      if (componentSignature(script) == signature)
      {
        return script;
      }
    }

    return nullptr;
  }

  std::vector<std::string> changedTopLevelKeys(const nlohmann::json& before, const nlohmann::json& after)
  {
    std::vector<std::string> changed;

    if (!before.is_object() || !after.is_object())
    {
      return changed;
    }

    for (const auto& [key, value] : before.items())
    {
      const auto it = after.find(key);
      if (it == after.end() || *it == value)
      {
        continue;
      }

      if (isFlagArray(value))
      {
        appendChangedFlags(changed, key, value, *it);
        continue;
      }

      changed.push_back(key);
    }

    return changed;
  }

  std::vector<std::string> mixedTopLevelKeys(const std::vector<nlohmann::json>& serializedForms)
  {
    std::vector<std::string> mixed;

    if (serializedForms.size() < 2 || !serializedForms[0].is_object())
    {
      return mixed;
    }

    for (const auto& [key, value] : serializedForms[0].items())
    {
      // Copied out of the structured binding before the lambdas below capture them: some older clang
      // versions (the ubuntu-22.04 CI image's, in C++20 mode) refuse to capture a structured binding by
      // reference at all, even though the standard has allowed it since C++20.
      const std::string keyName = key;
      const nlohmann::json& keyValue = value;

      if (isNamedEntryArray(keyValue))
      {
        for (const auto& entry : keyValue)
        {
          if (!entry.contains("name"))
          {
            continue;
          }

          const std::string name = entry.at("name");
          const auto entryValue = entry.contains("value") ? entry.at("value") : nlohmann::json();

          const bool disagrees = std::any_of(serializedForms.begin() + 1, serializedForms.end(),
            [&](const nlohmann::json& form) {
              const auto it = form.find(keyName);
              if (it == form.end())
              {
                return true;
              }
              const auto* other = findEntryByName(*it, name);
              const auto otherValue = other && other->contains("value") ? other->at("value") : nlohmann::json();
              return !other || otherValue != entryValue;
            });

          if (disagrees)
          {
            mixed.push_back(keyName + "." += name);
          }
        }

        continue;
      }

      if (isFlagArray(keyValue))
      {
        for (std::size_t i = 0; i < keyValue.size(); ++i)
        {
          const bool differs = std::any_of(serializedForms.begin() + 1, serializedForms.end(),
            [&](const nlohmann::json& form) {
              const auto it = form.find(keyName);
              return it == form.end() || i >= it->size() || it->at(i) != keyValue.at(i);
            });

          if (differs)
          {
            mixed.push_back(keyName + "." + std::to_string(i));
          }
        }

        continue;
      }

      const bool disagrees = std::any_of(serializedForms.begin() + 1, serializedForms.end(),
        [&](const nlohmann::json& form) {
          const auto it = form.find(keyName);
          return it == form.end() || *it != keyValue;
        });

      if (disagrees)
      {
        mixed.push_back(keyName);
      }
    }

    return mixed;
  }

  namespace {
    // A convex hull's and a triangle mesh's geometry: each component has only its own of these.
    const std::vector<std::string> geometryGroup{ "vertices",    "indices",       "mesh",
                                                  "vertexCount", "triangleCount", "sourceModel" };

    bool inGeometryGroup(const std::string& key)
    {
      return std::ranges::find(geometryGroup, key) != geometryGroup.end();
    }

    // An audio source reads its max distance as at least the min, so a min edit can move it without being an edit
    // of it: the max then reads as the new min, or drops from the old min to reveal the stored value.
    bool maxFollowedMin(const nlohmann::json& before, const nlohmann::json& after)
    {
      const auto& maxAfter = after.at("maxDistance");

      return maxAfter == after.at("minDistance") ||
             (before.at("maxDistance") == before.at("minDistance") && maxAfter <= before.at("maxDistance"));
    }

    // Puts one touched field of `target` back to what `start` holds.
    void restoreField(nlohmann::json& target, const nlohmann::json& start, const std::string& key,
                      const std::string& entryName)
    {
      if (!start.contains(key) || !target.contains(key))
      {
        return;
      }

      if (entryName.empty())
      {
        target[key] = start.at(key);
        return;
      }

      if (isFlagArray(start.at(key)))
      {
        copyFlag(target[key], start.at(key), entryName);
        return;
      }

      const auto* startEntry = findEntryByName(start.at(key), entryName);
      if (!startEntry || !startEntry->contains("value"))
      {
        return;
      }

      for (auto& entry : target[key])
      {
        if (entry.contains("name") && entry.at("name") == entryName)
        {
          entry["value"] = startEntry->at("value");
        }
      }
    }
  }

  std::vector<std::string> propagatedKeys(const std::vector<std::string>& namedKeys, const nlohmann::json& before,
                                          const nlohmann::json& after)
  {
    auto keys = changedTopLevelKeys(before, after);
    for (const auto& key : namedKeys)
    {
      appendUnique(keys, key);
    }

    if (std::ranges::find(namedKeys, "maxDistance") == namedKeys.end() &&
        std::ranges::find(keys, "minDistance") != keys.end() &&
        std::ranges::find(keys, "maxDistance") != keys.end() && maxFollowedMin(before, after))
    {
      std::erase(keys, "maxDistance");
    }

    return withLinkedKeys(keys, after);
  }

  std::vector<std::string> withLinkedKeys(const std::vector<std::string>& keys, const nlohmann::json& after)
  {
    constexpr auto inGroup = inGeometryGroup;

    std::vector<std::string> linked = keys;

    if (std::ranges::none_of(keys, inGroup))
    {
      return linked;
    }

    for (const auto& key : geometryGroup)
    {
      if (after.contains(key) && std::ranges::find(linked, key) == linked.end())
      {
        linked.push_back(key);
      }
    }

    return linked;
  }

  nlohmann::json applyKeyDelta(const nlohmann::json& target, const nlohmann::json& before,
                               const nlohmann::json& after, const std::vector<std::string>& keys)
  {
    nlohmann::json merged = target;

    for (const auto& key : keys)
    {
      const auto [field, entryName] = splitKey(key);
      const auto afterIt = after.find(field);
      if (afterIt == after.end())
      {
        continue;
      }

      // A Script-shaped fields array: merge per entry (by name) instead of replacing the whole array, or
      // every other object's untouched fields would be clobbered by the primary's whole field list.
      if (isNamedEntryArray(*afterIt) && merged.contains(field) && merged.at(field).is_array())
      {
        const auto beforeIt = before.find(field);
        const auto names = entryName.empty()
          ? changedEntryNames(beforeIt != before.end() ? *beforeIt : nlohmann::json::array(), *afterIt)
          : std::vector<std::string>{ entryName };

        copyEntries(merged.at(field), *afterIt, names);
      }
      else if (!entryName.empty() && isFlagArray(*afterIt) && merged.contains(field))
      {
        copyFlag(merged.at(field), *afterIt, entryName);
      }
      else if (entryName.empty())
      {
        merged[field] = *afterIt;
      }
    }

    return merged;
  }

  MultiEditGesture::MultiEditGesture(std::vector<nlohmann::json> starts)
    : m_starts(std::move(starts))
  {}

  void MultiEditGesture::advance(const std::vector<std::string>& namedKeys, const nlohmann::json& primaryNow)
  {
    for (const auto& key : namedKeys)
    {
      appendUnique(m_named, key);
    }

    m_keys = propagatedKeys(m_named, m_starts.front(), primaryNow);
    m_primaryNow = primaryNow;
    touch();
  }

  void MultiEditGesture::revert(const std::string& key)
  {
    const auto [field, entryName] = splitKey(key);
    std::erase(m_named, key);
    restoreField(m_primaryNow, m_starts.front(), field, entryName);
    m_keys = propagatedKeys(m_named, m_starts.front(), m_primaryNow);
  }

  void MultiEditGesture::touch()
  {
    for (const auto& key : m_keys)
    {
      const auto [field, entryName] = splitKey(key);
      if (entryName.empty() && m_primaryNow.contains(field) && isNamedEntryArray(m_primaryNow.at(field)))
      {
        for (const auto& name : changedEntryNames(m_starts.front().at(field), m_primaryNow.at(field)))
        {
          m_touched.emplace(field, name);
        }
        continue;
      }

      m_touched.emplace(field, entryName);

      // Setting a min or a near plane can raise the max or far plane beside it, so each object starts again from
      // its own.
      if (field == "minDistance")
      {
        m_touched.emplace("maxDistance", std::string{});
      }
      else if (field == "nearPlane")
      {
        m_touched.emplace("farPlane", std::string{});
      }
    }
  }

  nlohmann::json MultiEditGesture::stateFor(const std::size_t index, const nlohmann::json& current) const
  {
    const auto& start = m_starts.at(index);

    nlohmann::json base = current;
    for (const auto& [key, entryName] : m_touched)
    {
      restoreField(base, start, key, entryName);
    }

    return applyKeyDelta(base, m_starts.front(), m_primaryNow, m_keys);
  }
}
