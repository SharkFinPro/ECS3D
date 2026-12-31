#include "ObjectClipboard.h"
#include "ClipboardText.h"
#include "ObjectTreeMove.h"
#include <ComponentRegistry.h>
#include <EditBroadcast.h>
#include <NewUuid.h>
#include <Replication.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/Reparent.h>
#include <objects/WorldPlacement.h>
#include <objects/components/Component.h>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace {
  using IdMap = std::unordered_map<uuids::uuid, std::string>;

  constexpr const char* malformed = "An object is malformed.";

  void require(const bool condition, const std::string& reason)
  {
    if (!condition)
    {
      throw std::runtime_error(reason);
    }
  }

  const nlohmann::json& member(const nlohmann::json& object, const char* key)
  {
    require(object.is_object() && object.contains(key), malformed);
    return object.at(key);
  }

  std::string text(const nlohmann::json& object, const char* key)
  {
    const auto& value = member(object, key);
    require(value.is_string(), malformed);
    return value.get<std::string>();
  }

  const nlohmann::json& list(const nlohmann::json& object, const char* key)
  {
    const auto& value = member(object, key);
    require(value.is_array(), malformed);
    return value;
  }

  void checkScript(const nlohmann::json& script, std::unordered_set<std::string>& classes)
  {
    const auto name = text(script, "className");
    require(classes.insert(name).second, "An object has two " + name + " scripts.");
  }

  // A second component of one type is dropped by Object, then loaded without an owner, so it is refused here.
  void checkComponents(const nlohmann::json& components, const ComponentRegistry& registry,
                       std::unordered_set<std::string>& classes)
  {
    std::unordered_set<ComponentType> types;
    for (const auto& component : components)
    {
      const auto type = text(component, "type");
      const auto key = type == "Collider" ? text(component, "subType") : type;
      const auto created = registry.create(key);
      require(created != nullptr, "Unknown component type: " + key);

      if (created->getType() == ComponentType::script)
      {
        checkScript(component, classes);
        continue;
      }

      require(types.insert(created->getType()).second, "An object has two " + type + " components.");
    }
  }

  void checkShape(const nlohmann::json& node, const ComponentRegistry& registry, const std::size_t depth)
  {
    require(depth <= maxObjectDepth, "The objects are nested too deeply.");
    static_cast<void>(text(node, "name"));
    require(uuids::uuid::from_string(text(node, "uuid")).has_value(), malformed);
    std::unordered_set<std::string> classes;
    checkComponents(list(node, "components"), registry, classes);

    for (const auto& script : list(node, "scripts"))
    {
      checkScript(script, classes);
    }

    // Object adds a script before loading its class, so one following a blank script is dropped as a repeat.
    require(classes.size() < 2 || !classes.contains(""), "A script has no class name.");

    for (const auto& child : list(node, "children"))
    {
      checkShape(child, registry, depth + 1);
    }
  }

  glm::vec3 finiteVector(const nlohmann::json& placement, const char* key)
  {
    const auto& values = list(placement, key);
    require(values.size() == 3, malformed);

    glm::vec3 result(0.0f);
    for (int axis = 0; axis < 3; ++axis)
    {
      require(values[axis].is_number(), malformed);
      const auto value = values[axis].get<double>();
      require(std::abs(value) <= std::numeric_limits<float>::max(),
              "A position, rotation or scale is too large.");
      result[axis] = static_cast<float>(value);
    }

    return result;
  }

  nlohmann::json vectorJson(const glm::vec3& value)
  {
    return { value.x, value.y, value.z };
  }

  bool isFinite(const glm::vec3& value)
  {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
  }

  nlohmann::json entryFor(const std::shared_ptr<Object>& object)
  {
    nlohmann::json entry = { { "object", object->serialize() } };

    if (const auto parent = object->getParent())
    {
      entry["parent"] = uuids::to_string(parent->getUUID());
    }

    // JSON has no infinity, so a placement that overflowed is left out rather than written as null.
    if (const auto placement = captureWorldPlacement(object);
        placement && isFinite(placement->position) && isFinite(placement->rotation) && isFinite(placement->scale))
    {
      entry["placement"] = {
        { "position", vectorJson(placement->position) },
        { "rotation", vectorJson(placement->rotation) },
        { "scale", vectorJson(placement->scale) }
      };
    }

    return entry;
  }

  // Keeps the local transform under the parent the entry was copied from, and the world placement elsewhere.
  void placeUnder(const std::shared_ptr<Object>& root, const nlohmann::json& entry,
                  const std::shared_ptr<Object>& parent)
  {
    if (!entry.contains("placement"))
    {
      return;
    }

    const auto& stored = entry.at("placement");
    const WorldPlacement placement{ finiteVector(stored, "position"), finiteVector(stored, "rotation"),
                                    finiteVector(stored, "scale") };

    const auto recorded = entry.contains("parent") ? text(entry, "parent") : std::string();
    const auto target = parent ? uuids::to_string(parent->getUUID()) : std::string();
    if (recorded != target)
    {
      restoreWorldPlacement(root, parent, placement);
    }
  }

  // Loading each body into a scratch manager refuses whatever the server could not build.
  std::vector<nlohmann::json> rebuildBodies(const nlohmann::json& content, const ObjectManager& scene,
                                            const std::shared_ptr<Object>& parent)
  {
    require(content.is_array() && !content.empty(), "There are no objects.");

    const auto registry = scene.getComponentRegistry();
    const std::size_t baseDepth = parent ? ancestorDepth(parent) + 1 : 0;
    ObjectManager scratch(registry);

    std::vector<nlohmann::json> bodies;
    for (const auto& entry : content)
    {
      const auto& object = member(entry, "object");
      checkShape(object, *registry, 0);

      const auto root = scratch.restoreSubtree(object, nullptr, scratch.getObjects().size());
      require(baseDepth + subtreeHeight(root) <= maxObjectDepth, "The objects would be nested too deeply here.");

      placeUnder(root, entry, parent);
      bodies.push_back(root->serialize());
    }

    return bodies;
  }

  // Each node gets its own uuid, even where the text repeats one; references follow the first holder.
  void assignIds(nlohmann::json& node, IdMap& renamed)
  {
    const auto old = uuids::uuid::from_string(node.at("uuid").get<std::string>());
    const auto fresh = uuids::to_string(newUuid());

    if (old && !old->is_nil())
    {
      renamed.emplace(*old, fresh);
    }

    node["uuid"] = fresh;

    for (auto& child : node.at("children"))
    {
      assignIds(child, renamed);
    }
  }

  void repoint(nlohmann::json& value, const IdMap& renamed)
  {
    if (value.is_string())
    {
      if (const auto id = uuids::uuid::from_string(value.get<std::string>()))
      {
        if (const auto match = renamed.find(*id); match != renamed.end())
        {
          value = match->second;
        }
      }
    }
    else if (value.is_structured())
    {
      for (auto& element : value)
      {
        repoint(element, renamed);
      }
    }
  }

  void repointObject(nlohmann::json& node, const IdMap& renamed)
  {
    repoint(node.at("components"), renamed);
    repoint(node.at("scripts"), renamed);

    for (auto& child : node.at("children"))
    {
      repointObject(child, renamed);
    }
  }

  nlohmann::json restoreEdit(const std::vector<nlohmann::json>& bodies, const ObjectManager& scene,
                             const std::shared_ptr<Object>& parent)
  {
    const auto parentUUID = parent ? std::optional(parent->getUUID()) : std::nullopt;
    const std::size_t end = parent ? parent->getChildren().size() : scene.getObjects().size();

    std::vector<nlohmann::json> ops;
    for (std::size_t i = 0; i < bodies.size(); ++i)
    {
      ops.push_back(replication::buildRestoreObject(bodies[i], parentUUID ? &*parentUUID : nullptr, end + i));
    }

    return ops.size() == 1 ? ops.front() : replication::buildBatch(ops);
  }

  // Throws the reason when the content cannot be added under `parent`.
  nlohmann::json buildEdit(const nlohmann::json& content, const ObjectManager& scene,
                           const std::shared_ptr<Object>& parent)
  {
    auto bodies = rebuildBodies(content, scene, parent);

    IdMap renamed;
    for (auto& body : bodies)
    {
      assignIds(body, renamed);
    }

    for (auto& body : bodies)
    {
      repointObject(body, renamed);
    }

    auto edit = restoreEdit(bodies, scene, parent);
    // Loading fills in defaults, so the edit can outgrow the text it came from.
    require(edit.dump().size() <= replication::maxCreatedObjectBytes, "The objects are too large to send.");

    return edit;
  }

  // Why a paste at the scene root would refuse text just copied, or empty when it would not.
  std::string copyRefusal(const std::string& copied, const ObjectManager& scene)
  {
    if (copied.size() > replication::maxCreatedObjectBytes)
    {
      return "They take more than 32 MiB as text.";
    }

    // Nesting is the only thing left that can make the parser refuse text written here.
    const auto parsed = clipboardText::parse(copied, objectClipboard::clipboardKind);
    if (!parsed.content)
    {
      return "They hold data nested too deeply.";
    }

    try
    {
      static_cast<void>(buildEdit(*parsed.content, scene, nullptr));
      return {};
    }
    catch (const std::exception& e)
    {
      return e.what();
    }
  }
}

namespace objectClipboard {
  std::vector<std::shared_ptr<Object>> topObjects(const ObjectManager& scene, const std::vector<uuids::uuid>& objects)
  {
    std::vector<std::shared_ptr<Object>> top;
    objectTreeMove::appendMoved(scene.getObjects(), { objects.begin(), objects.end() }, top);
    return top;
  }

  Copy copyText(const ObjectManager& scene, const std::vector<uuids::uuid>& objects)
  {
    const std::string failed = "The objects could not be copied. ";

    nlohmann::json content = nlohmann::json::array();
    for (const auto& object : topObjects(scene, objects))
    {
      content.push_back(entryFor(object));
    }

    if (content.empty())
    {
      return { std::nullopt, failed + "None of them exist anymore." };
    }

    auto written = clipboardText::write(clipboardKind, content);
    if (!written)
    {
      return { std::nullopt, failed + "A name or value in them is not valid UTF-8 text." };
    }

    // A cut must not remove objects whose text a paste would refuse.
    if (const auto reason = copyRefusal(*written, scene); !reason.empty())
    {
      return { std::nullopt, failed + reason };
    }

    return { std::move(written), {} };
  }

  Paste pasteEdit(const std::string_view text, const ObjectManager& scene, const std::shared_ptr<Object>& parent)
  {
    try
    {
      const auto parsed = clipboardText::parse(text, clipboardKind);
      if (!parsed.content)
      {
        return { std::nullopt, parsed.error };
      }

      return { buildEdit(*parsed.content, scene, parent), {} };
    }
    catch (const std::exception& e)
    {
      return { std::nullopt, std::string("The clipboard objects could not be pasted. ") + e.what() };
    }
  }
}
