"""Host-only Android packaging checks. No SDK, Gradle, network or device required."""
import contextlib
import importlib.util
import io
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch


spec = importlib.util.spec_from_file_location("build_package", Path(__file__).with_name("build-package.py"))
package = importlib.util.module_from_spec(spec)
spec.loader.exec_module(package)


class StageTests(unittest.TestCase):
    def stage(self, system, abi, *, ionice=True, sly3="ON", stale=False):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        root = Path(directory.name)
        sdk = root / "SDK"
        ndk = sdk / "ndk" / package.NDK_VERSION
        host = "darwin-x86_64" if system == "Darwin" else "linux-x86_64"
        tools = ndk / "toolchains/llvm/prebuilt" / host
        triple = "aarch64-linux-android" if abi == "arm64-v8a" else "x86_64-linux-android"
        native = root / "build" / ("android-arm64" if abi == "arm64-v8a" else "android-x86_64")
        deps = root / "build/android-deps" / abi / "install"

        def create(path, text="stub"):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding="utf-8")
            return path

        create(ndk / "build/cmake/android.toolchain.cmake")
        create(tools / "bin/llvm-strip")
        create(tools / "sysroot/usr/lib" / triple / "libc++_shared.so", host + " " + triple)
        create(root / "licenses/README")
        create(root / "THIRD_PARTY_NOTICES.md")
        create(root / "android/SDL-LICENSE.txt")
        create(native / "CMakeCache.txt", "CANE_BUILD_SLY1:BOOL=OFF\nCANE_BUILD_SLY3:BOOL=" + sly3 + "\n")
        for library in ("safehouse", "cane-extractor", "Sly2-Release", "hook_impl", "main_hook"):
            create(native / "lib" / ("lib" + library + ".so"))
        if sly3 == "ON" or stale:
            create(native / "lib/libSly3-Release.so")
        if stale:
            create(native / "lib/libSly1-Release.so")
        for library in ("SDL2", "avcodec", "avformat", "avutil", "swscale"):
            create(deps / "lib" / ("lib" + library + ".so"))
        xr = create(root / "libopenxr_loader.so")
        commands = []

        def fake_run(argv, **kwargs):
            commands.append([str(part) for part in argv])

        def which(tool):
            if tool == "ionice" and not ionice:
                return None
            return "/usr/bin/" + tool

        args = ["build-package.py", "--sdk", str(sdk), "--abi", abi, "--no-bentley", "--native-only"]
        with patch.object(package, "ROOT", root), patch.object(package, "openxr_loader", return_value=xr), \
                patch.object(sys, "argv", args), patch("platform.system", return_value=system), \
                patch("shutil.which", side_effect=which), patch("subprocess.run", side_effect=fake_run), \
                patch.dict(os.environ, {"SAFEHOUSE_VERSION": ""}), contextlib.redirect_stdout(io.StringIO()):
            package.main()

        jni = root / "build/android-package" / abi / "jniLibs" / abi
        self.assertEqual((jni / "libc++_shared.so").read_text(), host + " " + triple)
        self.assertEqual((jni / "libSly3-Release.so").is_file(), sly3 == "ON")
        self.assertFalse((jni / "libSly1-Release.so").exists())
        self.assertEqual((jni / "libhook_impl.so").is_file(), abi == "arm64-v8a")
        for command in commands[:3]:
            self.assertEqual(command[:3], ["nice", "-n", "19"])
            self.assertEqual("ionice" in command, system == "Linux" and ionice)
        for command in commands[3:]:
            self.assertEqual(command[0], str(tools / "bin/llvm-strip"))

    def test_linux_arm64(self):
        self.stage("Linux", "arm64-v8a")

    def test_linux_no_ionice(self):
        self.stage("Linux", "x86_64", ionice=False)

    def test_macos_arm64(self):
        self.stage("Darwin", "arm64-v8a")

    def test_macos_emulator(self):
        self.stage("Darwin", "x86_64")

    def test_disabled_games_do_not_leak_from_old_build(self):
        self.stage("Linux", "arm64-v8a", sly3="OFF", stale=True)

    def test_missing_enabled_library_remains_required(self):
        library = Path(__file__).with_name("missing-libSly3-Release.so")
        for value in ("ON", "YES", "1", "TRUE"):
            self.assertTrue(package.game_enabled("CANE_BUILD_SLY3:BOOL=" + value, "CANE_BUILD_SLY3", library))
        self.assertFalse(package.game_enabled("CANE_BUILD_SLY3_EXTRAS:BOOL=ON", "CANE_BUILD_SLY3", library))

    def test_unset_cache_options_fall_back_to_existing_files(self):
        self.assertTrue(package.game_enabled("", "CANE_BUILD_SLY3", Path(__file__)))
        for value in ("OFF", "NO", "0", "false"):
            self.assertFalse(package.game_enabled("CANE_BUILD_SLY3:BOOL=" + value, "CANE_BUILD_SLY3", Path(__file__)))


if __name__ == "__main__":
    unittest.main()
