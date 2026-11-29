# Build

The root `AGENTS.md` summarizes this topic and links here. Read this file before changing the code it describes,
and update it in the same change when that behavior moves.

## Top-level configuration

Top-level config: C++23, `bin/` output (executables and shared libraries) when top-level, `compile_commands.json`, `include(CTest)`, the
`ECS3D_SANITIZE`, `ECS3D_COVERAGE` and `ECS3D_PROFILE` options, `CMAKE_CXX_SCAN_FOR_MODULES` off by default,
MSVC (the Microsoft Visual C++ compiler) export-all-symbols. `compile_commands.json` is exported by default for the
Ninja and Makefile generators, and an explicit false value such as `-DCMAKE_EXPORT_COMPILE_COMMANDS=OFF` opts out. Then `add_subdirectory(source)`.

`ECS3D_PROFILER_SCOPES` (default ON, defined by `ECS3DProfile`) compiles the `ECS3D_PROFILE_SCOPE` timers in; it is
separate from `ECS3D_PROFILE`, which only sets flags for external profilers. `ECS3D_PROFILE` also defaults
`VKE_SHADER_DEBUG_INFO` to ON (a cache default set before VulkanEngine is fetched), so shaders carry source and line
info for GPU profilers.

Module scanning is off (`CMAKE_CXX_SCAN_FOR_MODULES`, root `CMakeLists.txt`). Nothing uses C++20
modules, and on MSVC the scan cost about an eighth of a clean build.

## Versioning

The repo-root `VERSION` file is the engine's single version source. Root CMake reads it for `project(VERSION)`, and the
launcher's `Version.props` (also imported by the managed test project) reads it for the .NET `Version`. Bump it there. The value must be dotted numeric (one to four parts, such as
`1.2.3`), because CMake's `project(VERSION)` accepts nothing else; root CMake fails the configure otherwise.

## Managed assemblies

dotnet 10 (the C# runtime and SDK) is required for the managed assemblies. `ecs3d_add_managed_assembly()` (in
`clrHost/cmake/ECS3DManaged.cmake`) `dotnet publish`es a C# class lib next to the executables and
writes its `runtimeconfig.json`; `ecs3d_deploy_clr_runtime()` copies `nethost.dll` beside each exe.
`FindDotnet.cmake` warms up the SDK's one-time first-run configuration once at configure time (a
single-threaded step that runs before any target's publish is scheduled), so no build-time `dotnet
publish` races through it; the two engine managed assembly targets additionally depend on each other
so they publish one at a time, while the launcher (`source/apps/launcher`) publishes independently.

Managed assemblies deployed at build time: `ScriptBridge` → `bin/scripts/ScriptBridge`,
`ECS3DNetTransport` → `bin/net/Transport`, user scripts → `bin/scripts/UserScripts`. All apps boot the
CLR (Common Language Runtime) from the same runtime; the server loads `ScriptBridge` on top.

Every C# project's `Directory.Build.props` adds its own local `obj/` and `bin/` to `DefaultItemExcludes`.
Visual Studio's CMake "Open Folder" mode also loads each `.csproj` into its C# project system and runs a
design-time build without `BuildRoot`, which writes generated `*AssemblyInfo.cs` into the source tree. The
relocated CMake publish would otherwise compile those a second time and fail with CS0579.

## UTF-8 code page (Windows)

Windows converts a narrow `char** argv` with the system ANSI code page, which turns a path outside that code page
(Cyrillic or CJK under cp1252) into `?` before `main` runs. Every C++ executable and `ECS3DTests` therefore embeds
`source/apps/Utf8.manifest`, which declares `<activeCodePage>UTF-8</activeCodePage>` (Windows 10 1903 or newer).
`ecs3d_add_utf8_manifest()` (`source/apps/Utf8Manifest.cmake`) adds it: MSVC's linker merges the `.manifest` source into
the manifest it generates, so the result is one manifest; other Windows toolchains embed it as a resource. With it, argv,
`std::filesystem::path(std::string)`, `path::string()` and the CRT's narrow file APIs carry UTF-8 as on Linux and
macOS, and the apps stay on `main`. Windows 10 1903 is the floor for non-Latin paths: older Windows ignores
`activeCodePage`, and `ServerProcess` widens its arguments with `CP_UTF8`, so the paths would be misread. Code that widens a narrow string for a Windows API (`ServerProcess`,
`ManagedHost`) uses `CP_UTF8` explicitly. `NonLatinProjectPathTest` checks the code page and loads a project from
Cyrillic and CJK folders.

## Precompiled headers

Precompiled headers (PCH) are set up in one block at the end of `source/CMakeLists.txt`: each
multi-file ECS3D target gets its own PCH of the most-included standard and third-party headers.
Targets differ in compile definitions (VulkanEngine adds the `GLM_FORCE_*`/`VULKAN_HPP_*` set), so
they do not share one. `windows.h` and GLFW stay out, since four files define macros before including
them. A new multi-file target adds itself to that block. Turning the `ECS3D_PRECOMPILED_HEADERS`
option off disables it. The `ecs3d-sanitize` preset does, so a local sanitize build catches a missing include in the
libraries the test suite builds; the nightly clang sanitize row makes the same check. **Still
include what you use** - the PCH is not a substitute.

## CLR host helpers

`ECS3DClrHost` — `ManagedHost` boots CoreCLR and hands out managed statics as native fn ptrs. Owns the CMake
helpers (`cmake/ECS3DManaged.cmake`, `FindDotnet.cmake`, `loadCS.cmake`).

## Templates

Shipped project templates and samples, one folder each (`project.ecs3d`, `assets/`, `scripts/`, `template.json`,
`thumbnail.png`). Its `README.md` documents the manifest, the uuid rules and the ground-tile convention. Copied
to `<runtime output dir>/templates/` at configure time (`apps/server/CMakeLists.txt`, beside `defaultAssets`).
`TemplateValidationTest` checks every folder here.

## Generated default assets

Python generator, using only the standard library, for the generated default models and textures in
`source/apps/server/defaultAssets/`. Its output is committed, so builds do not run it; the README records the
ground-tile convention. `library.py` holds the convex shape library's vertex formulas, a small convex hull and
the flat-shaded models.

## Continuous integration

`cmake-multi-platform.yml` — on every pull request and push to `main`, builds Debug on Windows (MSVC), Linux
(gcc+clang) and macOS (clang) with the Vulkan SDK, plus Release on Linux clang (the fastest Release row), then runs
the suite through the `check` target.

`nightly.yml` — calls that workflow once a day (09:00 UTC) and on manual dispatch with `full: true`, which adds
Release on the other three toolchains, `ecs3d-sanitize` on Linux gcc and clang (the gcc row turns precompiled headers
back on, since it is the slowest job and the clang row still catches a missing include), and one row on
ubuntu-24.04 with gcc-14 that runs `ecs3d-coverage` and uploads a gcovr/cobertura `coverage-report` artifact (the
report needs GCC 14's gcov: gcovr reads gcov's JSON, which keeps every template instantiation, only at that
version, and the text output older gcov writes drops some). To run the full matrix on a branch before merging,
dispatch `nightly.yml` against it. A newer push to a pull request cancels that pull request's previous run.
