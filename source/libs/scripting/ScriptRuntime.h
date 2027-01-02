#ifndef SCRIPTRUNTIME_H
#define SCRIPTRUNTIME_H

#include <CollisionContact.h>
#include <assets/ScriptClassAssets.h>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace scripting {
  inline const std::string defaultUserScriptsDir = "scripts/UserScripts";
}

// Names one attached instance in the per-tick calls; 0 names none. Never reused, so a stale one is harmless.
using ScriptInstanceHandle = std::int32_t;

// What an instance needs each tick: its per-tick calls, and the contact data of its collision events. The values are
// shared with ScriptBridge.TickNeeds.
enum class TickNeed {
  fixedUpdate = 1,
  variableUpdate = 2,
  enterContact = 4,
  stayContact = 8
};

// What ScriptSystem needs from the managed script host: per-instance lifecycle calls and the
// exposed-field accessors. Behind an interface so ScriptSystem's bookkeeping can run against a fake
// without booting the CLR. An instance handed to ScriptSystem is already initialized.
class ScriptRuntime {
public:
  virtual ~ScriptRuntime() = default;

  // True when freshly compiled scripts replaced the loaded ones, so every instance is gone; false when
  // the compile failed and the previous instances keep running.
  [[nodiscard]] virtual bool reloadScripts() const = 0;

  // The script classes the last successful compile produced, object and scene scripts alike. nullopt until a
  // compile has succeeded, which is not the same as a compile that produced no classes.
  [[nodiscard]] virtual std::optional<std::vector<ScriptClassInfo>> scriptClassNames() const = 0;

  // The new instance's handle; 0 when the class is missing or its constructor threw.
  [[nodiscard]] virtual ScriptInstanceHandle attachScript(const char* uuid,
                                                          const char* className) const = 0;

  // Same, for a scene: uuid is the scene's, and only a SceneScript class can be instantiated. A class of
  // the wrong kind reports 0, like a missing one.
  [[nodiscard]] virtual ScriptInstanceHandle attachSceneScript(const char* uuid,
                                                               const char* className) const = 0;

  // Runs the attached scene script's preview on a temporary instance. A non-finite time asks for the script's
  // previewStart, and time returns as the 0-1 value used. False when there is nothing to preview (no healthy
  // scene script under the pair, or its class does not override preview) or the preview threw.
  [[nodiscard]] virtual bool previewSceneScript(const char* uuid,
                                                const char* className,
                                                float& time) const = 0;

  // True when an instance exists under the pair and has not faulted.
  [[nodiscard]] virtual bool isHealthy(const char* uuid,
                                       const char* className) const = 0;

  virtual void detachScript(const char* uuid,
                            const char* className) const = 0;

  virtual void start(const char* uuid,
                     const char* className) const = 0;

  virtual void stop(const char* uuid,
                    const char* className) const = 0;

  // Whether the instance needs that call or contact data. It can change at any time, from any script.
  [[nodiscard]] virtual bool needsTick(ScriptInstanceHandle handle, TickNeed need) const = 0;

  virtual void fixedUpdate(ScriptInstanceHandle handle,
                           float dt) const = 0;

  virtual void variableUpdate(ScriptInstanceHandle handle) const = 0;

  // event matches CollisionEvent in ScriptSystem.h. contact is as seen by uuid, or null when there is none.
  virtual void onCollision(const char* uuid,
                           const char* className,
                           const char* otherUuid,
                           int event,
                           const CollisionContact* contact) const = 0;

  // A clip that does not loop reached its end on the object's Animator.
  virtual void onAnimationFinished(const char* uuid,
                                   const char* className,
                                   const char* clipName) const = 0;

  // event matches SceneEvent in ScriptSystem.h. objectUuid is "" and slot is -1 when the event carries none.
  virtual void onSceneEvent(const char* sceneUuid,
                            const char* className,
                            int event,
                            const char* objectUuid,
                            int slot) const = 0;

  [[nodiscard]] virtual std::string getExposedFields(const char* uuid,
                                                     const char* className) const = 0;

  [[nodiscard]] virtual float getFieldFloat(const char* uuid,
                                            const char* className,
                                            const char* fieldName) const = 0;

  [[nodiscard]] virtual int getFieldInt(const char* uuid,
                                        const char* className,
                                        const char* fieldName) const = 0;

  [[nodiscard]] virtual bool getFieldBool(const char* uuid,
                                          const char* className,
                                          const char* fieldName) const = 0;

  [[nodiscard]] virtual std::string getFieldString(const char* uuid,
                                                   const char* className,
                                                   const char* fieldName) const = 0;

  virtual void getFieldVector3(const char* uuid,
                               const char* className,
                               const char* fieldName,
                               float& x, float& y, float& z) const = 0;

  // The field kinds with no accessors of their own, as JSON text. Empty when the field cannot be read.
  [[nodiscard]] virtual std::string getFieldJson(const char* uuid,
                                                 const char* className,
                                                 const char* fieldName) const = 0;

  virtual void setFieldFloat(const char* uuid,
                             const char* className,
                             const char* fieldName,
                             float value) const = 0;

  virtual void setFieldInt(const char* uuid,
                           const char* className,
                           const char* fieldName,
                           int value) const = 0;

  virtual void setFieldBool(const char* uuid,
                            const char* className,
                            const char* fieldName,
                            bool value) const = 0;

  virtual void setFieldString(const char* uuid,
                              const char* className,
                              const char* fieldName,
                              const char* value) const = 0;

  virtual void setFieldVector3(const char* uuid,
                               const char* className,
                               const char* fieldName,
                               float x, float y, float z) const = 0;

  virtual void setFieldJson(const char* uuid,
                            const char* className,
                            const char* fieldName,
                            const char* json) const = 0;

  // As setFieldJson, for a saved value being restored: a part that no longer fits keeps its default.
  virtual void setSavedFieldJson(const char* uuid,
                                 const char* className,
                                 const char* fieldName,
                                 const char* json) const = 0;
};

#endif //SCRIPTRUNTIME_H
