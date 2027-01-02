#include "ScriptEngine.h"
#include "bindings/BindingCoverage.h"
#include "bindings/TransformBindings.h"
#include "bindings/RigidBodyBindings.h"
#include "bindings/InputUtilsBindings.h"
#include "bindings/WorldBindings.h"
#include "bindings/ComponentOpsBindings.h"
#include "bindings/CameraBindings.h"
#include "bindings/ColliderBindings.h"
#include "bindings/ModelRendererBindings.h"
#include "bindings/LightRendererBindings.h"
#include "bindings/ParticleEmitterBindings.h"
#include "bindings/AudioSourceBindings.h"
#include "bindings/AudioListenerBindings.h"
#include "bindings/EnvironmentBindings.h"
#include "bindings/PostProcessingBindings.h"
#include "bindings/ConstantMotionBindings.h"
#include "bindings/AnimatorBindings.h"
#include "bindings/PlayerControllerBindings.h"
#include "bindings/LogBindings.h"
#include "bindings/ScriptFaultBindings.h"
#include "bindings/ScriptTickBindings.h"
#include "ScriptDirectories.h"
#include <Log.h>
#include <ManagedHost.h>
#include <filesystem>
#include <stdexcept>
#include <utility>

namespace {
  // The gameplay bridge, published next to the executable by ecs3d_add_managed_assembly.
  const std::string kBridgeDll = "ScriptBridge.dll";
  const std::string kBridgeType = "ScriptBridge.Bridge, ScriptBridge";
}

ScriptEngine::ScriptEngine(std::shared_ptr<ManagedHost> host)
  : m_host(std::move(host))
{}

void ScriptEngine::init(const std::string& bridgeDir,
                        const std::vector<std::filesystem::path>& scriptDirs,
                        const bool debugScripts)
{
  if (!m_host || !m_host->isInitialized())
  {
    throw std::runtime_error("[ScriptEngine] ManagedHost is not initialized.");
  }

  const std::string assemblyPath = (std::filesystem::path(bridgeDir) / kBridgeDll).string();

  // Resolve the bridge entrypoints into native function pointers. Each is an [UnmanagedCallersOnly]
  // static on ScriptBridge.Bridge, so getDelegate is called without a delegate type.
  const auto resolve = [&](const char* method)
  {
    return m_host->getDelegate(assemblyPath, kBridgeType, method);
  };

  const auto initBridge = reinterpret_cast<InitBridgeFn>(resolve("init"));
  m_reload = reinterpret_cast<ReloadFn>(resolve("reloadScripts"));
  m_attachScript = reinterpret_cast<AttachScriptFn>(resolve("attachScript"));
  m_attachSceneScript = reinterpret_cast<AttachScriptFn>(resolve("attachSceneScript"));
  m_previewSceneScript = reinterpret_cast<PreviewSceneScriptFn>(resolve("previewSceneScript"));
  m_isHealthy = reinterpret_cast<IsHealthyFn>(resolve("isScriptHealthy"));
  m_detachScript = reinterpret_cast<DetachScriptFn>(resolve("detachScript"));

  m_start = reinterpret_cast<StartFn>(resolve("start"));
  m_stop = reinterpret_cast<StopFn>(resolve("stop"));

  m_fixedUpdate = reinterpret_cast<FixedUpdateFn>(resolve("fixedUpdate"));
  m_variableUpdate = reinterpret_cast<VariableUpdateFn>(resolve("variableUpdate"));
  m_onCollision = reinterpret_cast<OnCollisionFn>(resolve("onCollision"));
  m_onAnimationFinished = reinterpret_cast<OnAnimationFinishedFn>(resolve("onAnimationFinished"));
  m_onSceneEvent = reinterpret_cast<OnSceneEventFn>(resolve("onSceneEvent"));

  m_getExposedFields = reinterpret_cast<GetExposedFieldsFn>(resolve("getExposedFields"));
  m_getScriptClassNames = reinterpret_cast<GetScriptClassNamesFn>(resolve("getScriptClassNames"));
  m_freeString = reinterpret_cast<FreeStringFn>(resolve("freeString"));

  m_getFieldFloat = reinterpret_cast<GetFieldFloatFn>(resolve("getFieldFloat"));
  m_getFieldInt = reinterpret_cast<GetFieldIntFn>(resolve("getFieldInt"));
  m_getFieldBool = reinterpret_cast<GetFieldBoolFn>(resolve("getFieldBool"));
  m_getFieldString = reinterpret_cast<GetFieldStringFn>(resolve("getFieldString"));
  m_getFieldVector3 = reinterpret_cast<GetFieldVector3Fn>(resolve("getFieldVector3"));
  m_getFieldJson = reinterpret_cast<GetFieldStringFn>(resolve("getFieldJson"));

  m_setFieldFloat = reinterpret_cast<SetFieldFloatFn>(resolve("setFieldFloat"));
  m_setFieldInt = reinterpret_cast<SetFieldIntFn>(resolve("setFieldInt"));
  m_setFieldBool = reinterpret_cast<SetFieldBoolFn>(resolve("setFieldBool"));
  m_setFieldString = reinterpret_cast<SetFieldStringFn>(resolve("setFieldString"));
  m_setFieldVector3 = reinterpret_cast<SetFieldVector3Fn>(resolve("setFieldVector3"));
  m_setFieldJson = reinterpret_cast<SetFieldStringFn>(resolve("setFieldJson"));
  m_setSavedFieldJson = reinterpret_cast<SetFieldStringFn>(resolve("setSavedFieldJson"));

  registerBindings(assemblyPath, kBridgeType);

  const std::string joinedDirs = scripting::joinScriptDirectories(scriptDirs);
  Log::info(LogCategory::script, "Initializing bridge, script dirs: " + joinedDirs);
  initBridge(joinedDirs.c_str(), debugScripts ? 1 : 0);

  m_initialized = true;
  Log::info(LogCategory::script, "Initialized successfully.");
}

void ScriptEngine::registerBindings(const std::string& assemblyPath,
                                    const std::string& typeName) const
{
  // Registered first so anything the bridge logs while the rest of this function runs already has a
  // binding to write through.
  using RegisterLogFn = void(*)(LogBindings);
  const auto registerLog =
    reinterpret_cast<RegisterLogFn>(m_host->getDelegate(assemblyPath, typeName, "registerLogBindings"));
  registerLog(LogBindingsProvider::getBindings());

  // Registered before any script can be attached, which is what reports through it.
  using RegisterScriptTickFn = void(*)(ScriptTickBindings);
  const auto registerScriptTick =
    reinterpret_cast<RegisterScriptTickFn>(m_host->getDelegate(assemblyPath, typeName, "registerScriptTickBindings"));
  registerScriptTick(ScriptTickBindingsProvider::getBindings());

  // Hand the managed side the C-ABI bindings it calls back into.
  using RegisterTransformFn = void(*)(TransformBindings);
  const auto registerTransform =
    reinterpret_cast<RegisterTransformFn>(m_host->getDelegate(assemblyPath, typeName, "registerTransformBindings"));
  registerTransform(TransformBindingsProvider::getBindings());

  using RegisterRigidBodyFn = void(*)(RigidBodyBindings);
  const auto registerRigidBody =
    reinterpret_cast<RegisterRigidBodyFn>(m_host->getDelegate(assemblyPath, typeName, "registerRigidBodyBindings"));
  registerRigidBody(RigidBodyBindingsProvider::getBindings());

  using RegisterWorldFn = void(*)(WorldBindings);
  const auto registerWorld =
    reinterpret_cast<RegisterWorldFn>(m_host->getDelegate(assemblyPath, typeName, "registerWorldBindings"));
  registerWorld(WorldBindingsProvider::getBindings());

  // Generic add/remove/query component operations, keyed by the ComponentRegistry's type-name strings.
  using RegisterComponentOpsFn = void(*)(ComponentOpsBindings);
  const auto registerComponentOps =
    reinterpret_cast<RegisterComponentOpsFn>(m_host->getDelegate(assemblyPath, typeName, "registerComponentOpsBindings"));
  registerComponentOps(ComponentOpsBindingsProvider::getBindings());

  // InputUtils reads the networked InputState (ServerApp writes it from the client's inputState
  // messages), since the headless server has no GLFW window of its own.
  using RegisterInputUtilsFn = void(*)(InputUtilsBindings);
  const auto registerInputUtils =
    reinterpret_cast<RegisterInputUtilsFn>(m_host->getDelegate(assemblyPath, typeName, "registerInputUtilsBindings"));
  registerInputUtils(InputUtilsBindingsProvider::getBindings());

  // Read-only camera access (its look direction), so a script can move relative to where the camera faces.
  using RegisterCameraFn = void(*)(CameraBindings);
  const auto registerCamera =
    reinterpret_cast<RegisterCameraFn>(m_host->getDelegate(assemblyPath, typeName, "registerCameraBindings"));
  registerCamera(CameraBindingsProvider::getBindings());

  using RegisterColliderFn = void(*)(ColliderBindings);
  const auto registerCollider =
    reinterpret_cast<RegisterColliderFn>(m_host->getDelegate(assemblyPath, typeName, "registerColliderBindings"));
  registerCollider(ColliderBindingsProvider::getBindings());

  using RegisterModelRendererFn = void(*)(ModelRendererBindings);
  const auto registerModelRenderer =
    reinterpret_cast<RegisterModelRendererFn>(m_host->getDelegate(assemblyPath, typeName, "registerModelRendererBindings"));
  registerModelRenderer(ModelRendererBindingsProvider::getBindings());

  using RegisterLightRendererFn = void(*)(LightRendererBindings);
  const auto registerLightRenderer =
    reinterpret_cast<RegisterLightRendererFn>(m_host->getDelegate(assemblyPath, typeName, "registerLightRendererBindings"));
  registerLightRenderer(LightRendererBindingsProvider::getBindings());

  using RegisterParticleEmitterFn = void(*)(ParticleEmitterBindings);
  const auto registerParticleEmitter =
    reinterpret_cast<RegisterParticleEmitterFn>(m_host->getDelegate(assemblyPath, typeName, "registerParticleEmitterBindings"));
  registerParticleEmitter(ParticleEmitterBindingsProvider::getBindings());

  using RegisterAudioSourceFn = void(*)(AudioSourceBindings);
  const auto registerAudioSource =
    reinterpret_cast<RegisterAudioSourceFn>(m_host->getDelegate(assemblyPath, typeName, "registerAudioSourceBindings"));
  registerAudioSource(AudioSourceBindingsProvider::getBindings());

  using RegisterAudioListenerFn = void(*)(AudioListenerBindings);
  const auto registerAudioListener = reinterpret_cast<RegisterAudioListenerFn>(
    m_host->getDelegate(assemblyPath, typeName, "registerAudioListenerBindings"));
  registerAudioListener(AudioListenerBindingsProvider::getBindings());

  using RegisterEnvironmentFn = void(*)(EnvironmentBindings);
  const auto registerEnvironment = reinterpret_cast<RegisterEnvironmentFn>(
    m_host->getDelegate(assemblyPath, typeName, "registerEnvironmentBindings"));
  registerEnvironment(EnvironmentBindingsProvider::getBindings());

  using RegisterPlayerControllerFn = void(*)(PlayerControllerBindings);
  const auto registerPlayerController =
    reinterpret_cast<RegisterPlayerControllerFn>(m_host->getDelegate(assemblyPath, typeName, "registerPlayerControllerBindings"));
  registerPlayerController(PlayerControllerBindingsProvider::getBindings());

  using RegisterScriptFaultFn = void(*)(ScriptFaultBindings);
  const auto registerScriptFault = reinterpret_cast<RegisterScriptFaultFn>(
    m_host->getDelegate(assemblyPath, typeName, "registerScriptFaultBindings"));
  registerScriptFault(ScriptFaultBindingsProvider::getBindings());

  using RegisterPostProcessingFn = void(*)(PostProcessingBindings);
  const auto registerPostProcessing = reinterpret_cast<RegisterPostProcessingFn>(
    m_host->getDelegate(assemblyPath, typeName, "registerPostProcessingBindings"));
  registerPostProcessing(PostProcessingBindingsProvider::getBindings());

  using RegisterConstantMotionFn = void(*)(ConstantMotionBindings);
  const auto registerConstantMotion = reinterpret_cast<RegisterConstantMotionFn>(
    m_host->getDelegate(assemblyPath, typeName, "registerConstantMotionBindings"));
  registerConstantMotion(ConstantMotionBindingsProvider::getBindings());

  using RegisterAnimatorFn = void(*)(AnimatorBindings);
  const auto registerAnimator = reinterpret_cast<RegisterAnimatorFn>(
    m_host->getDelegate(assemblyPath, typeName, "registerAnimatorBindings"));
  registerAnimator(AnimatorBindingsProvider::getBindings());
}

bool ScriptEngine::reloadScripts() const
{
  if (!m_reload)
  {
    return false;
  }

  Log::info(LogCategory::script, "Hot-reloading scripts...");
  const bool replaced = m_reload();

  if (replaced)
  {
    Log::info(LogCategory::script, "Reload complete.");
  }

  return replaced;
}

ScriptInstanceHandle ScriptEngine::attachScript(const char* uuid,
                                                const char* className) const
{
  return m_attachScript ? m_attachScript(uuid, className) : 0;
}

ScriptInstanceHandle ScriptEngine::attachSceneScript(const char* uuid,
                                                     const char* className) const
{
  return m_attachSceneScript ? m_attachSceneScript(uuid, className) : 0;
}

bool ScriptEngine::previewSceneScript(const char* uuid,
                                      const char* className,
                                      float& time) const
{
  return m_previewSceneScript && m_previewSceneScript(uuid, className, &time);
}

bool ScriptEngine::isHealthy(const char* uuid,
                             const char* className) const
{
  return m_isHealthy && m_isHealthy(uuid, className);
}

void ScriptEngine::detachScript(const char* uuid,
                                const char* className) const
{
  if (m_detachScript)
  {
    m_detachScript(uuid, className);
  }
}

void ScriptEngine::start(const char* uuid,
                         const char* className) const
{
  if (m_start)
  {
    m_start(uuid, className);
  }
}

void ScriptEngine::stop(const char* uuid,
                        const char* className) const
{
  if (m_stop)
  {
    m_stop(uuid, className);
  }
}

bool ScriptEngine::needsTick(const ScriptInstanceHandle handle, const TickNeed need) const
{
  return ScriptTickBindingsProvider::needsTick(handle, need);
}

void ScriptEngine::fixedUpdate(const ScriptInstanceHandle handle,
                               const float dt) const
{
  if (m_fixedUpdate)
  {
    m_fixedUpdate(handle, dt);
  }
}

void ScriptEngine::variableUpdate(const ScriptInstanceHandle handle) const
{
  if (m_variableUpdate)
  {
    m_variableUpdate(handle);
  }
}

void ScriptEngine::onCollision(const char* uuid,
                               const char* className,
                               const char* otherUuid,
                               const int event,
                               const CollisionContact* contact) const
{
  if (!m_onCollision)
  {
    return;
  }

  if (!contact)
  {
    m_onCollision(uuid, className, otherUuid, event, nullptr);
    return;
  }

  const NativeContact native{
    .point = { contact->point.x, contact->point.y, contact->point.z },
    .normal = { contact->normal.x, contact->normal.y, contact->normal.z },
    .impulse = { contact->impulse.x, contact->impulse.y, contact->impulse.z },
    .relativeSpeed = contact->relativeSpeed,
    .pointCount = static_cast<std::int32_t>(contact->points.size()),
    .points = contact->points.empty() ? nullptr : &contact->points.front().x
  };
  m_onCollision(uuid, className, otherUuid, event, &native);
}

void ScriptEngine::onAnimationFinished(const char* uuid, const char* className, const char* clipName) const
{
  if (m_onAnimationFinished)
  {
    m_onAnimationFinished(uuid, className, clipName);
  }
}

void ScriptEngine::onSceneEvent(const char* sceneUuid,
                                const char* className,
                                const int event,
                                const char* objectUuid,
                                const int slot) const
{
  if (m_onSceneEvent)
  {
    m_onSceneEvent(sceneUuid, className, event, objectUuid, slot);
  }
}

std::optional<std::vector<ScriptClassInfo>> ScriptEngine::scriptClassNames() const
{
  if (!m_getScriptClassNames)
  {
    return std::nullopt;
  }

  char* raw = m_getScriptClassNames();
  if (!raw)
  {
    return std::nullopt;
  }

  const std::string joined(raw);
  if (m_freeString)
  {
    m_freeString(raw);
  }

  return parseScriptClassList(joined);
}

std::string ScriptEngine::getExposedFields(const char* uuid,
                                           const char* className) const
{
  if (!m_getExposedFields)
  {
    return "[]";
  }

  char* raw = m_getExposedFields(uuid, className);
  if (!raw)
  {
    return "[]";
  }

  std::string result(raw);
  if (m_freeString)
  {
    m_freeString(raw);
  }

  return result;
}

float ScriptEngine::getFieldFloat(const char* uuid,
                                  const char* className,
                                  const char* fieldName) const
{
  return m_getFieldFloat ? m_getFieldFloat(uuid, className, fieldName) : 0.0f;
}

int ScriptEngine::getFieldInt(const char* uuid,
                              const char* className,
                              const char* fieldName) const
{
  return m_getFieldInt ? m_getFieldInt(uuid, className, fieldName) : 0;
}

bool ScriptEngine::getFieldBool(const char* uuid,
                                const char* className,
                                const char* fieldName) const
{
  return m_getFieldBool ? m_getFieldBool(uuid, className, fieldName) : false;
}

std::string ScriptEngine::getFieldString(const char* uuid,
                                         const char* className,
                                         const char* fieldName) const
{
  return readText(m_getFieldString, uuid, className, fieldName);
}

std::string ScriptEngine::getFieldJson(const char* uuid,
                                       const char* className,
                                       const char* fieldName) const
{
  return readText(m_getFieldJson, uuid, className, fieldName);
}

std::string ScriptEngine::readText(const GetFieldStringFn read,
                                   const char* uuid,
                                   const char* className,
                                   const char* fieldName) const
{
  if (!read)
  {
    return {};
  }

  char* raw = read(uuid, className, fieldName);
  if (!raw)
  {
    return {};
  }

  std::string result(raw);
  if (m_freeString)
  {
    m_freeString(raw);
  }

  return result;
}

void ScriptEngine::getFieldVector3(const char* uuid,
                                   const char* className,
                                   const char* fieldName,
                                   float& x, float& y, float& z) const
{
  if (m_getFieldVector3)
  {
    m_getFieldVector3(uuid, className, fieldName, &x, &y, &z);
  }
}

void ScriptEngine::setFieldFloat(const char* uuid,
                                 const char* className,
                                 const char* fieldName,
                                 const float value) const
{
  if (m_setFieldFloat)
  {
    m_setFieldFloat(uuid, className, fieldName, value);
  }
}

void ScriptEngine::setFieldInt(const char* uuid,
                               const char* className,
                               const char* fieldName,
                               const int value) const
{
  if (m_setFieldInt)
  {
    m_setFieldInt(uuid, className, fieldName, value);
  }
}

void ScriptEngine::setFieldBool(const char* uuid,
                                const char* className,
                                const char* fieldName,
                                const bool value) const
{
  if (m_setFieldBool)
  {
    m_setFieldBool(uuid, className, fieldName, value);
  }
}

void ScriptEngine::setFieldString(const char* uuid,
                                  const char* className,
                                  const char* fieldName,
                                  const char* value) const
{
  if (m_setFieldString)
  {
    m_setFieldString(uuid, className, fieldName, value);
  }
}

void ScriptEngine::setFieldVector3(const char* uuid,
                                   const char* className,
                                   const char* fieldName,
                                   const float x, const float y, const float z) const
{
  if (m_setFieldVector3)
  {
    m_setFieldVector3(uuid, className, fieldName, x, y, z);
  }
}

void ScriptEngine::setFieldJson(const char* uuid,
                                const char* className,
                                const char* fieldName,
                                const char* json) const
{
  if (m_setFieldJson)
  {
    m_setFieldJson(uuid, className, fieldName, json);
  }
}

void ScriptEngine::setSavedFieldJson(const char* uuid,
                                     const char* className,
                                     const char* fieldName,
                                     const char* json) const
{
  if (m_setSavedFieldJson)
  {
    m_setSavedFieldJson(uuid, className, fieldName, json);
  }
}
