# ECS3D

This project focuses on developing a robust 3D Entity Component System, which is seamlessly integrated with a high-performance 3D rendering engine.

## Download a nightly build

Every night a prerelease with prebuilt Windows, Linux and macOS packages is published on the
[Releases page](https://github.com/SharkFinPro/ECS3D/releases). Download the archive for your OS, extract it and run
`ECS3DLauncher`. You need:

- All platforms: the .NET 10 runtime.
- Windows: a GPU driver with Vulkan support. The binaries are unsigned, so SmartScreen may warn (More info, then Run
  anyway), and the zip may need Unblock in its Properties before extracting.
- Linux: Ubuntu 22.04, Debian 12, Fedora 36 or newer (glibc 2.35), a Vulkan driver and loader (`libvulkan1`),
  GTK 3, `libfontconfig1` and X11 or Wayland.
- macOS (Apple silicon): the Vulkan SDK installed with its system-global option, which supplies MoltenVK; the loader
  ships in the package. The binaries are unsigned, so run `xattr -dr com.apple.quarantine <folder>` after extracting.

Once it runs, the launcher offers newer nightly builds itself (Update, Later or Skip this version), and Settings has a
Check now button and a way to roll back to the previous build. More detail is in
[tools/release/README.md](tools/release/README.md).

## Build Instructions

### Prerequisites

Before building, ensure you have the following dependencies installed:

1. **CMake** (version 3.29 or higher)
2. **Ninja** — the presets pin it as the generator, so a build behaves the same everywhere
3. **Vulkan SDK** (latest version recommended)
4. **.NET SDK 10** — the C# transport and script bridge are built through CMake
5. **Git** (for cloning the repository)

On Windows, configure and build from a Developer Command Prompt (or after running `vcvarsall`), since
Ninja needs `cl.exe` on the path rather than finding it the way the Visual Studio generator does.

### Cloning the Repository and Building the Project

1. Clone the Repository

First, clone the repository to your local machine:

```bash
git clone https://github.com/SharkFinPro/ECS3D.git
cd ECS3D
```

1. Configure and Build

`CMakePresets.json` at the repo root defines the configure presets, each carrying the generator, the
build type and its own binary directory, so there is nothing to remember when configuring. The build
then runs against that directory:

```bash
cmake --preset ecs3d-debug
cmake --build cmake-build-ecs3d-debug
```

`ecs3d-release` is the same with optimizations on, writing to `cmake-build-ecs3d-release`, so the two can
coexist. For profiling, see [Profiling](#profiling).

With the `VCPKG_ROOT` environment variable set to a [vcpkg](https://github.com/microsoft/vcpkg) checkout, a
freshly configured build directory installs its dependencies through vcpkg instead of building them from source;
pass `-DECS3D_USE_VCPKG=OFF` to opt out. Details are in [build.md](docs/architecture/build.md).

The C# projects are built **through CMake**, never directly. Running `dotnet build` or `dotnet publish`
on them produces a second set of generated attributes and the next CMake build fails with `CS0579:
Duplicate attribute`.

1. Run the Tests

`check` builds the test suite and runs it through CTest:

```bash
cmake --build cmake-build-ecs3d-debug --target check
```

To re-run the tests without rebuilding:

```bash
ctest --test-dir cmake-build-ecs3d-debug --output-on-failure
```

1. Run the Executable

Everything is written to the preset's `bin` directory. You can run the editor with:

```bash
cd cmake-build-ecs3d-debug/bin
./ECS3DEditor
```

### Building with Sanitizers

The `ecs3d-sanitize` preset is `ecs3d-debug` plus AddressSanitizer, and UndefinedBehaviorSanitizer on the
toolchains that have it (Clang and GCC; MSVC ships ASan only):

```bash
cmake --preset ecs3d-sanitize
cmake --build cmake-build-ecs3d-sanitize --target check
```

It is aimed at the **test suite**, which is headless and links no CLR. Running the editor or the server
under ASan is a different problem: they host CoreCLR, which does its own memory management and needs
sanitizer options set before it starts. Treat an app crash under this preset as a question about the
setup, not as a finding, until the suite itself is clean.

Pull request CI does not run this preset; the nightly run does, on Linux gcc and clang, so run it locally when a
change touches memory handling. Under this preset each GoogleTest suite runs as one process. For an assertion
failure the CTest entry names the suite and its output names the failing case; a crash, or a LeakSanitizer report at exit, fails the whole suite's entry.

Two things to know before the first run:

- **On Windows**, the tests link the dynamic CRT, so ASan is a DLL. `clang_rt.asan_dynamic-x86_64.dll`
  must be on `PATH` or the test executable fails to start — and because CTest registers the tests by
  *running* the executable at build time, that shows up as the build dying with `0xC0000135` rather
  than as a test failure. A Developer Command Prompt puts it on the path; otherwise add
  `<VS>\VC\Tools\MSVC\<version>\bin\Hostx64\x64` yourself.
- **On Linux and macOS**, ASan turns on LeakSanitizer at exit, so a one-time allocation that is never
  freed fails the whole suite rather than one test. `ASAN_OPTIONS=detect_leaks=0` separates "this leaks"
  from "this is broken" while you work through them.

### Measuring Coverage

The `ecs3d-coverage` preset is `ecs3d-debug` instrumented for line and branch coverage. Install gcovr
(`pipx install gcovr`), then on Linux with gcc:

```bash
cmake --preset ecs3d-coverage
cmake --build cmake-build-ecs3d-coverage --target check
gcovr --root . cmake-build-ecs3d-coverage --filter 'source/libs/' --filter 'source/apps/' \
  --exclude 'source/tests/' --exclude '.*/_deps/.*' --exclude-throw-branches \
  --exclude-unreachable-branches --html-details coverage.html
```

With Clang, including Apple Clang on macOS, add `--gcov-executable "llvm-cov gcov"` to the gcovr command
(`--gcov-executable "xcrun llvm-cov gcov"` on macOS).

The managed suite writes its cobertura report to `cmake-build-ecs3d-coverage/coverage/managed`. On Windows,
run the test executable under `Microsoft.CodeCoverage.Console collect "<exe>" --output-format cobertura`.
CI runs this preset on Linux gcc and uploads the reports as the `coverage-report` artifact.

### Profiling

The `ecs3d-profile` preset builds with `RelWithDebInfo`: Release optimization plus full debug info and
frame pointers, so a sampling profiler can unwind call stacks and resolve them to source lines.

```bash
cmake --preset ecs3d-profile
cmake --build cmake-build-ecs3d-profile
```

Run the apps from `cmake-build-ecs3d-profile/bin`, as with any other preset.

- **Windows:** the PDBs sit beside the executables. Visual Studio's Performance Profiler, ETW-based tools
  and VTune read them. The preset keeps the linker's `/OPT:REF` but not `/OPT:ICF`, which would fold
  identical functions together and blur which one a sample belongs to.
- **Linux:** `perf record --call-graph fp ./ECS3DServer`, then `perf report`.
- **macOS:** profile the executable with Instruments.

The preset also compiles the engine's shaders with debug info (`VKE_SHADER_DEBUG_INFO`), so a GPU profiler or
capture tool such as RenderDoc or Nsight can show shader source and attribute GPU time to lines. It makes the
`.spv` files larger; `-DVKE_SHADER_DEBUG_INFO=OFF` turns it off.

The managed assemblies (scripts and the network transport) are always built in Release, whatever the
preset.
