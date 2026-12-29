#ifndef OBJECT_H
#define OBJECT_H

#include "ObjectManager.h"
#include <nlohmann/json_fwd.hpp>
#include <vector>
#include <unordered_map>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <uuid.h>

namespace net {
  class Message;
  class MessageReader;
}

enum class ComponentType : uint8_t;
class Component;
class ObjectIndex;

// A wire or JSON payload can claim arbitrarily deep object nesting; recursing that deep in
// Object::unpack, Object::loadChildren, or ObjectManager::reassignUUIDs would exhaust the stack before
// any handler gets a chance to reject it. 64 is far beyond any authored hierarchy but leaves comfortable
// headroom under a Debug build's larger stack frames.
inline constexpr std::size_t maxObjectDepth = 64;

class Object : public std::enable_shared_from_this<Object> {
public:
  explicit Object(std::string name = "Object");

  // An object whose uuid the caller already knows, without routing it through the json constructor. The
  // creating scene edits use this so the sender that chose the uuid can record what its edit produced.
  // setManager leaves a non-nil uuid alone, so registering this object keeps the uuid given here.
  Object(std::string name, uuids::uuid uuid);

  explicit Object(const std::vector<std::shared_ptr<Component>>& components,
                  std::string name = "Object");

  Object(const nlohmann::json& objectData,
         ObjectManager* manager);

  // A copy would share the index entry and manager of the original without being registered itself.
  Object(const Object&) = delete;
  Object& operator=(const Object&) = delete;

  // depth is the nesting level of the children being built (the caller's own depth + 1); defaulted so
  // every existing call site still means "load the direct children of this object". Throws past
  // maxObjectDepth, the same guard unpack applies to the wire path.
  void loadChildren(const nlohmann::json& childrenData, std::size_t depth = 1);

  void setParent(const std::shared_ptr<Object>& parent);

  [[nodiscard]] std::shared_ptr<Object> getParent() const;

  void addChild(std::shared_ptr<Object> child);

  // Same as addChild, but at a specific sibling index (clamped to m_children.size(), so an index past
  // the end appends) instead of always at the end - restoreSubtree uses this to put a restored child
  // back exactly where it was.
  void addChild(std::shared_ptr<Object> child, std::size_t index);

  void removeChild(const std::shared_ptr<Object>& child);

  [[nodiscard]] const std::vector<std::shared_ptr<Object>>& getChildren() const;

  void addComponent(const std::shared_ptr<Component>& component);

  void removeComponent(const std::shared_ptr<Component>& component);

  template<typename T>
  [[nodiscard]] std::shared_ptr<T> getComponent(ComponentType type) const;

  void setManager(ObjectManager* objectManager);
  [[nodiscard]] ObjectManager* getManager() const;

  // Whether a manager's lookups hold this object; false once it has left the scene.
  [[nodiscard]] bool isRegistered() const { return m_index != nullptr; }

  [[nodiscard]] std::string getName() const;
  void setName(const std::string& name);

  void start();

  void stop();

  [[nodiscard]] nlohmann::json serialize();

  [[nodiscard]] uuids::uuid getUUID() const;

  // Valid until this object is destroyed or its uuid is reassigned by unpack/loadFromJSON; do not store it.
  [[nodiscard]] std::string_view getUUIDString() const;

  // Null-terminated view of the same cached string, with the same lifetime.
  [[nodiscard]] const char* getUUIDCString() const;

  // True when object sits somewhere below this one in the hierarchy. An object is not its own
  // ancestor, so a caller guarding against cycles has to check for self separately.
  [[nodiscard]] bool isAncestorOf(const std::shared_ptr<Object>& object) const;

  [[nodiscard]] const std::unordered_map<ComponentType, std::shared_ptr<Component>>& getComponents() const;

  [[nodiscard]] const std::vector<std::shared_ptr<Component>>& getScripts() const;

  void pack(net::Message& message) const;

  // depth is this object's own nesting level (root = 0); defaulted so every existing call site still
  // means "unpack this object". Throws past maxObjectDepth rather than recursing further.
  void unpack(net::MessageReader& messageReader, std::size_t depth = 0);

private:
  friend class ObjectIndex;

  // Descendants resolve their world transform through this object only while it has a Transform, so one
  // arriving or leaving must move their world stamps.
  void refreshChildWorldStamps() const;

  std::unordered_map<ComponentType, std::shared_ptr<Component>> m_components;
  std::vector<std::shared_ptr<Component>> m_scripts;

  ObjectManager* m_manager = nullptr;

  // Set only while a manager's index holds this object, so a removed object never reaches it.
  ObjectIndex* m_index = nullptr;

  // Whether this object has been started, so a component added to it mid-run is started too.
  bool m_started = false;

  std::weak_ptr<Object> m_parent;

  std::vector<std::shared_ptr<Object>> m_children;

  uuids::uuid m_uuid;

  mutable std::string m_uuidString;

  std::string m_name;

  [[nodiscard]] std::shared_ptr<Component> getComponent(ComponentType type) const;

  void loadFromJSON(const nlohmann::json& objectData);

  // Every write of m_uuid or m_name on a registered object is followed by this.
  void refreshIndex();

  // A component's own exception says what was wrong with the value but not whose value it was, and the
  // project load aborts on the first one, so the name and uuid are prepended before it propagates.
  [[nodiscard]] std::string describeLoadFailure(const std::string& componentType,
                                                const std::exception& error) const;

  // The body of unpack, split out so unpack itself is only the stop/start bracket around it and can
  // restore the running state whichever way this exits.
  void unpackFields(net::MessageReader& messageReader, std::size_t depth);
};


template<typename T>
std::shared_ptr<T> Object::getComponent(const ComponentType type) const
{
  auto component = getComponent(type);

  return component ? std::dynamic_pointer_cast<T>(std::move(component)) : nullptr;
}

#endif //OBJECT_H
