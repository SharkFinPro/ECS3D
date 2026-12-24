"""Builds the version, package, manifest and smoke test steps of an ECS3D release."""
# Standard library only, so a CI runner needs nothing installed beyond Python.
import argparse
import datetime
import glob
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import time
import zipfile

NAME = "ECS3D"
CHANNELS = ["nightly"]
PLATFORMS = ["linux-x64", "macos-arm64", "windows-x64"]
# macOS runners are too scarce to gate a nightly on; packaging still supports it.
RELEASED_PLATFORMS = ["linux-x64", "windows-x64"]
EXECUTABLES = ["ECS3DServer", "ECS3DClient", "ECS3DEditor", "ECS3DLauncher"]
REQUIRED_DIRS = ["assets", "templates", "scripts", "net"]
EXCLUDED_PATTERNS = ["*.pdb", "*.ilk", "*.lib", "*.exp", "*.a", "*.dSYM", "imgui.ini"]
VERSION_PATTERN = re.compile(r"^[0-9]+(\.[0-9]+)?(\.[0-9]+)?(\.[0-9]+)?$")
SYSTEM_LIBRARIES = ["libvulkan.so.1"]
# The test suite links these; no app does.
TEST_LIBRARY_PREFIXES = ("libgtest", "libgmock")
WINDOWS_CRT_DLLS = ["vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll"]
MACHO_MAGIC = {b"\xcf\xfa\xed\xfe", b"\xce\xfa\xed\xfe", b"\xca\xfe\xba\xbe", b"\xfe\xed\xfa\xcf"}
MACOS_SYSTEM_PREFIXES = ("/usr/lib/", "/System/")
MACOS_RELATIVE_PREFIXES = ("@rpath/", "@executable_path/", "@loader_path/")


class ReleaseError(Exception):
    """Raised for any condition that must fail the release step."""


def is_windows(platform):
    """Returns whether the platform id names a Windows target."""
    return platform.startswith("windows")


def check_platform(platform):
    """Rejects a platform id the release does not build."""
    if platform not in PLATFORMS:
        raise ReleaseError(f"unknown platform '{platform}', expected one of {', '.join(PLATFORMS)}")


def format_version(core, date, run):
    """Returns the nightly version and tag for a core version, a UTC date and a run number."""
    if not VERSION_PATTERN.match(core):
        raise ReleaseError(f"invalid core version '{core}'")
    if not re.fullmatch(r"[0-9]{8}", date):
        raise ReleaseError(f"invalid date '{date}', expected YYYYMMDD")
    if run < 1:
        raise ReleaseError(f"invalid run number {run}, expected a positive integer")
    return f"{core}+nightly.{date}.{run}", f"nightly-{date}.{run}"


def package_stem(tag, platform):
    """Returns the archive name without its extension, which is also the top-level folder."""
    return f"{NAME}-{tag}-{platform}"


def archive_name(tag, platform):
    """Returns the archive file name for a platform."""
    extension = ".zip" if is_windows(platform) else ".tar.gz"
    return package_stem(tag, platform) + extension


def _ignore(directory, names):
    ignored = set()
    for pattern in EXCLUDED_PATTERNS:
        ignored.update(shutil.ignore_patterns(pattern)(directory, names))
    return ignored


def check_required(stage, platform):
    """Fails with the list of required files and folders the staged tree lacks."""
    suffix = ".exe" if is_windows(platform) else ""
    missing = [name + suffix for name in EXECUTABLES if not os.path.isfile(os.path.join(stage, name + suffix))]
    missing += [name for name in REQUIRED_DIRS if not os.path.isdir(os.path.join(stage, name))]
    if is_windows(platform) and not os.path.isfile(os.path.join(stage, "nethost.dll")):
        missing.append("nethost.dll")
    if missing:
        raise ReleaseError("the build output is missing: " + ", ".join(missing))


def _is_shared_library(name, platform):
    if name.startswith(TEST_LIBRARY_PREFIXES):
        return False
    if platform.startswith("macos"):
        return name.endswith(".dylib")
    return name.endswith(".so") or ".so." in name


def copy_vcpkg_libraries(vcpkg_installed, stage, platform):
    """Copies the shared libraries from every triplet's top-level lib folder, keeping symlinks."""
    copied = []
    for lib_dir in sorted(glob.glob(os.path.join(vcpkg_installed, "*", "lib"))):
        if os.path.basename(os.path.dirname(lib_dir)) == "vcpkg":
            continue
        for name in sorted(os.listdir(lib_dir)):
            source = os.path.join(lib_dir, name)
            if _is_shared_library(name, platform) and not os.path.isdir(source):
                _copy_entry(source, os.path.join(stage, name))
                copied.append(name)
    if not copied:
        raise ReleaseError(f"no shared libraries found under {vcpkg_installed}")
    return copied


def _copy_entry(source, destination):
    if os.path.lexists(destination):
        os.remove(destination)
    if os.path.islink(source):
        os.symlink(os.readlink(source), destination)
    else:
        shutil.copy2(source, destination)


def copy_vulkan_loader(vulkan_sdk, stage):
    """Copies the Vulkan loader dylibs from a Vulkan SDK's lib folder, keeping symlinks."""
    lib_dir = os.path.join(vulkan_sdk, "lib")
    sources = glob.glob(os.path.join(lib_dir, "libvulkan.1*.dylib"))
    sources += glob.glob(os.path.join(lib_dir, "libvulkan.dylib"))
    if not sources:
        raise ReleaseError(f"no Vulkan loader found under {lib_dir}")
    for source in sorted(sources):
        _copy_entry(source, os.path.join(stage, os.path.basename(source)))


def copy_windows_crt(redist_dir, stage):
    """Copies the app-local C runtime DLLs from a VC redist directory."""
    dlls = glob.glob(os.path.join(redist_dir, "x64", "Microsoft.VC*.CRT", "*.dll"))
    if not dlls:
        raise ReleaseError(f"no CRT DLLs found under {redist_dir}")
    for dll in dlls:
        shutil.copy2(dll, stage)


def check_windows_crt(stage):
    """Fails when the staged tree lacks one of the C runtime DLLs the executables link."""
    present = {name.lower() for name in os.listdir(stage)}
    missing = [name for name in WINDOWS_CRT_DLLS if name not in present]
    if missing:
        raise ReleaseError("the C runtime is missing: " + ", ".join(missing))


def write_json(path, data):
    """Writes a JSON file with 2-space indent and a trailing newline."""
    with open(path, "w", encoding="utf-8", newline="\n") as handle:
        json.dump(data, handle, indent=2)
        handle.write("\n")


def make_archive(stage, archive, platform):
    """Archives the staged folder with the folder itself as the single top-level entry."""
    top = os.path.basename(stage)
    if is_windows(platform):
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED, strict_timestamps=False) as bundle:
            for root, dirs, files in os.walk(stage):
                dirs.sort()
                relative = os.path.relpath(root, os.path.dirname(stage))
                bundle.write(root, relative)
                for name in sorted(files):
                    bundle.write(os.path.join(root, name), os.path.join(relative, name))
    else:
        with tarfile.open(archive, "w:gz") as bundle:
            bundle.add(stage, arcname=top)


def add_runtime_libraries(args, stage):
    """Adds the libraries a copied bin/ lacks: the C runtime on Windows, vcpkg and the loader elsewhere."""
    if is_windows(args.platform):
        if not args.windows_crt:
            raise ReleaseError("--windows-crt is required for a Windows package")
        copy_windows_crt(args.windows_crt, stage)
        check_windows_crt(stage)
        return
    if args.vcpkg_installed:
        copy_vcpkg_libraries(args.vcpkg_installed, stage, args.platform)
    if args.vulkan_sdk:
        if not args.platform.startswith("macos"):
            raise ReleaseError("--vulkan-sdk applies to macOS packages only")
        copy_vulkan_loader(args.vulkan_sdk, stage)


def package(args):
    """Stages, completes and archives one platform package, returning the archive path."""
    check_platform(args.platform)
    stem = package_stem(args.tag, args.platform)
    stage = os.path.join(args.out_dir, stem)
    if os.path.exists(stage):
        shutil.rmtree(stage)
    os.makedirs(args.out_dir, exist_ok=True)
    shutil.copytree(args.bin, stage, symlinks=True, ignore=_ignore)
    check_required(stage, args.platform)
    add_runtime_libraries(args, stage)
    write_json(os.path.join(stage, "build.json"), {
        "name": NAME, "channel": args.channel, "version": args.version, "tag": args.tag,
        "platform": args.platform, "commit": args.commit,
    })
    archive = os.path.join(args.out_dir, archive_name(args.tag, args.platform))
    make_archive(stage, archive, args.platform)
    shutil.rmtree(stage)
    return archive


def file_sha256(path):
    """Returns the lowercase hex SHA-256 of a file."""
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _find_archives(dist, tag):
    expected = {platform: archive_name(tag, platform) for platform in RELEASED_PLATFORMS}
    present = {os.path.basename(path) for path in glob.glob(os.path.join(dist, NAME + "-*"))}
    missing = [platform for platform, name in expected.items() if name not in present]
    if missing:
        raise ReleaseError("missing packages for: " + ", ".join(missing))
    extra = sorted(present - set(expected.values()))
    if extra:
        raise ReleaseError("unexpected packages: " + ", ".join(extra))
    return expected


def _utc_now():
    return datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def manifest(args):
    """Writes manifest.json and SHA256SUMS for the released archives in the dist folder."""
    files = _find_archives(args.dist, args.tag)
    platforms = {}
    for platform in sorted(files):
        path = os.path.join(args.dist, files[platform])
        platforms[platform] = {
            "file": files[platform],
            "url": f"https://github.com/{args.repo}/releases/download/{args.tag}/{files[platform]}",
            "sha256": file_sha256(path),
            "size": os.path.getsize(path),
        }
    write_json(os.path.join(args.dist, "manifest.json"), {
        "schema": 1, "channel": args.channel, "version": args.version, "tag": args.tag,
        "commit": args.commit, "published": args.published or _utc_now(), "platforms": platforms,
    })
    sums = sorted((entry["file"], entry["sha256"]) for entry in platforms.values())
    with open(os.path.join(args.dist, "SHA256SUMS"), "w", encoding="utf-8", newline="\n") as handle:
        for name, digest in sums:
            handle.write(f"{digest}  {name}\n")


def extract_archive(archive, destination):
    """Extracts an archive and returns the single top-level folder inside it."""
    if archive.endswith(".zip"):
        with zipfile.ZipFile(archive) as bundle:
            bundle.extractall(destination)
    else:
        with tarfile.open(archive, "r:gz") as bundle:
            if hasattr(tarfile, "data_filter"):
                bundle.extractall(destination, filter="data")
            else:
                bundle.extractall(destination)
    entries = os.listdir(destination)
    if len(entries) != 1:
        raise ReleaseError(f"expected one top-level folder in the archive, found {entries}")
    return os.path.join(destination, entries[0])


def ldd_problems(ldd_output):
    """Returns the ldd lines that report something not found, except the allowed system libraries."""
    problems = []
    for line in ldd_output.splitlines():
        library = line.split("=>")[0].strip()
        if "not found" in line and library not in SYSTEM_LIBRARIES:
            problems.append(line.strip())
    return problems


def unresolved_macho_dependencies(file_name, otool_output, package_names):
    """Returns the dependencies in otool -L output that a user's machine could not resolve."""
    problems = []
    for line in otool_output.splitlines():
        # Dependencies are indented; unindented lines name the file, once per slice of a universal binary.
        if not line[:1].isspace():
            continue
        dependency = line.strip().split(" (compatibility", 1)[0].strip()
        if not dependency or os.path.basename(dependency) == file_name:
            continue
        if dependency.startswith(MACOS_SYSTEM_PREFIXES):
            continue
        if dependency.startswith(MACOS_RELATIVE_PREFIXES) and os.path.basename(dependency) in package_names:
            continue
        problems.append(f"{file_name}: {dependency}")
    return problems


def _package_files(folder, magics):
    for name in sorted(os.listdir(folder)):
        path = os.path.join(folder, name)
        if os.path.islink(path) or not os.path.isfile(path):
            continue
        with open(path, "rb") as handle:
            if handle.read(4) in magics:
                yield name, path


def _tool_output(command):
    return subprocess.run(command, capture_output=True, text=True, check=False).stdout


def missing_libraries(folder):
    """Lists the unresolved libraries ldd reports for every ELF file in the folder."""
    problems = []
    for name, path in _package_files(folder, {b"\x7fELF"}):
        problems += [f"{name}: {line}" for line in ldd_problems(_tool_output(["ldd", path]))]
    return problems


def macho_problems(folder):
    """Lists the dependencies of every Mach-O file in the folder that the package does not satisfy."""
    names = set(os.listdir(folder))
    problems = []
    for name, path in _package_files(folder, MACHO_MAGIC):
        problems += unresolved_macho_dependencies(name, _tool_output(["otool", "-L", path]), names)
    return problems


def _wait_for_port(process, port_file, timeout):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if process.poll() is not None:
            return False
        if os.path.isfile(port_file):
            with open(port_file, encoding="utf-8") as handle:
                if handle.read().strip().isdigit():
                    return True
        time.sleep(0.25)
    return False


def _stop(process):
    process.terminate()
    try:
        process.wait(timeout=10)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()


def run_server(folder, port_file, timeout, platform):
    """Starts the packaged server and returns whether it reported its port, its output and its exit code."""
    suffix = ".exe" if is_windows(platform) else ""
    log_path = os.path.join(os.path.dirname(port_file), "server.log")
    with open(log_path, "w+", encoding="utf-8", errors="replace") as log:
        process = subprocess.Popen(
            [os.path.join(folder, "ECS3DServer" + suffix), "--port", "0", "--port-file", port_file],
            cwd=folder, stdout=log, stderr=subprocess.STDOUT)
        try:
            started = _wait_for_port(process, port_file, timeout)
            exit_code = process.poll()
        finally:
            _stop(process)
        log.seek(0)
        return started, log.read(), exit_code


def smoke(args):
    """Extracts the archive and checks that the packaged server starts and reports its port."""
    check_platform(args.platform)
    with tempfile.TemporaryDirectory() as work:
        folder = extract_archive(args.archive, os.path.join(work, "extract"))
        problems = []
        if args.platform.startswith("linux"):
            problems = missing_libraries(folder)
        elif args.platform.startswith("macos"):
            problems = macho_problems(folder)
        if problems:
            raise ReleaseError("unresolved libraries:\n" + "\n".join(problems))
        started, output, exit_code = run_server(folder, os.path.join(work, "port"), args.timeout, args.platform)
        if not started:
            reason = f"exited with code {exit_code}" if exit_code is not None else f"timed out after {args.timeout}s"
            raise ReleaseError(f"the packaged server did not report a port ({reason}):\n{output}")


def read_core_version(path):
    """Returns the core version from the version file."""
    with open(path, encoding="utf-8") as handle:
        return handle.read().strip()


def _version_command(args):
    version, tag = format_version(read_core_version(args.version_file), args.date, args.run)
    print(f"version={version}")
    print(f"tag={tag}")


def _package_command(args):
    print(package(args))


def _manifest_command(args):
    manifest(args)


def _smoke_command(args):
    smoke(args)


def _add_release_arguments(parser):
    parser.add_argument("--channel", choices=CHANNELS, default="nightly")
    parser.add_argument("--version", required=True)
    parser.add_argument("--tag", required=True)
    parser.add_argument("--commit", required=True)


def build_parser():
    """Builds the command-line parser."""
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)

    version = commands.add_parser("version", help="print the version and tag for $GITHUB_OUTPUT")
    version.add_argument("--channel", choices=CHANNELS, required=True)
    version.add_argument("--date", required=True)
    version.add_argument("--run", type=int, required=True)
    version.add_argument("--version-file", default="VERSION")
    version.set_defaults(handler=_version_command)

    pack = commands.add_parser("package", help="stage and archive one platform's build output")
    _add_release_arguments(pack)
    pack.add_argument("--bin", required=True)
    pack.add_argument("--platform", required=True, choices=PLATFORMS)
    pack.add_argument("--out-dir", required=True)
    pack.add_argument("--vcpkg-installed")
    pack.add_argument("--windows-crt")
    pack.add_argument("--vulkan-sdk")
    pack.set_defaults(handler=_package_command)

    index = commands.add_parser("manifest", help="write manifest.json and SHA256SUMS")
    _add_release_arguments(index)
    index.add_argument("--repo", required=True)
    index.add_argument("--dist", required=True)
    index.add_argument("--published")
    index.set_defaults(handler=_manifest_command)

    check = commands.add_parser("smoke", help="start the packaged server from an extracted archive")
    check.add_argument("--archive", required=True)
    check.add_argument("--platform", required=True, choices=PLATFORMS)
    check.add_argument("--timeout", type=int, default=90)
    check.set_defaults(handler=_smoke_command)
    return parser


def main(argv=None):
    """Runs the command-line interface and returns the process exit code."""
    args = build_parser().parse_args(argv)
    try:
        args.handler(args)
    except (ReleaseError, OSError, tarfile.TarError, zipfile.BadZipFile, ValueError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
