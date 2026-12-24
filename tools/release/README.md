# Release tooling

`release.py` is the one script behind the nightly releases. It uses only the Python standard library (3.10 or
newer). `.github/workflows/nightly.yml` and `.github/workflows/cmake-multi-platform.yml` call it; see
[build.md](../../docs/architecture/build.md#nightly-releases) for how the workflows fit together.

## Commands

| Command | Does |
|---------|------|
| `version` | Prints `version=` and `tag=` lines for `$GITHUB_OUTPUT` from the repo-root `VERSION`, a date and a run number. |
| `package` | Copies a build's `bin/` into `ECS3D-<tag>-<platform>/`, adds runtime libraries and `build.json`, archives it. |
| `manifest` | Writes `manifest.json` and `SHA256SUMS` for the released archives in a folder. |
| `smoke` | Extracts an archive, checks its library dependencies, and starts the packaged `ECS3DServer` with `--port 0 --port-file`. |

## Names

- Version: `<core>+nightly.<YYYYMMDD>.<run>`, for example `0.1.0+nightly.20261218.42`. The `+` suffix is build
  metadata, so the launcher still reads it as `0.1.0` for template `minEngineVersion` checks.
- Tag: `nightly-<YYYYMMDD>.<run>`. A `stable` channel can sit beside `nightly` with its own tag prefix.
- Platform ids: `windows-x64`, `linux-x64`, `macos-arm64`.
- Assets: `ECS3D-<tag>-<platform>.zip` on Windows and `.tar.gz` elsewhere, holding one top-level folder named like
  the archive. File names never contain a `+`.

Packages add what a copied `bin/` lacks. Windows gets the app-local C runtime from `--windows-crt`, which is
required. Linux and macOS get the vcpkg shared libraries from `--vcpkg-installed`, and macOS also gets the Vulkan
loader from `--vulkan-sdk`.

The nightly publishes the Windows and Linux packages. The script can still package `macos-arm64`, which is not
published. To publish it again, add it to `RELEASED_PLATFORMS` in `release.py`, and add a macOS row and its
`package_ids` entry to `cmake-multi-platform.yml`.

`smoke` checks dependencies before starting the server. On Linux it runs `ldd` on every ELF file and fails on any
`not found` line except `libvulkan.so.1`. On macOS it runs `otool -L` on every Mach-O file and accepts only system
libraries and `@rpath`, `@executable_path` or `@loader_path` entries that name a file in the package. CI renames the
build directory before `smoke` on Linux and macOS so absolute build paths cannot hide a gap; it leaves the Windows
build directory alone, since Windows binaries carry no such paths.

The launcher's updater consumes `manifest.json` and each package's `build.json`; both formats are a contract it
reads.

Each package carries a `build.json` with `name`, `channel`, `version`, `tag`, `platform` and `commit`, so an
installed copy knows its exact build.

## manifest.json

`schema` is `1`. An updater reads this file from the release and compares `version` and `tag` with its own
`build.json`.

```json
{
  "schema": 1,
  "channel": "nightly",
  "version": "0.1.0+nightly.20261218.42",
  "tag": "nightly-20261218.42",
  "commit": "<sha>",
  "published": "2026-12-18T09:30:00Z",
  "platforms": {
    "linux-x64": {
      "file": "ECS3D-nightly-20261218.42-linux-x64.tar.gz",
      "url": "https://github.com/OWNER/NAME/releases/download/nightly-20261218.42/<file>",
      "sha256": "<lowercase hex>",
      "size": 123
    }
  }
}
```

`platforms` always holds every released id, sorted by key. `SHA256SUMS` lists the same hashes in `sha256sum` format.

## Runtime prerequisites

- All platforms: the .NET 10 runtime. The apps host the CLR, and the launcher is framework-dependent.
- Windows: a GPU driver with Vulkan support. The C runtime ships in the package. The binaries are unsigned, so
  SmartScreen may warn (More info, then Run anyway), and the zip may need Unblock in its Properties before extracting.
- Linux: built on Ubuntu 22.04, so glibc 2.35 and a matching libstdc++ (Ubuntu 22.04, Debian 12, Fedora 36 or
  newer). Also a Vulkan driver and loader (`libvulkan1`), GTK 3 for file dialogs, `libfontconfig1` for the
  launcher, and X11 or Wayland.
- macOS (Apple silicon), for a locally built package: the Vulkan loader ships in the package. Install the Vulkan SDK
  with its system-global option, which supplies the MoltenVK driver and the ICD file the loader finds in
  `/usr/local/share/vulkan`. The binaries are unsigned, so run `xattr -dr com.apple.quarantine <folder>` after
  extracting.

## Tests

```bash
python -m unittest discover -s tools/release -v
```

The tests build fake `bin/` trees in temp directories and need no network or real build. `smoke` needs a real build,
so only its argument parsing is unit tested; CI exercises the rest on each package row.
