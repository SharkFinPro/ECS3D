# AGENTS.md - tests

Agents load this file when they read a file in `source/tests/`. It holds what a change here must keep. The full notes
are in [docs/architecture/testing.md](../../docs/architecture/testing.md).

- A test that steps a whole scene or body simulation for seconds, or generates a whole built-in terrain, goes in
  `integration/` (`ECS3DIntegrationTests`); any other goes here (`ECS3DTests`). A pull request's Debug rows run only
  the latter. Keep a GoogleTest suite name in one of the two executables.
- The tests stay headless: no window, GPU or server. `ECS3DTestSupport` links `ECS3DData`, `ECS3DSim`,
  `ECS3DSettings`, `ECS3DProfile`, `ECS3DAudio`, `ECS3DNetProtocol` and the CLR-free `ECS3DNetCore`,
  `ECS3DScriptingCore`, `ECS3DServerCore` and `ECS3DClrHelp`; add a CLR-free net, scripting or server source to its
  core library. Some render and editor sources compile straight into the tests because they need no Vulkan (ImGui core
  and `ObjectGUIManager.cpp` are the one ImGui exception).
- Add each new test file to the `add_executable` source list in its executable's `CMakeLists.txt`. A file left out
  compiles nothing and adds no coverage.
- Build a scene through `fixtures::Scene` and the helpers in `TestScene.h` instead of repeating the setup.
- Compare a `glm::vec3` that came out of matrix math with the tolerance helpers, not exactly.
- `Object::serialize` fills `"components"` from an unordered map. Sort the components before comparing whole json.
- Give an assertion that only checks absence a positive control in the same test, so a subsystem that stopped working
  cannot pass it.
- Managed tests live in `managed/` and have their own `AGENTS.md`.
- Template fixtures live in `fixtures/templates/`, and `TemplateValidation.h` is the validator
  `TemplateValidationTest` runs over every shipped template.
