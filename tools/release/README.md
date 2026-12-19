# Release tooling

`release.py` is the one script behind the nightly releases. It uses only the Python standard library (3.10 or
newer). `.github/workflows/nightly.yml` and `.github/workflows/cmake-multi-platform.yml` call it; see
[build.md](../../docs/architecture/build.md#nightly-releases) for how the workflows fit together.

## Commands

| Command | Does |
|---------|------|
| `version` | Prints `version=` and `tag=` lines for `$GITHUB_OUTPUT` from the repo-root `VERSION`, a date and a run number. |
| `package` | Copies a build's `bin/` into `ECS3D-<tag>-<platform>/`, adds runtime libraries and `build.json`, archives it. |
| `manifest` | Writes `manifest.json` and `SHA256SUMS` for the three archives in a folder. |
| `smoke` | Extracts an archive and starts the packaged `ECS3DServer` with `--port 0 --port-file`. |

## Names

- Version: `<core>+nightly.<YYYYMMDD>.<run>`, for example `0.1.0+nightly.20261218.42`. The `+` suffix is build
  metadata, so the launcher still reads it as `0.1.0` for template `minEngineVersion` checks.
- Tag: `nightly-<YYYYMMDD>.<run>`. A `stable` channel can sit beside `nightly` with its own tag prefix.
- Platform ids: `windows-x64`, `linux-x64`, `macos-arm64`.
- Assets: `ECS3D-<tag>-<platform>.zip` on Windows and `.tar.gz` elsewhere, holding one top-level folder named like
  the archive. File names never contain a `+`.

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

`platforms` always holds all three ids, sorted by key. `SHA256SUMS` lists the same hashes in `sha256sum` format.

## Runtime prerequisites

- All platforms: the .NET 10 runtime. The apps host the CLR, and the launcher is framework-dependent.
- Windows: a GPU driver with Vulkan support. The C runtime ships in the package.
- Linux: a Vulkan driver and loader (`libvulkan1`), GTK 3 for file dialogs, and X11 or Wayland.
- macOS (Apple silicon): the Vulkan SDK installed with its system-global option, which provides MoltenVK and the
  loader. The binaries are unsigned, so run `xattr -dr com.apple.quarantine <folder>` after extracting.

## Tests

```bash
python -m unittest discover -s tools/release -v
```

The tests build fake `bin/` trees in temp directories and need no network or real build. `smoke` needs a real build,
so only its argument parsing is unit tested; CI exercises the rest on each package row.
