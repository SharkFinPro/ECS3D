# AGENTS.md - tests

Agents load this file when they read a file in `source/tests/`. It holds what a change here must keep. The full notes
are in [docs/architecture/testing.md](../../docs/architecture/testing.md).

- A test that steps a whole scene or body simulation for seconds, or generates the Terrain Basin tiles, goes in
  `integration/` (`ECS3DIntegrationTests`); any other goes here (`ECS3DTests`). A pull request's Debug rows run only
  the latter. Keep a GoogleTest suite name in one of the two executables.
- The tests stay headless: no window or GPU. Only `integration/ScriptedPlayersTest.cpp` starts a server, with
  `ECS3DTestPlayer` processes (`player/`).
- `ECS3DTestSupport` links `ECS3DData`, `ECS3DSim`,
  `ECS3DSettings`, `ECS3DProfile`, `ECS3DAudio`, `ECS3DNetProtocol`, `ECS3DClrHelp` and the `*Core` libraries of net,
  scripting, server, render and editor. Add a headless source to its core library. Only ImGui core, the editor sources
  that need it, `Gizmo.cpp` and a few engine files compile straight into the tests; `CMakeLists.txt` says why.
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
