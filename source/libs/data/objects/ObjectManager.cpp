#include "ObjectManager.h"
#include "Object.h"
#include "Reparent.h"
#include "WorldPlacement.h"
#include "../ScriptObjectReferences.h"
#include "components/Animator.h"
#include "components/Component.h"
#include "components/FixedJoint.h"
#include "components/HingeJoint.h"
#include <nlohmann/json.hpp>
#include <Log.h>
#include <NewUuid.h>
#include <Protocol.h>
#include <algorithm>
#include <atomic>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace
{
  std::atomic<uint64_t> g_structureRevision{1};
  std::atomic<uint64_t> g_componentRevision{1};
}

ObjectManager::ObjectManager(std::shared_ptr<ComponentRegistry> componentRegistry)
  : m_componentRegistry(std::move(componentRegistry))
{
  // A cache keyed by a manager's address must not survive that address being reused.
  noteStructureChange();
}

uint64_t ObjectManager::structureRevision()
{
  return g_structureRevision.load(std::memory_order_relaxed);
}

void ObjectManager::noteStructureChange()
{
  g_structureRevision.fetch_add(1, std::memory_order_relaxed);
}

uint64_t ObjectManager::componentRevision()
{
  return g_componentRevision.load(std::memory_order_relaxed);
}

void ObjectManager::noteComponentChange()
{
  g_componentRevision.fetch_add(1, std::memory_order_relaxed);
}

std::shared_ptr<ComponentRegistry> ObjectManager::getComponentRegistry() const
{
  return m_componentRegistry;
}

void ObjectManager::addObject(const std::shared_ptr<Object>& object)
{
  object->setManager(this);

  // Colliders aren't registered here: CollisionSystem discovers them by scanning the objects each tick.

  if (m_scriptPassDepth > 0)
  {
    // A script pass is ranging over m_allObjects right now, running user code inside the loop
    // (ScriptSystem::fixedUpdate/variableUpdate); appending straight to m_allObjects/m_objects could
    // reallocate the vector out from under that range-for. Parenting and starting the object touch
    // neither vector, so they still happen immediately - the spawning script can position or query the
    // object it just created in the same call. Only the flat-list membership waits for
    // flushPendingAdditions; the index takes pending objects too, so lookups keep working meanwhile.
    if (object->getParent() != nullptr)
    {
      object->getParent()->addChild(object);
    }

    if (m_started)
    {
      object->start();
    }

    m_pendingAdditions.push_back(object);
    m_index.add(*object, true);
    return;
  }

  m_allObjects.push_back(object);
  m_index.add(*object, false);
  noteStructureChange();

  if (object->getParent() == nullptr)
  {
    m_objects.push_back(object);
  }
  else
  {
    object->getParent()->addChild(object);
  }

  // Registered while the scene is running: without this the object's components stay backed by their
  // authored values, so anything the run writes to them is saved into the scene as if it had been
  // authored. This is the object-level counterpart of Object::addComponent's own start.
  if (m_started)
  {
    object->start();
  }
}

void ObjectManager::adoptSubtree(const std::shared_ptr<Object>& root)
{
  listSubtree(root);
  m_objects.push_back(root);
  noteStructureChange();
}

void ObjectManager::listSubtree(const std::shared_ptr<Object>& object)
{
  object->setManager(this);
  m_allObjects.push_back(object);
  m_index.add(*object, false);

  if (m_started)
  {
    object->start();
  }

  for (const auto& child : object->getChildren())
  {
    listSubtree(child);
  }
}

ObjectManager::ScriptPassGuard::ScriptPassGuard(ObjectManager& manager)
  : m_manager(manager)
{
  ++m_manager.m_scriptPassDepth;
}

ObjectManager::ScriptPassGuard::~ScriptPassGuard()
{
  --m_manager.m_scriptPassDepth;
}

void ObjectManager::flushPendingAdditions()
{
  if (m_pendingAdditions.empty())
  {
    return;
  }

  // Taken out first: deleteObjectsMarkedForDeletion runs right after this call (see
  // ServerApp::broadcastStructuralChanges), and an object a script spawned then destroyed in the same
  // pass has to be a real member of m_allObjects/m_objects before that pass can find and remove it.
  const auto pending = std::move(m_pendingAdditions);
  m_pendingAdditions.clear();

  for (const auto& object : pending)
  {
    m_allObjects.push_back(object);
    m_index.place(*object);

    // A move during the pass may have listed it already.
    if (object->getParent() == nullptr && std::ranges::find(m_objects, object) == m_objects.end())
    {
      m_objects.push_back(object);
    }
  }

  noteStructureChange();
}

void ObjectManager::listPendingRoots(const std::shared_ptr<Object>& skipped)
{
  for (const auto& pending : m_pendingAdditions)
  {
    if (pending != skipped && !pending->getParent() && std::ranges::find(m_objects, pending) == m_objects.end())
    {
      m_objects.push_back(pending);
    }
  }
}

void ObjectManager::moveObject(const std::shared_ptr<Object>& object, const std::shared_ptr<Object>& parent,
                               const bool keepWorldTransform)
{
  // Captured before the detach: the world getters compose with the current parent.
  const auto placement = keepWorldTransform ? captureWorldPlacement(object) : std::nullopt;

  if (const auto oldParent = object->getParent())
  {
    oldParent->removeChild(object);
  }
  else
  {
    removeObjectFromRoot(object);
  }

  object->setParent(parent);

  if (parent)
  {
    parent->addChild(object);
  }
  else
  {
    // Spawns made before this move go ahead of it in the root list, as on a view.
    listPendingRoots(object);
    addObjectToRoot(object);
  }

  if (placement)
  {
    restoreWorldPlacement(object, parent, *placement);
  }

  noteStructureChange();
}

void ObjectManager::addObjectToRoot(const std::shared_ptr<Object>& object)
{
  m_objects.push_back(object);
}

void ObjectManager::addObjectToRoot(const std::shared_ptr<Object>& object, const std::size_t index)
{
  const std::size_t clampedIndex = std::min(index, m_objects.size());
  m_objects.insert(m_objects.begin() + static_cast<std::ptrdiff_t>(clampedIndex), object);
}

void ObjectManager::removeObjectFromRoot(const std::shared_ptr<Object>& object)
{
  std::erase(m_objects, object);
}

namespace {
  // Copies source's live component values onto copy, which is already running and so takes unpack's
  // writes into its live slots, leaving its authored values as the source's. Scripts are not in
  // getComponents(), so their instances are left alone: their state lives in the script host.
  void copyLiveValues(const Object& source, const Object& copy)
  {
    for (const auto& [key, component] : source.getComponents())
    {
      const auto& copyComponents = copy.getComponents();
      const auto copyIt = copyComponents.find(key);

      if (copyIt == copyComponents.end())
      {
        continue;
      }

      net::Message message;
      component->pack(message);

      // pack() writes the discriminator first; a shape mismatch (a different collider) has another layout.
      net::MessageReader reader(message);
      if (reader.read<ComponentType>() != copyIt->second->getPackedType())
      {
        continue;
      }

      copyIt->second->unpack(reader);

      if (key == ComponentType::animator)
      {
        auto& animator = static_cast<Animator&>(*copyIt->second);
        animator.continueFrom(static_cast<const Animator&>(*component));
        // The copy goes out as a new object, whose first state a view shows at once.
        animator.markStateSent();
      }
    }

    const auto& sourceChildren = source.getChildren();
    const auto& copyChildren = copy.getChildren();

    if (sourceChildren.size() != copyChildren.size())
    {
      Log::warn(LogCategory::engine, "Duplicate of '" + source.getName()
        + "' has a different child count than its source; children keep their authored values");
      return;
    }

    for (std::size_t i = 0; i < sourceChildren.size(); ++i)
    {
      copyLiveValues(*sourceChildren[i], *copyChildren[i]);
    }
  }

  void mapUuids(const Object& source, const Object& copy, std::unordered_map<uuids::uuid, uuids::uuid>& sourceToCopy)
  {
    sourceToCopy[source.getUUID()] = copy.getUUID();

    const auto& sourceChildren = source.getChildren();
    const auto& copyChildren = copy.getChildren();

    for (std::size_t i = 0; i < std::min(sourceChildren.size(), copyChildren.size()); ++i)
    {
      mapUuids(*sourceChildren[i], *copyChildren[i], sourceToCopy);
    }
  }

  // copyLiveValues carries the source's live connectedObject over, which names the source's own tree.
  void retargetLiveJoints(const Object& copy, const std::unordered_map<uuids::uuid, uuids::uuid>& sourceToCopy)
  {
    const auto retarget = [&sourceToCopy](const auto& joint)
    {
      if (!joint)
      {
        return;
      }

      if (const auto it = sourceToCopy.find(joint->getConnectedObject()); it != sourceToCopy.end())
      {
        joint->setConnectedObject(it->second);
      }
    };

    retarget(copy.getComponent<HingeJoint>(ComponentType::hingeJoint));
    retarget(copy.getComponent<FixedJoint>(ComponentType::fixedJoint));

    for (const auto& child : copy.getChildren())
    {
      retargetLiveJoints(*child, sourceToCopy);
    }
  }

  // object's own position among its current siblings (root list when it has no parent), read before it
  // is removed from that list - deleteObjectsMarkedForDeletion uses this to promote its children into the
  // slot it vacated instead of appending them at the end.
  std::size_t siblingIndexOf(const ObjectManager& manager, const std::shared_ptr<Object>& object)
  {
    const auto parent = object->getParent();
    const auto& siblings = parent ? parent->getChildren() : manager.getObjects();

    for (std::size_t index = 0; index < siblings.size(); ++index)
    {
      if (siblings[index] == object)
      {
        return index;
      }
    }

    return siblings.size();
  }
}

namespace
{
  // uuids::uuid::from_string also accepts braced and upper-case forms, so references are keyed by the parsed value.
  [[nodiscard]] std::optional<std::string> canonicalUuid(const std::string& text)
  {
    const auto parsed = uuids::uuid::from_string(text);
    if (!parsed.has_value())
    {
      return std::nullopt;
    }

    return uuids::to_string(*parsed);
  }

  [[nodiscard]] std::optional<std::string> authoredUuid(const nlohmann::json& objectData)
  {
    const auto uuid = objectData.find("uuid");
    if (uuid == objectData.end() || !uuid->is_string())
    {
      return std::nullopt;
    }

    return canonicalUuid(uuid->get<std::string>());
  }

  void rewriteJointReferences(nlohmann::json& objectData, const std::unordered_map<std::string, std::string>& renamed)
  {
    if (const auto components = objectData.find("components"); components != objectData.end() && components->is_array())
    {
      for (auto& component : *components)
      {
        const auto type = component.is_object() ? component.find("type") : component.end();
        if (type == component.end() || !type->is_string()
            || (type->get<std::string>() != "HingeJoint" && type->get<std::string>() != "FixedJoint"))
        {
          continue;
        }

        const auto connected = component.find("connectedObject");
        if (connected == component.end() || !connected->is_string())
        {
          continue;
        }

        const auto key = canonicalUuid(connected->get<std::string>());
        if (!key.has_value())
        {
          continue;
        }

        if (const auto it = renamed.find(*key); it != renamed.end())
        {
          *connected = it->second;
        }
      }
    }
  }

  void rewriteScriptReferences(nlohmann::json& objectData,
                               const std::unordered_map<std::string, std::string>& renamed)
  {
    const auto scripts = objectData.find("scripts");
    if (scripts == objectData.end() || !scripts->is_array())
    {
      return;
    }

    for (auto& script : *scripts)
    {
      if (const auto fields = script.is_object() ? script.find("fields") : script.end();
          fields != script.end() && fields->is_array())
      {
        for (auto& entry : *fields)
        {
          retargetScriptObjectReference(entry, renamed);
        }
      }
    }
  }

  // The tree's depth was already checked by the pass that built renamed, so this one does not repeat it.
  void rewriteObjectReferences(nlohmann::json& objectData,
                               const std::unordered_map<std::string, std::string>& renamed)
  {
    rewriteJointReferences(objectData, renamed);
    rewriteScriptReferences(objectData, renamed);

    if (const auto children = objectData.find("children"); children != objectData.end() && children->is_array())
    {
      for (auto& child : *children)
      {
        rewriteObjectReferences(child, renamed);
      }
    }
  }
}

struct ObjectManager::UuidAssignment {
  // Set when the caller chose the root's uuid: every descendant's uuid is then derived from it.
  std::optional<uuids::uuid> chosenRoot;
  std::unordered_set<std::string> names;
  std::unordered_map<std::string, std::string> renamed;
};

uuids::uuid ObjectManager::descendantUUID(const uuids::uuid& root, const std::string& name)
{
  const auto derived = uuids::uuid_name_generator(root)(name);

  // A descendant moved out of an earlier copy of this tree still holds the derived uuid.
  return getObjectByUUID(derived) ? newUuid() : derived;
}

void ObjectManager::assignFreshUUIDs(nlohmann::json& objectData, const std::size_t depth,
                                     const uuids::uuid* rootUUID, const std::string& path,
                                     UuidAssignment& assignment)
{
  if (depth > maxObjectDepth)
  {
    throw std::runtime_error("Object nesting exceeds maximum depth");
  }

  const auto authored = authoredUuid(objectData);

  // A missing or repeated uuid cannot tell two nodes apart, so such a node is named by its position.
  const bool isUnique = authored.has_value() && assignment.names.insert(*authored).second;

  uuids::uuid uuid;
  if (rootUUID)
  {
    uuid = *rootUUID;
  }
  else if (assignment.chosenRoot.has_value())
  {
    uuid = descendantUUID(*assignment.chosenRoot, isUnique ? *authored : path);
  }
  else
  {
    uuid = newUuid();
  }

  const auto freshUUID = uuids::to_string(uuid);

  // References keep to the first node of a repeated uuid, as a lookup by uuid does.
  if (isUnique)
  {
    assignment.renamed[*authored] = freshUUID;
  }

  objectData["uuid"] = freshUUID;

  if (objectData.contains("children"))
  {
    std::size_t index = 0;
    for (auto& child : objectData.at("children"))
    {
      assignFreshUUIDs(child, depth + 1, nullptr, path + "/" + std::to_string(index++), assignment);
    }
  }
}

void ObjectManager::reassignUUIDs(nlohmann::json& objectData, const std::size_t depth, const uuids::uuid* rootUUID)
{
  UuidAssignment assignment;
  if (rootUUID)
  {
    assignment.chosenRoot = *rootUUID;
  }

  assignFreshUUIDs(objectData, depth, rootUUID, "0", assignment);
  rewriteObjectReferences(objectData, assignment.renamed);
}

std::shared_ptr<Object> ObjectManager::instantiateUnder(const nlohmann::json& objectData,
                                                       const std::shared_ptr<Object>& parent,
                                                       const uuids::uuid* rootUUID)
{
  // Work on a copy: reassignUUIDs rewrites the blob, and a prefab body is reused across instantiations.
  auto data = objectData;

  // A body is only as deep as it claims to be in isolation - but landing it under a live parent adds
  // that parent's own depth on top, and this is reachable under any object (duplicateObject passes the
  // source's own parent; an instantiatePrefab that can target an arbitrary object would too), so the
  // combined tree is what has to fit under maxObjectDepth, not just the body by itself.
  const std::size_t baseDepth = parent ? ancestorDepth(parent) + 1 : 0;

  // Give the new object (and every descendant) new uuids - reusing the originals would collide in the
  // uuid-keyed replication/picking.
  reassignUUIDs(data, baseDepth, rootUUID);

  const auto newObject = std::make_shared<Object>(data, this);
  newObject->setParent(parent);

  addObject(newObject);

  // Object's ctor loads only its own components/scripts; children are separate objects, so build them.
  // Each child registers itself before it is loaded, so a body whose child names a component this build
  // does not know would strand a half-built subtree - and callers here are expected to catch and carry
  // on, which is precisely what leaves the wreckage in the scene. serialize() always writes "children" as
  // an array, empty for a leaf, so an emptiness check (not just contains()) is what tells a leaf body from
  // one with something to load - otherwise a leaf landing exactly at maxObjectDepth would be rejected for
  // children it does not have.
  if (const auto childrenIt = data.find("children"); childrenIt != data.end() && !childrenIt->empty())
  {
    try
    {
      newObject->loadChildren(*childrenIt, baseDepth + 1);
    }
    catch (...)
    {
      discardSubtree(newObject);
      throw;
    }
  }

  return newObject;
}

std::shared_ptr<Object> ObjectManager::instantiate(const nlohmann::json& objectData)
{
  return instantiateUnder(objectData, nullptr);
}

void ObjectManager::duplicateObject(const std::shared_ptr<Object>& object, const uuids::uuid* rootUUID)
{
  auto objectData = object->serialize();
  objectData["name"] = std::string(objectData.at("name")) + " - Copy";

  // A duplicate sits beside its original; a prefab instance (instantiate) lands at the scene root.
  const auto copy = instantiateUnder(objectData, object->getParent(), rootUUID);

  // serialize() writes authored values, so a copy made mid-run would otherwise drop the source's runtime
  // changes. Stop discards runtime objects, so only the copy's live values are seeded.
  if (m_started)
  {
    copyLiveValues(*object, *copy);

    std::unordered_map<uuids::uuid, uuids::uuid> sourceToCopy;
    mapUuids(*object, *copy, sourceToCopy);
    retargetLiveJoints(*copy, sourceToCopy);
  }
}

void ObjectManager::start()
{
  m_started = true;

  for (const auto& object : m_allObjects)
  {
    object->start();
  }
}

bool ObjectManager::isStarted() const
{
  return m_started;
}

void ObjectManager::stop()
{
  m_started = false;

  for (const auto& object : m_allObjects)
  {
    object->stop();
  }
}

nlohmann::json ObjectManager::serialize() const
{
  nlohmann::json data = {
    { "objects", nlohmann::json::array() }
  };

  for (const auto& object : m_objects)
  {
    data["objects"].push_back(object->serialize());
  }

  return data;
}

void ObjectManager::pack(net::Message& message) const
{
  // Mirrors serialize(): only the root objects are written, each packing its own subtree recursively.
  message.write(static_cast<uint32_t>(m_objects.size()));

  for (const auto& object : m_objects)
  {
    object->pack(message);
  }
}

void ObjectManager::restoreFromJSON(const nlohmann::json& objectsData)
{
  // Mirrors unpack(): replace, not append, and no fresh uuids - the run's spawn/destroy/reparent has
  // already happened, so this puts the tree back exactly as it was captured before the run started.
  m_queryCache.reset();
  m_index.clear();
  m_objects.clear();
  m_allObjects.clear();
  m_objectsToRemove.clear();
  m_pendingAdditions.clear();
  noteStructureChange();

  for (const auto& objectData : objectsData)
  {
    auto object = std::make_shared<Object>(objectData, this);
    addObject(object);

    if (objectData.contains("children"))
    {
      object->loadChildren(objectData.at("children"));
    }
  }
}

void ObjectManager::unpack(net::MessageReader& messageReader)
{
  // Replace, not append: every caller today unpacks into a manager it just constructed (see
  // ProjectPacker::unpack/SceneAsset::unpack, which parse into fresh instances and swap on success), so
  // clearing here can't undo a live scene - but a manager that already holds objects must not keep them
  // once a new snapshot is read into it.
  m_queryCache.reset();
  m_index.clear();
  m_objects.clear();
  m_allObjects.clear();
  m_objectsToRemove.clear();
  m_pendingAdditions.clear();
  noteStructureChange();

  const uint32_t objectCount = messageReader.read<uint32_t>();

  for (uint32_t i = 0; i < objectCount; ++i)
  {
    auto object = std::make_shared<Object>();
    addObject(object);

    object->unpack(messageReader);
  }
}

bool ObjectManager::removeObject(const std::shared_ptr<Object>& object)
{
  if (std::ranges::find(m_objectsToRemove, object) != m_objectsToRemove.end())
  {
    return false;
  }

  m_objectsToRemove.push_back(object);
  return true;
}

bool ObjectManager::isMarkedForDeletion(const std::shared_ptr<Object>& object) const
{
  return std::ranges::find(m_objectsToRemove, object) != m_objectsToRemove.end();
}

void ObjectManager::deleteObjectsMarkedForDeletion()
{
  if (m_objectsToRemove.empty())
  {
    return;
  }

  for (const auto& object : m_objectsToRemove)
  {
    const auto parent = object->getParent();

    // Read before the erase below shifts anything: this is the slot object occupied among its own
    // siblings, and its children are promoted starting there so they keep the relative order they had
    // under it instead of landing at the end of the new parent's list.
    const std::size_t insertIndex = siblingIndexOf(*this, object);

    if (parent)
    {
      parent->removeChild(object);
    }
    else
    {
      removeObjectFromRoot(object);
    }

    const auto children = object->getChildren();
    for (std::size_t childOffset = 0; childOffset < children.size(); ++childOffset)
    {
      const auto& child = children[childOffset];

      // Captured while child's parent chain still runs through the deleted object, so its world
      // placement includes that object's own transform - children are
      // kept in place, not left at the new parent's origin.
      const auto placement = captureWorldPlacement(child);

      object->removeChild(child);
      child->setParent(parent);

      const std::size_t childIndex = insertIndex + childOffset;
      if (parent)
      {
        parent->addChild(child, childIndex);
      }
      else
      {
        addObjectToRoot(child, childIndex);
      }

      if (placement)
      {
        restoreWorldPlacement(child, parent, *placement);
      }
    }

    // (No CollisionSystem deregistration needed: it rescans the live objects each tick, so a removed
    // object naturally drops out.)

    m_index.removePlaced(*object);
    std::erase(m_allObjects, object);
    noteStructureChange();
  }

  m_objectsToRemove.clear();
}

std::shared_ptr<Object> ObjectManager::restoreSubtree(const nlohmann::json& body,
                                                       const std::shared_ptr<Object>& parent,
                                                       const std::size_t index)
{
  // uuids are preserved, unlike instantiateUnder (prefab drop) and duplicateObject: the undo history
  // already names this subtree's objects by these uuids (EditCommand::RemoveObjectData), so minting
  // fresh ones the way a prefab instantiation does would break every entry that points at them.
  const auto root = std::make_shared<Object>(body, this);
  root->setParent(parent);

  const std::size_t baseDepth = parent ? ancestorDepth(parent) + 1 : 0;

  m_allObjects.push_back(root);
  m_index.add(*root, false);
  noteStructureChange();

  if (parent)
  {
    parent->addChild(root, index);
  }
  else
  {
    addObjectToRoot(root, index);
  }

  if (m_started)
  {
    root->start();
  }

  // Same shape as instantiateUnder: a body whose child names a component this build does not know
  // would otherwise strand a half-built subtree in the scene.
  try
  {
    if (const auto childrenIt = body.find("children"); childrenIt != body.end() && !childrenIt->empty())
    {
      root->loadChildren(*childrenIt, baseDepth + 1);
    }
  }
  catch (...)
  {
    discardSubtree(root);
    throw;
  }

  return root;
}

void ObjectManager::removeSubtree(const std::shared_ptr<Object>& object)
{
  // discardSubtree already does exactly this for a live subtree - detach from its parent or the root
  // list and erase it and every descendant from m_allObjects - so it is reused rather than walking the
  // tree a second time.
  discardSubtree(object);
}

void ObjectManager::discardSubtree(std::shared_ptr<Object> root)
{
  if (!root)
  {
    return;
  }

  // The root's parent stays in the scene, so its reference has to go too - otherwise the subtree is gone
  // from the manager but still hanging off a live object.
  if (const auto parent = root->getParent())
  {
    parent->removeChild(root);
  }

  eraseSubtree(root);
}

void ObjectManager::eraseSubtree(const std::shared_ptr<Object>& object)
{
  for (const auto& child : object->getChildren())
  {
    eraseSubtree(child);
  }

  m_index.remove(*object);
  std::erase(m_allObjects, object);
  std::erase(m_objects, object);
  noteStructureChange();

  // A queued removal would otherwise outlive the discard and be reparented back into the scene by the
  // next deletion pass.
  std::erase(m_objectsToRemove, object);

  // A subtree discarded mid script pass (instantiateUnder/restoreSubtree unwinding a bad body) may still
  // be sitting in the pending-additions queue rather than m_allObjects/m_objects yet - without this,
  // flushPendingAdditions would resurrect the wreckage this call is meant to drop.
  std::erase(m_pendingAdditions, object);
}

std::shared_ptr<Object> ObjectManager::getObjectByUUID(const uuids::uuid uuid) const
{
  return m_index.findByUUID(uuid);
}

std::shared_ptr<Object> ObjectManager::findObjectByName(const std::string& name) const
{
  return m_index.findByName(name);
}

std::shared_ptr<void>& ObjectManager::queryCache()
{
  return m_queryCache;
}

std::unordered_map<uuids::uuid, std::shared_ptr<Object>> ObjectManager::buildUUIDIndex() const
{
  std::unordered_map<uuids::uuid, std::shared_ptr<Object>> index;
  index.reserve(m_allObjects.size() + m_pendingAdditions.size());

  for (const auto& object : m_allObjects)
  {
    index.emplace(object->getUUID(), object);
  }

  for (const auto& object : m_pendingAdditions)
  {
    index.emplace(object->getUUID(), object);
  }

  return index;
}

const std::vector<std::shared_ptr<Object>>& ObjectManager::getObjects() const
{
  return m_objects;
}

const std::vector<std::shared_ptr<Object>>& ObjectManager::getAllObjects() const
{
  return m_allObjects;
}

const std::vector<std::shared_ptr<Object>>& ObjectManager::getPendingAdditions() const
{
  return m_pendingAdditions;
}

std::unique_ptr<ObjectManager> makeScratchCopy(const ObjectManager& source)
{
  auto copy = std::make_unique<ObjectManager>(source.getComponentRegistry());
  copy->restoreFromJSON(source.serialize().at("objects"));
  return copy;
}
