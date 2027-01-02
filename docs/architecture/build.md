# Build

The root `AGENTS.md` summarizes this topic and links here. Read this file before changing the code it describes,
and update it in the same change when that behavior moves.

## Top-level configuration

Top-level config: C++23, `bin/` output (executables and shared libraries) when top-level, `compile_commands.json`, `include(CTest)`, the
`ECS3D_SANITIZE`, `ECS3D_COVERAGE`, `ECS3D_PROFILE` and `ECS3D_USE_VCPKG` options, `CMAKE_CXX_SCAN_FOR_MODULES` off by default,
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

## Dependencies and vcpkg

Every dependency is declared with `FetchContent` and builds from source by default. When vcpkg is available, the same
packages are installed from it instead, which is much faster once its binary cache is warm. `FetchContent` stays as the
fallback, both for a package vcpkg does not provide and when vcpkg fails.

**Enabling it.** Set `VCPKG_ROOT` to a vcpkg checkout and configure a fresh build directory. The choice is cached with
the toolchain, so `-DECS3D_USE_VCPKG=OFF` on an existing build directory changes nothing; use a new one. Only when
ECS3D is the top-level project and no toolchain was passed does the root `CMakeLists.txt` include `cmake/Vcpkg.cmake`
before `project()`. That module runs `vcpkg install` for the root `vcpkg.json` manifest itself (bootstrapping vcpkg if
needed) and sets vcpkg's toolchain file, with `VCPKG_MANIFEST_INSTALL` off, only if the install succeeded. A failed
install, or an unknown host triplet, prints a warning with the log location (`vcpkg-manifest-install.log` in the build
directory) and sets no toolchain, so every package comes from `FetchContent`. A successful install leaves a stamp in the
build directory, so a reconfigure with nothing changed does not run vcpkg again.

`ECS3D_VCPKG_REQUIRED` (default OFF) turns those fallbacks into errors: a failed install, an unknown triplet, or a
missing `VCPKG_ROOT` stops the configure instead. CI sets it on the vcpkg rows, so a broken vcpkg path cannot pass by
building from source. It does not apply when you pass your own toolchain (`-DCMAKE_TOOLCHAIN_FILE` or a preset),
because that bypasses this module.

Independently of the option, a build directory that already uses vcpkg's toolchain cannot fall back, since the cached
toolchain would keep resolving packages against a stale `vcpkg_installed`. A failed reinstall, an unset
`VCPKG_ROOT` or an unknown triplet there is an error: fix the problem, or configure a fresh build directory, with
`-DECS3D_USE_VCPKG=OFF` if you do not want vcpkg.

**Triplets.** The root picks a triplet only when it sets the toolchain: `<arch>-windows`, `<arch>-linux-dynamic` or
`<arch>-osx-dynamic`. It reads the architecture from the compiler environment on Windows and from `uname -m` elsewhere,
because `CMAKE_HOST_SYSTEM_PROCESSOR` is empty before `project()`. `VCPKG_TARGET_TRIPLET` and then
`VCPKG_DEFAULT_TRIPLET` win. VulkanEngine builds its dependencies as shared libraries and the apps call glfw directly,
so there must be exactly one shared glfw. That is why Linux and macOS use dynamic triplets: vcpkg's defaults there are
static, and so are those of a toolchain you pass yourself. On Windows vcpkg copies the DLLs next to each executable.
Elsewhere the root appends `vcpkg_installed/<triplet>/lib` to the build and install RPATH under vcpkg, after `$ORIGIN`,
so the executables in `bin/` find the libraries there and a library copied next to them wins.

`cmake/vcpkg-triplets/` holds release-only overlay triplets that CI uses (see below). They suit Release builds only: a
Debug build on Windows needs the full triplet, whose debug libraries match the debug C runtime. To use one locally, pass
`-DVCPKG_OVERLAY_TRIPLETS=<repo>/cmake/vcpkg-triplets` and `-DVCPKG_TARGET_TRIPLET=<name>-release`.

**How a package is chosen.** Under vcpkg's toolchain each `FetchContent_Declare` carries `FIND_PACKAGE_ARGS`, so
`find_package` runs first and the fetch is the fallback. Without the toolchain no lookup happens, so a system or
Homebrew copy is never picked up. A package is also not looked up where the manifest does not list it, so a system copy
cannot stand in there. Configure prints one line per package: `fetched with FetchContent` or `found with find_package`.

| Package | Source under vcpkg | Why |
|---------|--------------------|-----|
| nlohmann/json, glm, stduuid, GoogleTest | vcpkg | Declared in `libs/CMakeLists.txt` and `tests/CMakeLists.txt`. |
| miniaudio | vcpkg | The port is the header alone, found by `libs/audio/cmake/Findminiaudio.cmake`. A fetch builds none of its targets. |
| nativefiledialog-extended | vcpkg on Windows and macOS, FetchContent on Linux | The FetchContent build uses GTK, but the vcpkg port uses the xdg portal through dbus. |
| glfw | vcpkg on Windows and macOS, FetchContent on Linux | The manifest lists glfw3 for `!linux`; the vcpkg port builds X11 only, where the fetched build has X11 and Wayland. |
| assimp, freetype, meshoptimizer | vcpkg | Declared by VulkanEngine's `External.cmake`. Its glm declare is ignored, since ECS3D's is made available first. |
| imgui | vcpkg on Windows and macOS, FetchContent on Linux | The manifest lists imgui for `!linux`, as for glfw, whose backend it builds against. VulkanEngine compiles the Vulkan backend itself from the same tag. The test suite reads the source directory of whichever fetch it finds. |
| stb | vcpkg, FetchContent as the fallback | Header-only, but listed so CI restores a small cached package instead of cloning stb's full history. VulkanEngine looks it up itself (a find module), versioned by date. The test suite reads the include directory from `VKE_STB_INCLUDE_DIR`, which VulkanEngine sets either way. |
| VulkanEngine | FetchContent | VulkanEngine is not packaged. It is pinned to a commit of its `main`. |

The vcpkg ports are not identical to the fetched builds. The assimp port builds every importer and exporter where the
fetched build has only glTF and OBJ, so treat the vcpkg build as a superset.

vcpkg reads only the top-level manifest, so `vcpkg.json` also lists the packages VulkanEngine needs. Its `overrides`
pin each package to the version the FetchContent tag names, and `builtin-baseline` fixes the port tree. The imgui tag
ends in `-docking`, which the version check ignores: the port's `docking-experimental` feature builds the same source.

An override may carry a `port-version` when a package's first port revision does not build; none does now. The
renderer's build note explains each pin. The version check compares the `version` field only.

**Keeping them in step.** Change a tag and its manifest override together. The `ECS3DVcpkgManifest` test
(`source/tests/cmake/VcpkgManifestTest.cmake`) fails when an override differs from a tag in `libs/CMakeLists.txt`,
`tests/CMakeLists.txt` or VulkanEngine's `External.cmake`, when a dependency has no override, and when a declare with
find arguments and a manifest dependency do not pair up. It also compares `vcpkg.json` with VulkanEngine's own manifest:
every renderer dependency must be present with the same platform, default-features and features, the baseline must
match, and every renderer override must match in version and port-version. VulkanEngine is fetched at
the commit `libs/CMakeLists.txt` pins (a hash of its `main`, not `main` itself), so a new renderer commit reaches a
build only by bumping that hash, and the bump fails `ECS3DVcpkgManifest` if the renderer's manifest changed until
ECS3D's `vcpkg.json` follows. Change the hash and the manifest together; a changed hash makes FetchContent refetch on
the next configure, with no `_deps` to delete. A new
dependency needs a name mapping in that script. Bumping the baseline can change what a package's other dependencies resolve to, so rebuild
afterwards.

**CI.** The Debug and Release rows clone vcpkg in full at the manifest's baseline (a shallow clone lacks the history
the overrides need, and a blobless one fetches it lazily during configure) and bootstrap it. The clone itself is not
cached, only vcpkg's binary cache. The newest cache for the operating system is restored, whatever the compiler or build
type, since ports build with the platform's default compiler. A step right after a successful configure saves a new one
when the hash of the cached file names changed, so a red build or test still leaves a warm cache. The rows use the
release-only overlay triplets, except Windows Debug, whose debug runtime needs the debug libraries. On Linux and macOS
a Debug build links release shared libraries without trouble, so one cache serves both. The Sanitize and Coverage rows
pass `-DECS3D_USE_VCPKG=OFF`, so their dependencies build with the same instrumentation and CI keeps exercising the
`FetchContent` path.

## Managed assemblies

dotnet 10 (the C# runtime and SDK) is required for the managed assemblies. `ecs3d_add_managed_assembly()` (in
`clrHost/cmake/ECS3DManaged.cmake`) `dotnet publish`es a C# class lib next to the executables and
writes its `runtimeconfig.json`; `ecs3d_deploy_clr_runtime()` copies `nethost.dll` beside each exe.
`FindDotnet.cmake` warms up the SDK's one-time first-run configuration once at configure time (a
single-threaded step that runs before any target's publish is scheduled), so no build-time `dotnet
publish` races through it; the two engine managed assembly targets additionally depend on each other
so they publish one at a time, while the launcher (`source/apps/launcher`) publishes independently.

`ECS3D_DOTNET_MAJOR` (in `DotnetVersion.cmake`) is the major version written into each `runtimeconfig.json` and named
in the error a player without that runtime gets. `FindDotnet.cmake` stops the configure when the SDK that
`dotnet --version` picks (which follows `global.json`) or every installed runtime is older, and the
`ECS3DDotnetVersion` test covers that. The launcher's csproj and each one under `libs/` set their own
`TargetFramework`, and `DotnetRuntimeHelpTest` fails when one disagrees.

Managed assemblies deployed at build time: `ScriptBridge` → `bin/scripts/ScriptBridge`,
`ECS3DNetTransport` → `bin/net/Transport`, user scripts → `bin/scripts/UserScripts`. All apps boot the
CLR (Common Language Runtime) from the same runtime; the server loads `ScriptBridge` on top.

Every C# project's `Directory.Build.props` adds its own local `obj/` and `bin/` to `DefaultItemExcludes`.
Visual Studio's CMake "Open Folder" mode also loads each `.csproj` into its C# project system and runs a
design-time build without `BuildRoot`, which writes generated `*AssemblyInfo.cs` into the source tree. The
relocated CMake publish would otherwise compile those a second time and fail with CS0579.

## UTF-8 code page (Windows)

Windows converts a narrow `char** argv` with the system ANSI code page, which turns a path outside that code page
(Cyrillic or CJK under cp1252) into `?` before `main` runs. Every C++ app and test executable therefore embeds
`source/apps/Utf8.manifest`, which declares `<activeCodePage>UTF-8</activeCodePage>` (Windows 10 1903 or newer).
`ecs3d_add_utf8_manifest()` (`source/apps/Utf8Manifest.cmake`) adds it: MSVC's linker merges the `.manifest` source into
the manifest it generates, so the result is one manifest; other Windows toolchains embed it as a resource. With it, argv,
`std::filesystem::path(std::string)`, `path::string()` and the CRT's narrow file APIs carry UTF-8 as on Linux and
macOS, and the apps stay on `main`. Windows 10 1903 is the floor for non-Latin paths: older Windows ignores
`activeCodePage`, and `ServerProcess` widens its arguments with `CP_UTF8`, so the paths would be misread. Code that widens a narrow string for a Windows API (`ServerProcess`,
`ManagedHost`) uses `CP_UTF8` explicitly. `NonLatinProjectPathTest` checks the code page and loads a project from
Cyrillic and CJK folders.

**Version resource.** `ecs3d_add_version_info()` (`source/apps/VersionInfo.cmake`) gives ECS3DServer, ECS3DClient and
ECS3DEditor a Win32 VERSIONINFO resource from `VersionInfo.rc.in`: company, product, description and file name, with
the version taken from the root `VERSION` file (the launcher's csproj sets the same fields). Inert off Windows.

## Precompiled headers

Precompiled headers (PCH) are set up in one block at the end of `source/CMakeLists.txt`: each
multi-file ECS3D target gets its own PCH of the most-included standard and third-party headers.
Targets differ in compile definitions (VulkanEngine adds the `GLM_FORCE_*`/`VULKAN_HPP_*` set), so
they do not share one. `windows.h` and GLFW stay out, since four files define macros before including
them. A new multi-file target adds itself to that block. Turning the `ECS3D_PRECOMPILED_HEADERS`
option off disables it. The `ecs3d-sanitize` preset does, so a local sanitize build catches a missing include in the
libraries the tests build; the nightly clang sanitize row makes the same check. **Still
include what you use** - the PCH is not a substitute.

## CLR host helpers

`ECS3DClrHost` — `ManagedHost` boots CoreCLR and hands out managed statics as native fn ptrs. Owns the CMake
helpers (`cmake/ECS3DManaged.cmake`, `DotnetVersion.cmake`, `FindDotnet.cmake`, `loadCS.cmake`).

## Templates

Shipped project templates and samples, one folder each (`project.ecs3d`, `assets/`, `scripts/`, `template.json`,
`thumbnail.png`). Its `README.md` documents the manifest, the uuid rules and the ground-tile convention. Copied
to `<runtime output dir>/templates/` at configure time (`apps/server/CMakeLists.txt`, beside `defaultAssets`).
`TemplateValidationTest` checks every folder here.

## Generated default assets

Python generator, using only the standard library, for the generated default models and textures in
`source/apps/server/defaultAssets/`. Its output is committed, so builds do not run it; the README records the
ground-tile convention. `library.py` holds the convex shape library's vertex formulas, a small convex hull and
the flat-shaded models. `tools/sounds` does the same for the default sounds in `defaultAssets/audio/`.

## Continuous integration

`cmake-multi-platform.yml` — on every pull request and push to `main`, builds Debug on Windows (MSVC) and Linux
(gcc+clang) with the Vulkan SDK, plus Release on Linux clang (the fastest Release row), then runs
the tests through the `check` target. Only the Release row configures `ECS3D_INTEGRATION_TESTS`, so the Debug rows
neither compile nor run `ECS3DIntegrationTests` and do not run the managed tests (see
[testing.md](testing.md#unit-and-integration-tests)), and every pull request still runs both once. Its Debug and Release rows resolve dependencies through vcpkg (see
[Dependencies and vcpkg](#dependencies-and-vcpkg)).

That set compiles through ccache, which the Windows row downloads at a pinned version because it needs the MSVC
precompiled header support of 4.14.4. Every run restores the newest cache for its compiler and build
type, and only a push to `main` saves one, so a pull request recompiles what differs from `main`. "Report the compiler
cache" in the job log shows the hit rate. A change to a header in a precompiled header recompiles everything that uses
it. The Debug rows also build without debug information, which nothing in CI reads; asserts are unaffected.

`nightly.yml` — calls that workflow once a day (07:17 UTC, though GitHub often starts it hours late) and on manual
dispatch with `full: true`, which runs the integration tests in every row and adds
Release on the other two toolchains, `ecs3d-sanitize` on Linux gcc and clang (the gcc row turns precompiled headers
back on, since it is the slowest job and the clang row still catches a missing include), and one row on
ubuntu-24.04 with gcc-14 that runs `ecs3d-coverage` and uploads a gcovr/cobertura `coverage-report` artifact (the
report needs GCC 14's gcov: gcovr reads gcov's JSON, which keeps every template instantiation, only at that
version, and the text output older gcov writes drops some). To run the full matrix on a branch before merging,
dispatch `nightly.yml` against it. A newer push to a pull request cancels that pull request's previous run. After
the matrix it publishes the nightly prerelease described below. A `release-tools` job in the other workflow runs the
unit tests of `tools/release/release.py` on every pull request.

### Nightly releases

With `package_version` set, which only `nightly.yml` does, the Release rows of Windows MSVC and Linux gcc also
package `bin/` through `tools/release/release.py`, smoke test the package and upload it as an artifact.
The packages add what a copied `bin/` lacks: the vcpkg shared libraries on Linux and macOS, the Vulkan loader on
macOS, the app-local C runtime on Windows (required), and a `build.json` naming the exact build. The package step
runs right after the build, before the tests, so test output never reaches an archive; the upload follows the
tests. The macOS build RPATH includes `@executable_path`, as Linux includes `$ORIGIN`, so the libraries beside the
executables are found.

- **Version:** the root `VERSION` plus `+nightly.<date>.<run>`. It is build metadata so that the launcher, which drops
  a `+` suffix, still sees the core version when it checks a template's `minEngineVersion`; a `-nightly`
  pre-release would sort below it. The tag is `nightly-<date>.<run>`, and asset names use the tag, never the `+`.
- **Smoke test:** on Linux the build directory is renamed first, so the absolute build RPATHs and the vcpkg
  tree are gone, as on a user's machine. The Windows directory is not renamed: it has no such RPATHs, and a lingering
  build process can hold it open. The extracted package is checked with `ldd` (Linux) or `otool -L` (macOS) for
  dependencies it does not carry, then must start `ECS3DServer` and have it report its port. The GUI apps are not
  launched, because the runners have no display.
- **Publishing:** the `release` job runs only on `main`, even when an unrelated row such as sanitize or coverage
  failed, because each package was built after its own row's tests passed. `manifest` fails unless both
  packages exist, so a partial release is never published. The release carries the two archives, `manifest.json`
  and `SHA256SUMS`; it is a prerelease, and the job keeps the newest 14 `nightly-*` releases, deleting older ones
  with their tags. A dispatch on another branch builds and tests the packages but publishes nothing.
- **Manifest:** `manifest.json` names the version, tag and commit beside each archive's url, sha256 and size, so a
  build can be checked without downloading it, and it is the contract a future updater reads. The schema, the naming
  rules and the runtime prerequisites are in [tools/release/README.md](../../tools/release/README.md).
- **Updater:** the launcher checks this feed, downloads and swaps the whole package, and restarts into it; see
  `source/apps/launcher/AGENTS.md`. The editor, client and server never check.
