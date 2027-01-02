# Tests

The root `AGENTS.md` summarizes this topic and links here. Read this file before changing the code it describes,
and update it in the same change when that behavior moves.

## Fixtures

Test fixtures live in `source/tests/TestScene.h` (namespace `fixtures`). `fixtures::Scene`
opens an `ObjectManager` over a `ComponentRegistry`, registering the data components in it unless the
`Components::none` constructor argument says otherwise - the setup every suite used to repeat - and the
free functions beside it add objects, colliders and rigid bodies, and compare `glm::vec3` with a
tolerance and a trace. Derive from `fixtures::Scene` to hang extra members off a scene. Only
`addObject`/`addChildObject` are reachable unqualified, by ADL (argument-dependent lookup) through their `Scene` argument;
everything else takes arguments that do not name `fixtures` (or, for `makeScene`, none at all), so it
needs `fixtures::` or a using-declaration. **Build a scene through these rather than re-deriving the scaffolding in a new suite.**

## Unit and integration tests

The native tests are two executables, both in `<build-dir>/tests`:

- `ECS3DTests` (`source/tests/`, CTest label `unit`): the default place for a test.
- `ECS3DIntegrationTests` (`source/tests/integration/`, CTest label `integration`): the slow tests, which step a
  whole scene or body simulation for seconds, generate the nine Terrain Basin tiles, or otherwise make a suite long.

The rule for a new test: if it only finishes after simulating seconds of a scene or generating the Basin
tiles, it is an integration test; otherwise it is a unit test. A test that starts a server is an integration
test too. A unit suite must also take under 5 seconds in CI's Windows Debug row. A suite that is slow as a whole
lives in `integration/`; when only some of its cases are, they go there as a `<Suite>Long` suite
(`<Suite>LongTest` if the name ends in `Test`), and helpers both halves use go in a header in `source/tests/`.
A GoogleTest suite name belongs to one executable only: under per-suite registration it is
the CTest test name. Suites that use the shared Terrain Basin fixture (`DefaultTerrainTilesTest`) stay in one
executable, so the tiles are generated once.

`ECS3D_INTEGRATION_TESTS` (default ON) configures the integration executable and the
[managed suite](#managed-suite). Off, neither is registered and the executable is not compiled. `check` builds and
runs whatever is configured. To run one set from a built tree, pass
`ctest --test-dir <build-dir> -L unit` or `-L integration` (the managed tests carry `integration` and `managed`);
to run one case, run its executable with
`--gtest_filter=<Suite>.<Case>`. The integration entries carry a CTest cost, so a parallel run starts these long
tests early. CI's per-change Debug rows configure it off; which rows run it is in
[build.md](build.md#continuous-integration).

`ECS3DTestSupport` is a static library of what both executables compile (`TestScene.cpp` and the headless engine
sources they share); it carries their libraries and include directories. `ecs3d_add_test_setup` in
`source/tests/CMakeLists.txt` gives each executable the rest.

## Scripted players

`ECS3DTestPlayer` (`source/tests/player/`) joins a server without a window, as a player or with `--role editor`, plays a timed script and
exits 0, or 1 with a message when an expectation fails, the join is refused or the connection drops. It links only
data, net, the CLR host and log, so it needs a dotnet runtime but no GPU or display. It is built into
`<build-dir>/tests` and does not ship. Run it from `<build-dir>/bin`, where the transport assembly is:

```
../tests/ECS3DTestPlayer --port 3000 [--host 127.0.0.1] --script walk.txt [--log-file walk.log]
```

```
# walk.txt: walk forward and see the other player come along
expect object "Player 2" within 10
press W
wait 1.5
release W
expect moved "Player 2" 3 within 10
log done
```

One command per line; a `#` that starts a word outside quotes starts a comment. The whole script is parsed before
connecting, and an error names its line.

| Command | Does |
|---------|------|
| `wait <seconds>` | Lets time pass. |
| `press <Key>`, `release <Key>`, `tap <Key>` | Sends input as `ClientApp` does. Keys are named as in the scripts' `Key` enum, in any case. |
| `expect object "<name>"`, `expect gone "<name>"` | An object of that name exists, or none does. |
| `expect moved "<name>" <distance>` | The object is farther than this from where the player first saw it. |
| `expect near "<name>" <x> <y> <z> <tolerance>` | The object is this close to the point. |
| `expect sound` | A script's one-shot sound arrived; each `expect sound` takes one. |
| `expect asset <uuid>` | The player holds an asset record with this uuid. |
| `expect skeleton <model> <skeleton>` | The model's record names this skeleton (uuids; the nil uuid for none). |
| `expect animation "<object>" <clip>` | The object's replicated Animator plays the clip with this uuid. |
| `log <text>` | Prints the text. |
| `play`, `pause` | As an editor, starts or pauses the scene. |
| `shift "<name>" <x> <y> <z>` | As an editor, moves the object by this much with a component edit. |
| `skeleton <model> <skeleton>` | As an editor, sends `setModelSkeleton`. The player changes only on the server's reply. |

An expectation may end in `within <seconds>`; without it, it must hold at that moment. Distances are in world
units (5 are 1 meter). The player sends no mouse movement or buttons; its cursor rests at the center of a 1280
by 720 view, as a locked cursor does. Replicated transforms are not interpolated.

The parser and `ScriptRunner` are in `ECS3DTestPlayerCore`, which touches no network and which
`ScriptedPlayerTest.cpp` covers. `integration/ScriptedPlayersTest.cpp` starts a loopback server and two players.
Sanitize and coverage builds leave out it and the player.

## Native suite

The tests link, through `ECS3DTestSupport`, `ECS3DData`, `ECS3DSim`, `ECS3DSettings`, `ECS3DProfile`,
`ECS3DAudio`, `ECS3DNetProtocol`, `ECS3DTestPlayerCore` and the `*Core` and `ECS3DClrHelp` libraries — not the
CLR-hosting `ECS3DNet` and `ECS3DScripting`, the renderer or the editor library — so they stay runnable
without a window or GPU. Only `ScriptedPlayersTest` starts a server, as a separate process. Each of those
libraries is the part of its parent that needs neither, and the parent links it, so a source compiles once:

| Library | Holds |
|---------|-------|
| `ECS3DNetCore` | Every `ECS3DNet` source but the `Managed*Transport` classes. `NetServer` and `NetClient` reach the transport only through an interface, which the tests fake. |
| `ECS3DScriptingCore` | All of scripting but `ScriptEngine` and its factory. |
| `ECS3DServerCore` | In `apps/server`: the built-in project generators, `ParentChannel`, `RestPose` and `ShutdownSignal`. |
| `ECS3DClrHelp` | `DotnetRuntimeHelp.cpp`. |
| `ECS3DRenderCore` | The render sources that need no Vulkan or engine library: billboard math, input focus and view, terrain sampling and the volume source, the particle description mapping, the rig conversion and the thumbnail pipeline. |
| `ECS3DEditorCore` | The editor sources that need no ImGui: asset references, the gizmo core, gizmo edit sending, profiler captures, the terrain create and save steps, transient objects and the hull rebuild. |

A headless source joins its core library, not the test source list. The render and editor cores use the engine's
headers where they need them, without linking it, and compile with the `GLM_FORCE_DEPTH_ZERO_TO_ONE` their parents
get from the engine. Other libraries and the tests do not define it, so an inline GLM function that reads it would have
two bodies in one program. The math is right-handed with depth 0 to 1, and calls say so by name
(`glm::perspectiveRH_ZO`, `glm::lookAtRH`); `GlmConventionsTest` fails on a define-dependent call.

Header-only code (`ServerPolicy.h`, `StatsSummary.h`, `StructuralChanges.h`, `SharedAssetLoads.h`,
`ObjectTreeOrder.h` and the like) is covered by including it, through the include path of the matching core library.
`PresetsTest` reads `CMakePresets.json` from the repo root via the `ECS3D_SOURCE_DIR` compile definition. The executables build into `<build-dir>/tests`, not `bin/`. GoogleTest is fetched in
`tests/CMakeLists.txt` rather than with the shared deps, and the directory is gated on
`PROJECT_IS_TOP_LEVEL` and `BUILD_TESTING` together — `BUILD_TESTING` is a cache variable a parent project may
already have set, so the top-level check is what actually keeps an embedded ECS3D from fetching
GoogleTest. `gtest_discover_tests` registers every case with CTest (except in per-suite mode, below), and the `check` target builds the
executables and runs them: `cmake --build <build-dir> --target check`. That target is what CI runs too, so a
defect in it is caught rather than shipped; it passes `--no-tests=error`, since ctest exits 0 on an
empty test set and would otherwise report green for a suite that registered nothing. It also passes
`--parallel` (one test per logical CPU), and the managed tests have a high test cost so they start first.
Under the `ecs3d-coverage` preset (`ECS3D_COVERAGE`) the same target also leaves the managed suite's
cobertura output in `<build-dir>/coverage/managed`; the native side is read with gcovr.
What is compiled straight into the tests is what a core library cannot hold. ImGui's core sources,
`editor/ObjectGUIManager.cpp`, `editor/ViewportGizmo.cpp` and `editor/ImGuiGizmoRenderer.cpp` let panel tests run a
real headless frame and gizmo tests drive `ViewportGizmo` through a headless ImGui context (the backends and Vulkan
stay out); a library holding them would have to link the `imgui` target, which brings Vulkan and glfw. The engine's
headless `MarchingCubesExtractor.cpp` and `VolumeChunking.cpp`, which `TerrainSeamNormalsTest` uses to mesh tiles as
the renderer does (both in `ECS3DTestSupport`), and
`ParticleEmitterDescription.cpp` (the validator `ParticleDescriptionTest` calls) come from
the fetched VulkanEngine source directory, read from the global `vulkanengine` FetchContent property;
`source/tests/CMakeLists.txt` stops the configure with a FATAL_ERROR when it is missing. VulkanEngine supplies stb
(vcpkg's port or a fetch), whose include directory is read from the cached `VKE_STB_INCLUDE_DIR`.
Some of the renderer's headers use Vulkan's types (`GraphicsQualityConversionTest` includes them), so
`ECS3DTestSupport` also takes the Vulkan headers' directory from `find_package(Vulkan)`; nothing links the loader.

The tests' own translation units, and `ECS3DTestSupport`, compile without optimization in Release (`/Od`, `-O0`; see
`source/tests/CMakeLists.txt`). They are most of a Release build's compile time, and the code a test runs hot lives in
the libraries it links, which stay optimized. Code that is header-only and instantiated in a test, such as the terrain
sampling, therefore runs unoptimized there; a test that needs speed from it should be sized for that.

## Per-suite registration

Under the sanitize and coverage presets each process pays a large fixed startup cost, which dominates when ~2,200
cases are separate CTest tests. When `ECS3D_TEST_PER_SUITE` is on, `tests/CMakeLists.txt` registers one CTest
test per GoogleTest suite instead of calling `gtest_discover_tests`. The CTest test names are the suite names
(`Library/ShapeDrop`), each runs `--gtest_filter=<Suite>.*` with brief output, and the cases of a suite run
serially in one process.

CI turns the option on in every row. Startup is also most of an ordinary build's test time (about 0.2 s a case on
Windows Debug), and one process per case repeats every `SetUpTestSuite`: the Terrain Basin suite would generate its nine
tiles again for each case.

The option defaults to ON when `ECS3D_SANITIZE` or `ECS3D_COVERAGE` is on, and OFF otherwise, so IDE test
explorers keep per-case entries. The default is computed when the cache entry is first created, so
reconfiguring an existing build directory keeps its value; pass `-DECS3D_TEST_PER_SUITE=ON` or `OFF` to change it.

A post-build step on each executable runs `cmake/RegisterTestSuites.cmake`, which lists the binary with
`--gtest_list_tests` and writes a CTest file included through `TEST_INCLUDE_FILES`. It skips suites GoogleTest
would not run (a `DISABLED_` name, or only `DISABLED_` cases) and fails the build if no suite remains or if an
unindented listing line is neither a suite header nor the `Running main()` banner.

`ProfileOverhead.DISABLED_ScopeCost` measures the cost of a profile scope and runs only by hand, from the build's
`tests` directory: `ECS3DTests --gtest_also_run_disabled_tests --gtest_filter=ProfileOverhead.*`. It prints
nanoseconds per scope with profiling enabled and disabled, and asserts no timing.

`BasinBenchmark.DISABLED_TimesTheTerrainBasinTickByTick` steps the built-in Terrain Basin scene (its nine generated
tiles and several hundred bodies) as the server does, for 20 seconds. It prints milliseconds per tick for each second,
how many bodies moved, and why the bodies still awake at the end are awake (see Sleeping in
[physics.md](physics.md)). It runs the same way by hand, from `ECS3DIntegrationTests` in a Release build. The collision loops pass `num_threads(6)`,
which `OMP_NUM_THREADS` does not override, so the single-threaded path is timed from a build with those pragmas
commented out. The stacks are placed at random each run, so compare runs over the whole 20 seconds, not tick by tick.

`AudioBenchmark.DISABLED_TimesSixtyFourSpatialSourcesAmongAThousandObjects` times the audio system's update and runs
the same way by hand.

Two consequences of sharing a process. A test must not depend on state a sibling case leaves behind. A case that
calls `GTEST_SKIP()` is not shown as skipped, because the suite's entry reports a pass; no skip regular
expression is set, since one skipped case would mark the whole suite skipped and hide its passes.

In both modes CTest runs the native tests with `OMP_WAIT_POLICY=PASSIVE`. The collision loops ask for six threads, and
idle ones spin by default, which slows parallel test processes several times over. Set it by hand when running several
copies of a test executable at once.

`ECS3DTestSuiteRegistration` is registered in every configuration. It runs the script over canned listings
(`cmake/RegisterTestSuitesTest.cmake`), including hostile comments, CRLF line endings and malformed input, so the
parser is proven by the ordinary builds too.

`ECS3DCompileCommandsExported` checks that `compile_commands.json` exists in the build directory. It registers only
when the export is enabled and the generator is Ninja or Unix Makefiles.

`ECS3DVcpkgManifest` runs `source/tests/cmake/VcpkgManifestTest.cmake`, which fails when a version in `vcpkg.json`
differs from the FetchContent tag of the same package, or when a manifest dependency has no override. It also compares
`vcpkg.json` with VulkanEngine's own manifest (dependencies, platforms, features, baseline and override versions), so a
change to the renderer's manifest fails it until `vcpkg.json` follows. See [build.md](build.md#dependencies-and-vcpkg).

`ECS3DDotnetVersion` runs `source/tests/cmake/DotnetVersionTest.cmake`, which runs `FindDotnet.cmake` against a fake
`dotnet` and fails when an SDK or runtime older than `ECS3D_DOTNET_MAJOR` is accepted. See [build.md](build.md#managed-assemblies).

## Managed suite

Managed tests (`source/tests/managed/`) build as `ECS3DManagedTests`, an xUnit project registered
through `add_test` in `tests/CMakeLists.txt` (guarded on `DOTNET_EXE` and `ECS3D_INTEGRATION_TESTS`; see
[CTest entries](#ctest-entries)) rather than a native executable. The launcher's `source/Services` (plain C#, no Avalonia) are compiled into it by
link, and so are its view models, models, `IconKeyConverter`, controls, the four tab views, the two dialogs, the
main window with its icon and mark, and the launcher's `Theme.axaml`, `Icons.axaml` and `AppStyles.axaml`, over the
Avalonia and CommunityToolkit.Mvvm packages; `DesignData` stays out. Launcher views and helpers with Avalonia behavior are tested on
Avalonia's headless platform through `HeadlessUnitTestSession`, in the serial `AvaloniaHeadless` collection. Most of
those tests load no theme, so they give their windows a template with a content presenter and a
`PART_VisualLayerManager` (popups need its overlay layer). `LauncherViewSmokeTests` instead installs the real theme
(`FluentTheme` plus the linked launcher resources and styles, with the font keys replaced because the launcher's
font assembly is absent) on the application for the length of one test and removes it afterwards. It builds each
tab view over its real view model with fake services, counts the visible, enabled buttons, toggles and context-menu
items, then presses each one in a fresh view through its automation peer (buttons and menu items are invoked,
toggles are toggled) and fails on a thrown exception, an unhandled dispatcher exception, a faulted fire-and-forget
task or a button with no command. The `...` buttons and the window's caption buttons use click handlers, so they are
exempt from that last check. Errors raised while a view closes are blamed on the target that was pressed.

`LauncherMainWindowSmokeTests` runs the same sweep over the real window, with the OS callbacks the window installs
(headless stand-ins). It has one state each for projects, no engine, a toast, the hosting panel, the hidden panel,
the quit prompt, the Join dialog and the New Project dialog. A new control is therefore pressed by the sweeps, which
catch throws and an unbound command, but its effect still needs its own assertion. A new overlay needs its own state.
Canary tests (in `LauncherViewSmokeCanaryTests` and the window's class) prove the sweep reports each of those
failures.

The suite covers pure, testable logic via `ProjectReference`s to
`Transport/ECS3DNetTransport.csproj` (wire framing/handshake) and `ScriptBridge/ScriptBridge.csproj`
(the `[ExposeToEditor]` field reflection/JSON and value-conversion logic behind `getExposedFields`/
`getField*`/`setField*` — `Bridge.BuildExposedFieldsJson`/`FindExposedField`/`ReadExposedField`/
`TryConvertFieldValue` (including its string rules)/`StringFieldToCoTaskMem`/`MapTypeName`/`Key`, plus the by-name script lookup `TryFindScript`/`ScriptHandle`, and the fault gate and init/reload sweep through `RunGuarded`/`Initialize`/`Reload`, which `ResetForTests` returns to a fresh state). The component wrappers (`World`, `Transform`, `RigidBody`, `Camera`, `Collider`, `ModelRenderer`,
`LightRenderer`, `PlayerController`, `InputUtils`/`PlayerInput`, `ScriptBase`) are covered too:
`FakeNatives.Install()` points every `NativeBindings.*` table at `[UnmanagedCallersOnly]` fakes that record
each call and answer from canned values (a native `bool` is a `byte` there, since the test assembly keeps runtime
marshalling on), and restores the tables when disposed; those suites share the serial `BridgeInstances`
collection.
`ShippedScriptsCompileTests` compiles every shipped script through `ScriptCompiler`, the compile step `Bridge`
uses at runtime. It finds the source tree through an `ECS3DSourceRoot` assembly attribute the csproj sets.
`TcpBackendLoopbackTests` also drives a live `TcpBackend` over loopback sockets: `TransportRecorder`
takes the addresses of `Transport`'s `[UnmanagedCallersOnly]` `set*Callback` exports as function pointers to
register its own callbacks (and unregisters them afterward), and records what the backends deliver, so
those tests share one non-parallel xUnit collection (`Transport`) and shorten `TcpBackend`'s internal
`SendTimeoutMs`/`BodyReadTimeoutMs`/`HandshakeTimeoutMs`/`MaxQueuedSendBytes`/`ConnectTimeoutMs`
fields and the connection caps, and set `AcceptedSendBufferBytes` rather
than waiting out production values.
`HeartbeatTests` covers the client heartbeat and the server's silence timeout on both backends, shrinking
`HeartbeatIntervalMs` and `SilenceTimeoutMs`.
`WebSocketBackendLoopbackTests` drives the WebSocket backend the same way: its `SendTimeoutMs` and `MaxQueuedSendBytes` are also internal
fields, and an internal `ClientReceiveLoopExiting` hook lets a test reconnect inside the window between the
client receive loop stopping and releasing its connection. Both loopback backends have an internal
`ServerConnectionExiting` hook, which lets a test hold a connection thread just before its disconnect is
delivered. `TransportExportsTests` calls `Transport`'s exports through function pointers.
The test project also compiles `UserScripts/` in (a `Compile` link in `ECS3DManagedTests.csproj`), so
`PlayerScript` and the starter scripts are tested through `FakeNatives` like the wrappers; a fake can
answer per uuid, name or key code by setting `"<fake key>:<argument>"`.
It also links `source/templates/coin-rush/scripts`, so the sample's `ScorePillar` is tested through
`FakeNatives` too.
`BridgeEntryPointTests` calls `ScriptBridge`'s `[UnmanagedCallersOnly]` entry points through function
pointers taken with `&`, with string arguments marshalled as native code does, as `TransportExportsTests`
does for `Transport`'s exports. Logic outside the entry points is tested as pure code over plain objects
or through a fake binding table. Private product logic is exposed to this
project through `internal` + `InternalsVisibleTo` (declared in `source/libs/net/Transport/AssemblyInfo.cs` and
`source/libs/scripting/ScriptBridge/AssemblyInfo.cs`), not reflection. Its `Directory.Build.props` redirects `obj`/`bin`
under `$(BuildRoot)obj/tests/` and `$(BuildRoot)bin/tests/` — one level deeper than `Transport`'s own
`$(BuildRoot)obj/` — so referencing `ECS3DNetTransport` by `ProjectReference` (which inherits the
`BuildRoot` global property `dotnet test` is invoked with) keeps the two projects' generated `obj`
output in separate directories — the CS0579 trap below. `ScriptBridge`'s own `Directory.Build.props`
additionally checks `ecs3d_add_managed_assembly`'s `DOTNET_BASE_INTERMEDIATE_OUTPUT_PATH` env var
itself (not the `.csproj` body, which is imported too late for `BaseIntermediateOutputPath` to reliably
take a value set there — the same `MSB3539` timing this file's own `Directory.Build.props` notes): when
that env var is set (the CMake publish), it wins unchanged; otherwise (a `ProjectReference` build under
someone else's `BuildRoot`, as `ECS3DManagedTests` now makes) the fallback nests under a `ScriptBridge/`
subfolder (`$(BuildRoot)obj/ScriptBridge/`) rather than the literal `$(BuildRoot)obj/` `Transport` uses,
so referencing both from this project under one shared `BuildRoot` does not point their generated `obj`
output at the same directory — the same trap between the two referenced assemblies instead of between
this project and one of them. Every
managed CTest command passes `-c Release -p:BuildRoot=...`, and building the project happens
only when ctest runs one, not as a step of a plain `cmake --build`: add a new managed test by adding a
`.cs` file under `source/tests/managed/` (globbed automatically, unlike the native suite's explicit
source list) and running it through `check`, the same way as every other test here. On a machine with
a cold NuGet cache, that first `check` run restores `xunit`, `xunit.runner.visualstudio`, the
test-SDK package, `Avalonia`, `CommunityToolkit.Mvvm`, and (via `ScriptBridge`)
`Microsoft.CodeAnalysis.CSharp` (the first five are listed in `ECS3DManagedTests.csproj`), which needs
network access.

### CTest entries

Most of the suite's time is the loopback transport suites waiting on sockets and timeouts, and they run one test at a
time within a process. They are therefore split over processes, so the waits overlap:

| CTest test | Runs |
|------------|------|
| `ECS3DManagedTests.Build` | `dotnet build`, the `ECS3DManagedBuild` fixture the others require |
| `ECS3DManagedTests.Heartbeat` | `HeartbeatTests` |
| `ECS3DManagedTests.Loopback` | the TCP and WebSocket backend loopback suites |
| `ECS3DManagedTests` | every class no entry above names |

`ctest -R ECS3DManaged` runs them all. A new class needs no registration; give a suite its own entry in
`ecs3d_add_managed_shard` only when its waiting dominates the run. Under `ECS3D_COVERAGE` there is one
`ECS3DManagedTests` entry for the whole suite, so the run leaves one cobertura file.

A test server binds `IPAddress.Loopback`: listening on every interface raises a Windows Firewall prompt.
