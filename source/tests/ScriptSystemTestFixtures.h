#ifndef SCRIPTSYSTEMTESTFIXTURES_H
#define SCRIPTSYSTEMTESTFIXTURES_H

#include <gtest/gtest.h>

#include "ScriptSystem.h"
#include "TestScene.h"
#include "bindings/BindingContext.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Script.h"

#include <glm/vec3.hpp>
#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <fstream>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>
#include <uuid.h>

namespace scriptSystemFixtures {
  // One onSceneEvent call. Kept out of RuntimeState::calls so a suite that pins that list exactly is unaffected;
  // callsBefore is calls.size() at the moment of the event, to order it against the lifecycle calls.
  struct SceneEventCall {
    std::string scene;
    std::string className;
    int event = 0;
    std::string object;
    int slot = 0;
    std::size_t callsBefore = 0;

    [[nodiscard]] bool operator==(const SceneEventCall& other) const
    {
      return scene == other.scene && className == other.className && event == other.event &&
             object == other.object && slot == other.slot;
    }
  };

  // Everything the fake runtime was asked to do, in order, plus the values it hands back. Owned by the
  // test so it outlives the runtime ScriptSystem holds.
  struct RuntimeState {
    std::vector<std::string> calls;
    std::vector<SceneEventCall> sceneEvents;
    // The contact of each onCollision call, in the order of the "collision" entries in calls.
    std::vector<std::optional<CollisionContact>> contacts;
    // Runs inside onSceneEvent, standing in for a handler's side effects.
    std::function<void(const SceneEventCall&)> sceneEventHook;
    // Run inside start/stop (uuid, class name), standing in for a script that spawns objects.
    std::function<void(const std::string&, const std::string&)> startHook;
    std::function<void(const std::string&, const std::string&)> stopHook;
    // Run inside attachScript and fixedUpdate (uuid, class name), standing in for a constructor or an update
    // that spawns or schedules another script's timer.
    std::function<void(const std::string&, const std::string&)> attachHook;
    std::function<void(const std::string&, const std::string&)> fixedHook;
    // Runs inside fixedUpdate, variableUpdate, onCollision and onAnimationFinished, with the class name.
    std::function<void(const std::string&)> updateHook;
    // Runs inside attachSceneScript (uuid, class name), standing in for a constructor's side effects.
    std::function<void(const std::string&, const std::string&)> attachSceneHook;
    // Stands in for a script's preview, with the time to change; unset, there is nothing to preview.
    std::function<bool(const std::string&, const std::string&, float&)> previewHook;
    // Run inside getFieldFloat (field name), standing in for a getter that faults the instance mid-read.
    std::function<void(const std::string&)> readFieldHook;
    std::map<std::string, std::string> exposedByClass;
    std::map<std::string, float> floats;
    std::map<std::string, int> ints;
    std::map<std::string, bool> bools;
    std::map<std::string, std::string> strings;
    std::map<std::string, glm::vec3> vectors;
    std::map<std::string, std::string> jsons;
    bool reloadThrows = false;
    bool reloadReplaces = true;
    std::optional<std::vector<ScriptClassInfo>> classNames;
    // Classes the fake cannot instantiate, and classes it reports as faulted.
    std::set<std::string> unresolvedClasses;
    std::set<std::string> unhealthyClasses;
    int created = 0;
    // Stands in for what the managed side reports: a class with no entry needs every call and contact.
    std::map<std::string, std::set<TickNeed>> needsByClass;
    // Live instances by handle, as (uuid, class name). Handles are never reused.
    std::map<ScriptInstanceHandle, std::pair<std::string, std::string>> instances;
    ScriptInstanceHandle lastHandle = 0;
  };

  inline std::string describe(const char* verb, const char* uuid, const char* className)
  {
    return std::string(verb) + "|" + uuid + "|" + className;
  }

  class RecordingRuntime final : public ScriptRuntime {
  public:
    explicit RecordingRuntime(RuntimeState& state)
      : m_state(state)
    {}

    [[nodiscard]] bool reloadScripts() const override
    {
      m_state.calls.emplace_back("reload");

      if (m_state.reloadThrows)
      {
        throw std::runtime_error("compile failed");
      }

      if (m_state.reloadReplaces)
      {
        m_state.instances.clear();
      }

      return m_state.reloadReplaces;
    }

    [[nodiscard]] std::optional<std::vector<ScriptClassInfo>> scriptClassNames() const override
    {
      return m_state.classNames;
    }

    [[nodiscard]] ScriptInstanceHandle attachScript(const char* uuid, const char* className) const override
    {
      m_state.calls.push_back(describe("attach", uuid, className));

      if (m_state.attachHook)
      {
        m_state.attachHook(uuid, className);
      }

      return create(uuid, className);
    }

    [[nodiscard]] ScriptInstanceHandle attachSceneScript(const char* uuid, const char* className) const override
    {
      m_state.calls.push_back(describe("attachScene", uuid, className));

      if (m_state.attachSceneHook)
      {
        m_state.attachSceneHook(uuid, className);
      }

      return create(uuid, className);
    }

    [[nodiscard]] bool previewSceneScript(const char* uuid, const char* className, float& time) const override
    {
      m_state.calls.push_back(describe("preview", uuid, className));

      return m_state.previewHook && m_state.previewHook(uuid, className, time);
    }

    [[nodiscard]] bool isHealthy(const char*, const char* className) const override
    {
      return !m_state.unhealthyClasses.contains(className);
    }

    void detachScript(const char* uuid, const char* className) const override
    {
      m_state.calls.push_back(describe("detach", uuid, className));
      std::erase_if(m_state.instances, [&](const auto& instance)
      {
        return instance.second.first == uuid && instance.second.second == className;
      });
    }

    void start(const char* uuid, const char* className) const override
    {
      m_state.calls.push_back(describe("start", uuid, className));

      if (m_state.startHook)
      {
        m_state.startHook(uuid, className);
      }
    }

    void stop(const char* uuid, const char* className) const override
    {
      m_state.calls.push_back(describe("stop", uuid, className));

      if (m_state.stopHook)
      {
        m_state.stopHook(uuid, className);
      }
    }

    [[nodiscard]] bool needsTick(const ScriptInstanceHandle handle, const TickNeed need) const override
    {
      const auto instance = m_state.instances.find(handle);
      if (instance == m_state.instances.end())
      {
        return false;
      }

      const auto needs = m_state.needsByClass.find(instance->second.second);
      return needs == m_state.needsByClass.end() || needs->second.contains(need);
    }

    void fixedUpdate(const ScriptInstanceHandle handle, float) const override
    {
      tick("fixed", handle);

      if (const auto instance = m_state.instances.find(handle); instance != m_state.instances.end())
      {
        // Copied, since a hook can detach the instance.
        const auto [uuid, className] = instance->second;
        if (m_state.fixedHook)
        {
          m_state.fixedHook(uuid, className);
        }
        runUpdateHook(className.c_str());
      }
    }

    void variableUpdate(const ScriptInstanceHandle handle) const override
    {
      tick("variable", handle);

      if (const auto instance = m_state.instances.find(handle); instance != m_state.instances.end())
      {
        const auto className = instance->second.second;
        runUpdateHook(className.c_str());
      }
    }

    void onCollision(const char* uuid, const char* className, const char* otherUuid, int event,
                     const CollisionContact* contact) const override
    {
      m_state.calls.push_back(describe("collision", uuid, className) + "|" + otherUuid + "|" + std::to_string(event));
      m_state.contacts.push_back(contact ? std::optional<CollisionContact>(*contact) : std::nullopt);
      runUpdateHook(className);
    }

    void onAnimationFinished(const char* uuid, const char* className, const char* clipName) const override
    {
      m_state.calls.push_back(describe("finished", uuid, className) + "|" + clipName);
      runUpdateHook(className);
    }

    void onSceneEvent(const char* sceneUuid, const char* className, int event, const char* objectUuid,
                      int slot) const override
    {
      m_state.sceneEvents.push_back({ sceneUuid, className, event, objectUuid, slot, m_state.calls.size() });

      if (m_state.sceneEventHook)
      {
        m_state.sceneEventHook(m_state.sceneEvents.back());
      }
    }

    [[nodiscard]] std::string getExposedFields(const char*, const char* className) const override
    {
      const auto it = m_state.exposedByClass.find(className);

      return it == m_state.exposedByClass.end() ? "[]" : it->second;
    }

    [[nodiscard]] float getFieldFloat(const char*, const char*, const char* fieldName) const override
    {
      if (m_state.readFieldHook)
      {
        m_state.readFieldHook(fieldName);
      }

      return m_state.floats[fieldName];
    }

    [[nodiscard]] int getFieldInt(const char*, const char*, const char* fieldName) const override
    {
      return m_state.ints[fieldName];
    }

    [[nodiscard]] bool getFieldBool(const char*, const char*, const char* fieldName) const override
    {
      return m_state.bools[fieldName];
    }

    [[nodiscard]] std::string getFieldString(const char*, const char*, const char* fieldName) const override
    {
      return m_state.strings[fieldName];
    }

    void getFieldVector3(const char*, const char*, const char* fieldName, float& x, float& y, float& z) const override
    {
      const auto value = m_state.vectors[fieldName];
      x = value.x;
      y = value.y;
      z = value.z;
    }

    [[nodiscard]] std::string getFieldJson(const char*, const char*, const char* fieldName) const override
    {
      return m_state.jsons[fieldName];
    }

    void setFieldJson(const char*, const char*, const char* fieldName, const char* json) const override
    {
      m_state.calls.push_back(std::string("setJson|") + fieldName);
      m_state.jsons[fieldName] = json;
    }

    void setSavedFieldJson(const char* uuid, const char* className, const char* fieldName,
                           const char* json) const override
    {
      m_state.calls.push_back(std::string("setSaved|") + fieldName);
      setFieldJson(uuid, className, fieldName, json);
    }

    void setFieldFloat(const char*, const char*, const char* fieldName, float value) const override
    {
      m_state.calls.push_back(std::string("setFloat|") + fieldName);
      m_state.floats[fieldName] = value;
    }

    void setFieldInt(const char*, const char*, const char* fieldName, int value) const override
    {
      m_state.calls.push_back(std::string("setInt|") + fieldName);
      m_state.ints[fieldName] = value;
    }

    void setFieldBool(const char*, const char*, const char* fieldName, bool value) const override
    {
      m_state.calls.push_back(std::string("setBool|") + fieldName);
      m_state.bools[fieldName] = value;
    }

    void setFieldString(const char*, const char*, const char* fieldName, const char* value) const override
    {
      m_state.calls.push_back(std::string("setString|") + fieldName);
      m_state.strings[fieldName] = value;
    }

    void setFieldVector3(const char*, const char*, const char* fieldName, float x, float y, float z) const override
    {
      m_state.calls.push_back(std::string("setVector3|") + fieldName);
      m_state.vectors[fieldName] = glm::vec3(x, y, z);
    }

  private:
    RuntimeState& m_state;

    [[nodiscard]] ScriptInstanceHandle create(const char* uuid, const char* className) const
    {
      if (m_state.unresolvedClasses.contains(className))
      {
        return 0;
      }

      m_state.instances[++m_state.lastHandle] = { uuid, className };
      return m_state.lastHandle;
    }

    // A call on a handle with no instance does nothing in the real runtime, so it is recorded as what it is.
    void tick(const char* verb, const ScriptInstanceHandle handle) const
    {
      const auto instance = m_state.instances.find(handle);
      m_state.calls.push_back(instance == m_state.instances.end()
                                ? std::string("stale|") + verb
                                : describe(verb, instance->second.first.c_str(), instance->second.second.c_str()));
    }

    void runUpdateHook(const char* className) const
    {
      if (m_state.updateHook)
      {
        m_state.updateHook(className);
      }
    }
  };

  const char* const exposedFieldsJson =
    R"([{"name":"speed","type":"float"},{"name":"count","type":"int"},)"
    R"({"name":"enabled","type":"bool"},{"name":"offset","type":"vector3"}])";

  const char* const exposedStringFieldJson = R"([{"name":"label","type":"string"},{"name":"count","type":"int"}])";

  class ScriptSystemTest : public ::testing::Test {
  protected:
    fixtures::Scene scene = fixtures::makeScene();
    RuntimeState state;

    [[nodiscard]] ScriptSystem::RuntimeFactory factory()
    {
      return [this]() -> std::unique_ptr<ScriptRuntime>
      {
        ++state.created;

        return std::make_unique<RecordingRuntime>(state);
      };
    }

    ScriptSystem scriptSystem{ factory() };

    void TearDown() override
    {
      BindingContext::setObjectManager(nullptr);
      BindingContext::setStepSeconds(BindingContext::defaultStepSeconds);
      BindingContext::setTick(0);
    }

    [[nodiscard]] ObjectManager& manager() const
    {
      return *scene.objectManager;
    }

    std::shared_ptr<Object> addScriptedObject(const std::string& name, const std::vector<std::string>& classNames)
    {
      const auto object = fixtures::addObject(scene, name);
      for (const auto& className : classNames)
      {
        addScript(object, className);
      }

      return object;
    }

    static std::shared_ptr<Script> addScript(const std::shared_ptr<Object>& object,
                                             const std::string& className,
                                             const nlohmann::json& fields = nlohmann::json::array())
    {
      const auto script = std::make_shared<Script>(className);
      script->setFields(fields);
      object->addComponent(script);

      return script;
    }

    [[nodiscard]] static std::string id(const std::shared_ptr<Object>& object)
    {
      return uuids::to_string(object->getUUID());
    }

    [[nodiscard]] static std::string call(const char* verb, const std::shared_ptr<Object>& object,
                                          const char* className)
    {
      return describe(verb, id(object).c_str(), className);
    }

    [[nodiscard]] std::ptrdiff_t count(const std::string& entry) const
    {
      return std::ranges::count(state.calls, entry);
    }

    [[nodiscard]] std::ptrdiff_t indexOf(const std::string& entry) const
    {
      const auto it = std::ranges::find(state.calls, entry);

      return it == state.calls.end() ? -1 : it - state.calls.begin();
    }
  };

  inline nlohmann::json findField(const std::shared_ptr<Script>& script, const std::string& name)
  {
    for (const auto& field : script->getFields())
    {
      if (field.at("name") == name)
      {
        return field;
      }
    }

    return nullptr;
  }
}

#endif //SCRIPTSYSTEMTESTFIXTURES_H
