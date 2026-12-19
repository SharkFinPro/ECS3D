"""Unit tests for the release script, run against fake build trees in temp directories."""
import argparse
import hashlib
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


def package_args(bin_dir, out_dir, platform, **extra):
    values = dict(bin=bin_dir, platform=platform, version=VERSION, tag=TAG, commit="abc123", out_dir=out_dir,
                  channel="nightly", vcpkg_installed=None, windows_crt=None)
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
        archive = release.package(package_args(bin_dir, self.out, "windows-x64"))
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
            release.package(package_args(bin_dir, self.out, "windows-x64"))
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
        for unwanted in ["libstatic.a", "manual-link/libmanual.so", "libmanual.so", "libdebug.so", "libmeta.so"]:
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

    def test_windows_crt_is_copied(self):
        bin_dir = self.make_bin("windows-x64")
        redist = os.path.join(self.root, "redist")
        _touch(os.path.join(redist, "x64", "Microsoft.VC143.CRT", "vcruntime140.dll"))
        _touch(os.path.join(redist, "x64", "Microsoft.VC143.CRT", "notes.txt"))
        archive = release.package(package_args(bin_dir, self.out, "windows-x64", windows_crt=redist))
        names = archive_names(archive)
        top = "ECS3D-nightly-20261218.42-windows-x64/"
        self.assertIn(top + "vcruntime140.dll", names)
        self.assertNotIn(top + "notes.txt", names)

    def test_windows_crt_fails_when_empty(self):
        bin_dir = self.make_bin("windows-x64")
        redist = os.path.join(self.root, "redist")
        os.makedirs(os.path.join(redist, "x64", "Microsoft.VC143.CRT"))
        with self.assertRaises(release.ReleaseError):
            release.package(package_args(bin_dir, self.out, "windows-x64", windows_crt=redist))
        _touch(os.path.join(redist, "x64", "Microsoft.VC143.CRT", "msvcp140.dll"))
        self.assertTrue(release.package(package_args(bin_dir, self.out, "windows-x64", windows_crt=redist)))


class ManifestTest(unittest.TestCase):
    def setUp(self):
        self._temp = tempfile.TemporaryDirectory()
        self.addCleanup(self._temp.cleanup)
        self.dist = self._temp.name

    def add_archive(self, platform, content):
        _touch(os.path.join(self.dist, release.archive_name(TAG, platform)), content)

    def add_all(self):
        for platform in release.PLATFORMS:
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
        self.assertEqual(list(data["platforms"]), sorted(release.PLATFORMS))
        entry = data["platforms"]["linux-x64"]
        name = "ECS3D-nightly-20261218.42-linux-x64.tar.gz"
        self.assertEqual(entry["file"], name)
        self.assertEqual(entry["url"], "https://github.com/Owner/Repo/releases/download/" + TAG + "/" + name)
        self.assertEqual(entry["sha256"], hashlib.sha256(b"linux-x64").hexdigest())
        self.assertEqual(entry["size"], len(b"linux-x64"))
        with open(os.path.join(self.dist, "SHA256SUMS"), encoding="utf-8") as handle:
            lines = handle.read().splitlines()
        self.assertEqual(len(lines), 3)
        self.assertEqual(lines, sorted(lines, key=lambda line: line.split("  ")[1]))
        self.assertIn(entry["sha256"] + "  " + name, lines)

    def test_missing_platform_fails(self):
        self.add_archive("linux-x64", b"a")
        self.add_archive("windows-x64", b"b")
        with self.assertRaises(release.ReleaseError) as caught:
            release.manifest(self.args())
        self.assertIn("macos-arm64", str(caught.exception))
        self.assertNotIn("linux-x64", str(caught.exception))
        self.add_archive("macos-arm64", b"c")
        release.manifest(self.args())

    def test_extra_archive_fails(self):
        self.add_all()
        _touch(os.path.join(self.dist, "ECS3D-nightly-20261217.41-linux-x64.tar.gz"))
        with self.assertRaises(release.ReleaseError):
            release.manifest(self.args())
        os.remove(os.path.join(self.dist, "ECS3D-nightly-20261217.41-linux-x64.tar.gz"))
        release.manifest(self.args())


class SmokeArgumentsTest(unittest.TestCase):
    def test_smoke_defaults_and_choices(self):
        args = release.build_parser().parse_args(["smoke", "--archive", "a.zip", "--platform", "windows-x64"])
        self.assertEqual(args.timeout, 90)
        with self.assertRaises(SystemExit):
            release.build_parser().parse_args(["smoke", "--archive", "a.zip", "--platform", "plan9"])


if __name__ == "__main__":
    unittest.main()
