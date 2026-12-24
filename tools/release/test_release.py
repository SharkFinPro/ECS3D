"""Unit tests for the release script, run against fake build trees in temp directories."""
import argparse
import contextlib
import hashlib
import io
import json
import os
import tarfile
import tempfile
import unittest
import zipfile

import release

TAG = "nightly-20261218.42"
VERSION = "0.1.0+nightly.20261218.42"


def _symlinks_work():
    with tempfile.TemporaryDirectory() as root:
        try:
            os.symlink("target", os.path.join(root, "link"))
        except (OSError, NotImplementedError):
            return False
    return True


def _touch(path, content=b"x"):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as handle:
        handle.write(content)


def make_bin(root, platform):
    suffix = ".exe" if platform.startswith("windows") else ""
    for name in release.EXECUTABLES:
        _touch(os.path.join(root, name + suffix))
    for name in release.REQUIRED_DIRS:
        _touch(os.path.join(root, name, "file.txt"))
    if platform.startswith("windows"):
        _touch(os.path.join(root, "nethost.dll"))


def make_crt(redist, names=None):
    for name in names or release.WINDOWS_CRT_DLLS:
        _touch(os.path.join(redist, "x64", "Microsoft.VC143.CRT", name))


def package_args(bin_dir, out_dir, platform, **extra):
    values = dict(bin=bin_dir, platform=platform, version=VERSION, tag=TAG, commit="abc123", out_dir=out_dir,
                  channel="nightly", vcpkg_installed=None, windows_crt=None, vulkan_sdk=None)
    values.update(extra)
    return argparse.Namespace(**values)


def archive_names(path):
    if path.endswith(".zip"):
        with zipfile.ZipFile(path) as bundle:
            return bundle.namelist()
    with tarfile.open(path, "r:gz") as bundle:
        return bundle.getnames()


class VersionTest(unittest.TestCase):
    def test_formats_version_and_tag(self):
        self.assertEqual(release.format_version("0.1.0", "20261218", 42), (VERSION, TAG))
        self.assertEqual(release.format_version("2", "20261218", 1)[1], "nightly-20261218.1")

    def test_rejects_bad_input(self):
        for core, date, run in [("1.x", "20261218", 1), ("1.2.3.4.5", "20261218", 1), ("0.1.0", "2026121", 1),
                                ("0.1.0", "2026-12-1", 1), ("0.1.0", "20261218", 0)]:
            with self.assertRaises(release.ReleaseError, msg=(core, date, run)):
                release.format_version(core, date, run)

    def test_cli_reads_version_file_and_limits_channels(self):
        with tempfile.TemporaryDirectory() as root:
            version_file = os.path.join(root, "VERSION")
            with open(version_file, "w", encoding="utf-8") as handle:
                handle.write("0.1.0\n")
            args = release.build_parser().parse_args(
                ["version", "--channel", "nightly", "--date", "20261218", "--run", "42",
                 "--version-file", version_file])
            self.assertEqual(release.read_core_version(args.version_file), "0.1.0")
        with self.assertRaises(SystemExit):
            release.build_parser().parse_args(
                ["version", "--channel", "stable", "--date", "20261218", "--run", "1"])


class PackageTest(unittest.TestCase):
    def setUp(self):
        self._temp = tempfile.TemporaryDirectory()
        self.addCleanup(self._temp.cleanup)
        self.root = self._temp.name
        self.out = os.path.join(self.root, "out")

    def make_bin(self, platform, name="bin"):
        path = os.path.join(self.root, name)
        make_bin(path, platform)
        return path

    def make_redist(self):
        redist = os.path.join(self.root, "redist")
        make_crt(redist)
        return redist

    def test_linux_package_drops_excluded_files(self):
        bin_dir = self.make_bin("linux-x64")
        _touch(os.path.join(bin_dir, "assets", "deep", "imgui.ini"))
        _touch(os.path.join(bin_dir, "debug.pdb"))
        _touch(os.path.join(bin_dir, "libfoo.a"))
        _touch(os.path.join(bin_dir, "libvulkan_stub.so"))
        archive = release.package(package_args(bin_dir, self.out, "linux-x64"))
        names = archive_names(archive)
        top = "ECS3D-nightly-20261218.42-linux-x64"
        self.assertTrue(archive.endswith("ECS3D-nightly-20261218.42-linux-x64.tar.gz"))
        self.assertTrue(all(name == top or name.startswith(top + "/") for name in names))
        self.assertIn(top + "/ECS3DServer", names)
        self.assertIn(top + "/libvulkan_stub.so", names)
        self.assertIn(top + "/build.json", names)
        self.assertNotIn(top + "/debug.pdb", names)
        self.assertNotIn(top + "/libfoo.a", names)
        self.assertNotIn(top + "/assets/deep/imgui.ini", names)
        self.assertFalse(os.path.exists(os.path.join(self.out, top)))

    def test_windows_package_is_zip_with_build_json(self):
        bin_dir = self.make_bin("windows-x64")
        _touch(os.path.join(bin_dir, "ECS3DServer.pdb"))
        archive = release.package(package_args(bin_dir, self.out, "windows-x64", windows_crt=self.make_redist()))
        top = "ECS3D-nightly-20261218.42-windows-x64"
        self.assertTrue(archive.endswith(top + ".zip"))
        names = archive_names(archive)
        self.assertIn(top + "/ECS3DServer.exe", names)
        self.assertIn(top + "/nethost.dll", names)
        self.assertNotIn(top + "/ECS3DServer.pdb", names)
        with zipfile.ZipFile(archive) as bundle:
            text = bundle.read(top + "/build.json").decode("utf-8")
        self.assertTrue(text.endswith("}\n"))
        self.assertEqual(json.loads(text), {
            "name": "ECS3D", "channel": "nightly", "version": VERSION, "tag": TAG,
            "platform": "windows-x64", "commit": "abc123"})

    def test_missing_items_are_named(self):
        bin_dir = self.make_bin("windows-x64")
        os.remove(os.path.join(bin_dir, "ECS3DEditor.exe"))
        os.remove(os.path.join(bin_dir, "nethost.dll"))
        with self.assertRaises(release.ReleaseError) as caught:
            release.package(package_args(bin_dir, self.out, "windows-x64", windows_crt=self.make_redist()))
        self.assertIn("ECS3DEditor.exe", str(caught.exception))
        self.assertIn("nethost.dll", str(caught.exception))
        self.assertNotIn("ECS3DServer.exe", str(caught.exception))

    def test_missing_directory_is_named(self):
        bin_dir = self.make_bin("linux-x64")
        os.remove(os.path.join(bin_dir, "templates", "file.txt"))
        os.rmdir(os.path.join(bin_dir, "templates"))
        with self.assertRaises(release.ReleaseError) as caught:
            release.package(package_args(bin_dir, self.out, "linux-x64"))
        self.assertIn("templates", str(caught.exception))
        self.assertNotIn("assets", str(caught.exception))

    def make_vcpkg(self):
        installed = os.path.join(self.root, "vcpkg_installed")
        lib = os.path.join(installed, "x64-linux-dynamic-release", "lib")
        _touch(os.path.join(lib, "libassimp.so.5.4.3"))
        _touch(os.path.join(lib, "libstatic.a"))
        _touch(os.path.join(lib, "libgtest.so.1.18.0"))
        _touch(os.path.join(lib, "libgmock.so"))
        _touch(os.path.join(lib, "manual-link", "libmanual.so"))
        _touch(os.path.join(installed, "x64-linux-dynamic-release", "debug", "lib", "libdebug.so"))
        _touch(os.path.join(installed, "vcpkg", "lib", "libmeta.so"))
        return installed, lib

    def test_vcpkg_libraries_are_copied(self):
        bin_dir = self.make_bin("linux-x64")
        installed, _ = self.make_vcpkg()
        archive = release.package(package_args(bin_dir, self.out, "linux-x64", vcpkg_installed=installed))
        top = "ECS3D-nightly-20261218.42-linux-x64/"
        names = archive_names(archive)
        self.assertIn(top + "libassimp.so.5.4.3", names)
        unwanted_names = ["libstatic.a", "libmanual.so", "libdebug.so", "libmeta.so", "libgtest.so.1.18.0", "libgmock.so"]
        for unwanted in unwanted_names:
            self.assertNotIn(top + unwanted, names)

    @unittest.skipUnless(_symlinks_work(), "symlinks are not available on this host")
    def test_vcpkg_symlinks_are_kept(self):
        bin_dir = self.make_bin("linux-x64")
        installed, lib = self.make_vcpkg()
        os.symlink("libassimp.so.5.4.3", os.path.join(lib, "libassimp.so.5"))
        archive = release.package(package_args(bin_dir, self.out, "linux-x64", vcpkg_installed=installed))
        with tarfile.open(archive, "r:gz") as bundle:
            link = bundle.getmember("ECS3D-nightly-20261218.42-linux-x64/libassimp.so.5")
            self.assertTrue(link.issym())
            self.assertEqual(link.linkname, "libassimp.so.5.4.3")

    def test_macos_copies_only_dylibs(self):
        bin_dir = self.make_bin("macos-arm64")
        installed = os.path.join(self.root, "vcpkg_installed")
        _touch(os.path.join(installed, "arm64-osx-dynamic-release", "lib", "libassimp.5.dylib"))
        _touch(os.path.join(installed, "arm64-osx-dynamic-release", "lib", "libother.so"))
        archive = release.package(package_args(bin_dir, self.out, "macos-arm64", vcpkg_installed=installed))
        names = archive_names(archive)
        self.assertIn("ECS3D-nightly-20261218.42-macos-arm64/libassimp.5.dylib", names)
        self.assertNotIn("ECS3D-nightly-20261218.42-macos-arm64/libother.so", names)

    def test_empty_vcpkg_folder_fails(self):
        bin_dir = self.make_bin("linux-x64")
        installed = os.path.join(self.root, "vcpkg_installed")
        _touch(os.path.join(installed, "x64-linux", "lib", "libstatic.a"))
        with self.assertRaises(release.ReleaseError):
            release.package(package_args(bin_dir, self.out, "linux-x64", vcpkg_installed=installed))
        _touch(os.path.join(installed, "x64-linux", "lib", "libreal.so"))
        self.assertTrue(release.package(package_args(bin_dir, self.out, "linux-x64", vcpkg_installed=installed)))

    def test_macos_vulkan_loader_is_copied(self):
        bin_dir = self.make_bin("macos-arm64")
        sdk = os.path.join(self.root, "sdk")
        _touch(os.path.join(sdk, "lib", "libvulkan.1.4.363.dylib"))
        _touch(os.path.join(sdk, "lib", "libvulkan.1.dylib"))
        _touch(os.path.join(sdk, "lib", "libMoltenVK.dylib"))
        archive = release.package(package_args(bin_dir, self.out, "macos-arm64", vulkan_sdk=sdk))
        names = archive_names(archive)
        top = "ECS3D-nightly-20261218.42-macos-arm64/"
        self.assertIn(top + "libvulkan.1.dylib", names)
        self.assertIn(top + "libvulkan.1.4.363.dylib", names)
        self.assertNotIn(top + "libMoltenVK.dylib", names)

    def test_macos_vulkan_loader_missing_fails(self):
        bin_dir = self.make_bin("macos-arm64")
        sdk = os.path.join(self.root, "sdk")
        _touch(os.path.join(sdk, "lib", "libMoltenVK.dylib"))
        with self.assertRaises(release.ReleaseError):
            release.package(package_args(bin_dir, self.out, "macos-arm64", vulkan_sdk=sdk))
        _touch(os.path.join(sdk, "lib", "libvulkan.1.dylib"))
        self.assertTrue(release.package(package_args(bin_dir, self.out, "macos-arm64", vulkan_sdk=sdk)))

    def test_vulkan_sdk_is_macos_only(self):
        bin_dir = self.make_bin("linux-x64")
        with self.assertRaises(release.ReleaseError):
            release.package(package_args(bin_dir, self.out, "linux-x64", vulkan_sdk=self.root))

    @unittest.skipIf(os.name == "nt", "exec bits are not available on Windows hosts")
    def test_exec_bit_is_kept_in_tar(self):
        bin_dir = self.make_bin("linux-x64")
        os.chmod(os.path.join(bin_dir, "ECS3DServer"), 0o755)
        archive = release.package(package_args(bin_dir, self.out, "linux-x64"))
        with tarfile.open(archive, "r:gz") as bundle:
            member = bundle.getmember("ECS3D-nightly-20261218.42-linux-x64/ECS3DServer")
        self.assertTrue(member.mode & 0o100)

    def test_windows_crt_is_copied(self):
        bin_dir = self.make_bin("windows-x64")
        redist = self.make_redist()
        _touch(os.path.join(redist, "x64", "Microsoft.VC143.CRT", "notes.txt"))
        archive = release.package(package_args(bin_dir, self.out, "windows-x64", windows_crt=redist))
        names = archive_names(archive)
        top = "ECS3D-nightly-20261218.42-windows-x64/"
        self.assertIn(top + "vcruntime140_1.dll", names)
        self.assertNotIn(top + "notes.txt", names)

    def test_windows_crt_is_required(self):
        bin_dir = self.make_bin("windows-x64")
        with self.assertRaises(release.ReleaseError) as caught:
            release.package(package_args(bin_dir, self.out, "windows-x64"))
        self.assertIn("--windows-crt", str(caught.exception))
        self.assertTrue(release.package(package_args(bin_dir, self.out, "windows-x64",
                                                     windows_crt=self.make_redist())))

    def test_windows_crt_fails_when_empty(self):
        bin_dir = self.make_bin("windows-x64")
        redist = os.path.join(self.root, "redist")
        os.makedirs(os.path.join(redist, "x64", "Microsoft.VC143.CRT"))
        with self.assertRaises(release.ReleaseError):
            release.package(package_args(bin_dir, self.out, "windows-x64", windows_crt=redist))

    def test_windows_crt_fails_when_incomplete(self):
        bin_dir = self.make_bin("windows-x64")
        redist = os.path.join(self.root, "redist")
        make_crt(redist, ["vcruntime140.dll", "msvcp140.dll"])
        with self.assertRaises(release.ReleaseError) as caught:
            release.package(package_args(bin_dir, self.out, "windows-x64", windows_crt=redist))
        self.assertIn("vcruntime140_1.dll", str(caught.exception))
        self.assertNotIn("msvcp140.dll", str(caught.exception))
        make_crt(redist)
        self.assertTrue(release.package(package_args(bin_dir, self.out, "windows-x64", windows_crt=redist)))


class ManifestTest(unittest.TestCase):
    def setUp(self):
        self._temp = tempfile.TemporaryDirectory()
        self.addCleanup(self._temp.cleanup)
        self.dist = self._temp.name

    def add_archive(self, platform, content):
        _touch(os.path.join(self.dist, release.archive_name(TAG, platform)), content)

    def add_all(self):
        for platform in release.RELEASED_PLATFORMS:
            self.add_archive(platform, platform.encode())

    def args(self):
        return argparse.Namespace(channel="nightly", version=VERSION, tag=TAG, commit="abc123",
                                  repo="Owner/Repo", dist=self.dist, published="2026-12-18T09:00:00Z")

    def test_manifest_and_sums(self):
        self.add_all()
        release.manifest(self.args())
        with open(os.path.join(self.dist, "manifest.json"), encoding="utf-8") as handle:
            data = json.load(handle)
        self.assertEqual(data["schema"], 1)
        self.assertEqual(data["published"], "2026-12-18T09:00:00Z")
        self.assertEqual(list(data["platforms"]), sorted(release.RELEASED_PLATFORMS))
        entry = data["platforms"]["linux-x64"]
        name = "ECS3D-nightly-20261218.42-linux-x64.tar.gz"
        self.assertEqual(entry["file"], name)
        self.assertEqual(entry["url"], "https://github.com/Owner/Repo/releases/download/" + TAG + "/" + name)
        self.assertEqual(entry["sha256"], hashlib.sha256(b"linux-x64").hexdigest())
        self.assertEqual(entry["size"], len(b"linux-x64"))
        with open(os.path.join(self.dist, "SHA256SUMS"), encoding="utf-8") as handle:
            lines = handle.read().splitlines()
        self.assertEqual(len(lines), 2)
        self.assertEqual(lines, sorted(lines, key=lambda line: line.split("  ")[1]))
        self.assertIn(entry["sha256"] + "  " + name, lines)

    def test_missing_platform_fails(self):
        self.add_archive("linux-x64", b"a")
        with self.assertRaises(release.ReleaseError) as caught:
            release.manifest(self.args())
        self.assertIn("windows-x64", str(caught.exception))
        self.assertNotIn("linux-x64", str(caught.exception))
        self.add_archive("windows-x64", b"b")
        release.manifest(self.args())

    def test_macos_is_not_released(self):
        self.add_archive("linux-x64", b"a")
        self.add_archive("windows-x64", b"b")
        release.manifest(self.args())
        with open(os.path.join(self.dist, "manifest.json"), encoding="utf-8") as handle:
            data = json.load(handle)
        self.assertEqual(list(data["platforms"]), ["linux-x64", "windows-x64"])
        self.add_archive("macos-arm64", b"c")
        with self.assertRaises(release.ReleaseError) as caught:
            release.manifest(self.args())
        self.assertIn(release.archive_name(TAG, "macos-arm64"), str(caught.exception))

    def test_extra_archive_fails(self):
        self.add_all()
        _touch(os.path.join(self.dist, "ECS3D-nightly-20261217.41-linux-x64.tar.gz"))
        with self.assertRaises(release.ReleaseError):
            release.manifest(self.args())
        os.remove(os.path.join(self.dist, "ECS3D-nightly-20261217.41-linux-x64.tar.gz"))
        release.manifest(self.args())


LDD_SAMPLE = """\tlinux-vdso.so.1 (0x00007ffd)
\tlibc.so.6 => /lib/x86_64-linux-gnu/libc.so.6 (0x00007f)
"""

OTOOL_SAMPLE = """/work/pkg/ECS3DClient:
\t@rpath/libVulkanEngine.dylib (compatibility version 0.0.0, current version 0.0.0)
\t@rpath/libvulkan.1.dylib (compatibility version 1.0.0, current version 1.4.363)
\t/usr/lib/libc++.1.dylib (compatibility version 1.0.0, current version 1700.0.0)
\t/System/Library/Frameworks/Metal.framework/Versions/A/Metal (compatibility version 1.0.0)
"""


class DependencyCheckTest(unittest.TestCase):
    def test_ldd_allows_the_vulkan_loader_only(self):
        self.assertEqual(release.ldd_problems(LDD_SAMPLE), [])
        self.assertEqual(release.ldd_problems(LDD_SAMPLE + "\tlibvulkan.so.1 => not found\n"), [])
        problems = release.ldd_problems(LDD_SAMPLE + "\tlibfoo.so.2 => not found\n")
        self.assertEqual(problems, ["libfoo.so.2 => not found"])

    def test_ldd_reports_missing_symbol_versions(self):
        text = LDD_SAMPLE + "\t./libx.so: version `GLIBCXX_3.4.32' not found (required by ./libx.so)\n"
        problems = release.ldd_problems(text)
        self.assertEqual(len(problems), 1)
        self.assertIn("GLIBCXX_3.4.32", problems[0])

    def test_otool_accepts_system_and_packaged_libraries(self):
        names = {"ECS3DClient", "libVulkanEngine.dylib", "libvulkan.1.dylib"}
        self.assertEqual(release.unresolved_macho_dependencies("ECS3DClient", OTOOL_SAMPLE, names), [])

    def test_otool_reports_unpackaged_and_absolute_dependencies(self):
        names = {"ECS3DClient", "libVulkanEngine.dylib"}
        problems = release.unresolved_macho_dependencies("ECS3DClient", OTOOL_SAMPLE, names)
        self.assertEqual(problems, ["ECS3DClient: @rpath/libvulkan.1.dylib"])
        text = OTOOL_SAMPLE + "\t/Users/runner/work/build/vcpkg_installed/lib/libassimp.5.dylib (compatibility)\n"
        problems = release.unresolved_macho_dependencies("ECS3DClient", text, names | {"libvulkan.1.dylib"})
        self.assertEqual(len(problems), 1)
        self.assertIn("/Users/runner/work/build/vcpkg_installed/lib/libassimp.5.dylib", problems[0])

    def test_otool_ignores_a_dylibs_own_install_name(self):
        text = "libfoo.dylib:\n\t@rpath/libfoo.dylib (compatibility version 1.0.0)\n\t/usr/lib/libSystem.B.dylib (x)\n"
        self.assertEqual(release.unresolved_macho_dependencies("libfoo.dylib", text, {"libfoo.dylib"}), [])

    def test_otool_skips_the_header_of_each_universal_slice(self):
        text = ("/tmp/x/libvulkan.1.4.dylib (architecture x86_64):\n\t@rpath/libvulkan.1.dylib (compatibility)\n"
                "\t/usr/lib/libSystem.B.dylib (x)\n"
                "/tmp/x/libvulkan.1.4.dylib (architecture arm64):\n\t@rpath/libvulkan.1.dylib (compatibility)\n")
        names = {"libvulkan.1.4.dylib", "libvulkan.1.dylib"}
        self.assertEqual(release.unresolved_macho_dependencies("libvulkan.1.4.dylib", text, names), [])
        problems = release.unresolved_macho_dependencies("libvulkan.1.4.dylib", text, {"libvulkan.1.4.dylib"})
        self.assertEqual(problems, ["libvulkan.1.4.dylib: @rpath/libvulkan.1.dylib"] * 2)


class ExtractArchiveTest(unittest.TestCase):
    def setUp(self):
        self._temp = tempfile.TemporaryDirectory()
        self.addCleanup(self._temp.cleanup)
        self.root = self._temp.name

    def make_archive(self, kind, tops):
        source = os.path.join(self.root, "source-" + kind + str(len(tops)))
        for top in tops:
            _touch(os.path.join(source, top, "file.txt"))
        archive = os.path.join(self.root, f"a{len(tops)}.{kind}")
        if kind == "zip":
            with zipfile.ZipFile(archive, "w") as bundle:
                for top in tops:
                    bundle.write(os.path.join(source, top, "file.txt"), top + "/file.txt")
        else:
            with tarfile.open(archive, "w:gz") as bundle:
                for top in tops:
                    bundle.add(os.path.join(source, top), arcname=top)
        return archive

    def test_one_top_level_folder_is_accepted_and_two_are_rejected(self):
        for kind in ["zip", "tar.gz"]:
            one = release.extract_archive(self.make_archive(kind, ["only"]), os.path.join(self.root, "x1" + kind))
            self.assertTrue(os.path.isfile(os.path.join(one, "file.txt")))
            with self.assertRaises(release.ReleaseError):
                release.extract_archive(self.make_archive(kind, ["a", "b"]), os.path.join(self.root, "x2" + kind))


class MainTest(unittest.TestCase):
    def run_version(self, date):
        with tempfile.TemporaryDirectory() as root:
            version_file = os.path.join(root, "VERSION")
            with open(version_file, "w", encoding="utf-8") as handle:
                handle.write("0.1.0\n")
            out, err = io.StringIO(), io.StringIO()
            with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                code = release.main(["version", "--channel", "nightly", "--date", date, "--run", "42",
                                     "--version-file", version_file])
        return code, out.getvalue(), err.getvalue()

    def test_main_returns_zero_on_success(self):
        code, out, _ = self.run_version("20261218")
        self.assertEqual(code, 0)
        self.assertIn("tag=" + TAG, out)

    def test_main_reports_release_errors(self):
        code, _, err = self.run_version("2026")
        self.assertEqual(code, 1)
        self.assertTrue(err.startswith("error:"))


class SmokeArgumentsTest(unittest.TestCase):
    def test_smoke_defaults_and_choices(self):
        args = release.build_parser().parse_args(["smoke", "--archive", "a.zip", "--platform", "windows-x64"])
        self.assertEqual(args.timeout, 90)
        with self.assertRaises(SystemExit):
            release.build_parser().parse_args(["smoke", "--archive", "a.zip", "--platform", "plan9"])


if __name__ == "__main__":
    unittest.main()
