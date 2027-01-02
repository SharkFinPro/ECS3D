#ifndef SCRIPTENGINE_H
#define SCRIPTENGINE_H

#include "ScriptRuntime.h"
#include <glm/vec3.hpp>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

class ManagedHost;

// ScriptBridge ABI: resolves the bridge's [UnmanagedCallersOnly] entrypoints into native function
// pointers via ManagedHost, registers component bindings with the managed side, and forwards
// attach/start/stop/fixedUpdate + the exposed-field getters/setters. Server only.
class ScriptEngine final : public ScriptRuntime {
public:
  explicit ScriptEngine(std::shared_ptr<ManagedHost> host);

  // bridgeDir holds ScriptBridge.dll (+ runtimeconfig); scriptDirs hold the .cs files the bridge compiles
  // together (see ScriptDirectories.h). Resolves every entrypoint, registers bindings, then tells the bridge
  // to compile.
  void init(const std::string& bridgeDir,
            const std::vector<std::filesystem::path>& scriptDirs,
            bool debugScripts);

  [[nodiscard]] bool reloadScripts() const override;

  // 0 when the class is missing (renamed, deleted, or the user scripts failed to compile) or its
  // constructor threw.
  [[nodiscard]] ScriptInstanceHandle attachScript(const char* uuid,
                                                  const char* className) const override;

  [[nodiscard]] ScriptInstanceHandle attachSceneScript(const char* uuid,
                                                       const char* className) const override;

  [[nodiscard]] bool previewSceneScript(const char* uuid,
                                        const char* className,
                                        float& time) const override;

  // True when an instance exists under the pair and has not faulted.
  [[nodiscard]] bool isHealthy(const char* uuid,
                               const char* className) const override;

  void detachScript(const char* uuid,
                    const char* className) const override;

  void start(const char* uuid,
             const char* className) const override;

  void stop(const char* uuid,
            const char* className) const override;

  [[nodiscard]] bool needsTick(ScriptInstanceHandle handle, TickNeed need) const override;

  void fixedUpdate(ScriptInstanceHandle handle,
                   float dt) const override;

  void variableUpdate(ScriptInstanceHandle handle) const override;

  // Forward a collision event to one script instance. event matches CollisionEvent in ScriptSystem.h; kept as a
  // raw int here so the ABI layer stays free of scripting's semantic enum.
  void onCollision(const char* uuid,
                   const char* className,
                   const char* otherUuid,
                   int event,
                   const CollisionContact* contact) const override;

  void onAnimationFinished(const char* uuid,
                           const char* className,
                           const char* clipName) const override;

  // Forward a scene event to one scene script. event matches SceneEvent in ScriptSystem.h; kept as a raw
  // int for the same reason as onCollision.
  void onSceneEvent(const char* sceneUuid,
                    const char* className,
                    int event,
                    const char* objectUuid,
                    int slot) const override;

  [[nodiscard]] std::optional<std::vector<ScriptClassInfo>> scriptClassNames() const override;

  [[nodiscard]] std::string getExposedFields(const char* uuid,
                                             const char* className) const override;

  [[nodiscard]] float getFieldFloat(const char* uuid,
                                    const char* className,
                                    const char* fieldName) const override;

  [[nodiscard]] int getFieldInt(const char* uuid,
                                const char* className,
                                const char* fieldName) const override;

  [[nodiscard]] bool getFieldBool(const char* uuid,
                                  const char* className,
                                  const char* fieldName) const override;

  [[nodiscard]] std::string getFieldString(const char* uuid,
                                           const char* className,
                                           const char* fieldName) const override;

  void getFieldVector3(const char* uuid,
                       const char* className,
                       const char* fieldName,
                       float& x, float& y, float& z) const override;

  [[nodiscard]] std::string getFieldJson(const char* uuid,
                                         const char* className,
                                         const char* fieldName) const override;

  void setFieldFloat(const char* uuid,
                     const char* className,
                     const char* fieldName,
                     float value) const override;

  void setFieldInt(const char* uuid,
                   const char* className,
                   const char* fieldName,
                   int value) const override;

  void setFieldBool(const char* uuid,
                    const char* className,
                    const char* fieldName,
                    bool value) const override;

  void setFieldString(const char* uuid,
                      const char* className,
                      const char* fieldName,
                      const char* value) const override;

  void setFieldVector3(const char* uuid,
                       const char* className,
                       const char* fieldName,
                       float x, float y, float z) const override;

  void setFieldJson(const char* uuid,
                    const char* className,
                    const char* fieldName,
                    const char* json) const override;

  void setSavedFieldJson(const char* uuid,
                         const char* className,
                         const char* fieldName,
                         const char* json) const override;

  [[nodiscard]] bool isInitialized() const { return m_initialized; }

private:
  using AttachScriptFn = ScriptInstanceHandle(*)(const char*, const char*);
  using PreviewSceneScriptFn = bool(*)(const char*, const char*, float*);
  using IsHealthyFn = bool(*)(const char*, const char*);
  using DetachScriptFn = void(*)(const char*, const char*);
  using StartFn = void(*)(const char*, const char*);
  using StopFn = void(*)(const char*, const char*);
  using FixedUpdateFn = void(*)(ScriptInstanceHandle, float);
  using VariableUpdateFn = void(*)(ScriptInstanceHandle);
  // Mirrored by ScriptBridge.CollisionContactData.
  struct NativeContact {
    float point[3];
    float normal[3];
    float impulse[3];
    float relativeSpeed;
    std::int32_t pointCount;
    const float* points;
  };
  static_assert(sizeof(glm::vec3) == 3 * sizeof(float));
  static_assert(offsetof(NativeContact, point) == 0 && offsetof(NativeContact, normal) == 12 &&
                offsetof(NativeContact, impulse) == 24 && offsetof(NativeContact, relativeSpeed) == 36 &&
                offsetof(NativeContact, pointCount) == 40 && offsetof(NativeContact, points) == 48 &&
                sizeof(NativeContact) == 56);

  using OnCollisionFn = void(*)(const char*, const char*, const char*, int, const NativeContact*);
  using OnAnimationFinishedFn = void(*)(const char*, const char*, const char*);
  using OnSceneEventFn = void(*)(const char*, const char*, int, const char*, int);
  using ReloadFn = bool(*)();
  using InitBridgeFn = void(*)(const char*, uint8_t);

  using GetExposedFieldsFn = char*(*)(const char*, const char*);
  using GetScriptClassNamesFn = char*(*)();
  using FreeStringFn = void(*)(char*);

  using GetFieldFloatFn = float(*)(const char*, const char*, const char*);
  using GetFieldIntFn = int(*)(const char*, const char*, const char*);
  using GetFieldBoolFn = bool(*)(const char*, const char*, const char*);
  using GetFieldStringFn = char*(*)(const char*, const char*, const char*);
  using GetFieldVector3Fn = void(*)(const char*, const char*, const char*, float*, float*, float*);

  using SetFieldFloatFn = void(*)(const char*, const char*, const char*, float);
  using SetFieldIntFn = void(*)(const char*, const char*, const char*, int);
  using SetFieldBoolFn = void(*)(const char*, const char*, const char*, bool);
  using SetFieldStringFn = void(*)(const char*, const char*, const char*, const char*);
  using SetFieldVector3Fn = void(*)(const char*, const char*, const char*, float, float, float);

  std::shared_ptr<ManagedHost> m_host;
  bool m_initialized = false;

  AttachScriptFn m_attachScript = nullptr;
  AttachScriptFn m_attachSceneScript = nullptr;
  PreviewSceneScriptFn m_previewSceneScript = nullptr;
  IsHealthyFn m_isHealthy = nullptr;
  DetachScriptFn m_detachScript = nullptr;
  StartFn m_start = nullptr;
  StopFn m_stop = nullptr;
  FixedUpdateFn m_fixedUpdate = nullptr;
  VariableUpdateFn m_variableUpdate = nullptr;
  OnCollisionFn m_onCollision = nullptr;
  OnAnimationFinishedFn m_onAnimationFinished = nullptr;
  OnSceneEventFn m_onSceneEvent = nullptr;
  ReloadFn m_reload = nullptr;

  GetExposedFieldsFn m_getExposedFields = nullptr;
  GetScriptClassNamesFn m_getScriptClassNames = nullptr;
  FreeStringFn m_freeString = nullptr;

  GetFieldFloatFn m_getFieldFloat = nullptr;
  GetFieldIntFn m_getFieldInt = nullptr;
  GetFieldBoolFn m_getFieldBool = nullptr;
  GetFieldStringFn m_getFieldString = nullptr;
  GetFieldVector3Fn m_getFieldVector3 = nullptr;
  GetFieldStringFn m_getFieldJson = nullptr;

  SetFieldFloatFn m_setFieldFloat = nullptr;
  SetFieldIntFn m_setFieldInt = nullptr;
  SetFieldBoolFn m_setFieldBool = nullptr;
  SetFieldStringFn m_setFieldString = nullptr;
  SetFieldVector3Fn m_setFieldVector3 = nullptr;
  SetFieldStringFn m_setFieldJson = nullptr;
  SetFieldStringFn m_setSavedFieldJson = nullptr;

  // Reads through an export that returns text for freeString to free. Empty when there is none.
  [[nodiscard]] std::string readText(GetFieldStringFn read,
                                     const char* uuid,
                                     const char* className,
                                     const char* fieldName) const;

  void registerBindings(const std::string& assemblyPath,
                        const std::string& typeName) const;
};



#endif //SCRIPTENGINE_H
