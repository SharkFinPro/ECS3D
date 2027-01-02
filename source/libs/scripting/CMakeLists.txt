project(ECS3DScripting)

# Everything but the CLR-backed ScriptEngine, so the test suite links it without a runtime.
add_library(ECS3DScriptingCore
  ScriptSystem.cpp
  ScriptSystem.h
  ScriptRuntime.h
  ScriptDirectories.h
  AttachedScripts.cpp
  AttachedScripts.h
  UnresolvedScripts.cpp
  UnresolvedScripts.h
  ScriptFieldEdit.cpp
  ScriptFieldEdit.h
  ScriptTimes.cpp
  ScriptTimes.h
  SceneObjectDiff.h
  ScenePreview.cpp
  ScenePreview.h
  bindings/BindingContext.cpp
  bindings/BindingContext.h
  bindings/BindingCoverage.h
  bindings/ObjectHandles.cpp
  bindings/ObjectHandles.h
  bindings/TransformBindings.cpp
  bindings/TransformBindings.h
  bindings/RigidBodyBindings.cpp
  bindings/RigidBodyBindings.h
  bindings/InputUtilsBindings.cpp
  bindings/InputUtilsBindings.h
  bindings/WorldBindings.cpp
  bindings/WorldBindings.h
  bindings/WorldHierarchyBindings.cpp
  bindings/WorldQueryBindings.cpp
  bindings/WorldSceneBindings.cpp
  bindings/ComponentOpsBindings.cpp
  bindings/ComponentOpsBindings.h
  bindings/CameraBindings.cpp
  bindings/CameraBindings.h
  bindings/ColliderBindings.cpp
  bindings/ColliderBindings.h
  bindings/ColliderLookup.h
  bindings/ColliderMaterialBindings.cpp
  bindings/ColliderStaticMeshBindings.cpp
  bindings/ModelRendererBindings.cpp
  bindings/ModelRendererBindings.h
  bindings/LightRendererBindings.cpp
  bindings/LightRendererBindings.h
  bindings/ParticleEmitterBindings.cpp
  bindings/ParticleEmitterBindings.h
  bindings/AudioSourceBindings.cpp
  bindings/AudioSourceBindings.h
  bindings/AudioListenerBindings.cpp
  bindings/AudioListenerBindings.h
  bindings/EnvironmentBindings.cpp
  bindings/EnvironmentBindings.h
  bindings/PostProcessingBindings.cpp
  bindings/PostProcessingBindings.h
  bindings/AnimatorBindings.cpp
  bindings/AnimatorBindings.h
  bindings/ConstantMotionBindings.cpp
  bindings/ConstantMotionBindings.h
  bindings/PlayerControllerBindings.cpp
  bindings/PlayerControllerBindings.h
  bindings/LogBindings.cpp
  bindings/LogBindings.h
  bindings/ScriptFaultBindings.cpp
  bindings/ScriptFaultBindings.h
  bindings/ScriptTickBindings.cpp
  bindings/ScriptTickBindings.h
  bindings/InputState.cpp
  bindings/InputState.h
)

target_include_directories(ECS3DScriptingCore PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${CMAKE_CURRENT_SOURCE_DIR}/bindings
)

target_link_libraries(ECS3DScriptingCore PUBLIC
  ECS3DData
  ECS3DLog
)

add_library(${PROJECT_NAME}
  ScriptEngine.cpp
  ScriptEngineFactory.cpp
  ScriptEngineFactory.h
  ScriptEngine.h
)

target_link_libraries(${PROJECT_NAME} PUBLIC
  ECS3DScriptingCore
  ECS3DClrHost
)

# The InputUtils binding reads the networked InputState (the headless server has no GLFW window):
# the client/editor sends the pressed keys, ServerApp writes them into InputState, and
# InputUtilsBindings reads them back.

# Build + deploy the C# ScriptBridge assembly (gameplay).
ecs3d_add_managed_assembly(${PROJECT_NAME}
  "${CMAKE_CURRENT_SOURCE_DIR}/ScriptBridge"
  "scripts/ScriptBridge"
  "ScriptBridge"
)

# Copy the user scripts next to the executable so the bridge can compile them at runtime (the bridge's
# init scans scripts/UserScripts).
add_custom_target(ECS3DUserScripts ALL
  COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${CMAKE_CURRENT_SOURCE_DIR}/UserScripts"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/scripts/UserScripts"
  COMMENT "Copying UserScripts next to the executable"
  VERBATIM
)
add_dependencies(${PROJECT_NAME} ECS3DUserScripts)
