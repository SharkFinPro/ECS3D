#include "Object.h"
#include "../ComponentRegistry.h"
#include "components/Component.h"
#include "components/Transform.h"
#include "ObjectIndex.h"
#include "ObjectJournal.h"
#include "ObjectManager.h"
#include "components/Script.h"
#include <nlohmann/json.hpp>
#include <NewUuid.h>
#include <glm/vec3.hpp>
#include <algorithm>
#include <stdexcept>
#include <utility>
#include <Protocol.h>

Object::Object(std::string name)
  : m_name(std::move(name))
{
  addComponent(std::make_shared<Transform>(glm::vec3(0), glm::vec3(1), glm::vec3(0)));
}

Object::Object(std::string name, const uuids::uuid uuid)
  : m_uuid(uuid),
    m_name(std::move(name))
{
  addComponent(std::make_shared<Transform>(glm::vec3(0), glm::vec3(1), glm::vec3(0)));
}

Object::Object(const std::vector<std::shared_ptr<Component>>& components, std::string name)
  : m_name(std::move(name))
{
  for (const auto& component : components)
  {
    addComponent(component);
  }
}

Object::Object(const nlohmann::json& objectData,
               ObjectManager* manager)
  : m_manager(manager)
{
  loadFromJSON(objectData);
}

void Object::loadChildren(const nlohmann::json& childrenData, const std::size_t depth)
{
  if (depth > maxObjectDepth)
  {
    throw std::runtime_error("Object nesting exceeds maximum depth");
  }

  for (const auto& childData : childrenData)
  {
    const auto child = std::make_shared<Object>(childData, m_manager);
    child->setParent(shared_from_this());

    m_manager->addObject(child);

    // serialize() always writes "children" as an array, empty for a leaf, so contains() alone cannot
    // tell a leaf from an internal node - it would recurse one call past every leaf just to iterate
    // nothing, and that phantom call's own depth check would reject a tree at exactly maxObjectDepth.
    if (const auto childrenIt = childData.find("children");
        childrenIt != childData.end() && !childrenIt->empty())
    {
      child->loadChildren(*childrenIt, depth + 1);
    }
  }
}

void Object::setParent(const std::shared_ptr<Object>& parent)
{
  m_parent = parent;
  m_parentObject = parent.get();

  // Here rather than in the callers: a replayed move writes the parent without going through the manager.
  ObjectManager::noteStructureChange();

  if (const auto transform = findComponent<Transform>(ComponentType::transform))
  {
    transform->markReparented();
  }
}

std::shared_ptr<Object> Object::getParent() const
{
  return m_parent.lock();
}

void Object::addChild(std::shared_ptr<Object> child)
{
  m_children.emplace_back(std::move(child));
}

void Object::addChild(std::shared_ptr<Object> child, const std::size_t index)
{
  const std::size_t clampedIndex = std::min(index, m_children.size());
  m_children.insert(m_children.begin() + static_cast<std::ptrdiff_t>(clampedIndex), std::move(child));
}

void Object::removeChild(const std::shared_ptr<Object>& child)
{
  std::erase(m_children, child);
}

const std::vector<std::shared_ptr<Object>>& Object::getChildren() const
{
  return m_children;
}

void Object::addComponent(const std::shared_ptr<Component>& component)
{
  if (component->getType() == ComponentType::script)
  {
    const auto newScript = std::dynamic_pointer_cast<Script>(component);

    for (const auto& script : m_scripts)
    {
      if (const auto scriptComponent = std::dynamic_pointer_cast<Script>(script);
          scriptComponent && newScript && scriptComponent->getClassName() == newScript->getClassName())
      {
        return;
      }
    }

    m_scripts.push_back(component);
    ObjectManager::noteStructureChange();
  }
  else
  {
    const auto [componentIt, added] = m_components.emplace(component->getType(), component);

    // An object holds one component per type, so a second of the same type is not added - and must not
    // be given an owner or started, or it would outlive the call as a live orphan.
    if (!added)
    {
      return;
    }

    m_slots[static_cast<std::size_t>(componentIt->first)] = &componentIt->second;
    ObjectManager::noteComponentChange();

    if (m_listed)
    {
      m_index->list(*this, componentIt->first);
    }
  }

  component->setOwner(this);

  // ConstantMotionRunner lists these objects until the structure changes.
  if (component->getType() == ComponentType::constantMotion)
  {
    ObjectManager::noteStructureChange();
  }

  if (component->getType() == ComponentType::transform)
  {
    // A transform replacing a removed one places this object anew, though no value on it was written.
    objectJournal::note(this);
    refreshChildWorldStamps();
  }
  else if (component->getType() == ComponentType::collider)
  {
    objectJournal::note(this);
    ObjectManager::noteStructureChange();
  }

  // Added to an object that is already running: without this its ComponentVariables stay backed by the
  // authored value, so a runtime write would be saved into the scene as if it had been authored.
  if (m_started)
  {
    component->start();
  }
}

void Object::removeComponent(const std::shared_ptr<Component>& componentToRemove)
{
  // A caller may pass a reference into m_components itself, which the erase below destroys - hold our own.
  const std::shared_ptr<Component> component = componentToRemove;

  // Erase by identity, not just by type/slot: a component instance that is not actually the one this
  // object holds (a stale pointer, or the wrong instance of the same type) must not be stopped, and
  // must not evict whatever this object actually has in that slot.
  if (component->getType() == ComponentType::script)
  {
    const auto scriptIt = std::ranges::find(m_scripts, component);
    if (scriptIt == m_scripts.end())
    {
      return;
    }

    m_scripts.erase(scriptIt);
    ObjectManager::noteStructureChange();
  }
  else
  {
    const auto componentIt = m_components.find(component->getType());
    if (componentIt == m_components.end() || componentIt->second != component)
    {
      return;
    }

    m_slots[static_cast<std::size_t>(componentIt->first)] = nullptr;
    m_components.erase(componentIt);
    ObjectManager::noteComponentChange();

    if (m_listed)
    {
      m_index->unlist(*this, component->getType());
    }

    if (component->getType() == ComponentType::constantMotion)
    {
      ObjectManager::noteStructureChange();
    }

    if (component->getType() == ComponentType::transform)
    {
      objectJournal::note(this);
      refreshChildWorldStamps();
    }
    else if (component->getType() == ComponentType::collider)
    {
      objectJournal::note(this);
      ObjectManager::noteStructureChange();
    }
  }

  // Mirrors addComponent: a component removed from a running object stays live (its ComponentVariables
  // still backed by the runtime value) unless stopped here, so it would serialize with whatever the run
  // last wrote to it instead of its authored value if the object is saved after removal.
  if (m_started)
  {
    component->stop();
  }
}

void Object::refreshChildWorldStamps() const
{
  for (const auto& child : m_children)
  {
    if (const auto childTransform = child->findComponent<Transform>(ComponentType::transform))
    {
      childTransform->markReparented();
    }
  }
}

void Object::setManager(ObjectManager* objectManager)
{
  m_manager = objectManager;

  if (m_uuid.is_nil())
  {
    m_uuid = newUuid();
    m_uuidString.clear();
    refreshIndex();
  }
}

ObjectManager* Object::getManager() const
{
  return m_manager;
}

std::string Object::getName() const
{
  return m_name;
}

void Object::setName(const std::string& name)
{
  m_name = name;
  refreshIndex();
}

void Object::refreshIndex()
{
  if (m_index)
  {
    m_index->refresh(*this);
  }
}

void Object::start()
{
  // Idempotent: a second start without an intervening stop would re-seed every live value from the
  // authored one, silently discarding whatever the run had done to it.
  if (m_started)
  {
    return;
  }

  m_started = true;

  for (const auto& [type, component] : m_components)
  {
    component->start();
  }

  for (const auto& script : m_scripts)
  {
    script->start();
  }
}

void Object::stop()
{
  if (!m_started)
  {
    return;
  }

  m_started = false;

  for (const auto& [type, component] : m_components)
  {
    component->stop();
  }

  for (const auto& script : m_scripts)
  {
    script->stop();
  }
}

nlohmann::json Object::serialize()
{
  std::string cleanName = m_name;
  cleanName.erase(std::ranges::find(cleanName, '\0'), cleanName.end());

  nlohmann::json data = {
    { "name", cleanName },
    { "children", nlohmann::json::array() },
    { "components", nlohmann::json::array() },
    { "scripts", nlohmann::json::array() },
    { "uuid", uuids::to_string(m_uuid) }
  };

  for (const auto& [_, component] : m_components)
  {
    data["components"].push_back(component->serialize());
  }

  for (const auto& script : m_scripts)
  {
    data["scripts"].push_back(script->serialize());
  }

  for (const auto& child : m_children)
  {
    data["children"].push_back(child->serialize());
  }

  return data;
}

uuids::uuid Object::getUUID() const
{
  return m_uuid;
}

std::string_view Object::getUUIDString() const
{
  if (m_uuidString.empty())
  {
    m_uuidString = uuids::to_string(m_uuid);
  }

  return m_uuidString;
}

const char* Object::getUUIDCString() const
{
  if (m_uuidString.empty())
  {
    m_uuidString = uuids::to_string(m_uuid);
  }

  return m_uuidString.c_str();
}

bool Object::isAncestorOf(const std::shared_ptr<Object>& object) const
{
  if (!object)
  {
    return false;
  }

  auto current = object->getParent();
  while (current)
  {
    if (current.get() == this)
    {
      return true;
    }

    current = current->getParent();
  }

  return false;
}

const std::unordered_map<ComponentType, std::shared_ptr<Component>>& Object::getComponents() const
{
  return m_components;
}

const std::vector<std::shared_ptr<Component>>& Object::getScripts() const
{
  return m_scripts;
}

void Object::pack(net::Message& message) const
{
  message.writeString(getUUIDString());

  std::string cleanName = m_name;
  cleanName.erase(std::ranges::find(cleanName, '\0'), cleanName.end());
  message.writeString(cleanName);

  message.write(static_cast<uint32_t>(m_components.size()));
  for (const auto& [_, component] : m_components)
  {
    component->pack(message);
  }

  message.write(static_cast<uint32_t>(m_scripts.size()));
  for (const auto& script : m_scripts)
  {
    script->pack(message);
  }

  message.write(static_cast<uint32_t>(m_children.size()));
  for (const auto& child : m_children)
  {
    child->pack(message);
  }
}

void Object::unpack(net::MessageReader& messageReader, const std::size_t depth)
{
  // A payload can claim as many nested children as it likes; refusing here rather than one frame deeper
  // (inside unpackFields) keeps the check in one place for both this object and unpackFields' own
  // recursive call into each child.
  if (depth > maxObjectDepth)
  {
    throw std::runtime_error("Object nesting exceeds maximum depth");
  }

  // Symmetric with pack(): reconstructs this object from scratch, creating any missing components,
  // scripts, and child objects (so it works on a fresh, empty Object as well as an existing one).
  //
  // Reconstruction writes authored values, so an object that is already running is stopped for the
  // duration and started again at the end, which re-seeds every live value from what was just read.
  // Unpacking into a started object would otherwise write through to the live slot and leave the
  // authored value at its constructor default, to be saved back later as if that were authored.
  const bool wasStarted = m_started;
  if (wasStarted)
  {
    stop();
  }

  try
  {
    unpackFields(messageReader, depth);
  }
  catch (...)
  {
    // A payload that runs out, or names something this build cannot build, must not leave a running
    // object stopped: every write to it afterwards would land in the authored slot and be saved into
    // the scene as if it had been authored - the defect the bracket exists to prevent, on the error
    // path. Callers discard the object today, but that is their choice, not this function's contract.
    if (wasStarted)
    {
      start();
    }

    throw;
  }

  if (wasStarted)
  {
    start();
  }
}

void Object::unpackFields(net::MessageReader& messageReader, const std::size_t depth)
{
  m_uuid = uuids::uuid::from_string(messageReader.readString()).value();
  ObjectManager::noteStructureChange();
  m_uuidString.clear();
  refreshIndex();
  m_name = messageReader.readString();
  refreshIndex();

  const auto& registry = m_manager->getComponentRegistry();

  // Reconciled the same way the children below already are: every lookup key (m_components slot) the
  // payload actually names is recorded here, and anything left over afterward - a component this object
  // had that the payload no longer carries - is dropped. Every caller today unpacks into a freshly built
  // object (just its constructor's Transform), so this has never had anything to drop before; it starts
  // mattering once something unpacks a script's post-tick component change into the live object it already
  // is (replication::applyObjectComponentsChanged).
  std::vector<ComponentType> packedComponentSlots;
  packedComponentSlots.reserve(m_components.size());

  const uint32_t componentCount = messageReader.read<uint32_t>();
  for (uint32_t i = 0; i < componentCount; ++i)
  {
    const auto packedType = messageReader.read<ComponentType>();

    // The discriminator comes off the network, so it has to name something that is actually packed
    // before it picks a slot on this object.
    const auto registryKey = componentTypeToRegistryKey.find(packedType);
    if (registryKey == componentTypeToRegistryKey.end())
    {
      throw std::runtime_error("Packed component type is not a component");
    }

    // script is a component type but never a discriminator in this section - scripts have their own,
    // after this one, and are keyed by class name. Claiming it here would create a nameless Script and
    // then read the next component's bytes as its field blob.
    if (packedType == ComponentType::script)
    {
      throw std::runtime_error("Script packed among the components");
    }

    // Colliders pack their subtype, but live under the parent "collider" key in m_components.
    auto lookupType = packedType;
    if (const auto parentIt = subComponentTypeToParent.find(packedType);
        parentIt != subComponentTypeToParent.end())
    {
      lookupType = parentIt->second;
    }

    packedComponentSlots.push_back(lookupType);

    // Look up directly (not via getComponent, which falls back to the parent's rigidBody) so a fresh
    // object reconstructs its own components instead of unpacking into an inherited one.
    auto componentIt = m_components.find(lookupType);
    auto component = componentIt != m_components.end() ? componentIt->second : nullptr;

    // The two collider shapes share that key but not a field layout. Reading a box body into a
    // SphereCollider would take a 12-byte vector where a 4-byte float belongs and misalign everything
    // after it, so the slot is rebuilt as the shape the payload describes rather than reused. Defensive
    // rather than live: every caller today unpacks into a freshly built object, which holds no collider.
    if (component && component->getPackedType() != packedType)
    {
      removeComponent(component);
      component = nullptr;
    }

    if (!component)
    {
      component = registry->create(registryKey->second);

      // create() returns null for a type this build never registered, and addComponent dereferences it
      // immediately to read getType(). A null dereference escapes every guard around this path,
      // including the run loops' catches and the spawn unwind - on a path that reads bytes off the wire.
      if (!component)
      {
        throw std::runtime_error("Unknown component type: " + registryKey->second);
      }

      addComponent(component);
    }

    component->unpack(messageReader);
  }

  // Drop whatever existing component slot the payload did not name - collected first (removeComponent
  // erases from m_components, the map this loop would otherwise be mutating while it walks it).
  std::vector<std::shared_ptr<Component>> staleComponents;
  for (const auto& [slot, existingComponent] : m_components)
  {
    if (std::ranges::find(packedComponentSlots, slot) == packedComponentSlots.end())
    {
      staleComponents.push_back(existingComponent);
    }
  }

  for (const auto& stale : staleComponents)
  {
    removeComponent(stale);
  }

  // Unlike the components above and the children below, an existing script whose class the payload does
  // not name is left alone here - nothing sends a payload that omits one today, so a future path that
  // replicates a script add/remove would need its own reconciliation, the way applyObjectComponentsChanged
  // needed one added for components.
  const uint32_t scriptCount = messageReader.read<uint32_t>();
  for (uint32_t i = 0; i < scriptCount; ++i)
  {
    // Not needed for the lookup, which goes by class name - but a section that does not carry the tag it
    // is supposed to is a payload claiming to be something it is not, and every read after it is off.
    if (messageReader.read<ComponentType>() != ComponentType::script)
    {
      throw std::runtime_error("Script section carries a type tag that is not a script");
    }

    const std::string className = messageReader.readString();

    std::shared_ptr<Script> script;
    for (const auto& scriptComp : m_scripts)
    {
      if (const auto existing = std::dynamic_pointer_cast<Script>(scriptComp);
          existing && existing->getClassName() == className)
      {
        script = existing;
        break;
      }
    }

    if (!script)
    {
      script = std::dynamic_pointer_cast<Script>(registry->create("Script"));

      if (!script)
      {
        throw std::runtime_error("Script component type is not registered");
      }

      script->setClassName(className);
      addComponent(script);
    }

    script->unpack(messageReader);
  }

  // Children. Each is packed as a full object (its uuid leads, read by the recursive unpack below).
  // Reconciled the same way as the components and scripts above: an existing child with the matching
  // uuid is unpacked into rather than duplicated, so refreshing an object that already has children does
  // not double its subtree. Packed order is kept, and any existing child not named in the packed data is
  // dropped afterward.
  // childCount comes off the wire, so it must not size anything before the bytes behind it are read -
  // the same reasoning replication::parseInputState applies to numKeys. Left unreserved rather than
  // bounded against a per-child minimum: push_back's own growth is what pays for an oversized count, not
  // an allocation sized from a number nothing has checked yet.
  const uint32_t childCount = messageReader.read<uint32_t>();
  const auto oldChildren = m_children;
  std::vector<std::shared_ptr<Object>> newChildren;

  for (uint32_t i = 0; i < childCount; ++i)
  {
    // Peek the child's uuid - its first field, per pack() - on a copy of the reader, so matching it
    // against an existing child does not disturb the real reader. Whichever object ends up unpacking
    // below, existing or freshly built, reads the child's fields itself, uuid included.
    net::MessageReader uuidPeek = messageReader;
    const auto childUUID = uuids::uuid::from_string(uuidPeek.readString()).value();

    // Two packed children sharing a uuid would otherwise alias one existing child twice in m_children,
    // or create two Objects registered under the same uuid - the uuid-keyed lookups everything else
    // relies on (ObjectManager::getObjectByUUID chief among them) assume that never happens.
    if (std::ranges::find_if(newChildren, [&childUUID](const auto& accepted) {
          return accepted->getUUID() == childUUID;
        }) != newChildren.end())
    {
      throw std::runtime_error("Packed children contain a duplicate uuid");
    }

    std::shared_ptr<Object> child;
    for (const auto& existing : oldChildren)
    {
      if (existing->getUUID() == childUUID)
      {
        child = existing;
        break;
      }
    }

    if (!child)
    {
      child = std::make_shared<Object>();
      child->setParent(shared_from_this());
      m_manager->addObject(child);
    }

    child->unpack(messageReader, depth + 1);
    newChildren.push_back(child);
  }

  m_children = newChildren;

  // Drop whatever existing child was not named in the packed data. discardSubtree both detaches it here
  // (it is this child's parent, so removeChild is a no-op against the already-updated m_children above)
  // and unregisters it, and its own descendants, from the manager - the same tracking a caller keeping a
  // half-built subtree already relies on it for.
  for (const auto& existing : oldChildren)
  {
    if (std::ranges::find(newChildren, existing) == newChildren.end())
    {
      m_manager->discardSubtree(existing);
    }
  }
}

std::shared_ptr<Component> Object::getComponent(const ComponentType type) const
{
  const auto* component = resolveSlot(type);

  return component ? *component : nullptr;
}

const std::shared_ptr<Component>* Object::resolveSlot(const ComponentType type) const
{
  if (const auto* component = slotFor(type))
  {
    return component;
  }

  // Only a rigid body is inherited, from the nearest ancestor that has one.
  if (type != ComponentType::rigidBody)
  {
    return nullptr;
  }

  for (const Object* ancestor = liveParent(); ancestor; ancestor = ancestor->liveParent())
  {
    if (const auto* component = ancestor->slotFor(type))
    {
      return component;
    }
  }

  return nullptr;
}

const std::shared_ptr<Component>* Object::slotFor(const ComponentType type) const
{
  const auto index = static_cast<std::size_t>(type);

  return index < m_slots.size() ? m_slots[index] : nullptr;
}

void Object::loadFromJSON(const nlohmann::json& objectData)
{
  m_uuid = uuids::uuid::from_string(std::string(objectData.at("uuid"))).value();
  m_uuidString.clear();
  m_name = objectData.at("name");
  refreshIndex();

  const auto& registry = m_manager->getComponentRegistry();

  for (const auto& componentData : objectData.at("components"))
  {
    const auto componentType = componentData.at("type").get<std::string>();

    // A Collider serializes as type "Collider" with a "subType" (Box/Sphere/Capsule/Cylinder); colliders are
    // registered under that subType, so resolve the registry key accordingly.
    const auto registryKey = componentType == "Collider"
      ? componentData.at("subType").get<std::string>()
      : componentType;

    const auto component = registry->create(registryKey);

    if (!component)
    {
      throw std::runtime_error("Unknown component type: " + registryKey);
    }

    addComponent(component);

    // The whole project load is atomic, so one bad field aborts every scene in the file. Naming the
    // object and the component here is the only thing that tells the log line which one it was.
    try
    {
      component->loadFromJSON(componentData);
    }
    catch (const std::exception& e)
    {
      throw std::runtime_error(describeLoadFailure(componentType, e));
    }
  }

  for (const auto& scriptData : objectData.at("scripts"))
  {
    const auto script = registry->create("Script");

    if (!script)
    {
      throw std::runtime_error("Script component type is not registered");
    }

    addComponent(script);

    try
    {
      script->loadFromJSON(scriptData);
    }
    catch (const std::exception& e)
    {
      throw std::runtime_error(describeLoadFailure("Script", e));
    }
  }
}

std::string Object::describeLoadFailure(const std::string& componentType, const std::exception& error) const
{
  return "object '" + m_name + "' (" + uuids::to_string(m_uuid) + "): " + componentType + ": " + error.what();
}
