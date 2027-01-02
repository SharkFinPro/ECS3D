#include "Replication.h"
#include "ComponentRegistry.h"
#include "assets/AssetRecordValidation.h"
#include "assets/AssetRegistry.h"
#include "scenes/SceneManager.h"
#include "scenes/SceneAsset.h"
#include "objects/ConstantMotionRunner.h"
#include "objects/DuplicateReferences.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/Reparent.h"
#include "objects/WorldPlacement.h"
#include "objects/components/Animator.h"
#include "objects/components/Component.h"
#include "objects/components/FiniteCheck.h"
#include "objects/components/Transform.h"
#include "objects/components/Script.h"
#include "ObjectIds.h"
#include "TransformWire.h"
#include "ProjectPaths.h"
#include "WireTypes.h"
#include "edits/AssetWireType.h"
#include "terrain/TerrainAddition.h"
#include "terrain/TerrainPalette.h"
#include "terrain/TerrainStore.h"
#include "Log.h"
#include <Protocol.h>
#include <RefusalLog.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <limits>
#include <new>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace replication {

namespace {
  struct DeltaEntry {
    transformWire::Entry wire;
    // Whether the entry goes as an offset within a cell, and which one.
    bool celled;
    transformWire::Cell cell;
    // Its place in the scene's order.
    uint32_t order;
  };

  DeltaEntry makeDeltaEntry(const transformWire::Entry& wire, const std::size_t order)
  {
    const bool celled = !wire.exact && wire.position;
    const auto cell = celled ? transformWire::cellOf(*wire.position) : transformWire::Cell(0);

    return { wire, celled, cell, static_cast<uint32_t>(order) };
  }

  // Entries without a cell first, then by cell, so that few entries have to name one.
  std::tuple<bool, int, int, int, uint32_t> sortKey(const DeltaEntry& entry)
  {
    return { entry.celled, entry.cell.x, entry.cell.y, entry.cell.z, entry.order };
  }

  // NaN/inf is never replicated: the receiver would write it straight into the scene.
  bool hasFiniteValues(const Transform& transform)
  {
    return finiteCheck::isFinite(transform.getLocalPosition()) && finiteCheck::isFinite(transform.getLocalRotation()) &&
      finiteCheck::isFinite(transform.getLocalScale());
  }

  bool needsExactEntry(const Transform& transform, const uint64_t changedAfter)
  {
    return changedAfter == 0 || transform.getMarkedUpdateID() > changedAfter ||
      !transformWire::fitsCells(transform.getLocalPosition());
  }

  // The parts written since changedAfter. moving: a ConstantMotion moves the object, so views may lack poses that
  // earlier deltas left out.
  void addChangedParts(transformWire::Entry& entry, const Transform& transform, const uint64_t changedAfter,
                       const bool moving)
  {
    // LOCAL transforms: the client rebuilds the world transform by walking parents itself, so a parent-combined
    // value would double-count under hierarchy.
    if (moving || transform.getPositionUpdateID() > changedAfter)
    {
      entry.position = transform.getLocalPosition();
    }

    if (moving || transform.getRotationUpdateID() > changedAfter)
    {
      entry.rotation = transform.getLocalRotation();
    }

    if (transform.getScaleUpdateID() > changedAfter)
    {
      entry.scale = transform.getLocalScale();
    }
  }

  // nullopt when there is nothing to send: a part is not finite, or none was written.
  std::optional<transformWire::Entry> entryFor(const Transform& transform, const uint64_t changedAfter,
                                               const bool moving)
  {
    if (!hasFiniteValues(transform))
    {
      return std::nullopt;
    }

    transformWire::Entry entry;
    entry.exact = needsExactEntry(transform, changedAfter);
    // An exact entry carries every part, as everything was written since 0.
    addChangedParts(entry, transform, entry.exact ? 0 : changedAfter, moving);

    if (!entry.position && !entry.rotation && !entry.scale)
    {
      return std::nullopt;
    }

    return entry;
  }

  // The object's entry under its id, unless motion says views compute its pose or there is nothing to send.
  std::optional<transformWire::Entry> entryToSend(const Object& object, const Transform& transform,
                                                  ServerObjectIds& ids, const uint64_t changedAfter,
                                                  const ConstantMotionRunner* motion)
  {
    // A full send carries every pose.
    const bool computed = changedAfter != 0 && motion && motion->isShownByViews(object.getUUID(), transform,
                                                                                 changedAfter);
    if (transform.getLocalUpdateID() <= changedAfter || computed)
    {
      return std::nullopt;
    }

    auto entry = entryFor(transform, changedAfter, motion && motion->isMoving(object.getUUID()));
    const auto id = entry ? ids.idFor(object.getUUID()) : std::nullopt;
    if (!id)
    {
      return std::nullopt;
    }

    entry->id = *id;

    return entry;
  }

  // A component's owner is set once, by the addComponent that attaches it, and nothing in the engine can attach
  // a component to one object while owning another - so this should be unreachable. Log loudly, once per object
  // rather than every tick, so a bug elsewhere cannot silently drop an object from the deltas.
  void reportForeignOwner(const Object& object, std::unordered_set<std::string>& reported,
                          std::unordered_set<std::string>& stillForeignOwned)
  {
    auto uuid = std::string(object.getUUIDString());

    if (reported.insert(uuid).second)
    {
      Log::error(LogCategory::server, "Object " + uuid +
                                       " has a transform owned by a different object; skipping it in "
                                       "the state delta.");
    }

    stillForeignOwned.insert(std::move(uuid));
  }

  void collectDeltaEntries(std::vector<DeltaEntry>& entries, const ObjectManager& objectManager,
                           ServerObjectIds& ids, const uint64_t changedAfter, const ConstantMotionRunner* motion)
  {
    // Remembered across calls and rebuilt each time from only what is still foreign-owned, so an object that
    // stops being foreign (fixed, or removed and its uuid never reused) would be logged again if it recurred.
    // Owning strings, not views: the set outlives the call, and the objects whose cached uuid a view would
    // point into can be destroyed in between.
    static std::unordered_set<std::string> reportedForeignOwners;
    std::unordered_set<std::string> stillForeignOwned;

    for (const auto& object : objectManager.getAllObjects())
    {
      const auto transform = object->findComponent<Transform>(ComponentType::transform);

      if (!transform)
      {
        continue;
      }

      // Before the changedAfter filter, so an unchanged object is still checked.
      if (transform->getOwner() != object.get())
      {
        reportForeignOwner(*object, reportedForeignOwners, stillForeignOwned);
        continue;
      }

      if (const auto entry = entryToSend(*object, *transform, ids, changedAfter, motion))
      {
        entries.push_back(makeDeltaEntry(*entry, entries.size()));
      }
    }

    reportedForeignOwners = std::move(stillForeignOwned);
  }
}

uint32_t packStateDelta(net::Message& message, const ObjectManager& objectManager, ServerObjectIds& ids,
                        const uint64_t changedAfter, const StateDeltaClock& clock,
                        const ConstantMotionRunner* motion)
{
  // Collected first so the entry count can lead: Message is append-only, so a header cannot be back-patched.
  // Kept between calls, so that a tick allocates no list of its own.
  static thread_local std::vector<DeltaEntry> entries;
  entries.clear();
  collectDeltaEntries(entries, objectManager, ids, changedAfter, motion);
  // Not a stable sort, which allocates: the order in the key keeps it deterministic.
  std::ranges::sort(entries, {}, sortKey);
  const auto count = static_cast<uint32_t>(entries.size());

  message.reserve(sizeof(clock.tick) + sizeof(clock.tickSeconds) + sizeof(count) +
                  entries.size() * transformWire::maxEntryBytes);
  message.write(clock.tick);
  message.write(clock.tickSeconds);
  message.write(count);
  transformWire::Cell cell(0);
  for (const auto& entry : entries)
  {
    transformWire::packEntry(message, entry.wire, cell);
  }

  return count;
}

StateDeltaClock readStateDelta(const net::Message& message, const ViewObjectIds& ids,
                               const std::function<void(const StateDeltaEntry&, const StateDeltaClock&)>& visit)
{
  net::MessageReader reader(message);

  StateDeltaClock clock;
  clock.tick = reader.read<uint64_t>();
  clock.tickSeconds = reader.read<float>();

  // Written so that a NaN step is refused too.
  if (clock.tick > maxStateDeltaTick || !(clock.tickSeconds > 0.0f && clock.tickSeconds <= maxStateDeltaTickSeconds))
  {
    throw std::runtime_error("StateDelta: the clock is out of range");
  }

  const auto count = reader.read<uint32_t>();
  transformWire::Cell cell(0);
  for (uint32_t i = 0; i < count; ++i)
  {
    const auto entry = transformWire::unpackEntry(reader, cell);

    if (const auto uuid = ids.uuidOf(entry.id))
    {
      visit({ *uuid, entry.position, entry.rotation, entry.scale }, clock);
    }
  }

  return clock;
}

StateDeltaClock unpackStateDelta(const ObjectManager& objectManager, const net::Message& message,
                                 const ViewObjectIds& ids)
{
  return readStateDelta(message, ids, [&](const StateDeltaEntry& entry, const StateDeltaClock&) {
    const auto object = objectManager.getObjectByUUID(entry.uuid);
    const auto transform = object ? object->findComponent<Transform>(ComponentType::transform) : nullptr;
    if (!transform)
    {
      return;
    }

    // The delta carries LOCAL transforms, so write them straight back as local values.
    if (entry.position)
    {
      transform->setPosition(*entry.position);
    }

    if (entry.rotation)
    {
      transform->setRotation(*entry.rotation);
    }

    if (entry.scale)
    {
      transform->setScale(*entry.scale);
    }
  });
}

net::Message buildComponentEdit(const uuids::uuid& objectUUID,
                                const std::shared_ptr<Component>& component)
{
  net::Message message(net::MessageType::editComponent);

  message.writeString(uuids::to_string(objectUUID));
  component->pack(message);

  return message;
}

// How the component an edit names takes the rest of the payload. Scripts always unpack whole.
using ComponentUnpack = std::function<void(const std::shared_ptr<Component>&, net::MessageReader&)>;

static ComponentEditResult applyEdit(const ObjectManager& objectManager, const net::Message& edit,
                                     const ComponentUnpack& unpack)
{
  net::MessageReader reader(edit);

  // A reader that runs off the end of the payload throws, as does a script's field blob failing to parse.
  // Every caller's run loop catches now, so an escaping exception costs the message rather than the
  // session - but a catch tells the caller nothing about which edit was lost or why, which is what the
  // result below is for.
  bool unpacking = false;

  try
  {
    const auto objectUUIDString = reader.readString();
    const auto objectUUID = uuids::uuid::from_string(objectUUIDString);
    if (!objectUUID.has_value())
    {
      return ComponentEditResult::malformedPayload;
    }

    const auto object = objectManager.getObjectByUUID(objectUUID.value());
    if (!object)
    {
      return ComponentEditResult::unknownObject;
    }

    // Each component packs its type (or, for colliders, its subtype) first as a discriminator. It comes
    // off the wire, so check it names something that is actually packed before using it to pick a slot on
    // the object. ComponentType::collider is the one that made this necessary: it is never a
    // discriminator, since colliders pack their shape, but it is a valid key in the component map - so a
    // payload claiming it went straight into whatever collider the object held.
    const auto componentType = reader.read<ComponentType>();
    if (!componentTypeToRegistryKey.contains(componentType))
    {
      return ComponentEditResult::malformedPayload;
    }

    // Scripts live in their own list, keyed by class name, and pack the name next so the right one can be
    // found before unpack() reads the remaining field data.
    if (componentType == ComponentType::script)
    {
      const auto className = reader.readString();

      for (const auto& script : object->getScripts())
      {
        if (const auto scriptComponent = std::dynamic_pointer_cast<Script>(script);
            scriptComponent && scriptComponent->getClassName() == className)
        {
          unpacking = true;
          script->unpack(reader);

          return ComponentEditResult::applied;
        }
      }

      return ComponentEditResult::unknownComponent;
    }

    // Colliders pack their subtype as the discriminator, but the component map is keyed by the parent
    // (collider) type, so map back before looking it up.
    auto lookupType = componentType;
    if (const auto parent = subComponentTypeToParent.find(componentType); parent != subComponentTypeToParent.end())
    {
      lookupType = parent->second;
    }

    const auto& components = object->getComponents();
    const auto componentIt = components.find(lookupType);
    if (componentIt == components.end())
    {
      return ComponentEditResult::unknownComponent;
    }

    // The two collider shapes share a map key but not a field layout, so the discriminator has to name
    // the shape that is actually there. A box-shaped edit unpacked into a SphereCollider - reachable
    // during an add/remove-component race - would read a 12-byte vector where a 4-byte float belongs,
    // corrupting the component and misaligning every remaining read in the message.
    if (componentIt->second->getPackedType() != componentType)
    {
      return ComponentEditResult::unknownComponent;
    }

    unpacking = true;
    unpack(componentIt->second, reader);

    return ComponentEditResult::applied;
  }
  catch (const std::bad_alloc&)
  {
    // Out of memory is not a malformed payload, and pretending otherwise would send the caller looking
    // for a wire bug.
    throw;
  }
  catch (const RefusedPayload&)
  {
    return ComponentEditResult::malformedPayload;
  }
  catch (const std::exception&)
  {
    return unpacking ? ComponentEditResult::partiallyApplied : ComponentEditResult::malformedPayload;
  }
}

ComponentEditResult applyComponentEdit(const ObjectManager& objectManager, const net::Message& edit)
{
  return applyEdit(objectManager, edit, [](const auto& component, auto& reader) { component->unpack(reader); });
}

ComponentEditResult applyEditorComponentEdit(const ObjectManager& objectManager, const net::Message& edit,
                                             std::optional<net::Message>& broadcast)
{
  std::shared_ptr<Animator> animator;

  const auto result = applyEdit(objectManager, edit, [&animator](const auto& component, auto& reader)
  {
    animator = std::dynamic_pointer_cast<Animator>(component);
    if (animator)
    {
      animator->unpackAuthored(reader);
    }
    else
    {
      component->unpack(reader);
    }
  });

  broadcast.reset();
  if (result == ComponentEditResult::applied)
  {
    // The editor's own message would hand the views its copy of an Animator's state.
    broadcast = animator ? buildComponentEdit(animator->getOwner()->getUUID(), animator) : edit;
  }

  return result;
}

std::string_view describe(const ComponentEditResult result)
{
  switch (result)
  {
    case ComponentEditResult::malformedPayload: return "the payload does not parse";
    case ComponentEditResult::partiallyApplied: return "the payload ran out mid-component";
    case ComponentEditResult::unknownObject: return "no such object";
    case ComponentEditResult::unknownComponent: return "the object has no such component";
    case ComponentEditResult::applied: return "it was applied";
  }

  return "it was applied";
}

void logMissedComponentEdit(const ComponentEditResult result, const net::Message& edit, const LogCategory category)
{
  if (result == ComponentEditResult::applied)
  {
    return;
  }

  // Re-read the packed prefix ([object uuid][type][className]) independently of applyComponentEdit,
  // purely to name what was skipped. A payload too broken to even name gets a placeholder instead of
  // throwing out of a logging call.
  std::string objectUUID = "an unreadable object";
  std::string componentName = "an unreadable component";

  try
  {
    net::MessageReader reader(edit);
    objectUUID = printableText(reader.readString());

    const auto componentType = reader.read<ComponentType>();
    const auto nameIt = componentTypeToString.find(componentType);
    componentName = nameIt != componentTypeToString.end() ? nameIt->second : "an unknown component";

    if (componentType == ComponentType::script)
    {
      componentName += " (" + printableText(reader.readString()) + ")";
    }
  }
  catch (const std::exception&)
  {
    // Leave the placeholders above; the result and describe() still say what went wrong.
  }

  if (result == ComponentEditResult::malformedPayload || result == ComponentEditResult::partiallyApplied)
  {
    Log::error(category, "Could not apply a component edit of " + componentName + " on " + objectUUID +
                          ": " + std::string(describe(result)) +
                          "; the view may be out of sync until the next snapshot.");
  }
  else
  {
    Log::debug(category, "Skipped a component edit of " + componentName + " on " + objectUUID + ": " +
                          std::string(describe(result)) + ".");
  }
}

nlohmann::json buildAddObject(const std::string& name, const uuids::uuid* parentUUID,
                              const uuids::uuid* objectUUID)
{
  nlohmann::json edit = {
    { "op", "addObject" },
    { "name", name }
  };

  if (parentUUID)
  {
    edit["parent"] = uuids::to_string(*parentUUID);
  }

  if (objectUUID)
  {
    edit["uuid"] = uuids::to_string(*objectUUID);
  }

  return edit;
}

nlohmann::json buildRemoveObject(const uuids::uuid& objectUUID)
{
  return {
    { "op", "removeObject" },
    { "object", uuids::to_string(objectUUID) }
  };
}

nlohmann::json buildAddComponent(const uuids::uuid& objectUUID, const std::string& componentKey,
                                 const nlohmann::json* data)
{
  nlohmann::json edit = {
    { "op", "addComponent" },
    { "object", uuids::to_string(objectUUID) },
    { "component", componentKey }
  };

  if (data)
  {
    edit["data"] = *data;
  }

  return edit;
}

nlohmann::json buildRemoveComponent(const uuids::uuid& objectUUID,
                                    const std::shared_ptr<Component>& component)
{
  nlohmann::json edit = {
    { "op", "removeComponent" },
    { "object", uuids::to_string(objectUUID) },
    { "type", component->serialize().at("type") }
  };

  if (const auto script = std::dynamic_pointer_cast<Script>(component))
  {
    edit["className"] = script->getClassName();
  }

  return edit;
}

nlohmann::json buildDuplicateObject(const uuids::uuid& objectUUID, const uuids::uuid* duplicateUUID)
{
  nlohmann::json edit = {
    { "op", "duplicateObject" },
    { "object", uuids::to_string(objectUUID) }
  };

  if (duplicateUUID)
  {
    edit["uuid"] = uuids::to_string(*duplicateUUID);
  }

  return edit;
}

nlohmann::json buildRenameObject(const uuids::uuid& objectUUID, const std::string& name)
{
  return {
    { "op", "renameObject" },
    { "object", uuids::to_string(objectUUID) },
    { "name", name }
  };
}

nlohmann::json buildAddScript(const uuids::uuid& objectUUID, const std::string& className)
{
  return {
    { "op", "addComponent" },
    { "object", uuids::to_string(objectUUID) },
    { "component", "Script" },
    { "className", className }
  };
}

nlohmann::json buildReparentObject(const uuids::uuid& objectUUID, const uuids::uuid* parentUUID)
{
  nlohmann::json edit = {
    { "op", "reparentObject" },
    { "object", uuids::to_string(objectUUID) }
  };

  if (parentUUID)
  {
    edit["parent"] = uuids::to_string(*parentUUID);
  }

  return edit;
}

nlohmann::json buildReorderObject(const uuids::uuid& objectUUID, const uuids::uuid* parentUUID,
                                  const std::size_t index)
{
  nlohmann::json edit = {
    { "op", "reorderObject" },
    { "object", uuids::to_string(objectUUID) },
    { "index", index }
  };

  if (parentUUID)
  {
    edit["parent"] = uuids::to_string(*parentUUID);
  }

  return edit;
}

nlohmann::json buildInstantiatePrefab(const uuids::uuid& prefabUUID, const uuids::uuid* parentUUID,
                                      const uuids::uuid* instanceUUID)
{
  nlohmann::json edit = {
    { "op", "instantiatePrefab" },
    { "prefab", uuids::to_string(prefabUUID) }
  };

  if (parentUUID)
  {
    edit["parent"] = uuids::to_string(*parentUUID);
  }

  if (instanceUUID)
  {
    edit["uuid"] = uuids::to_string(*instanceUUID);
  }

  return edit;
}

nlohmann::json buildRestoreObject(const nlohmann::json& body, const uuids::uuid* parentUUID,
                                  const std::size_t index, const nlohmann::json* adopt)
{
  nlohmann::json edit = {
    { "op", "restoreObject" },
    { "body", body },
    { "index", index }
  };

  if (parentUUID)
  {
    edit["parent"] = uuids::to_string(*parentUUID);
  }

  if (adopt)
  {
    edit["adopt"] = *adopt;
  }

  return edit;
}

nlohmann::json buildRemoveSubtree(const uuids::uuid& objectUUID)
{
  return {
    { "op", "removeSubtree" },
    { "object", uuids::to_string(objectUUID) }
  };
}

nlohmann::json buildBatch(const std::vector<nlohmann::json>& ops)
{
  return {
    { "op", "batch" },
    { "ops", ops }
  };
}

namespace {
  // Result of walking a restoreObject body before anything is built: whether any node's uuid is missing
  // or failed to parse (malformed - the wire and the sender disagree about the payload), whether any
  // node's uuid is nil or already names a live object (collides - refuse rather than corrupt the uuid-keyed
  // lookups everything else relies on), and the body's own height (0 for a leaf), so the caller can add
  // it to a target depth before building anything.
  struct RestoreBodyWalk {
    bool malformed = false;
    bool collides = false;
    std::size_t height = 0;
  };

  // seenInThisBody accumulates every uuid already visited by this walk (across the whole recursion, not
  // just siblings): checking a node's uuid only against the live manager would let two nodes in the same
  // body share a uuid neither of which exists yet, and both would still get registered - the same
  // uuid-keyed corruption the live-manager check exists to prevent, just from within the body itself.
  RestoreBodyWalk walkRestoreBody(const ObjectManager& objectManager, const nlohmann::json& node,
                                  const std::size_t depth, std::unordered_set<uuids::uuid>& seenInThisBody)
  {
    if (depth > maxObjectDepth || !node.is_object() || !node.contains("uuid"))
    {
      return { .malformed = true };
    }

    const auto nodeUUID = uuids::uuid::from_string(std::string(node.at("uuid")));
    if (!nodeUUID.has_value())
    {
      return { .malformed = true };
    }

    // The nil uuid is never a usable identity: the root would keep it (restoreSubtree does not register it)
    // while a descendant would be silently renumbered, so refuse it anywhere in the body, like the create ops.
    RestoreBodyWalk result;
    result.collides = nodeUUID->is_nil() || objectManager.getObjectByUUID(nodeUUID.value()) != nullptr
      || !seenInThisBody.insert(nodeUUID.value()).second;

    if (node.contains("children"))
    {
      // serialize() always writes "children" as an array, and building anything from one that is not -
      // a string, a number, whatever a malformed wire payload sends - would iterate over the wrong thing
      // (or, for a scalar, over the node's own single value) instead of failing cleanly.
      if (!node.at("children").is_array())
      {
        return { .malformed = true };
      }

      for (const auto& child : node.at("children"))
      {
        const auto childResult = walkRestoreBody(objectManager, child, depth + 1, seenInThisBody);
        if (childResult.malformed)
        {
          return childResult;
        }

        result.collides = result.collides || childResult.collides;
        result.height = std::max(result.height, childResult.height + 1);
      }
    }

    return result;
  }

  // The registry key a component blob's own "type"/"subType" identify - the same resolution
  // Object::loadFromJSON uses to turn a serialized blob back into a registry lookup (a Collider blob
  // carries a "subType" of Box/Sphere/Capsule/Cylinder; every other type's own "type" field is the key). nullopt for a
  // blob missing or misshaping either field - addComponent's "data" handling refuses rather than hands a
  // blob to loadFromJSON that was never this component's own serialize() output.
  std::optional<std::string> registryKeyFromComponentBlob(const nlohmann::json& data)
  {
    if (!data.is_object())
    {
      return std::nullopt;
    }

    const auto typeField = data.find("type");
    if (typeField == data.end() || !typeField->is_string())
    {
      return std::nullopt;
    }

    if (typeField->get<std::string>() != "Collider")
    {
      return typeField->get<std::string>();
    }

    const auto subTypeField = data.find("subType");
    if (subTypeField == data.end() || !subTypeField->is_string())
    {
      return std::nullopt;
    }

    return subTypeField->get<std::string>();
  }

}

// Shared by restoreObject and reorderObject: an explicit range check against std::size_t's own limits
// rather than casting into a signed type and looking for wraparound - a value near UINT64_MAX read into
// a signed type is implementation-defined at best, so it should never be the thing a refusal relies on.
// nullopt means the field was missing, not a number, or out of range - the caller reports malformedEdit.
std::optional<std::size_t> parseIndexField(const nlohmann::json& indexField)
{
  if (indexField.is_number_unsigned())
  {
    const auto rawIndex = indexField.get<std::uint64_t>();
    if (rawIndex > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max()))
    {
      return std::nullopt;
    }

    return static_cast<std::size_t>(rawIndex);
  }

  if (indexField.is_number_integer())
  {
    const auto rawIndex = indexField.get<std::int64_t>();
    if (rawIndex < 0)
    {
      return std::nullopt;
    }

    return static_cast<std::size_t>(rawIndex);
  }

  return std::nullopt;
}

namespace {
  // A restoreObject's own recorded local Transform for one reclaimed child - checked structurally (the
  // same fields Transform::loadFromJSON reads) so a malformed entry is refused before anything mutates,
  // rather than throwing loadFromJSON's own way into the generic "failed" result after the child has
  // already been detached.
  bool isPlausibleTransformBlob(const nlohmann::json& blob)
  {
    if (!blob.is_object())
    {
      return false;
    }

    for (const char* key : { "position", "rotation", "scale" })
    {
      const auto field = blob.find(key);
      if (field == blob.end() || !field->is_array() || field->size() < 3)
      {
        return false;
      }
    }

    return true;
  }

  // One entry of a restoreObject's "adopt" list, resolved against the live scene: the still-live object a
  // removeObject undo is reclaiming, the sibling index it held under the object being restored, and its
  // own recorded local Transform. Resolved before anything mutates, same as every other restoreObject
  // check - see applyStructuralEdit's restoreObject handling.
  struct ResolvedAdoptee {
    std::shared_ptr<Object> object;
    std::size_t index = 0;
    const nlohmann::json* transform = nullptr;
  };

  // Result of parsing and resolving a restoreObject's "adopt" field: a refusal to report (leaving the
  // scene untouched), or the resolved list. seenBodyUUIDs is the restoreObject body's own uuid set (see
  // walkRestoreBody) - an adoptee uuid the body also names would double-register that uuid.
  struct AdoptResolution {
    std::optional<SceneEditResult> refusal;
    std::vector<ResolvedAdoptee> adoptees;
  };

  AdoptResolution resolveAdoptList(const ObjectManager& objectManager, const nlohmann::json& edit,
                                   const std::shared_ptr<Object>& targetParent,
                                   const std::unordered_set<uuids::uuid>& seenBodyUUIDs)
  {
    if (!edit.contains("adopt"))
    {
      return {};
    }

    const auto& adoptField = edit.at("adopt");
    if (!adoptField.is_array())
    {
      return { .refusal = SceneEditResult::malformedEdit };
    }

    AdoptResolution result;
    std::unordered_set<uuids::uuid> seenAdoptees;

    for (const auto& entry : adoptField)
    {
      if (!entry.is_object() || !entry.contains("object") || !entry.contains("index")
          || !entry.contains("transform"))
      {
        return { .refusal = SceneEditResult::malformedEdit };
      }

      const auto parsedUUID = uuids::uuid::from_string(std::string(entry.at("object")));
      if (!parsedUUID.has_value())
      {
        return { .refusal = SceneEditResult::malformedEdit };
      }

      const auto parsedIndex = parseIndexField(entry.at("index"));
      if (!parsedIndex.has_value())
      {
        return { .refusal = SceneEditResult::malformedEdit };
      }

      if (!isPlausibleTransformBlob(entry.at("transform")))
      {
        return { .refusal = SceneEditResult::malformedEdit };
      }

      // A uuid this adopt list already named, or the body itself names, would otherwise double-register
      // the same object once as a reclaimed child and once (again) as a body node.
      if (!seenAdoptees.insert(parsedUUID.value()).second || seenBodyUUIDs.contains(parsedUUID.value()))
      {
        return { .refusal = SceneEditResult::rejected };
      }

      const auto object = objectManager.getObjectByUUID(parsedUUID.value());
      if (!object)
      {
        return { .refusal = SceneEditResult::unknownObject };
      }

      // The adoptee has to be living exactly where deleteObjectsMarkedForDeletion would have promoted it
      // to - under the removed object's own parent - or reclaiming it under the restored object would
      // pull it out from wherever it actually is now.
      if (object->getParent() != targetParent)
      {
        return { .refusal = SceneEditResult::rejected };
      }

      result.adoptees.push_back({ .object = object, .index = parsedIndex.value(),
                                  .transform = &entry.at("transform") });
    }

    return result;
  }

  // What a creating op's optional "uuid" field came to: a refusal to report, a uuid to create the object
  // with, or neither when the op named none and the manager picks one as it always has.
  struct RequestedUUID {
    std::optional<SceneEditResult> refusal;
    std::optional<uuids::uuid> value;

    [[nodiscard]] const uuids::uuid* pointer() const
    {
      return value.has_value() ? &value.value() : nullptr;
    }
  };

  // Resolved before the op builds anything, so a uuid that cannot be honored leaves the scene untouched.
  RequestedUUID requestedObjectUUID(const ObjectManager& objectManager, const nlohmann::json& edit)
  {
    if (!edit.contains("uuid"))
    {
      return {};
    }

    const auto parsed = uuids::uuid::from_string(std::string(edit.at("uuid")));
    if (!parsed.has_value())
    {
      return { .refusal = SceneEditResult::malformedEdit };
    }

    // The nil uuid parses, so it is a well-formed request the authority simply will not honor: an object
    // registered carrying one has the manager generate a uuid for it instead, which would leave the
    // sender waiting for the uuid it asked for. A uuid the scene already uses is refused for the same
    // reason - the sender would be told about an object that is not the one its edit meant to create.
    if (parsed->is_nil() || objectManager.getObjectByUUID(parsed.value()))
    {
      return { .refusal = SceneEditResult::rejected };
    }

    return { .value = parsed.value() };
  }

  // The object a duplicateObject op copies, null for any other op.
  std::shared_ptr<Object> duplicateSource(const ObjectManager& objectManager, const nlohmann::json& edit)
  {
    if (edit.value("op", std::string{}) != "duplicateObject")
    {
      return nullptr;
    }

    const auto uuid = uuids::uuid::from_string(edit.value("object", std::string{}));

    return uuid ? objectManager.getObjectByUUID(*uuid) : nullptr;
  }

  // A batch's ops, each already applied to a scratch copy of the scene.
  SceneEditResult applyCheckedOps(ObjectManager& objectManager, const nlohmann::json& ops,
                                  const AssetRegistry* assetRegistry)
  {
    DuplicateReferences duplicates;
    for (const auto& subEdit : ops)
    {
      const auto source = duplicateSource(objectManager, subEdit);
      if (applySceneEdit(objectManager, subEdit, assetRegistry) != SceneEditResult::applied)
      {
        // The dry run just said every op applies - a real-manager failure here means the scene and the
        // scratch copy have diverged in some way the dry run could not predict, not a malformed edit.
        return SceneEditResult::failed;
      }

      if (source)
      {
        // A duplicate is appended beside its source.
        const auto parent = source->getParent();
        duplicates.add(*source, parent ? parent->getChildren().back() : objectManager.getObjects().back());
      }
    }

    duplicates.retarget();

    return SceneEditResult::applied;
  }

  SceneEditResult applyStructuralEdit(ObjectManager& objectManager, const nlohmann::json& edit,
                                      const AssetRegistry* assetRegistry)
  {
    const std::string op = edit.at("op");

    if (op == "batch")
    {
      const auto opsIt = edit.find("ops");
      if (opsIt == edit.end() || !opsIt->is_array() || opsIt->empty())
      {
        return SceneEditResult::malformedEdit;
      }

      for (const auto& subEdit : *opsIt)
      {
        if (!subEdit.is_object() || subEdit.value("op", std::string{}) == "batch")
        {
          return SceneEditResult::malformedEdit;
        }
      }

      // Dry run against a scratch copy first: a batch is all-or-nothing, so a later op refusing must
      // leave the real scene untouched by every op before it.
      const auto scratch = makeScratchCopy(objectManager);
      for (const auto& subEdit : *opsIt)
      {
        if (const auto result = applySceneEdit(*scratch, subEdit, assetRegistry);
            result != SceneEditResult::applied)
        {
          return result;
        }
      }

      return applyCheckedOps(objectManager, *opsIt, assetRegistry);
    }

    if (op == "instantiatePrefab")
    {
      // The only op keyed by an asset rather than an existing object: pull the prefab's body from the
      // registry and clone it in with fresh uuids.
      if (!assetRegistry)
      {
        return SceneEditResult::unknownAsset;
      }

      const auto parsedPrefab = uuids::uuid::from_string(std::string(edit.at("prefab")));
      if (!parsedPrefab.has_value())
      {
        return SceneEditResult::malformedEdit;
      }

      const auto body = assetRegistry->getPrefabBody(parsedPrefab.value());
      if (!body.is_object())
      {
        return SceneEditResult::unknownAsset;
      }

      // Same "named parent" handling as addObject/reparentObject: absent means the scene root, named and
      // unresolvable is a stale view rather than a silent root.
      std::shared_ptr<Object> parent;
      if (edit.contains("parent"))
      {
        const auto parsedParent = uuids::uuid::from_string(std::string(edit.at("parent")));
        if (!parsedParent.has_value())
        {
          return SceneEditResult::malformedEdit;
        }

        parent = objectManager.getObjectByUUID(parsedParent.value());
        if (!parent)
        {
          return SceneEditResult::unknownObject;
        }
      }

      const auto requested = requestedObjectUUID(objectManager, edit);
      if (requested.refusal.has_value())
      {
        return requested.refusal.value();
      }

      // Guarded here rather than left to the catch below: the body belongs to the asset, not to the
      // edit, so a prefab whose stored blob is broken is a failure to apply and not a malformed edit -
      // reporting it as one sends whoever reads the log to look at the wire.
      try
      {
        objectManager.instantiateUnder(body, parent, requested.pointer());
      }
      catch (const std::bad_alloc&)
      {
        throw;
      }
      catch (const std::exception&)
      {
        return SceneEditResult::failed;
      }

      return SceneEditResult::applied;
    }

    if (op == "addObject")
    {
      const std::string name = edit.value("name", "Object");

      // A parent that is named and does not resolve is not the same as no parent named at all: the
      // sender asked for a child of something, and rooting the object instead and calling it applied
      // reports the wrong answer for a view that is a round trip behind the authority. Resolved (and
      // depth-checked) before anything is built: an editor connection could otherwise chain adds, each
      // naming the previous object as parent, into a tree deep enough to overflow the stack the next
      // time the server recurses through it (a snapshot broadcast, or this same check on a later edit).
      std::shared_ptr<Object> parent;
      if (edit.contains("parent"))
      {
        const auto parsed = uuids::uuid::from_string(std::string(edit.at("parent")));
        if (!parsed.has_value())
        {
          return SceneEditResult::malformedEdit;
        }

        parent = objectManager.getObjectByUUID(parsed.value());
        if (!parent)
        {
          return SceneEditResult::unknownObject;
        }

        if (ancestorDepth(parent) + 1 > maxObjectDepth)
        {
          return SceneEditResult::rejected;
        }
      }

      const auto requested = requestedObjectUUID(objectManager, edit);
      if (requested.refusal.has_value())
      {
        return requested.refusal.value();
      }

      const auto object = requested.value.has_value()
                            ? std::make_shared<Object>(name, requested.value.value())
                            : std::make_shared<Object>(name);
      object->setParent(parent);

      objectManager.addObject(object);
      return SceneEditResult::applied;
    }

    if (op == "restoreObject")
    {
      // Not keyed by an existing object either (like addObject), so this has to be handled before the
      // generic "object" lookup below, which every other op relies on.
      const auto& body = edit.at("body");
      if (!body.is_object())
      {
        return SceneEditResult::malformedEdit;
      }

      const auto parsedIndex = parseIndexField(edit.at("index"));
      if (!parsedIndex.has_value())
      {
        return SceneEditResult::malformedEdit;
      }

      const std::size_t index = parsedIndex.value();

      // Same "named parent" handling as addObject/instantiatePrefab: absent means the scene root, named
      // and unresolvable is a stale view rather than a silent root.
      std::shared_ptr<Object> parent;
      if (edit.contains("parent"))
      {
        const auto parsedParent = uuids::uuid::from_string(std::string(edit.at("parent")));
        if (!parsedParent.has_value())
        {
          return SceneEditResult::malformedEdit;
        }

        parent = objectManager.getObjectByUUID(parsedParent.value());
        if (!parent)
        {
          return SceneEditResult::unknownObject;
        }
      }

      std::unordered_set<uuids::uuid> seenInThisBody;
      const auto bodyWalk = walkRestoreBody(objectManager, body, 0, seenInThisBody);
      if (bodyWalk.malformed)
      {
        return SceneEditResult::malformedEdit;
      }

      if (bodyWalk.collides)
      {
        return SceneEditResult::rejected;
      }

      // Undo of a removeObject: the still-live children deleteObjectsMarkedForDeletion promoted to
      // parent, reclaimed back under the object this op is about to recreate. Resolved (and validated)
      // before anything mutates, same as the body above - see resolveAdoptList.
      const auto adoptResolution = resolveAdoptList(objectManager, edit, parent, seenInThisBody);
      if (adoptResolution.refusal.has_value())
      {
        return adoptResolution.refusal.value();
      }

      const auto& adoptees = adoptResolution.adoptees;

      std::size_t requiredHeight = bodyWalk.height;
      if (!adoptees.empty())
      {
        std::size_t maxAdopteeHeight = 0;
        for (const auto& adoptee : adoptees)
        {
          maxAdopteeHeight = std::max(maxAdopteeHeight, subtreeHeight(adoptee.object));
        }

        requiredHeight = std::max(requiredHeight, 1 + maxAdopteeHeight);
      }

      const std::size_t baseDepth = parent ? ancestorDepth(parent) + 1 : 0;
      if (baseDepth + requiredHeight > maxObjectDepth)
      {
        return SceneEditResult::rejected;
      }

      // Detached from their current list FIRST: index (the restored object's own position) is read
      // against the list with the adoptees already removed, which is exactly the pre-removal list minus
      // the removed object - deleteObjectsMarkedForDeletion spliced them into its slot, so removing them
      // again here undoes exactly that splice before the removed object is reinserted at its old index.
      // Each detached object's own position is remembered (in removal order) so a restoreSubtree failure
      // can put every one of them back exactly where it was, in reverse order, before this op fails.
      std::vector<std::pair<std::shared_ptr<Object>, std::size_t>> detachedInOrder;
      detachedInOrder.reserve(adoptees.size());

      for (const auto& adoptee : adoptees)
      {
        const auto& currentSiblings = parent ? parent->getChildren() : objectManager.getObjects();
        const auto currentIt = std::ranges::find(currentSiblings, adoptee.object);
        detachedInOrder.emplace_back(adoptee.object,
                                     static_cast<std::size_t>(currentIt - currentSiblings.begin()));

        if (parent)
        {
          parent->removeChild(adoptee.object);
        }
        else
        {
          objectManager.removeObjectFromRoot(adoptee.object);
        }
      }

      const auto restoreAdoptees = [&] {
        for (auto it = detachedInOrder.rbegin(); it != detachedInOrder.rend(); ++it)
        {
          if (parent)
          {
            parent->addChild(it->first, it->second);
          }
          else
          {
            objectManager.addObjectToRoot(it->first, it->second);
          }
        }
      };

      // Same reasoning as instantiatePrefab/duplicateObject: a body naming a component this build does
      // not know is a failure to apply, not a malformed edit.
      std::shared_ptr<Object> restored;
      try
      {
        restored = objectManager.restoreSubtree(body, parent, index);
      }
      catch (const std::bad_alloc&)
      {
        restoreAdoptees();
        throw;
      }
      catch (const std::exception&)
      {
        restoreAdoptees();
        return SceneEditResult::failed;
      }

      // Reattach each reclaimed child under the restored object, in ascending recorded-index order so the
      // index-taking addChild overload reproduces the original arrangement exactly, then put its own
      // local Transform back to the value it held just before the removal - the exact pre-removal values,
      // not what deleteObjectsMarkedForDeletion's WorldPlacement rewrite left it with while it sat
      // promoted under parent.
      std::vector<ResolvedAdoptee> orderedAdoptees = adoptees;
      std::ranges::sort(orderedAdoptees, {}, &ResolvedAdoptee::index);

      for (const auto& adoptee : orderedAdoptees)
      {
        adoptee.object->setParent(restored);
        restored->addChild(adoptee.object, adoptee.index);

        if (const auto transform = adoptee.object->findComponent<Transform>(ComponentType::transform))
        {
          transform->loadFromJSON(*adoptee.transform);
        }
      }

      return SceneEditResult::applied;
    }

    // Every other op targets an existing object.
    const auto parsed = uuids::uuid::from_string(std::string(edit.at("object")));
    if (!parsed.has_value())
    {
      return SceneEditResult::malformedEdit;
    }

    const auto object = objectManager.getObjectByUUID(parsed.value());
    if (!object)
    {
      return SceneEditResult::unknownObject;
    }

    if (op == "removeObject")
    {
      objectManager.removeObject(object);
      objectManager.deleteObjectsMarkedForDeletion();
      return SceneEditResult::applied;
    }

    if (op == "renameObject")
    {
      object->setName(edit.at("name"));
      return SceneEditResult::applied;
    }

    if (op == "duplicateObject")
    {
      const auto requested = requestedObjectUUID(objectManager, edit);
      if (requested.refusal.has_value())
      {
        return requested.refusal.value();
      }

      // Same reasoning as the prefab body: this re-parses the object's own serialization, so a failure
      // is the scene's and not the edit's.
      try
      {
        objectManager.duplicateObject(object, requested.pointer());
      }
      catch (const std::bad_alloc&)
      {
        throw;
      }
      catch (const std::exception&)
      {
        return SceneEditResult::failed;
      }

      return SceneEditResult::applied;
    }

    if (op == "reparentObject")
    {
      // No parent named means "move to the scene root", which is a real request. A parent that is named
      // and does not resolve is a stale view, and falling through to a null parent would silently
      // detach the object from the parent it has instead - and report that as applied.
      std::shared_ptr<Object> parent;
      if (edit.contains("parent"))
      {
        const auto parsedParent = uuids::uuid::from_string(std::string(edit.at("parent")));
        if (!parsedParent.has_value())
        {
          return SceneEditResult::malformedEdit;
        }

        parent = objectManager.getObjectByUUID(parsedParent.value());
        if (!parent)
        {
          return SceneEditResult::unknownObject;
        }
      }

      // Dropping an object back onto the parent it already has would only move it to the end of the
      // sibling list and cost a broadcast. A move checks for a cycle and for depth: the check at unpack/load
      // time only bounds a tree as it arrives, and the server must never produce a snapshot its own clients
      // would refuse to unpack.
      if (object->getParent() == parent || !canMoveUnder(object, parent))
      {
        return SceneEditResult::rejected;
      }

      objectManager.moveObject(object, parent, true);

      return SceneEditResult::applied;
    }

    if (op == "reorderObject")
    {
      // Drop-BETWEEN-siblings: same "named parent" handling as reparentObject, but unlike reparentObject
      // this can also target the parent the object already has, to reorder within it.
      std::shared_ptr<Object> parent;
      if (edit.contains("parent"))
      {
        const auto parsedParent = uuids::uuid::from_string(std::string(edit.at("parent")));
        if (!parsedParent.has_value())
        {
          return SceneEditResult::malformedEdit;
        }

        parent = objectManager.getObjectByUUID(parsedParent.value());
        if (!parent)
        {
          return SceneEditResult::unknownObject;
        }
      }

      // Don't create a cycle (drop onto self or a descendant) - same guard as reparentObject.
      if (object == parent || (parent && object->isAncestorOf(parent)))
      {
        return SceneEditResult::rejected;
      }

      const auto parsedIndex = parseIndexField(edit.at("index"));
      if (!parsedIndex.has_value())
      {
        return SceneEditResult::malformedEdit;
      }

      const std::size_t index = parsedIndex.value();

      const auto oldParent = object->getParent();
      const bool changesParent = oldParent != parent;

      // Reordering within the same parent cannot deepen anything - only a move to a different parent
      // needs the same depth guard reparentObject applies.
      if (changesParent)
      {
        if (const std::size_t newDepth = (parent ? ancestorDepth(parent) + 1 : 0) + subtreeHeight(object);
            newDepth > maxObjectDepth)
        {
          return SceneEditResult::rejected;
        }
      }

      // index is read against the target list AFTER object is removed from wherever it sits now. Refused
      // rather than clamped when it runs past that list's end, so a sender whose view of the list is
      // stale learns that instead of landing somewhere it did not ask for.
      const auto& targetSiblings = parent ? parent->getChildren() : objectManager.getObjects();
      const auto currentIt = std::ranges::find(targetSiblings, object);
      const std::size_t targetSize = changesParent ? targetSiblings.size()
                                                   : targetSiblings.size() - 1;
      if (index > targetSize)
      {
        return SceneEditResult::rejected;
      }

      // Same slot it already occupies (removing then reinserting at its own old index reproduces the
      // same arrangement) - well formed, but a no-op not worth a broadcast.
      if (!changesParent
          && static_cast<std::size_t>(currentIt - targetSiblings.begin()) == index)
      {
        return SceneEditResult::rejected;
      }

      // Only a parent change needs its world placement preserved - reordering within the same parent
      // does not touch the object's local transform at all.
      const auto placement = changesParent ? captureWorldPlacement(object) : std::nullopt;

      if (oldParent)
      {
        oldParent->removeChild(object);
      }
      else
      {
        objectManager.removeObjectFromRoot(object);
      }

      object->setParent(parent);

      if (parent)
      {
        parent->addChild(object, index);
      }
      else
      {
        objectManager.addObjectToRoot(object, index);
      }

      if (placement)
      {
        restoreWorldPlacement(object, parent, *placement);
      }

      return SceneEditResult::applied;
    }

    if (op == "addComponent")
    {
      const std::string key = edit.at("component");

      const auto component = objectManager.getComponentRegistry()->create(key);
      if (!component)
      {
        return SceneEditResult::unknownComponent;
      }

      // "data" is a full serialize() blob - undo of a removeComponent putting the exact removed
      // component back in one op, rather than the blank default this branch otherwise creates. This is a
      // wire entry point any editor-role client can reach, so the blob's own identity is checked against
      // "component" before it is trusted with loadFromJSON: a blob for the wrong type would otherwise be
      // interpreted field-by-field as if it were the one just created.
      if (edit.contains("data"))
      {
        if (registryKeyFromComponentBlob(edit.at("data")) != key)
        {
          return SceneEditResult::malformedEdit;
        }

        try
        {
          component->loadFromJSON(edit.at("data"));
        }
        catch (const std::bad_alloc&)
        {
          throw;
        }
        catch (const std::exception&)
        {
          return SceneEditResult::failed;
        }
      }
      else if (edit.contains("className"))
      {
        if (const auto script = std::dynamic_pointer_cast<Script>(component))
        {
          script->setClassName(edit.at("className"));
        }
      }

      object->addComponent(component);

      return SceneEditResult::applied;
    }

    if (op == "removeComponent")
    {
      const std::string type = edit.at("type");
      const std::string className = edit.contains("className") ? edit.at("className") : "";

      const auto matches = [&](const std::shared_ptr<Component>& component) {
        if (component->serialize().at("type") != type)
        {
          return false;
        }

        if (const auto script = std::dynamic_pointer_cast<Script>(component))
        {
          return script->getClassName() == className;
        }

        return true;
      };

      for (const auto& [componentType, component] : object->getComponents())
      {
        if (matches(component))
        {
          object->removeComponent(component);
          return SceneEditResult::applied;
        }
      }

      for (const auto& script : object->getScripts())
      {
        if (matches(script))
        {
          object->removeComponent(script);
          return SceneEditResult::applied;
        }
      }

      return SceneEditResult::unknownComponent;
    }

    if (op == "removeSubtree")
    {
      objectManager.removeSubtree(object);
      return SceneEditResult::applied;
    }

    return SceneEditResult::malformedEdit;
  }
}

std::string_view describe(const SceneEditResult result)
{
  switch (result)
  {
    case SceneEditResult::malformedEdit: return "the edit is missing a field it needs";
    case SceneEditResult::unknownObject: return "no such object";
    case SceneEditResult::unknownComponent: return "no such component";
    case SceneEditResult::unknownAsset: return "no such prefab";
    case SceneEditResult::rejected: return "it would change nothing, or make a cycle";
    case SceneEditResult::failed: return "it threw part way through";
    case SceneEditResult::applied: return "it was applied";
  }

  return "it was applied";
}

SceneEditResult applySceneEdit(ObjectManager& objectManager, const nlohmann::json& edit,
                               const AssetRegistry* assetRegistry)
{
  // Every op reaches its fields with at(), and instantiatePrefab builds a whole subtree from a body that
  // may name a component this build does not know. Without this the authority's only guard is the run
  // loop's catch, which logs the throw as a generic bad message and tells the caller nothing.
  try
  {
    return applyStructuralEdit(objectManager, edit, assetRegistry);
  }
  catch (const std::bad_alloc&)
  {
    // Out of memory is not a malformed edit, and pretending otherwise would send the caller looking for
    // a wire bug.
    throw;
  }
  catch (const nlohmann::json::exception&)
  {
    // A field the op needs is missing, or is not the type it is read as.
    return SceneEditResult::malformedEdit;
  }
  catch (const std::exception&)
  {
    return SceneEditResult::failed;
  }
}

std::optional<nlohmann::json> parseSceneEditMessage(const net::Message& message)
{
  const std::string payload(message.bytes().begin(), message.bytes().end());

  auto json = nlohmann::json::parse(payload, nullptr, false);
  if (json.is_discarded())
  {
    return std::nullopt;
  }

  return json;
}

net::Message buildObjectSpawned(const Object& object)
{
  net::Message message(net::MessageType::objectSpawned);
  object.pack(message);
  return message;
}

net::Message buildObjectDestroyed(const uuids::uuid& objectUUID)
{
  net::Message message(net::MessageType::objectDestroyed);
  message.writeString(uuids::to_string(objectUUID));
  return message;
}

void applyObjectSpawned(ObjectManager& objectManager, const net::Message& message)
{
  // Symmetric with buildObjectSpawned: reconstruct one root object exactly as ObjectManager::unpack does
  // per object (fresh Object, registered so it has a manager, then unpacked from the packed blob).
  net::MessageReader reader(message);

  auto object = std::make_shared<Object>();
  objectManager.addObject(object);

  try
  {
    object->unpack(reader);
  }
  catch (...)
  {
    // unpack registers each node with the manager before reading it, so a payload that runs out part way
    // through would otherwise strand a half-built subtree in the live scene.
    objectManager.discardSubtree(object);
    throw;
  }
}

void applyObjectDestroyed(ObjectManager& objectManager, const net::Message& message)
{
  net::MessageReader reader(message);

  const auto parsed = uuids::uuid::from_string(reader.readString());
  if (!parsed.has_value())
  {
    return;
  }

  const auto object = objectManager.getObjectByUUID(parsed.value());
  if (!object)
  {
    return;
  }

  objectManager.removeObject(object);
  objectManager.deleteObjectsMarkedForDeletion();
}

net::Message buildObjectComponentsChanged(const Object& object)
{
  net::Message message(net::MessageType::objectComponentsChanged);
  object.pack(message);
  return message;
}

void applyObjectComponentsChanged(ObjectManager& objectManager, const net::Message& message)
{
  net::MessageReader reader(message);

  // Peek the uuid - Object::pack's leading field - on a copy of the reader, so resolving the target below
  // does not disturb the read Object::unpack performs on the real one.
  net::MessageReader uuidPeek = reader;
  const auto parsed = uuids::uuid::from_string(uuidPeek.readString());
  if (!parsed.has_value())
  {
    return;
  }

  const auto object = objectManager.getObjectByUUID(parsed.value());
  if (!object)
  {
    // Routine: this view may not have the object yet (a round trip behind) or has already dropped it.
    return;
  }

  // Unlike applyObjectSpawned this unpacks into an object that already lives in the scene, so a payload
  // that runs out part way through is not this function's to clean up - the object stays exactly as far
  // unpacked as it got, the same partially-applied risk applyComponentEdit already accepts for a value
  // edit. Object::unpack's own stop/start bracket still protects a running object's live values either way.
  object->unpack(reader);
}

namespace {
  // Builds the scene an addAsset describes, or null when its body is present but does not load.
  std::shared_ptr<SceneAsset> buildSceneFromAsset(const std::shared_ptr<ComponentRegistry>& componentRegistry,
                                                  const uuids::uuid& uuid,
                                                  const std::string& name,
                                                  const std::string& body,
                                                  RefusalLog* refusals)
  {
    auto scene = std::make_shared<SceneAsset>(uuid, name, componentRegistry);

    if (body.empty())
    {
      return scene;
    }

    const auto sceneData = nlohmann::json::parse(body, nullptr, false);
    if (!sceneData.is_object() || !sceneData.contains("objects"))
    {
      refuseOrWarn(refusals, LogCategory::assets,
                   "Ignored an addAsset for scene " + printableText(name) + ": its body is not a scene.");
      return nullptr;
    }

    try
    {
      scene->loadObjects(sceneData.at("objects"));

      if (sceneData.contains("scripts"))
      {
        scene->loadScripts(sceneData.at("scripts"), refusals);
      }
    }
    catch (const std::exception& e)
    {
      // The exception can quote the body.
      refuseOrWarn(refusals, LogCategory::assets, "Ignored an addAsset for scene " + printableText(name) + ": "
                   + printableText(e.what(), RefusalLog::maxReasonLength));
      return nullptr;
    }

    return scene;
  }

  bool addSceneAsset(AssetRegistry& assetRegistry,
                     SceneManager& sceneManager,
                     const std::shared_ptr<ComponentRegistry>& componentRegistry,
                     const uuids::uuid& uuid,
                     const nlohmann::json& asset,
                     RefusalLog* refusals)
  {
    if (sceneManager.getScene(uuid))
    {
      return true;
    }

    const std::string name = asset.value("name", std::string{ "New Scene" });
    // A new scene always defaults to the same fixed name, so a second one collides immediately - resolve
    // it here, before the AssetRegistry key is derived, rather than letting it silently drop out.
    // Scenes share the registry's path-key space with prefabs and assets, and registerAsset is first-wins.
    const std::string uniqueName = sceneManager.uniqueSceneName(uuid, name, [&](const std::string& candidate) {
      return assetRegistry.isPathOwnedByOther(candidate, uuid);
    });

    // A body is a SceneAsset::serialize() blob: undo of a scene removal carries the removed scene whole. It
    // loads before anything is added, so a bad body leaves the project untouched.
    const auto scene = buildSceneFromAsset(componentRegistry, uuid, uniqueName,
                                           asset.value("body", std::string{}), refusals);
    if (!scene)
    {
      return false;
    }

    sceneManager.addScene(scene);
    // Also register it as an asset so it shows in the browser (double-click to load).
    assetRegistry.registerAsset({ .uuid = uuid, .type = AssetType::Scene, .path = uniqueName }, refusals);

    return true;
  }

  // registerAsset is first-wins on the path key, so a record of another type already owning it would
  // silently swallow the add. Same-type owners are left to registerAsset (prefab body update, file no-op).
  bool refuseCrossTypeKey(const AssetRegistry& assetRegistry, const AssetType type, const std::string& key,
                          RefusalLog* refusals)
  {
    if (key.empty())
    {
      return false;
    }

    const auto* owner = assetRegistry.getByPath(key);
    if (!owner || owner->type == type)
    {
      return false;
    }

    refuseOrWarn(refusals, LogCategory::assets,
                 "Ignored an addAsset for " + edits::assetTypeToWireString(type) + " '" + printableText(key) +
                 "': the name belongs to a " + edits::assetTypeToWireString(owner->type) + ".");
    return true;
  }

  // registerAsset silently drops an unusable record (a prefab body that is not a JSON object, a uuid already
  // registered under another path), so report whether the record, or one under its key, is now present.
  bool registerReportingPresence(AssetRegistry& assetRegistry, const AssetRecord& record, RefusalLog* refusals)
  {
    const auto versionBefore = assetRegistry.getVersion();
    assetRegistry.registerAsset(record, refusals);

    // An older record under the key or uuid must not pass for this one, whose body may have been refused.
    if (isAnimationAsset(record.type))
    {
      return assetRegistry.getVersion() != versionBefore;
    }

    return assetRegistry.getVersion() != versionBefore ||
           (!record.path.empty() && assetRegistry.getByPath(record.path) != nullptr) ||
           assetRegistry.getByUUID(record.uuid) != nullptr;
  }
}

bool applyAddAsset(AssetRegistry& assetRegistry,
                   SceneManager& sceneManager,
                   const std::shared_ptr<ComponentRegistry>& componentRegistry,
                   const nlohmann::json& asset,
                   RefusalLog* refusals)
{
  const auto parsed = uuids::uuid::from_string(asset.value("uuid", std::string{}));
  if (!parsed.has_value())
  {
    return false;
  }

  const auto uuid = parsed.value();
  const std::string type = asset.value("assetType", std::string{});

  if (const auto reason = refuseAddedAssetReason(asset))
  {
    refuseOrWarn(refusals, LogCategory::assets,
                 "Ignored an addAsset for " + printableText(type) + ": " + *reason + ".");
    return false;
  }

  const std::string displayName = asset.value("displayName", std::string{});

  if (type == "scene")
  {
    return addSceneAsset(assetRegistry, sceneManager, componentRegistry, uuid, asset, refusals);
  }

  if (type == "model" || type == "texture" || type == "script" || type == "terrain" || type == "audio")
  {
    const std::string path = asset.value("path", std::string{});
    const AssetType assetType = edits::assetTypeFromWireString(type);
    if (refuseCrossTypeKey(assetRegistry, assetType, path, refusals))
    {
      return false;
    }

    AssetRecord record = { .uuid = uuid, .type = assetType, .path = path, .displayName = displayName };
    if (assetType == AssetType::Model)
    {
      record.skeleton = skeletonOf(asset);
    }

    if (assetType == AssetType::Script)
    {
      record.className = asset.value("className", std::string{});
    }

    return registerReportingPresence(assetRegistry, record, refusals);
  }

  if (type == "prefab")
  {
    // Keyed by display name (like a scene) and carrying its body inline. Re-registering an existing name
    // updates that prefab's body in place, so "Save as Prefab" over an existing name means "update it" -
    // registerAsset's in-place branch only touches body, so an existing record's own displayName survives
    // a body-only update untouched even though this record carries an empty one.
    const std::string name = asset.value("name", std::string{});
    if (refuseCrossTypeKey(assetRegistry, AssetType::Prefab, name, refusals))
    {
      return false;
    }

    return registerReportingPresence(assetRegistry, { .uuid = uuid, .type = AssetType::Prefab, .path = name,
      .body = asset.value("body", std::string{}), .displayName = displayName }, refusals);
  }

  if (type == "particleEffect" || type == "physicsMaterial" || type == "skeleton" || type == "animationClip"
      || type == "ragdoll" || type == "blendSpace")
  {
    // Name-keyed like a prefab: an existing name updates that record's body in place, keeping its uuid.
    const AssetType assetType = edits::assetTypeFromWireString(type);
    const std::string name = asset.value("name", std::string{});
    if (refuseCrossTypeKey(assetRegistry, assetType, name, refusals))
    {
      return false;
    }

    return registerReportingPresence(assetRegistry, { .uuid = uuid, .type = assetType, .path = name,
      .body = asset.value("body", std::string{}), .displayName = displayName }, refusals);
  }

  return false;
}

bool applyAddAssetWithTerrain(AssetRegistry& assetRegistry,
                              SceneManager& sceneManager,
                              const std::shared_ptr<ComponentRegistry>& componentRegistry,
                              terrain::TerrainStore& terrainStore,
                              const nlohmann::json& asset,
                              const bool expectUpload,
                              std::optional<terrain::TerrainDescription>* created,
                              RefusalLog* refusals)
{
  if (!terrain::hasAddedTerrainBody(asset))
  {
    return applyAddAsset(assetRegistry, sceneManager, componentRegistry, asset, refusals);
  }

  // Checked first so a refusal leaves neither the registry nor the store changed.
  const auto description = terrain::parseAddedTerrain(asset);
  const auto* owner = description ? assetRegistry.getByUUID(description->uuid) : nullptr;
  const auto* held = description ? terrainStore.description(description->uuid) : nullptr;

  if (description && held != nullptr && owner != nullptr && owner->type == AssetType::Terrain)
  {
    // A body over a terrain both sides hold replaces its palette; the registry record and the volume stay.
    if (description->voxelSize != held->voxelSize)
    {
      refuseOrWarn(refusals, LogCategory::assets,
                   "Ignored a terrain palette replacement: it changes the voxel size.");
      return false;
    }

    // The server re-snapshots after every terrain addAsset, so a sender refused here receives the server's palette.
    const auto base = terrain::addedTerrainFromPaletteHash(asset);
    if (!base || *base != terrain::paletteHash(held->palette))
    {
      refuseOrWarn(refusals, LogCategory::assets,
                   "Ignored a terrain palette replacement: it was made from another palette.");
      return false;
    }

    auto replaced = *held;
    replaced.palette = description->palette;

    return terrainStore.applyDescription(replaced);
  }

  if (!description || terrainStore.find(description->uuid) != nullptr ||
      (owner != nullptr && owner->type != AssetType::Terrain))
  {
    refuseOrWarn(refusals, LogCategory::assets,
                 "Ignored an addAsset for a terrain: its description is unusable, or the uuid already belongs to a "
                 "terrain or another asset.");
    return false;
  }

  // registerAsset can drop the record silently, so the store only follows a record that is really there.
  if (!applyAddAsset(assetRegistry, sceneManager, componentRegistry, asset, refusals) ||
      assetRegistry.getByUUIDOfType(description->uuid, AssetType::Terrain) == nullptr ||
      !terrain::applyAddedTerrain(terrainStore, *description, expectUpload))
  {
    return false;
  }

  if (created)
  {
    *created = *description;
  }

  return true;
}

net::Message packAddAsset(const nlohmann::json& asset)
{
  net::Message message(net::MessageType::addAsset);

  message.writeString(asset.value("assetType", std::string{}));
  message.writeString(asset.value("uuid", std::string{}));
  message.writeString(asset.value("path", std::string{}));
  message.writeString(asset.value("name", std::string{}));
  message.writeString(asset.value("className", std::string{}));
  message.writeString(asset.value("body", std::string{}));
  message.writeString(asset.value("displayName", std::string{}));
  message.writeString(asset.value("skeleton", std::string{}));

  return message;
}

nlohmann::json unpackAddAsset(const net::Message& message)
{
  net::MessageReader reader(message);

  nlohmann::json asset;
  asset["assetType"] = reader.readString();
  asset["uuid"] = reader.readString();
  asset["path"] = reader.readString();
  asset["name"] = reader.readString();
  asset["className"] = reader.readString();
  asset["body"] = reader.readString();
  // Appended after the original six fields - a message packed before displayName existed has nothing left
  // to read here, so leave it empty rather than let readString() underflow.
  asset["displayName"] = reader.remaining() > 0 ? reader.readString() : std::string{};
  asset["skeleton"] = reader.remaining() > 0 ? reader.readString() : std::string{};

  return asset;
}

nlohmann::json buildRenameAsset(const uuids::uuid& assetUUID, const std::string& displayName)
{
  return {
    { "uuid", uuids::to_string(assetUUID) },
    { "displayName", displayName }
  };
}

nlohmann::json buildSetModelSkeleton(const uuids::uuid& model, const uuids::uuid& skeleton)
{
  return {
    { "uuid", uuids::to_string(model) },
    { "skeleton", uuids::to_string(skeleton) }
  };
}

nlohmann::json buildRemoveAsset(const uuids::uuid& assetUUID)
{
  return {
    { "uuid", uuids::to_string(assetUUID) }
  };
}

namespace {
  bool isBlankName(const std::string& name)
  {
    return name.find_first_not_of(" \t\r\n") == std::string::npos;
  }

  bool renameScene(AssetRegistry& assetRegistry, SceneManager& sceneManager, const uuids::uuid& uuid,
                   const std::string& name)
  {
    const auto scene = sceneManager.getScene(uuid);
    if (!scene)
    {
      return false;
    }

    if (scene->getName() == name)
    {
      return !isBlankName(name);
    }

    if (!isSceneNameAvailable(assetRegistry, &sceneManager, uuid, name))
    {
      return false;
    }

    scene->setName(name);

    // A scene record is keyed by its name, so it is re-registered under the new one.
    assetRegistry.removeAsset(uuid);
    assetRegistry.registerAsset({ .uuid = uuid, .type = AssetType::Scene, .path = name });

    return true;
  }
}

bool isSceneNameAvailable(const AssetRegistry& assetRegistry, const SceneManager* sceneManager,
                          const uuids::uuid& self, const std::string& name)
{
  if (isBlankName(name))
  {
    return false;
  }

  if (assetRegistry.isPathOwnedByOther(name, self))
  {
    return false;
  }

  if (sceneManager)
  {
    for (const auto& [uuid, scene] : sceneManager->getScenes())
    {
      if (uuid != self && scene->getName() == name)
      {
        return false;
      }
    }
  }

  return true;
}

bool applyRenameAsset(AssetRegistry& assetRegistry, SceneManager& sceneManager, const nlohmann::json& op)
{
  const auto parsed = uuids::uuid::from_string(op.value("uuid", std::string{}));
  if (!parsed.has_value())
  {
    return false;
  }

  const auto name = op.value("displayName", std::string{});

  const auto* record = assetRegistry.getByUUID(parsed.value());
  if (record && record->type == AssetType::Scene)
  {
    return renameScene(assetRegistry, sceneManager, parsed.value(), name);
  }

  if (!record)
  {
    return false;
  }

  assetRegistry.renameAsset(parsed.value(), name);

  return true;
}

bool applySetModelSkeleton(AssetRegistry& assetRegistry, const nlohmann::json& op)
{
  const auto model = uuids::uuid::from_string(op.value("uuid", std::string{}));
  const auto skeleton = uuids::uuid::from_string(op.value("skeleton", std::string{}));
  if (!model || !skeleton || !assetRegistry.getByUUIDOfType(*model, AssetType::Model)
      || (!skeleton->is_nil() && !assetRegistry.getByUUIDOfType(*skeleton, AssetType::Skeleton)))
  {
    return false;
  }

  assetRegistry.setModelSkeleton(*model, *skeleton);

  return true;
}

bool applyRemoveAsset(AssetRegistry& assetRegistry, SceneManager& sceneManager, const nlohmann::json& op)
{
  const auto parsed = uuids::uuid::from_string(op.value("uuid", std::string{}));
  if (!parsed.has_value())
  {
    return false;
  }

  const auto* record = assetRegistry.getByUUID(parsed.value());
  if (!record)
  {
    return false;
  }

  // A scene's record is regenerated from the SceneManager on every snapshot, so the scene has to go first.
  if (record->type == AssetType::Scene && !sceneManager.removeScene(parsed.value()))
  {
    return false;
  }

  assetRegistry.removeAsset(parsed.value());

  return true;
}

net::Message packRenameAsset(const nlohmann::json& op)
{
  net::Message message(net::MessageType::renameAsset);

  message.writeString(op.value("uuid", std::string{}));
  message.writeString(op.value("displayName", std::string{}));

  return message;
}

nlohmann::json unpackRenameAsset(const net::Message& message)
{
  net::MessageReader reader(message);

  nlohmann::json op;
  op["uuid"] = reader.readString();
  op["displayName"] = reader.readString();

  return op;
}

net::Message packSetModelSkeleton(const nlohmann::json& op)
{
  net::Message message(net::MessageType::setModelSkeleton);

  message.writeString(op.value("uuid", std::string{}));
  message.writeString(op.value("skeleton", std::string{}));

  return message;
}

nlohmann::json unpackSetModelSkeleton(const net::Message& message)
{
  net::MessageReader reader(message);

  nlohmann::json op;
  op["uuid"] = reader.readString();
  op["skeleton"] = reader.readString();

  return op;
}

net::Message packRemoveAsset(const nlohmann::json& op)
{
  net::Message message(net::MessageType::removeAsset);

  message.writeString(op.value("uuid", std::string{}));

  return message;
}

nlohmann::json unpackRemoveAsset(const net::Message& message)
{
  net::MessageReader reader(message);

  nlohmann::json op;
  op["uuid"] = reader.readString();

  return op;
}

namespace {
  constexpr std::size_t keyEventBytes = sizeof(int32_t) + sizeof(uint8_t);

  void writeKeyEvents(net::Message& message, const std::vector<KeyEvent>& events, const std::size_t count)
  {
    message.write(static_cast<uint32_t>(count));
    for (std::size_t i = 0; i < count; ++i)
    {
      message.write(static_cast<int32_t>(events[i].key));
      message.write(static_cast<uint8_t>(events[i].down));
    }
  }

  // False for a count the payload has no bytes for. Events past maxKeyEvents are read and dropped, so what
  // follows them stays aligned.
  bool readKeyEvents(net::MessageReader& reader, std::vector<KeyEvent>& events)
  {
    if (reader.remaining() < sizeof(uint32_t))
    {
      return true;
    }

    const auto count = reader.read<uint32_t>();
    if (count > reader.remaining() / keyEventBytes)
    {
      return false;
    }

    for (uint32_t i = 0; i < count; ++i)
    {
      const auto key = reader.read<int32_t>();
      const bool down = reader.read<uint8_t>() != 0;
      if (events.size() < maxKeyEvents)
      {
        events.push_back({ key, down });
      }
    }

    return true;
  }
}

net::Message buildInputState(const InputStatePayload& input)
{
  constexpr std::size_t fixedBytes = sizeof(uint8_t) + 2 * sizeof(uint32_t) + 5 * sizeof(float) + sizeof(uint8_t);
  constexpr std::size_t viewFixedBytes = sizeof(uint32_t) + 4 * sizeof(float);
  const std::size_t viewBytes = input.view ? viewFixedBytes + input.view->camera.size() : 0;
  const std::size_t eventCount = std::min(input.keyEvents.size(), maxKeyEvents);

  net::Message message(net::MessageType::inputState);
  message.reserve(fixedBytes + input.keysPressed.size() * sizeof(int32_t) + eventCount * keyEventBytes + viewBytes);
  message.write(input.focused);
  message.write(static_cast<uint32_t>(input.keysPressed.size()));
  for (const auto& key : input.keysPressed)
  {
    message.write(static_cast<int32_t>(key));
  }

  writeKeyEvents(message, input.keyEvents, eventCount);

  message.write(input.mouseX);
  message.write(input.mouseY);
  message.write(input.mouseDeltaX);
  message.write(input.mouseDeltaY);
  message.write(input.scrollY);
  message.write(input.buttons);

  if (input.view)
  {
    message.writeString(input.view->camera);
    message.write(input.view->cursorX);
    message.write(input.view->cursorY);
    message.write(input.view->width);
    message.write(input.view->height);
  }

  return message;
}

namespace {
  // A non-finite value reads as 0, so it cannot reach InputState or a script.
  float readMouseValue(net::MessageReader& reader, const float limit)
  {
    const auto value = reader.read<float>();
    return finiteCheck::isFinite(value) ? std::clamp(value, -limit, limit) : 0.0f;
  }

  // A string, then four floats. Probed on a copy so a block cut short is left unread instead of throwing out of
  // the reader.
  void readViewBlock(net::MessageReader& reader, InputStatePayload& payload)
  {
    constexpr size_t viewFloatBytes = 4 * sizeof(float);
    auto probe = reader;
    if (probe.remaining() < sizeof(uint32_t))
    {
      return;
    }

    const size_t cameraBytes = probe.read<uint32_t>();
    if (probe.remaining() < viewFloatBytes || cameraBytes > probe.remaining() - viewFloatBytes
        || cameraBytes > maxViewCameraBytes)
    {
      return;
    }

    InputView view;
    view.camera = reader.readString();
    view.cursorX = reader.read<float>();
    view.cursorY = reader.read<float>();
    view.width = reader.read<float>();
    view.height = reader.read<float>();

    if (finiteCheck::isFinite(view.cursorX) && finiteCheck::isFinite(view.cursorY)
        && finiteCheck::isFinite(view.width) && finiteCheck::isFinite(view.height))
    {
      payload.view = std::move(view);
    }
  }

  // Guarded on remaining() so an older client that predates mouse input degrades to "no mouse" instead of
  // throwing an underflow.
  void readMouseBlock(net::MessageReader& reader, InputStatePayload& payload)
  {
    constexpr size_t mouseBytes = 5 * sizeof(float) + sizeof(uint8_t);
    if (reader.remaining() < mouseBytes)
    {
      return;
    }

    payload.hasMouse = true;
    payload.mouseX = readMouseValue(reader, maxMousePosition);
    payload.mouseY = readMouseValue(reader, maxMousePosition);
    payload.mouseDeltaX = readMouseValue(reader, maxMouseDelta);
    payload.mouseDeltaY = readMouseValue(reader, maxMouseDelta);
    payload.scrollY = readMouseValue(reader, maxMouseScroll);
    payload.buttons = reader.read<uint8_t>();

    readViewBlock(reader, payload);
  }
}

std::optional<InputStatePayload> parseInputState(const net::Message& message)
{
  net::MessageReader reader(message);

  InputStatePayload payload;
  payload.focused = reader.read<bool>();

  // The count arrives from the network, so bound it against what is left of the payload before sizing
  // anything: the message cannot hold more key codes than it has bytes for, and without the check a
  // client asking for a billion keys gets the allocation attempted first and the underflow only after.
  // It is a ceiling, not an exact length - the trailing mouse block is counted as if it could be key
  // codes - so a client that predates that block still degrades to "no mouse" rather than being refused.
  const auto numKeys = reader.read<uint32_t>();
  if (numKeys > reader.remaining() / sizeof(int32_t))
  {
    // Dropped rather than thrown, like every other malformed message here: the drain loop logs what it
    // catches to a flushed stderr, which a client could otherwise spam from the tick thread.
    return std::nullopt;
  }

  payload.keysPressed.resize(numKeys);
  for (auto& key : payload.keysPressed)
  {
    key = reader.read<int32_t>();
  }

  if (!readKeyEvents(reader, payload.keyEvents))
  {
    return std::nullopt;
  }

  readMouseBlock(reader, payload);

  return payload;
}

net::Message buildPossessSlot(const int32_t slot)
{
  net::Message message(net::MessageType::possessSlot);
  message.write(slot);
  return message;
}

std::optional<int32_t> parsePossessSlot(const net::Message& message)
{
  net::MessageReader reader(message);
  if (reader.remaining() < sizeof(int32_t))
  {
    return std::nullopt;
  }

  return reader.read<int32_t>();
}

net::Message buildPlayerSlot(const uint64_t nonce, const int32_t slot)
{
  net::Message message(net::MessageType::playerSlot);
  message.write(nonce);
  message.write(slot);
  return message;
}

std::optional<PlayerSlotPayload> parsePlayerSlot(const net::Message& message)
{
  net::MessageReader reader(message);
  if (reader.remaining() < sizeof(uint64_t) + sizeof(int32_t))
  {
    return std::nullopt;
  }

  PlayerSlotPayload payload;
  payload.nonce = reader.read<uint64_t>();
  payload.slot = reader.read<int32_t>();
  return payload;
}


net::Message buildJoin(const std::optional<uint64_t> nonce)
{
  net::Message message(net::MessageType::join);

  if (nonce)
  {
    message.write(*nonce);
  }

  return message;
}

std::optional<uint64_t> parseJoinNonce(const net::Message& message)
{
  net::MessageReader reader(message);

  if (reader.remaining() < sizeof(uint64_t))
  {
    return std::nullopt;
  }

  return reader.read<uint64_t>();
}

void appendProjectScriptRoot(net::Message& message, const std::filesystem::path& root)
{
  message.writeString(pathToUtf8(root));
}

net::Message buildProjectRoot(const std::filesystem::path& root)
{
  net::Message message(net::MessageType::projectRoot);
  appendProjectScriptRoot(message, root);

  return message;
}

std::optional<std::filesystem::path> readProjectScriptRoot(net::MessageReader& reader)
{
  if (reader.remaining() == 0)
  {
    return std::nullopt;
  }

  return pathFromUtf8(reader.readString().c_str());
}

std::optional<std::filesystem::path> readProjectScriptRootOrIgnore(net::MessageReader& reader) noexcept
{
  try
  {
    return readProjectScriptRoot(reader);
  }
  catch (const std::exception&)
  {
    return std::nullopt;
  }
}

net::Message buildSceneStatus(const SceneStatus status)
{
  net::Message message(net::MessageType::sceneStatus);
  message.write(status);

  return message;
}

std::optional<SceneStatus> parseSceneStatus(const net::Message& message)
{
  net::MessageReader reader(message);

  if (reader.remaining() < sizeof(SceneStatus))
  {
    return std::nullopt;
  }

  const auto status = reader.read<SceneStatus>();
  if (status != SceneStatus::running && status != SceneStatus::stopped && status != SceneStatus::paused)
  {
    return std::nullopt;
  }

  return status;
}

net::Message buildEditStatus(const bool editable)
{
  net::Message message(net::MessageType::editStatus);
  message.write(editable);

  return message;
}

std::optional<bool> parseEditStatus(const net::Message& message)
{
  net::MessageReader reader(message);

  if (reader.remaining() < sizeof(uint8_t))
  {
    return std::nullopt;
  }

  return reader.read<bool>();
}
}
