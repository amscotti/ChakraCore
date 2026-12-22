#!/usr/bin/env python3
#-------------------------------------------------------------------------------------------------------
# Copyright (c) ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
"""Focused failure-path tests for the B1-B3 build verification tools.

Run with: python3 tools/build/test_build_tools.py
The fixtures are private temporary trees; no engine sources or installed
artifacts are changed.
"""

import contextlib
import copy
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import platform
import shutil
import signal
import stat
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
sys.path.insert(0, str(HERE))
import common
import check_fulljit
import check_gcstress
import check_jit
import check_metadata
import check_metadata_linux
import check_metadata_windows
import check_native
import check_nodeapi
import check_chakracore_exports
import check_regression
import check_regression_linux
import check_regression_windows
import check_sanitize
import check_smoke_windows
import check_wasm_p1
import gen_nodeapi_exports
import install_profile
import test_incremental


def load_verifier():
    spec = importlib.util.spec_from_file_location(
        "verify_b1_review_test", ROOT / "tools/build-contract/verify_b1.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class B1VerdictTests(unittest.TestCase):
    def run_verifier(self, reference=False, reference_matches=True, preserve_live=False):
        verifier = load_verifier()
        with tempfile.TemporaryDirectory(prefix="b1-verdict-test-") as tmp:
            root = Path(tmp)
            config = b"fixture config\n"
            doc_files = ["pal/src/fixture%d.cpp" % i for i in range(91)]
            if reference:
                ref = root / verifier.REFERENCE_CONFIG
                ref.parent.mkdir(parents=True)
                ref.write_bytes(config if reference_matches else b"wrong\n")
            log_path = root / "evidence.log"
            live_markers = [root / ".zig-cache/review-marker", root / "zig-out/review-marker"]
            if preserve_live:
                for path in live_markers:
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_bytes(b"existing profile output\n")

            def run(cmd, timeout, cwd=None):
                if cmd == verifier.ZIG + ["version"]:
                    return 0, "0.17.0\n", 0
                if cmd == verifier.ZIG + ["env"]:
                    return 0, "fixture zig env\n", 0
                if cmd[:len(verifier.ZIG) + 1] == verifier.ZIG + ["build"] and not any(
                        arg.startswith("-D") for arg in cmd):
                    prefix = Path(cmd[cmd.index("--prefix") + 1]) if "--prefix" in cmd else root / "zig-out"
                    gen = prefix / verifier.GENERATED_CONFIG.removeprefix("zig-out/")
                    gen.parent.mkdir(parents=True)
                    gen.write_bytes(config)
                    archive = prefix / verifier.ARCHIVE_B2.removeprefix("zig-out/")
                    archive.parent.mkdir(parents=True)
                    archive.write_bytes(b"fixture archive")
                    return 0, "95/95 checks match the contract\n", 0
                if cmd[:2] == ["ar", "t"]:
                    members = ["__.SYMDEF"] + [
                        "%04d-%s.o" % (i, Path(src).name)
                        for i, src in enumerate(doc_files)]
                    return 0, "\n".join(members), 0
                if cmd[0] == "cmp":
                    return (0 if reference_matches else 1), "", 0
                if cmd[:len(verifier.ZIG) + 1] == verifier.ZIG + ["build"]:
                    # Every negative gate emits its named diagnostics.
                    messages = [word for case in verifier.FAIL_CASES
                                for word in case["want"]]
                    return 1, "build error: " + " ".join(messages), 0
                raise AssertionError("unexpected command: %r" % cmd)

            output = io.StringIO()
            with mock.patch.object(verifier, "ROOT", str(root)), \
                    mock.patch.object(verifier, "EXPECTED_CONFIG_MD5",
                                      hashlib.md5(config).hexdigest()), \
                    mock.patch.object(verifier, "FAIL_CASES",
                                      copy.deepcopy(verifier.FAIL_CASES)), \
                    mock.patch.object(verifier, "run", side_effect=run), \
                    mock.patch.object(verifier, "expected_objects_from_doc",
                                      return_value=(doc_files, set(doc_files))), \
                    mock.patch.object(verifier.shutil, "which", return_value="mise"), \
                    mock.patch.object(sys, "argv", ["verify_b1.py", "--log", str(log_path)]), \
                    contextlib.redirect_stdout(output):
                rc = verifier.main()
            if preserve_live:
                self.assertTrue(all(path.is_file() and path.read_bytes() == b"existing profile output\n"
                                    for path in live_markers), "B1 verifier destroyed live profile state")
            return rc, output.getvalue()

    def test_verifier_preserves_existing_cache_and_installed_profiles(self):
        rc, _ = self.run_verifier(preserve_live=True)
        self.assertEqual(rc, 0)

    def test_clean_checkout_verdict_does_not_require_optional_reference(self):
        rc, output = self.run_verifier()
        self.assertEqual(rc, 0)
        self.assertIn("SUMMARY: 14/14 PASS", output)
        self.assertIn("verify_b1: PASS\n", output)

    def test_local_reference_comparison_keeps_its_own_verdict(self):
        rc, output = self.run_verifier(reference=True)
        self.assertEqual(rc, 0)
        self.assertIn("SUMMARY: 15/15 PASS", output)
        self.assertIn("verify_b1: PASS\n", output)

    def test_reference_mismatch_cannot_emit_success_verdict(self):
        rc, output = self.run_verifier(reference=True, reference_matches=False)
        self.assertEqual(rc, 1)
        self.assertNotIn("verify_b1: PASS\n", output)
        self.assertIn("verify_b1: FAIL\n", output)

    def test_source_validator_fails_on_missing_compile_database_members(self):
        with tempfile.TemporaryDirectory(prefix="contract-test-") as tmp:
            database = Path(tmp) / "compile_commands.json"
            database.write_text(json.dumps([]))
            proc = subprocess.run(
                [sys.executable, str(ROOT / "tools/build-contract/validate_contract.py"),
                 "--database", str(database)], capture_output=True, text=True,
                timeout=30)
            self.assertIn("MISSING from DB (564)", proc.stdout)
            self.assertEqual(proc.returncode, 1)

    @unittest.skipUnless(sys.platform == "darwin" and platform.machine() in ("arm64", "aarch64")
                         and shutil.which("mise"), "requires the native Mac Zig toolchain")
    def test_non_object_sdk_settings_fail_clearly(self):
        with tempfile.TemporaryDirectory(prefix="sdk-settings-test-") as tmp:
            (Path(tmp) / "SDKSettings.json").write_text("[]")
            proc = subprocess.run(["mise", "exec", "--", "zig", "build",
                                   "-Dsdk-path=" + tmp], cwd=ROOT,
                                  capture_output=True, text=True, timeout=30)
            self.assertNotEqual(proc.returncode, 0)
            self.assertIn("SDKSettings.json root must be an object", proc.stderr)

    @unittest.skipUnless(sys.platform == "darwin" and platform.machine() in ("arm64", "aarch64")
                         and shutil.which("mise"), "requires the native Mac Zig toolchain")
    def test_foreign_object_format_fails_before_probing(self):
        proc = subprocess.run(["mise", "exec", "--", "zig", "build", "-Dofmt=elf"],
                              cwd=ROOT, capture_output=True, text=True, timeout=30)
        self.assertNotEqual(proc.returncode, 0)
        self.assertIn("unsupported object format elf", proc.stderr)
        self.assertNotIn("pal-config:", proc.stderr)


class IncrementalFailureTests(unittest.TestCase):
    def test_touch_restores_source_and_propagates_failure(self):
        with tempfile.TemporaryDirectory(prefix="incremental-test-") as tmp:
            source = Path(tmp) / "build.zig"
            source.write_bytes(b"original\n")
            before = source.stat().st_mtime_ns
            with mock.patch.object(test_incremental, "ROOT", tmp):
                with self.assertRaisesRegex(RuntimeError, "build failed"):
                    with test_incremental.touched("build.zig", "// probe\n"):
                        raise RuntimeError("build failed")
            self.assertEqual(source.read_bytes(), b"original\n")
            self.assertEqual(source.stat().st_mtime_ns, before)

    @unittest.skipUnless(os.name == "posix", "POSIX exec-bit repair semantics")
    def test_installer_repairs_execute_permission_without_changing_bytes(self):
        with tempfile.TemporaryDirectory(prefix="install-mode-test-") as tmp:
            src, dest = Path(tmp) / "source-ch", Path(tmp) / "installed-ch"
            src.write_bytes(b"same binary bytes")
            dest.write_bytes(src.read_bytes())
            src.chmod(0o755)
            dest.chmod(0o644)
            self.assertTrue(install_profile.copy_if_changed(str(src), str(dest)))
            self.assertEqual(stat.S_IMODE(dest.stat().st_mode), 0o755)
            self.assertEqual(dest.read_bytes(), src.read_bytes())
            self.assertFalse(install_profile.copy_if_changed(str(src), str(dest)))


class ProfileInstallerTests(unittest.TestCase):
    """Confinement and no-op tests for tools/build/install_profile.py.

    Every fixture lives in a private temporary root. main() derives the
    checkout root from __file__, so the fixture writes its own
    out/<profile> and never touches the real out/jit.
    """

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory(prefix="install-profile-test-")
        self.root = Path(self._tmp.name)
        (self.root / "tools/build").mkdir(parents=True)
        self.script = self.root / "tools/build/install_profile.py"
        self.script.write_text("# fixture installer path\n")
        self.src = self.root / "source/ch"
        self.src.parent.mkdir()
        self.src.write_bytes(b"fixture ch binary\n")
        self.src.chmod(0o755)
        self.dest = self.root / "out/jit"

    def tearDown(self):
        self._tmp.cleanup()

    def install(self, maps, symlinks=()):
        argv = ["install_profile.py", "--profile", "jit", "--dest", "out/jit"]
        argv.extend("--map=" + item for item in maps)
        argv.extend("--symlink=" + item for item in symlinks)
        stdout, stderr = io.StringIO(), io.StringIO()
        with mock.patch.object(install_profile, "__file__", str(self.script)), \
                contextlib.redirect_stdout(stdout), \
                contextlib.redirect_stderr(stderr):
            rc = install_profile.main(argv)
        return rc, stdout.getvalue(), stderr.getvalue()

    def assert_install_fails(self, result, needle):
        rc, stdout, stderr = result
        self.assertEqual(rc, 1, stdout + stderr)
        self.assertIn("install_profile: FAIL:", stderr)
        self.assertIn(needle, stderr)

    @unittest.skipUnless(os.name == "posix", "POSIX modes, inodes, and symlinks")
    def test_normal_install_and_noop_preserve_inode_and_mtime(self):
        result = self.install(["ch=" + str(self.src)],
                              ["libch.dylib=ch"])
        self.assertEqual(result[0], 0, result[2])
        installed = self.dest / "ch"
        self.assertEqual(installed.read_bytes(), self.src.read_bytes())
        self.assertEqual(stat.S_IMODE(installed.stat().st_mode), 0o755)
        self.assertEqual(os.readlink(self.dest / "libch.dylib"), "ch")
        self.assertEqual((self.dest / ".profile").read_text(), "jit\n")
        self.assertEqual((self.dest / ".manifest").read_text(),
                         ".profile\nch\nlibch.dylib\n")
        first = installed.stat()

        result = self.install(["ch=" + str(self.src)],
                              ["libch.dylib=ch"])
        self.assertEqual(result[0], 0, result[2])
        self.assertIn("0 copied", result[1])
        second = installed.stat()
        self.assertEqual(first.st_ino, second.st_ino)
        self.assertEqual(first.st_mtime_ns, second.st_mtime_ns)
        self.assertEqual(os.readlink(self.dest / "libch.dylib"), "ch")

    def test_symlinked_profile_root_is_rejected_before_writing_target(self):
        target = self.root / "out/release-shared"
        target.mkdir(parents=True)
        sentinel = target / "keep"
        sentinel.write_bytes(b"release profile state\n")
        self.dest.symlink_to("release-shared", target_is_directory=True)

        self.assert_install_fails(self.install(["ch=" + str(self.src)]),
                                  "linked profile root")
        self.assertEqual(sentinel.read_bytes(), b"release profile state\n")
        self.assertEqual(sorted(path.name for path in target.iterdir()),
                         ["keep"])

    def test_symlinked_profile_root_to_external_path_is_rejected(self):
        escape = self.root / "escape"
        self.dest.parent.mkdir(parents=True)
        self.dest.symlink_to("../escape", target_is_directory=True)

        self.assert_install_fails(self.install(["ch=" + str(self.src)]),
                                  "linked profile root")
        self.assertFalse(escape.exists())

    def test_in_prefix_symlinked_parent_blocks_map_without_aliasing(self):
        (self.dest / "escape").mkdir(parents=True)
        (self.dest / "bin").symlink_to("escape", target_is_directory=True)

        self.assert_install_fails(
            self.install(["bin/ch=" + str(self.src)]), "symlinked component")
        self.assertFalse((self.dest / "escape/ch").exists())
        self.assertFalse((self.dest / ".profile").exists())
        self.assertFalse((self.dest / ".manifest").exists())

    def test_map_through_in_prefix_symlink_does_not_overwrite_target(self):
        real = self.dest / "real"
        real.mkdir(parents=True)
        victim = real / "userfile"
        victim.write_bytes(b"original user data\n")
        before = victim.stat()
        (self.dest / "linkdir").symlink_to("real", target_is_directory=True)

        self.assert_install_fails(
            self.install(["ch=" + str(self.src),
                          "linkdir/userfile=" + str(self.src)]),
            "symlinked component")
        self.assertEqual(victim.read_bytes(), b"original user data\n")
        after = victim.stat()
        self.assertEqual(before.st_ino, after.st_ino)
        self.assertEqual(before.st_mtime_ns, after.st_mtime_ns)
        self.assertFalse((self.dest / "ch").exists())
        self.assertFalse((self.dest / ".profile").exists())
        self.assertFalse((self.dest / ".manifest").exists())

    def test_symlinked_parent_resolving_outside_prefix_is_rejected(self):
        escape = self.root / "escape"
        escape.mkdir()
        self.dest.mkdir(parents=True)
        (self.dest / "bin").symlink_to(str(escape), target_is_directory=True)

        self.assert_install_fails(
            self.install(["bin/ch=" + str(self.src)]), "symlinked component")
        self.assertFalse((escape / "ch").exists())

    def test_orphan_through_in_prefix_symlink_does_not_delete_target(self):
        real = self.dest / "real"
        real.mkdir(parents=True)
        victim = real / "userfile"
        victim.write_bytes(b"keep this\n")
        before = victim.stat()
        (self.dest / "linkdir").symlink_to("real", target_is_directory=True)
        (self.dest / ".manifest").write_text("linkdir/userfile\n")

        self.assert_install_fails(self.install(["ch=" + str(self.src)]),
                                  "symlinked component")
        self.assertEqual(victim.read_bytes(), b"keep this\n")
        after = victim.stat()
        self.assertEqual(before.st_ino, after.st_ino)
        self.assertEqual(before.st_mtime_ns, after.st_mtime_ns)
        self.assertFalse((self.dest / "ch").exists())
        self.assertEqual((self.dest / ".manifest").read_text(),
                         "linkdir/userfile\n")

    def test_symlink_targets_must_be_bare_relative_names(self):
        targets = ("../escape", "sub/escape", "sub\\escape",
                   "/tmp/escape", "..", "lib..so")
        for target in targets:
            with self.subTest(target=target):
                self.assert_install_fails(
                    self.install(["ch=" + str(self.src)],
                                 ["esc=" + target]),
                    "bare relative name")
                self.assertFalse((self.dest / "esc").exists())
                self.assertFalse((self.dest / "esc").is_symlink())
                self.assertFalse((self.dest / "ch").exists())
                self.assertFalse((self.dest / ".profile").exists())

    def test_symlink_replacement_is_atomic_and_targets_untouched(self):
        self.dest.mkdir(parents=True)
        old = self.dest / "libch.1.dylib"
        new = self.dest / "libch.2.dylib"
        old.write_bytes(b"old target\n")
        new.write_bytes(b"new target\n")
        link = self.dest / "libch.dylib"
        link.symlink_to("libch.1.dylib")
        old_before = old.stat()
        new_before = new.stat()

        result = self.install(["ch=" + str(self.src)],
                              ["libch.dylib=libch.2.dylib"])
        self.assertEqual(result[0], 0, result[2])
        self.assertEqual(os.readlink(link), "libch.2.dylib")
        self.assertEqual(old.read_bytes(), b"old target\n")
        self.assertEqual(new.read_bytes(), b"new target\n")
        self.assertEqual(old.stat().st_mtime_ns, old_before.st_mtime_ns)
        self.assertEqual(new.stat().st_mtime_ns, new_before.st_mtime_ns)
        self.assertFalse(any(name.endswith(".tmp")
                             for name in os.listdir(self.dest)))

        # A failed swap leaves the previous link and both targets intact.
        link.unlink()
        link.symlink_to("libch.1.dylib")
        with mock.patch.object(install_profile.os, "replace",
                               side_effect=OSError("injected replace failure")):
            with self.assertRaises(OSError):
                install_profile.symlink_if_changed("libch.2.dylib",
                                                   str(link))
        self.assertEqual(os.readlink(link), "libch.1.dylib")
        self.assertEqual(old.read_bytes(), b"old target\n")
        self.assertEqual(new.read_bytes(), b"new target\n")
        self.assertFalse(any(name.endswith(".tmp")
                             for name in os.listdir(self.dest)))


class NativeVerdictTests(unittest.TestCase):
    def test_property_assertion_diagnostic_cannot_pass(self):
        text = "\n".join(suite + " : PASS" for suite in check_native.STATIC_SUITES)
        text += "\n" + check_native.SHARED_IGNORE + "\nJsObjectDeleteProperty failed\n"
        self.assertTrue(check_native.check_output_static(text))

    def test_shared_gate_rejects_duplicate_ignores_hiding_a_missing_suite(self):
        ignores = list(check_native.STATIC_SUITES)
        ignores[-1] = ignores[0]
        shared = "\n".join(suite + " : PASS" for suite in check_native.SHARED_SUITES)
        text = shared + "\n" + "\n".join(
            "Ignoring " + suite for suite in ignores)
        self.assertTrue(check_native.check_output(text))

    def test_shared_gate_requires_all_seven_shared_suites(self):
        ignores = "\n".join("Ignoring " + suite for suite in check_native.STATIC_SUITES)
        all_shared = "\n".join(suite + " : PASS" for suite in check_native.SHARED_SUITES)
        self.assertEqual(check_native.check_output(all_shared + "\n" + ignores), [])
        for missing in check_native.SHARED_SUITES:
            partial = "\n".join(
                suite + " : PASS" for suite in check_native.SHARED_SUITES if suite != missing
            )
            self.assertTrue(
                check_native.check_output(partial + "\n" + ignores),
                f"dropping {missing} must fail check_native.check_output",
            )

    def test_pass_text_must_be_a_complete_line(self):
        ignores = "\n".join("Ignoring " + suite for suite in check_native.STATIC_SUITES)
        shared_bad = "\n".join("NOT " + suite + " : PASS" for suite in check_native.SHARED_SUITES)
        self.assertTrue(check_native.check_output(shared_bad + "\n" + ignores))
        static = "\n".join("NOT " + suite + " : PASS"
                           for suite in check_native.STATIC_SUITES)
        self.assertTrue(check_native.check_output_static(
            static + "\n" + check_native.SHARED_IGNORE))

    @unittest.skipUnless(
        sys.platform != "win32" and shutil.which("make") and shutil.which("bash"),
        "native POSIX test harness requires bash and make",
    )
    def test_native_sample_success_text_does_not_hide_nonzero_exit(self):
        with tempfile.TemporaryDirectory(prefix="native-status-test-") as tmp:
            root = Path(tmp)
            work = root / "native-tests"
            work.mkdir()
            for suite in ("test-static-char", "test-shared-basic"):
                (work / suite).mkdir()
                (work / suite / "Platform.js").write_text("// fixture\n")
            sample = work / "test-static-char/sample.o"
            sample.write_text("#!/bin/sh\nprintf 'SUCCESS\\n'\nexit 9\n")
            sample.chmod(0o755)
            ch = root / "ch"
            ch.write_text("#!%s\nimport os\n"
                          "if os.path.basename(os.getcwd()) == 'test-shared-basic':\n"
                          "    print('# IGNORE_THIS_TEST')\n"
                          "else:\n"
                          "    print('all:\\n\\t@true')\n" % sys.executable)
            ch.chmod(0o755)
            proc = subprocess.run(
                ["bash", str(ROOT / "test/native-tests/test_native.sh"),
                 str(ch), "Debug", "clang", "clang++", str(ROOT)],
                cwd=work, capture_output=True, text=True, timeout=30)
            self.assertNotEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            self.assertNotIn("test-static-char : PASS", proc.stdout)
            self.assertIn("test-static-char FAILED", proc.stdout + proc.stderr)

    def test_makefile_static_link_darwin_positive_and_negative(self):
        good = (
            "PLATFORM=darwin\n"
            "LDIR=$(LIB)/libChakraCoreStatic.a\n"
            "FORCE_STARTS=-Wl,-force_load,\n"
        )
        self.assertIsNone(
            check_native.check_makefile_links_static(good, "test-static-char"))
        self.assertIsNotNone(check_native.check_makefile_links_static(
            "LDIR=$(LIB)/libChakraCoreStatic.a\nFORCE_STARTS=-Wl,-force_load,\n",
            "test-static-char"))
        self.assertIsNotNone(check_native.check_makefile_links_static(
            "PLATFORM=darwin\nLDIR=$(LIB)/libChakraCore.dylib\nFORCE_STARTS=-Wl,-force_load,\n",
            "test-static-char"))
        self.assertIsNotNone(check_native.check_makefile_links_static(
            "PLATFORM=darwin\nLDIR=$(LIB)/libChakraCoreStatic.a\n",
            "test-static-char"))
        # Bare force_load without -Wl,-force_load, is rejected on darwin.
        self.assertIsNotNone(check_native.check_makefile_links_static(
            "PLATFORM=darwin\nLDIR=$(LIB)/libChakraCoreStatic.a\n# force_load\n",
            "test-static-char"))

    def test_makefile_static_link_linux_positive_and_negative(self):
        good_linux = (
            "PLATFORM=linux\n"
            "ARCH=AMD64\n"
            "LDIR=$(LIBRARY_PATH)/libChakraCoreStatic.a \n"
            "ifeq (darwin, ${PLATFORM})\n"
            "\tFORCE_STARTS=-Wl,-force_load,\n"
            "\tFORCE_ENDS=\n"
            "else\n"
            "\tFORCE_STARTS=-Wl,--whole-archive\n"
            "\tFORCE_ENDS=-Wl,--no-whole-archive\n"
            "endif\n"
            "\t$(CC) sample.cpp $(CFLAGS) $(FORCE_STARTS) $(LDIR) $(FORCE_ENDS) $(LIBS)\n"
        )
        self.assertIsNone(check_native.check_makefile_links_static(
            good_linux, "test-static-char"))
        # Linux Makefile must not pass vacuously via the inactive darwin branch.
        vacuous_linux = (
            "PLATFORM=linux\n"
            "LDIR=$(LIBRARY_PATH)/libChakraCoreStatic.a\n"
            "ifeq (darwin, ${PLATFORM})\n"
            "\tFORCE_STARTS=-Wl,-force_load,\n"
            "endif\n"
            "\t$(CC) sample.cpp $(FORCE_STARTS) $(LDIR) $(FORCE_ENDS)\n"
        )
        self.assertIsNotNone(check_native.check_makefile_links_static(
            vacuous_linux, "test-static-char"))
        self.assertIsNotNone(check_native.check_makefile_links_static(
            good_linux.replace("--whole-archive", "--bogus"),
            "test-static-char"))
        self.assertIsNotNone(check_native.check_makefile_links_static(
            good_linux.replace("--no-whole-archive", "--bogus"),
            "test-static-char"))
        self.assertIsNotNone(check_native.check_makefile_links_static(
            good_linux.replace("$(FORCE_STARTS) $(LDIR) $(FORCE_ENDS)", "$(LDIR)"),
            "test-static-char"))
        self.assertIsNotNone(check_native.check_makefile_links_static(
            good_linux.replace("libChakraCoreStatic.a", "libChakraCore.so"),
            "test-static-char"))


@unittest.skipUnless(os.name == "posix", "the check_jit stub binary is a POSIX shell script")
class CheckJitTests(unittest.TestCase):
    """Tests for tools/build/check_jit.py debug flaglist + Release fallback."""

    def make_stub_ch(self, root, *, release=False, fail_run=False,
                     wrong_stdout=False, fail_forcenative=False,
                     no_trace=False, with_dylib=True):
        bindir = root / "bin"
        bindir.mkdir(parents=True, exist_ok=True)
        if with_dylib:
            dylib_name = ("libChakraCore.dylib" if sys.platform == "darwin"
                          else "libChakraCore.so")
            (bindir / dylib_name).write_bytes(b"stub\n")
        log_path = root / "invocations.log"
        ch = bindir / "ch"
        want_lines = "\\n".join(check_jit.WANT)
        if release:
            help_body = ("printf 'Note: [flaglist] is not supported in "
                         "Release builds; try a Debug or Test build.\\n'")
        else:
            help_body = "printf 'Usage: ch [flaglist] <source file>\\n'"
        if fail_run:
            run_body = "printf 'simulated crash\\n' >&2\nexit 1"
        elif wrong_stdout:
            run_body = "printf 'wrong-line\\n'\nexit 0"
        elif fail_forcenative:
            run_body = (
                "case \"$*\" in\n"
                "  *-trace:BackEnd*) printf -- '---BeginBackEnd: add---\\n---EndBackEnd---\\n%s\\n'; exit 0 ;;\n"
                "  *-forceNative*) printf 'wrong-jit\\n'; exit 1 ;;\n"
                "  *) printf '%s\\n' ; exit 0 ;;\n"
                "esac" % (want_lines, want_lines)
            )
        elif no_trace:
            run_body = "printf '%s\\n'\nexit 0" % want_lines
        else:
            run_body = (
                "case \"$*\" in\n"
                "  *-trace:BackEnd*) printf -- '---BeginBackEnd: add---\\n---EndBackEnd---\\n%s\\n'; exit 0 ;;\n"
                "  *) printf '%s\\n'; exit 0 ;;\n"
                "esac" % (want_lines, want_lines)
            )
        ch.write_text(
            "#!/bin/sh\n"
            "printf '%s\\n' \"$*\" >> " + repr(str(log_path)) + "\n"
            "if [ \"$1\" = \"-?\" ]; then\n"
            "  " + help_body + "\n"
            "  exit 0\n"
            "fi\n"
            + run_body + "\n"
        )
        ch.chmod(0o755)
        return ch, log_path

    def run_check_jit(self, ch, *, symbol_err=None):
        stdout, stderr = io.StringIO(), io.StringIO()
        with mock.patch.object(check_jit, "check_symbols", return_value=symbol_err), \
                contextlib.redirect_stdout(stdout), \
                contextlib.redirect_stderr(stderr):
            rc = check_jit.main(["check_jit.py", str(ch)])
        return rc, stdout.getvalue(), stderr.getvalue()

    def test_release_fallback_executes_default_flags_and_passes(self):
        with tempfile.TemporaryDirectory(prefix="check-jit-rel-pass-") as tmp:
            root = Path(tmp)
            ch, log_path = self.make_stub_ch(root, release=True)
            rc, out, err = self.run_check_jit(ch)
            self.assertEqual(rc, 0, out + err)
            self.assertIn(
                "check_jit: PASS (release build: symbol + default-flags runtime "
                "verified; debug flaglist skipped)", out)
            calls = log_path.read_text().splitlines()
            self.assertEqual(len(calls), 2)
            self.assertEqual(calls[0], "-?")
            self.assertNotIn("-mic:1", calls[1])
            self.assertNotIn("-forceNative", calls[1])

    def test_release_fallback_detects_nonzero_exit(self):
        with tempfile.TemporaryDirectory(prefix="check-jit-rel-rc-") as tmp:
            root = Path(tmp)
            ch, _ = self.make_stub_ch(root, release=True, fail_run=True)
            rc, out, err = self.run_check_jit(ch)
            self.assertEqual(rc, 1, out + err)
            self.assertIn("check_jit: FAIL:", err)
            self.assertIn("<default> exited 1", err)
            self.assertNotIn("PASS", out)

    def test_release_fallback_detects_wrong_stdout(self):
        with tempfile.TemporaryDirectory(prefix="check-jit-rel-out-") as tmp:
            root = Path(tmp)
            ch, _ = self.make_stub_ch(root, release=True, wrong_stdout=True)
            rc, out, err = self.run_check_jit(ch)
            self.assertEqual(rc, 1, out + err)
            self.assertIn("check_jit: FAIL:", err)
            self.assertIn("stdout", err)
            self.assertNotIn("PASS", out)

    def test_debug_flaglist_runs_both_jit_legs(self):
        with tempfile.TemporaryDirectory(prefix="check-jit-dbg-pass-") as tmp:
            root = Path(tmp)
            ch, log_path = self.make_stub_ch(root, release=False)
            rc, out, err = self.run_check_jit(ch)
            self.assertEqual(rc, 0, out + err)
            self.assertIn("check_jit: PASS\n", out)
            calls = log_path.read_text().splitlines()
            self.assertEqual(len(calls), 4)
            self.assertEqual(calls[0], "-?")
            self.assertTrue(calls[1].startswith("-mic:1 -bgjit- -trace:BackEnd "))
            self.assertTrue(calls[2].startswith("-mic:1 -bgjit- "))
            self.assertTrue(calls[3].startswith("-forceNative -off:simpleJit -bgJitDelay:0 "))

    def test_non_pe_missing_backend_trace_fails_loudly(self):
        with tempfile.TemporaryDirectory(prefix="check-jit-notrace-") as tmp:
            root = Path(tmp)
            ch, log_path = self.make_stub_ch(root, release=False, no_trace=True)
            rc, out, err = self.run_check_jit(ch)
            self.assertEqual(rc, 1, out + err)
            self.assertIn("BeginBackEnd", err)
            self.assertNotIn("PASS", out)
            calls = log_path.read_text().splitlines()
            self.assertEqual(len(calls), 2)
            self.assertTrue(calls[1].startswith("-mic:1 -bgjit- -trace:BackEnd "))

    def test_debug_flaglist_detects_forcenative_failure(self):
        with tempfile.TemporaryDirectory(prefix="check-jit-dbg-fail-") as tmp:
            root = Path(tmp)
            ch, _ = self.make_stub_ch(root, release=False, fail_forcenative=True)
            rc, out, err = self.run_check_jit(ch)
            self.assertEqual(rc, 1, out + err)
            self.assertIn("check_jit: FAIL:", err)
            self.assertNotIn("PASS", out)

    def test_missing_sibling_dylib_fails_before_running_ch(self):
        with tempfile.TemporaryDirectory(prefix="check-jit-nodll-") as tmp:
            root = Path(tmp)
            ch, log_path = self.make_stub_ch(root, release=True, with_dylib=False)
            stdout, stderr = io.StringIO(), io.StringIO()
            with contextlib.redirect_stdout(stdout), \
                    contextlib.redirect_stderr(stderr):
                rc = check_jit.main(["check_jit.py", str(ch)])
            self.assertEqual(rc, 1)
            self.assertIn("sibling dylib not found", stderr.getvalue())
            self.assertFalse(log_path.exists())


class EngineInitAbortTests(unittest.TestCase):
    # Strict semantics: BLOCKED means an observed qemu guest SIGABRT
    # only -- at least one qemu `uncaught target signal 6 (`
    # occurrence and zero occurrences of any other qemu-phrased
    # signal number (occurrence-based; 61 never reads as 6),
    # nonzero rc, and no ` : PASS` anywhere. A bare shell
    # `Aborted` with no signal-6 occurrence, any other
    # qemu-phrased signal, or a native abort grades FAIL.
    QEMU_SIGABRT = ("qemu-x86_64: uncaught target signal 6 (Aborted) - "
                    "core dumped\n")

    def test_qemu_signal6_string_is_engine_init_abort(self):
        text = "Testing test-shared-basic\n" + self.QEMU_SIGABRT
        self.assertTrue(common.is_engine_init_abort(134, text))
        self.assertTrue(common.is_engine_init_abort(-6, text))
        self.assertTrue(common.is_engine_init_abort(1, text))

    def test_qemu_signal6_lines_is_engine_init_abort(self):
        lines = ["Failed to generate 64bit JsBuiltin Bytecode\n",
                 self.QEMU_SIGABRT]
        self.assertTrue(common.is_engine_init_abort(1, lines))

    def test_bare_shell_aborted_is_not_engine_init_abort(self):
        self.assertFalse(common.is_engine_init_abort(
            134, "Aborted (core dumped)\n"))
        self.assertFalse(common.is_engine_init_abort(
            -6, "Aborted (core dumped)\n"))
        self.assertFalse(common.is_engine_init_abort(
            1, ["Aborted (core dumped)\n"]))

    def test_signal11_is_not_engine_init_abort(self):
        text = ("qemu-x86_64: uncaught target signal 11 "
                "(Segmentation fault) - core dumped\n")
        self.assertFalse(common.is_engine_init_abort(139, text))
        self.assertFalse(common.is_engine_init_abort(-11, text))

    def test_mixed_signal6_and_signal11_separate_lines_is_not_abort(self):
        sig11 = ("qemu-x86_64: uncaught target signal 11 "
                 "(Segmentation fault) - core dumped\n")
        self.assertFalse(common.is_engine_init_abort(
            134, self.QEMU_SIGABRT + sig11))
        self.assertFalse(common.is_engine_init_abort(
            134, sig11 + self.QEMU_SIGABRT))
        self.assertFalse(common.is_engine_init_abort(
            134, [sig11, self.QEMU_SIGABRT]))

    def test_mixed_signal6_and_signal11_same_line_is_not_abort(self):
        same_line = ("qemu-x86_64: uncaught target signal 6 (Aborted) - "
                     "core dumped; qemu-x86_64: uncaught target signal 11 "
                     "(Segmentation fault) - core dumped\n")
        self.assertFalse(common.is_engine_init_abort(134, same_line))
        reverse = ("qemu-x86_64: uncaught target signal 11 "
                   "(Segmentation fault) - core dumped; "
                   "qemu-x86_64: uncaught target signal 6 (Aborted) - "
                   "core dumped\n")
        self.assertFalse(common.is_engine_init_abort(134, reverse))

    def test_signal61_is_not_engine_init_abort(self):
        # "signal 6" must not substring-match signals 60-69.
        text = ("qemu-x86_64: uncaught target signal 61 "
                "(Real-time event 61) - core dumped\n")
        self.assertFalse(common.is_engine_init_abort(134, text))
        self.assertFalse(common.is_engine_init_abort(1, text))

    def test_pass_containing_output_is_not_engine_init_abort(self):
        text = "test-shared-basic : PASS\n" + self.QEMU_SIGABRT
        self.assertFalse(common.is_engine_init_abort(134, text))

    def test_abort_free_failure_is_not_engine_init_abort(self):
        self.assertFalse(common.is_engine_init_abort(
            1, "test-static-char FAILED\n"))
        self.assertFalse(common.is_engine_init_abort(134, "output\n"))
        self.assertFalse(common.is_engine_init_abort(
            0, "Aborted (core dumped)\n"))
        self.assertFalse(common.is_engine_init_abort(0, self.QEMU_SIGABRT))

    def test_bytecode_gate_uses_the_shared_predicate(self):
        import verify_bytecode_pure
        self.assertIs(verify_bytecode_pure.common.is_engine_init_abort,
                      common.is_engine_init_abort)
        self.assertFalse(hasattr(verify_bytecode_pure, "check_native"))


class RegressionLinuxGradeTests(unittest.TestCase):
    SIG6 = "qemu: uncaught target signal 6 (Aborted) - core dumped"
    SIG11 = "qemu: uncaught target signal 11 (Segmentation fault) - core dumped"
    SIG61 = "qemu: uncaught target signal 61 (Real-time event 61) - core dumped"

    def setUp(self):
        self._saved_baseline = check_regression_linux.RECORDED_BASELINE
        check_regression_linux.RECORDED_BASELINE = {
            "interpreted": (10, 0), "dynapogo": (10, 0)}

    def tearDown(self):
        check_regression_linux.RECORDED_BASELINE = self._saved_baseline

    def test_rc0_matching_counts_passes(self):
        verdict, _ = check_regression_linux.grade_variant(
            "interpreted", 0, ["Total: passed 10, failed 0"])
        self.assertEqual(verdict, "PASS")

    def test_nonzero_rc_with_matching_counts_fails_and_names_rc(self):
        verdict, detail = check_regression_linux.grade_variant(
            "interpreted", 139, ["Total: passed 10, failed 0"])
        self.assertEqual(verdict, "FAIL")
        self.assertIn("139", detail)

    def test_count_mismatch_at_rc0_fails(self):
        verdict, _ = check_regression_linux.grade_variant(
            "interpreted", 0, ["Total: passed 9, failed 1"])
        self.assertEqual(verdict, "FAIL")

    def test_all_signal6_zero_pass_is_blocked_despite_nonzero_rc(self):
        verdict, _ = check_regression_linux.grade_variant(
            "interpreted", 1,
            ["Total: passed 0, failed 2", self.SIG6, self.SIG6])
        self.assertEqual(verdict, "BLOCKED")

    def test_all_signal11_zero_pass_fails(self):
        verdict, _ = check_regression_linux.grade_variant(
            "interpreted", 139,
            ["Total: passed 0, failed 2", self.SIG11, self.SIG11])
        self.assertEqual(verdict, "FAIL")

    def test_summary_less_signal11_fails(self):
        verdict, _ = check_regression_linux.grade_variant(
            "interpreted", 139, ["some harness output", self.SIG11])
        self.assertEqual(verdict, "FAIL")

    def test_summary_less_signal6_is_blocked(self):
        verdict, _ = check_regression_linux.grade_variant(
            "interpreted", 134, ["some harness output", self.SIG6])
        self.assertEqual(verdict, "BLOCKED")

    def test_summary_less_signal61_fails(self):
        verdict, _ = check_regression_linux.grade_variant(
            "interpreted", 134, ["some harness output", self.SIG61])
        self.assertEqual(verdict, "FAIL")

    def test_all_signal61_zero_pass_fails(self):
        verdict, _ = check_regression_linux.grade_variant(
            "interpreted", 134,
            ["Total: passed 0, failed 2", self.SIG61, self.SIG61])
        self.assertEqual(verdict, "FAIL")

    def test_mixed_signal6_and_signal11_zero_pass_fails(self):
        # A non-signal-6 qemu death vetos BLOCKED even when the
        # signal-6 count alone covers `failed`.
        verdict, _ = check_regression_linux.grade_variant(
            "interpreted", 1,
            ["Total: passed 0, failed 2", self.SIG6, self.SIG11, self.SIG6])
        self.assertEqual(verdict, "FAIL")

    def test_mixed_same_line_zero_pass_fails(self):
        # One physical line carrying both signals must still veto:
        # the veto is per occurrence, not per line.
        mixed_line = self.SIG6 + "; " + self.SIG11
        verdict, _ = check_regression_linux.grade_variant(
            "interpreted", 1,
            ["Total: passed 0, failed 2", mixed_line, self.SIG6])
        self.assertEqual(verdict, "FAIL")

    def test_two_signal6_occurrences_on_one_line_count_as_two(self):
        # The counting path counts signal-6 occurrences, not lines.
        verdict, _ = check_regression_linux.grade_variant(
            "interpreted", 1,
            ["Total: passed 0, failed 2", self.SIG6 + "; " + self.SIG6])
        self.assertEqual(verdict, "BLOCKED")

    def test_summary_less_mixed_separate_lines_fails(self):
        for lines in (["some harness output", self.SIG11, self.SIG6],
                      ["some harness output", self.SIG6, self.SIG11]):
            verdict, _ = check_regression_linux.grade_variant(
                "interpreted", 134, lines)
            self.assertEqual(verdict, "FAIL")

    def test_summary_less_mixed_same_line_fails(self):
        mixed_line = self.SIG6 + "; " + self.SIG11
        verdict, _ = check_regression_linux.grade_variant(
            "interpreted", 134, ["some harness output", mixed_line])
        self.assertEqual(verdict, "FAIL")

    def test_all_signal6_zero_pass_at_rc0_is_not_blocked(self):
        verdict, _ = check_regression_linux.grade_variant(
            "interpreted", 0,
            ["Total: passed 0, failed 2", self.SIG6, self.SIG6])
        self.assertEqual(verdict, "FAIL")

    def test_summary_less_signal6_at_rc0_is_not_blocked(self):
        verdict, _ = check_regression_linux.grade_variant(
            "interpreted", 0, ["some harness output", self.SIG6])
        self.assertEqual(verdict, "FAIL")


class GateCountsTests(unittest.TestCase):
    """tools/build/gate_counts.json is the single source of the Mac
    regression pins: check_regression.py must follow it exactly, and a
    missing/malformed source must fail loudly (no silent defaults)."""

    def load_source(self):
        with open(HERE / "gate_counts.json", encoding="utf-8") as f:
            return json.load(f)

    def test_source_shape(self):
        data = self.load_source()
        for select in ("test", "debug", "fulljit"):
            self.assertIsInstance(data[select]["passed"], int)
            self.assertIsInstance(data[select]["failed"], int)
            self.assertNotIsInstance(data[select]["passed"], bool)
            self.assertNotIsInstance(data[select]["failed"], bool)
            self.assertGreaterEqual(data[select]["passed"], 0)
            self.assertGreaterEqual(data[select]["failed"], 0)
        self.assertEqual(data["fulljit"], {"passed": 707, "failed": 0})
        for key in ("debug", "win32_test", "win32_debug"):
            entry = data["fulljit_variants"][key]
            self.assertIsInstance(entry["passed"], int)
            self.assertIsInstance(entry["failed"], int)
            self.assertNotIsInstance(entry["passed"], bool)
            self.assertNotIsInstance(entry["failed"], bool)
            self.assertGreaterEqual(entry["passed"], 0)
            self.assertGreaterEqual(entry["failed"], 0)

    def test_check_regression_follows_source(self):
        data = self.load_source()
        for select in ("test", "debug"):
            self.assertEqual(check_regression.SELECT_COUNTS[select],
                             (data[select]["passed"], data[select]["failed"]))
        self.assertEqual((check_regression.EXPECTED_PASSED,
                          check_regression.EXPECTED_FAILED),
                         check_regression.SELECT_COUNTS["test"])

    def test_wrong_counts_rejected(self):
        tp, tf = check_regression.SELECT_COUNTS["test"]
        line = "Total: passed %d, failed %d" % (tp, tf)
        self.assertIsNone(check_regression.check_counts(
            check_regression.parse_total([line]), tp, tf))
        self.assertIsNotNone(check_regression.check_counts(
            check_regression.parse_total(
                ["Total: passed %d, failed %d" % (tp + 1, tf)]), tp, tf))
        if (check_regression.SELECT_COUNTS["test"]
                != check_regression.SELECT_COUNTS["debug"]):
            dp, df = check_regression.SELECT_COUNTS["debug"]
            dbg = "Total: passed %d, failed %d" % (dp, df)
            self.assertIsNotNone(check_regression.check_counts(
                check_regression.parse_total([dbg]), tp, tf))
            self.assertIsNotNone(check_regression.check_counts(
                check_regression.parse_total([line]), dp, df))

    def run_isolated_selftest(self, gate_counts_text=None):
        with tempfile.TemporaryDirectory(prefix="gate-counts-test-") as tmp:
            root = Path(tmp)
            shutil.copy(HERE / "check_regression.py",
                        root / "check_regression.py")
            shutil.copy(HERE / "common.py", root / "common.py")
            if gate_counts_text is not None:
                (root / "gate_counts.json").write_text(gate_counts_text)
            return subprocess.run(
                [sys.executable, str(root / "check_regression.py"),
                 "--self-test"],
                capture_output=True, text=True, timeout=60)

    def test_missing_source_fails_loudly(self):
        proc = self.run_isolated_selftest()
        self.assertNotEqual(proc.returncode, 0)
        self.assertIn("gate_counts.json", proc.stderr)

    def test_malformed_source_fails_loudly(self):
        proc = self.run_isolated_selftest('{"test": {"passed": 1}}')
        self.assertNotEqual(proc.returncode, 0)
        self.assertIn("gate_counts.json", proc.stderr)

    def run_isolated_fulljit_selftest(self, gate_counts_text=None):
        with tempfile.TemporaryDirectory(prefix="fulljit-gate-counts-") as tmp:
            root = Path(tmp)
            for name in ("check_fulljit.py", "check_jit.py",
                         "check_metadata_windows.py", "common.py"):
                shutil.copy(HERE / name, root / name)
            if gate_counts_text is not None:
                (root / "gate_counts.json").write_text(gate_counts_text)
            return subprocess.run(
                [sys.executable, str(root / "check_fulljit.py"),
                 "--self-test"],
                capture_output=True, text=True, timeout=60)

    def test_fulljit_missing_or_malformed_source_fails_loudly(self):
        proc_missing = self.run_isolated_fulljit_selftest()
        self.assertEqual(proc_missing.returncode, 2)
        self.assertIn("gate_counts.json", proc_missing.stderr)
        proc_bad = self.run_isolated_fulljit_selftest(
            '{"test": {"passed": 2100, "failed": 0}, "fulljit": {"passed": true, "failed": 0}}')
        self.assertEqual(proc_bad.returncode, 2)
        self.assertIn("gate_counts.json", proc_bad.stderr)


class LegacyMacFloorTests(unittest.TestCase):
    """Legacy cmake leg (F1) macOS floor pin: the default
    -mmacosx-version-min in CMakeLists.txt must stay at or above 13.3,
    the availability floor of libc++'s floating-point std::to_chars
    (used by the exact Number formatter, NUMBERUTILS_EXACT_FORMATTING).
    Rolling it back re-breaks the F1 compile with
    "'to_chars' is unavailable: introduced in macOS 13.3"."""

    # to_chars(char*, char*, double, chars_format, int) is
    # macOS 13.3+ in every SDK the F1 leg builds against.
    MIN_FLOOR = (13, 3)

    def osx_default_block(self):
        import re
        text = (ROOT / "CMakeLists.txt").read_text()
        # The deployment-target block (not the earlier arch-flags
        # CC_TARGET_OS_OSX block): the default floor lives here.
        start = text.index('set(OSX_DEPLOYMENT_TARGET "$ENV{MACOSX_DEPLOYMENT_TARGET} CC")')
        # Column-0 else(): the inner env-override fallback is indented.
        end = re.search(r"^else\(\)", text[start:], re.MULTILINE).start()
        return text[start:start + end]

    def test_default_floor_meets_tochars_availability(self):
        import re
        block = self.osx_default_block()
        floors = re.findall(r"-mmacosx-version-min=(\d+)\.(\d+)", block)
        self.assertTrue(floors, "no -mmacosx-version-min in OSX block")
        for major, minor in floors:
            self.assertGreaterEqual(
                (int(major), int(minor)), self.MIN_FLOOR,
                "legacy floor below to_chars availability")

    def test_no_pre_tochars_floor_left_in_osx_default(self):
        block = self.osx_default_block()
        self.assertNotIn("10.9", block)

    def test_exact_gate_requires_cpp17_declarations(self):
        # The SDK guards the floating-point to_chars declarations on
        # _LIBCPP_STD_VER >= 17; without the same requirement here a
        # pre-C++17 effective standard selects the exact path and dies
        # with "no member named 'to_chars'" instead of clean fallback.
        text = (ROOT / "lib/Common/Common/NumberUtilities.h").read_text()
        gate = text[text.index("#if defined(NUMBERUTILS_HAS_CHARCONV)"):]
        gate = gate[:gate.index("NUMBERUTILS_EXACT_FORMATTING 1")]
        self.assertIn("_LIBCPP_STD_VER", gate)
        self.assertIn("17", gate)


class BytecodePurityTests(unittest.TestCase):
    def make_fixture(self, root, verdict=0, interrupt=False):
        js_dir = root / "lib/Runtime/Library/InJavascript"
        js_dir.mkdir(parents=True)
        original = js_dir / "JsBuiltIn.nojit.bc.64b.h"
        original.write_bytes(b"original header\n")
        for name in ("JsBuiltIn.nojit.bc.32b.h", "JsBuiltIn.bc.64b.h", "JsBuiltIn.bc.32b.h"):
            (js_dir / name).write_bytes(b"another header\n")
        (js_dir / "Intl.js").write_text("// fixture\n")
        tools = root / "tools"
        tools.mkdir()
        regen = tools / "regenByteCode.py"
        regen.write_text(
            "import os, signal, sys, time\nfrom pathlib import Path\n"
            "root = Path(__file__).resolve().parent.parent\n"
            "header = root / 'lib/Runtime/Library/InJavascript/JsBuiltIn.nojit.bc.64b.h'\n"
            "header.write_bytes(b'regenerated header\\n')\n"
            + ("os.kill(os.getppid(), signal.SIGINT)\ntime.sleep(0.2)\n" if interrupt else "")
            + "if Path(%r).read_bytes() != b'original header\\n':\n"
              "    print('SOURCE HEADER MODIFIED DURING VERIFICATION', flush=True)\n"
              "    sys.exit(7)\n"
              "sys.exit(%d)\n" % (str(original), verdict))
        return regen, original

    def invoke(self, regen, binary=True):
        cmd = [sys.executable, str(HERE / "verify_bytecode_pure.py"),
               str(regen), "--noJit", "--verify"]
        if binary:
            cmd += ["--binary=" + sys.executable]
        return subprocess.run(cmd, capture_output=True, text=True, timeout=10)

    def test_verification_never_exposes_regenerated_source_headers(self):
        with tempfile.TemporaryDirectory(prefix="bytecode-purity-test-") as tmp:
            regen, original = self.make_fixture(Path(tmp))
            before = original.stat().st_mtime_ns
            proc = self.invoke(regen)
            self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            self.assertEqual(original.read_bytes(), b"original header\n")
            self.assertEqual(original.stat().st_mtime_ns, before)

    def test_failed_verification_stays_failed_on_repeat(self):
        with tempfile.TemporaryDirectory(prefix="bytecode-failure-test-") as tmp:
            regen, original = self.make_fixture(Path(tmp), verdict=1)
            for _ in range(2):
                proc = self.invoke(regen)
                self.assertEqual(proc.returncode, 1, proc.stdout + proc.stderr)
                self.assertEqual(original.read_bytes(), b"original header\n")

    def test_interrupted_verification_keeps_source_intact(self):
        with tempfile.TemporaryDirectory(prefix="bytecode-interrupt-test-") as tmp:
            regen, original = self.make_fixture(Path(tmp), interrupt=True)
            proc = self.invoke(regen)
            self.assertNotEqual(proc.returncode, 0)
            self.assertEqual(original.read_bytes(), b"original header\n")

    def test_pure_check_requires_a_built_binary(self):
        with tempfile.TemporaryDirectory(prefix="bytecode-args-test-") as tmp:
            regen, original = self.make_fixture(Path(tmp))
            proc = self.invoke(regen, binary=False)
            self.assertEqual(proc.returncode, 2)
            self.assertEqual(original.read_bytes(), b"original header\n")


@unittest.skipUnless(os.name == "posix", "the regen stub binary is a POSIX shell script")
class RegenSingleVariantGuardTests(unittest.TestCase):
    """The regenByteCode.py single-variant overwrite guard (b5-guid-rotation
    hazard): a --jit/--noJit-only run whose content differs from the checked-in
    headers must refuse (exit 1) and restore the headers instead of silently
    rewriting them."""

    def make_fixture(self, root):
        js_dir = root / "lib/Runtime/Library/InJavascript"
        js_dir.mkdir(parents=True)
        for name in ("JsBuiltIn.nojit.bc.64b.h", "JsBuiltIn.nojit.bc.32b.h",
                     "JsBuiltIn.bc.64b.h", "JsBuiltIn.bc.32b.h"):
            (js_dir / name).write_bytes(b"original header\n")
        (js_dir / "Intl.js").write_text("// fixture\n")
        (js_dir / "Array_prototype.js").write_text("// fixture\n")
        (js_dir / "Math_object.js").write_text("// fixture\n")
        tools = root / "tools"
        tools.mkdir()
        shutil.copyfile(HERE.parent / "regenByteCode.py", tools / "regenByteCode.py")
        stub = root / "stub-ch.sh"
        stub.write_text("#!/bin/sh\nprintf 'stub bytecode output\\\\n'\n")
        stub.chmod(0o755)
        return js_dir, stub

    def invoke(self, root, extra):
        cmd = [sys.executable, str(root / "tools/regenByteCode.py"),
               "--skip-build", "--noJit", "--binary=" + str(root / "stub-ch.sh")] + extra
        return subprocess.run(cmd, capture_output=True, text=True, timeout=60)

    def test_single_variant_content_change_is_refused_and_restored(self):
        with tempfile.TemporaryDirectory(prefix="regen-guard-test-") as tmp:
            root = Path(tmp)
            js_dir, stub = self.make_fixture(root)
            proc = self.invoke(root, [])
            self.assertEqual(proc.returncode, 1, proc.stdout + proc.stderr)
            self.assertIn("REFUSED", proc.stdout + proc.stderr)
            for name in ("JsBuiltIn.nojit.bc.64b.h", "JsBuiltIn.nojit.bc.32b.h",
                         "JsBuiltIn.bc.64b.h", "JsBuiltIn.bc.32b.h"):
                self.assertEqual((js_dir / name).read_bytes(), b"original header\n",
                                 name + " restored byte-identical")

    def test_single_variant_no_change_stays_green(self):
        with tempfile.TemporaryDirectory(prefix="regen-guard-green-test-") as tmp:
            root = Path(tmp)
            js_dir, stub = self.make_fixture(root)
            # Pre-write the exact content the stub generates so the run is a
            # no-op: generate once with the escape hatch, snapshot, restore the
            # snapshot as the baseline, then run guarded.
            proc = self.invoke(root, ["--allow-single-variant-write"])
            self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            snapshot = {name: (js_dir / name).read_bytes()
                        for name in ("JsBuiltIn.nojit.bc.64b.h", "JsBuiltIn.nojit.bc.32b.h")}
            proc = self.invoke(root, [])
            self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            self.assertIn("not required", proc.stdout + proc.stderr)
            for name, content in snapshot.items():
                self.assertEqual((js_dir / name).read_bytes(), content)

    def test_escape_hatch_allows_scratch_single_variant_writes(self):
        with tempfile.TemporaryDirectory(prefix="regen-guard-escape-test-") as tmp:
            root = Path(tmp)
            js_dir, stub = self.make_fixture(root)
            proc = self.invoke(root, ["--allow-single-variant-write"])
            self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            self.assertIn("one variant only", proc.stdout + proc.stderr)
            self.assertNotEqual((js_dir / "JsBuiltIn.nojit.bc.64b.h").read_bytes(),
                                b"original header\n")

    def test_single_variant_refusal_deletes_newly_created_missing_header(self):
        with tempfile.TemporaryDirectory(prefix="regen-guard-missing-test-") as tmp:
            root = Path(tmp)
            js_dir, stub = self.make_fixture(root)
            missing = js_dir / "JsBuiltIn.nojit.bc.32b.h"
            missing.unlink()
            self.assertFalse(missing.exists())
            proc = self.invoke(root, [])
            self.assertEqual(proc.returncode, 1, proc.stdout + proc.stderr)
            self.assertIn("REFUSED", proc.stdout + proc.stderr)
            self.assertFalse(missing.exists(),
                             "newly created missing header must be deleted on refusal")
            for name in ("JsBuiltIn.nojit.bc.64b.h", "JsBuiltIn.bc.64b.h", "JsBuiltIn.bc.32b.h"):
                self.assertEqual((js_dir / name).read_bytes(), b"original header\n",
                                 name + " restored byte-identical")

    def test_single_variant_refusal_when_only_change_is_missing_header(self):
        with tempfile.TemporaryDirectory(prefix="regen-guard-only-missing-test-") as tmp:
            root = Path(tmp)
            js_dir, stub = self.make_fixture(root)
            # Generate baseline matching content for --jit first so the only
            # difference on the guarded run is a deleted checked-in header.
            jit_args = ["--skip-build", "--jit", "--binary=" + str(stub)]
            prep = subprocess.run(
                [sys.executable, str(root / "tools/regenByteCode.py")]
                + jit_args + ["--allow-single-variant-write"],
                capture_output=True, text=True, timeout=60)
            self.assertEqual(prep.returncode, 0, prep.stdout + prep.stderr)
            hdr64 = js_dir / "JsBuiltIn.bc.64b.h"
            hdr32 = js_dir / "JsBuiltIn.bc.32b.h"
            hdr64_bytes = hdr64.read_bytes()
            hdr32.unlink()
            self.assertFalse(hdr32.exists())

            proc = subprocess.run(
                [sys.executable, str(root / "tools/regenByteCode.py")] + jit_args,
                capture_output=True, text=True, timeout=60)
            self.assertEqual(proc.returncode, 1, proc.stdout + proc.stderr)
            self.assertIn("REFUSED", proc.stdout + proc.stderr)
            self.assertFalse(hdr32.exists(),
                             "refused --jit run must delete newly created missing header")
            self.assertEqual(hdr64.read_bytes(), hdr64_bytes)
            for name in ("JsBuiltIn.nojit.bc.64b.h", "JsBuiltIn.nojit.bc.32b.h"):
                self.assertEqual((js_dir / name).read_bytes(), b"original header\n",
                                 name + " untouched")


@unittest.skipUnless(os.name == "posix", "the regen stub binaries are POSIX shell scripts")
class RegenGuidPathTests(unittest.TestCase):
    """The GUID mint path (swarm-trie mint-path fix, must-before-Linux): the
    release-file-version header must be written through the TRACKED casing
    lib/Runtime/ByteCode/ (capital C). A lowercase 'Bytecode' component
    wrote the same file on case-insensitive macOS but created an UNTRACKED
    sibling on case-sensitive Linux, leaving the tracked header stale."""

    TRACKED = "lib/Runtime/ByteCode/ByteCodeCacheReleaseFileVersion.h"

    def make_fixture(self, root):
        js_dir = root / "lib/Runtime/Library/InJavascript"
        js_dir.mkdir(parents=True)
        for name in ("JsBuiltIn.nojit.bc.64b.h", "JsBuiltIn.nojit.bc.32b.h",
                     "JsBuiltIn.bc.64b.h", "JsBuiltIn.bc.32b.h"):
            (js_dir / name).write_bytes(b"original header\n")
        (js_dir / "Intl.js").write_text("// fixture\n")
        (js_dir / "Array_prototype.js").write_text("// fixture\n")
        (js_dir / "Math_object.js").write_text("// fixture\n")
        tools = root / "tools"
        tools.mkdir()
        shutil.copyfile(HERE.parent / "regenByteCode.py", tools / "regenByteCode.py")
        # Dual-variant stub binaries at the default out/ paths, so the run
        # passes the single-variant guard and reaches the GUID mint. Their
        # output differs from the pre-written headers => changes detected.
        for variant in ("noJit", "jit"):
            stub = root / "out" / variant / "debug" / "ch"
            stub.parent.mkdir(parents=True)
            stub.write_text("#!/bin/sh\nprintf 'stub bytecode output\\\\n'\n")
            stub.chmod(0o755)
        guid_header = root / self.TRACKED
        guid_header.parent.mkdir(parents=True)
        guid_header.write_text("// old version header\n")
        return js_dir, guid_header

    def test_mint_writes_the_tracked_cased_path(self):
        with tempfile.TemporaryDirectory(prefix="regen-guid-path-test-") as tmp:
            root = Path(tmp)
            js_dir, guid_header = self.make_fixture(root)
            proc = subprocess.run(
                [sys.executable, str(root / "tools/regenByteCode.py"), "--skip-build"],
                capture_output=True, text=True, timeout=60)
            self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            self.assertIn("Generating new GUID", proc.stdout + proc.stderr)
            # The tracked-path file was overwritten in place (not shadowed).
            content = guid_header.read_text()
            self.assertNotIn("old version header", content)
            self.assertIn("byteCodeCacheReleaseFileVersion", content)
            # Exact-cased directory entries: on a case-sensitive filesystem a
            # lowercase-writing script leaves a 'Bytecode' sibling; on a
            # case-insensitive one the constant check below still pins it.
            self.assertIn("ByteCode", os.listdir(root / "lib/Runtime"))
            self.assertNotIn("Bytecode", os.listdir(root / "lib/Runtime"))
            self.assertIn("ByteCodeCacheReleaseFileVersion.h",
                          os.listdir(root / "lib/Runtime/ByteCode"))
            self.assertNotIn("Bytecode", os.listdir(root / "lib/Runtime/ByteCode"))

    def test_script_uses_the_exact_tracked_cased_constant(self):
        source = (HERE.parent / "regenByteCode.py").read_text()
        self.assertIn("'/../lib/Runtime/ByteCode/ByteCodeCacheReleaseFileVersion.h'",
                      source)
        self.assertNotIn("'/../lib/Runtime/Bytecode/ByteCodeCacheReleaseFileVersion.h'",
                         source)
        # And the constant names a file git actually tracks.
        tracked = subprocess.run(["git", "-C", str(ROOT), "ls-files", "--",
                                  self.TRACKED], capture_output=True, text=True)
        self.assertEqual(tracked.stdout.strip(), self.TRACKED)


@unittest.skipUnless(os.name == "posix", "Mac check helpers use POSIX process groups")
class SubprocessLifetimeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        # The budgets below assume a fast interpreter startup; under
        # emulation (qemu-user) startup alone can exceed them, so measure
        # once and scale every budget. The mechanism under test (kill the
        # group, bound the drain) is identical at any scale, and scaling
        # up is assertion-safe (every bound is an upper bound or a
        # presence check). Fast hosts keep SCALE=1: byte-identical budgets.
        t0 = time.monotonic()
        subprocess.run([sys.executable, "-c", "pass"], check=True,
                       stdout=subprocess.DEVNULL)
        cls.SCALE = 10 if time.monotonic() - t0 > 0.1 else 1

    def check_timeout(self, tee, parent_exits=False):
        s = self.SCALE
        with tempfile.TemporaryDirectory(prefix="check-timeout-test-") as tmp:
            marker = Path(tmp) / "surviving-descendant"
            grandchild = ("import time; from pathlib import Path; time.sleep(%d); "
                          "Path(%r).write_text('still running')" % (s, str(marker)))
            parent = ("import subprocess, sys, time; "
                      "subprocess.Popen([sys.executable, '-c', %r]); "
                      "print('descendant-ready', flush=True); "
                      "time.sleep(%s)" % (grandchild, "0" if parent_exits else "5"))
            cmd = [sys.executable, "-c", parent]
            output = io.StringIO()
            start = time.monotonic()
            with contextlib.redirect_stdout(output):
                with self.assertRaises(subprocess.TimeoutExpired) as raised:
                    if tee:
                        common.run_tee(cmd, timeout=0.3 * s)
                    else:
                        common.run_capture(cmd, timeout=0.3 * s)
            elapsed = time.monotonic() - start
            if tee:
                self.assertIn("descendant-ready", output.getvalue())
            else:
                self.assertIn(b"descendant-ready", raised.exception.output)
            self.assertLess(elapsed, 0.9 * s, "timeout also has to bound pipe draining")
            time.sleep(1.1 * s)
            self.assertFalse(marker.exists(), "descendant survived the failed check")

    def test_tee_timeout_kills_descendants(self):
        self.check_timeout(tee=True)

    def test_capture_timeout_kills_descendants(self):
        self.check_timeout(tee=False)

    def test_tee_timeout_bounds_inherited_pipe_after_parent_exit(self):
        self.check_timeout(tee=True, parent_exits=True)

    def test_tee_timeout_bounds_group_escaping_daemon_loudly(self):
        with tempfile.TemporaryDirectory(prefix="check-daemon-test-") as tmp:
            pidfile = str(Path(tmp) / "daemon.pid")
            daemon = ("import os, time; from pathlib import Path; "
                      "Path(%r).write_text(str(os.getpid())); time.sleep(30)"
                      % pidfile)
            parent = ("import subprocess, sys; "
                      "subprocess.Popen([sys.executable, '-c', %r], "
                      "stdout=sys.stdout, start_new_session=True); " % daemon
                      + "print('decoy-ready', flush=True)")
            cmd = [sys.executable, "-c", parent]
            out, err = io.StringIO(), io.StringIO()
            start = time.monotonic()
            try:
                with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err), \
                        mock.patch.object(common, "PUMP_DRAIN_TIMEOUT", 2):
                    with self.assertRaises(subprocess.TimeoutExpired) as raised:
                        common.run_tee(cmd, timeout=1)
            finally:
                try:
                    pid = int(Path(pidfile).read_text().strip())
                except OSError:
                    pid = None
                if pid:
                    try:
                        os.kill(pid, signal.SIGKILL)
                    except ProcessLookupError:
                        pass
            elapsed = time.monotonic() - start
            output = raised.exception.output
            self.assertIn("decoy-ready", "".join(
                output if isinstance(output, list) else [output or ""]))
            self.assertLess(elapsed, 20, "drain ceiling did not bound delivery")
            self.assertIn("TIMEOUT draining child output", err.getvalue())
            self.assertIsInstance(raised.exception.__cause__,
                                  subprocess.TimeoutExpired)

    def test_kill_group_tolerates_zombie_only_group(self):
        # Deterministic core: killpg raising EPERM (Darwin zombie-only
        # groups) is swallowed like ESRCH, and the leader is still reaped.
        proc = subprocess.Popen([sys.executable, "-c", "pass"],
                                start_new_session=True)
        try:
            time.sleep(0.5)  # let the leader exit; no reap -> zombie
            self.assertIsNone(proc.returncode)
            with mock.patch.object(os, "killpg",
                                   side_effect=PermissionError) as killpg:
                common._kill_group(proc)
            self.assertEqual(killpg.call_count, 1)
            self.assertIsNotNone(proc.returncode)
        finally:
            try:
                proc.wait(timeout=5)
            except Exception:
                pass
        # Live probe: a real zombie-only group must not leak PermissionError
        # (killpg raises ESRCH on Linux, EPERM on Darwin here).
        live = subprocess.Popen([sys.executable, "-c", "pass"],
                                start_new_session=True)
        try:
            time.sleep(0.5)
            self.assertIsNone(live.returncode)
            common._kill_group(live)
            self.assertIsNotNone(live.returncode)
        finally:
            try:
                live.wait(timeout=5)
            except Exception:
                pass


class GcStressStartupContractTests(unittest.TestCase):
    """GCStress startup (e12 card, fixed 2026-11-10): GCStress passes a
    null ThreadService* meaning "no host callback; Recycler owns its
    background thread". Calling HasCallback() through that null pointer
    was UB whose this-null check clang elides -> startup SIGSEGV at 0x0
    (crash report GCStress-2026-11-05: HasCallback <- InitializeConcurrent
    <- EnableConcurrent). These pins keep the null contract out of the
    member call: HasCallback must not test `this`, and the Recycler must
    guard/normalize a null service before any member call. Source pins
    (same style as RegenGuidPathTests); the behavioral proof is the
    bounded GCStress run recorded in doc/review-swarm-fixes.md."""

    def test_has_callback_does_not_test_this(self):
        text = (ROOT / "lib/Common/Common/ThreadService.h").read_text()
        self.assertNotIn("this != nullptr", text)
        self.assertIn("return threadService != nullptr;", text)

    def test_recycler_normalizes_null_thread_service(self):
        text = (ROOT / "lib/Common/Memory/Recycler.cpp").read_text()
        self.assertIn(
            "if (threadService == nullptr || !threadService->HasCallback())",
            text)
        self.assertIn("noCallbackThreadService", text)

    def test_gcstress_still_exercises_null_service_path(self):
        text = (ROOT / "bin/GCStress/GCStress.cpp").read_text()
        self.assertIn("nullptr /* threadService */", text)


class GcStressConcurrentContractTests(unittest.TestCase):
    """Concurrent GCStress (fixed 2026-11-10 follow-up): heap-internal
    Scanned slots used plain stores, which only Windows write-watch
    (RECYCLER_WRITE_WATCH) makes visible to a concurrent rescan. On
    software-write-barrier platforms the store must set the card or a
    live target is swept (vptr-null crash in GetRandomLocation;
    Scanned-only graph crashed, Barrier-only and barrier-store graphs
    survived). Pins: ScannedHeap exists with the write-watch split and
    Scanned/Finalized objects use it for heap slots. Behavioral proof:
    bounded concurrent GCStress soaks in doc/review-swarm-fixes.md."""

    def test_scanned_heap_factory_splits_on_write_watch(self):
        text = (ROOT / "bin/GCStress/GCStress.h").read_text()
        self.assertIn("static Location ScannedHeap", text)
        self.assertIn("RECYCLER_WRITE_WATCH", text)

    def test_scanned_and_finalized_use_scanned_heap(self):
        text = (ROOT / "bin/GCStress/RecyclerTestObject.h").read_text()
        self.assertEqual(text.count("Location::ScannedHeap(&references"), 2)
        self.assertNotIn("Location::Scanned(&references", text)

    def test_recycler_stress_alignment_matches_allocator(self):
        # HeapConstants::ObjectGranularity is 16 (mask 0xF); asserting 32
        # false-fired -RecyclerTest on legitimate 16-mod-32 objects.
        text = (ROOT / "lib/Common/Memory/StressTest.h").read_text()
        self.assertIn("const int OBJALIGN = 16;", text)


class CheckMetadataLinuxParamTests(unittest.TestCase):
    """Parameterization contracts for tools/build/check_metadata_linux.py."""

    def test_self_test_exits_zero(self):
        proc = subprocess.run(
            [sys.executable, str(HERE / "check_metadata_linux.py"),
             "--self-test"],
            capture_output=True, text=True, timeout=30)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertIn("ALL NEGATIVE CONTROLS BEHAVE", proc.stdout)

    def test_profile_and_jit_archive_counts(self):
        import check_metadata_linux as cml
        self.assertEqual(cml.want_icu_needed("74"),
                         ("libicuuc.so.74", "libicui18n.so.74"))
        self.assertEqual(cml.want_icu_needed("76"),
                         ("libicuuc.so.76", "libicui18n.so.76"))
        self.assertEqual(cml.expected_archive_members("test", jit=True)[
            "lib/libChakraCoreStatic.a"], 695)
        self.assertEqual(cml.expected_archive_members("test", jit=False)[
            "lib/libChakraCoreStatic.a"], 604)
        self.assertEqual(
            cml.expected_archive_members("release-shared", jit=True)[
                "lib/libChakraCoreStatic.a"], 658)
        self.assertEqual(
            cml.expected_archive_members("release-shared", jit=False)[
                "lib/libChakraCoreStatic.a"], 567)
        self.assertEqual(
            cml.expected_archive_members("debug-static", jit=True),
            {"lib/libChakraCoreStatic.a": 695})
        self.assertEqual(
            cml.expected_archive_members("debug-static", jit=False),
            {"lib/libChakraCoreStatic.a": 604})

    def test_tables_linux_has_no_duplicate_sources_and_matches_compile_count(self):
        import re
        tables_text = (HERE / "tables_linux.zig").read_text()
        linux_text = (HERE / "linux.zig").read_text()
        groups = {}
        for m in re.finditer(r"pub const (\w+_group) = Group\{(.*?)\n\};",
                             tables_text, re.S):
            name, body = m.group(1), m.group(2)
            files = []
            for field in ("cxx", "c", "asm_files"):
                fm = re.search(rf"\.{field} = &\.\{{(.*?)\}}", body, re.S)
                if fm:
                    files.extend(re.findall(r'"([^"]+)"', fm.group(1)))
            self.assertEqual(len(files), len(set(files)),
                             f"duplicate source in {name}")
            groups[name] = files
        all_match = re.search(
            r"(?:pub\s+)?const all_groups = \[_\]\*const tables\.Group\{(.*?)\n\};",
            linux_text, re.S)
        self.assertIsNotNone(all_match)
        referenced = re.findall(r"&tables\.(\w+_group)", all_match.group(1))
        total = 0
        seen = set()
        for g in referenced:
            self.assertIn(g, groups)
            for src in groups[g]:
                self.assertNotIn(src, seen,
                                 f"duplicate source across groups: {src}")
                seen.add(src)
                total += 1
        self.assertEqual(total, 709)

    def _render_wabt_config_bytes(self):
        tmpl = (ROOT / "lib/wabt/src/config.h.in").read_text(encoding="utf-8")
        replacements = {
            "HAVE_ALLOCA_H": "1",
            "HAVE_UNISTD_H": "1",
            "HAVE_SNPRINTF": "1",
            "HAVE_SYSCONF": "1",
            "HAVE_SSIZE_T": "1",
            "HAVE_STRCASECMP": "1",
            "HAVE_WIN32_VT100": "0",
            "COMPILER_IS_CLANG": "1",
            "COMPILER_IS_GNU": "0",
            "COMPILER_IS_MSVC": "0",
            "WITH_EXCEPTIONS": "0",
        }
        out_lines = []
        for line in tmpl.split("\n"):
            if line.startswith("#cmakedefine01 "):
                name = line[len("#cmakedefine01 "):]
                out_lines.append(f"#define {name} {replacements[name]}")
            elif "@SIZEOF_SIZE_T@" in line:
                out_lines.append(line.replace("@SIZEOF_SIZE_T@", "8"))
            else:
                out_lines.append(line)
        return "\n".join(out_lines).encode("utf-8")

    def _build_synthetic_linux_prefix(self, root, *, base_profile="test",
                                      marker_profile="test", jit=True,
                                      with_nodeapi=False):
        import struct
        elf64_dyn = (
            b"\x7fELF" + bytes([2, 1, 1, 0]) + b"\x00" * 8 +
            struct.pack("<HHIQQQIHHHHHH",
                        check_metadata_linux.ET_DYN,
                        check_metadata_linux.EM_X86_64,
                        1, 0, 0, 0, 0, 64, 56, 1, 64, 0, 0)
        )
        (root / "bin").mkdir(parents=True, exist_ok=True)
        (root / "lib").mkdir(parents=True, exist_ok=True)
        (root / "pal/src").mkdir(parents=True, exist_ok=True)
        (root / "include").mkdir(parents=True, exist_ok=True)

        (root / "bin/ch").write_bytes(elf64_dyn)
        (root / "bin/GCStress").write_bytes(elf64_dyn)
        if base_profile != "debug-static":
            (root / "bin/libChakraCore.so").write_bytes(elf64_dyn)
            (root / "lib/libChakraCore.so").write_bytes(elf64_dyn)
        if with_nodeapi:
            (root / "lib/libChakraNodeApi.so").write_bytes(elf64_dyn)

        for rel in check_metadata_linux.expected_archive_members(base_profile, jit=jit):
            (root / rel).write_bytes(b"!<arch>\n")

        (root / "pal/src/config.h").write_text(
            "".join(check_metadata_linux.PAL_MARKERS), encoding="utf-8", newline="\n")
        if base_profile != "release-shared":
            (root / "lib/wabt").mkdir(parents=True, exist_ok=True)
            (root / "lib/wabt/config.h").write_bytes(self._render_wabt_config_bytes())

        for staged_rel, src_rel in check_metadata_linux.HEADERS:
            (root / staged_rel).write_bytes((ROOT / src_rel).read_bytes())

        (root / ".profile").write_text(marker_profile + "\n", encoding="utf-8", newline="\n")

    def _run_linux_metadata_mocked(self, args, *, base_profile="test",
                                   so_needed=None, ch_needed=None,
                                   gs_needed=None, nodeapi_needed=None,
                                   so_defined_extra=(), ch_defined_extra=(),
                                   so_dyn_syms=None, ch_dyn_syms=None,
                                   gs_dyn_syms=None, nodeapi_dyn_syms=None,
                                   archive_undef_syms=None,
                                   jit=True, so_omit=()):
        so_refs = [
            s for s in check_metadata_linux.read_export_ref(
                check_metadata_linux.EXPORTS_SO)
            if s not in so_omit
        ]
        ch_refs = check_metadata_linux.read_export_ref(
            check_metadata_linux.EXPORTS_CH)
        nodeapi_refs = check_metadata_linux.read_export_ref(
            check_metadata_linux.NODEAPI_EXPORTS)
        archive_counts = check_metadata_linux.expected_archive_members(
            base_profile, jit=jit)

        def fmt_dyn_section(soname, needed):
            lines = []
            if soname is not None:
                lines.append(f" 0x000000000000000e (SONAME) Library soname: [{soname}]")
            for lib in needed:
                lines.append(f" 0x0000000000000001 (NEEDED) Shared library: [{lib}]")
            return "\n".join(lines) + "\n"

        def fmt_nm_defined(syms):
            return "\n".join(f"0000000000001000 T {s}" for s in syms) + "\n"

        def fmt_nm_all(defined_syms, extra_lines):
            out = [f"0000000000001000 T {s}" for s in defined_syms]
            out.extend(extra_lines)
            return "\n".join(out) + "\n"

        def fake_run(cmd):
            if cmd[:2] == ["readelf", "-d"]:
                target = Path(cmd[2]).name
                if target == "libChakraCore.so":
                    return 0, fmt_dyn_section("libChakraCore.so", so_needed or []), ""
                if target == "libChakraNodeApi.so":
                    return 0, fmt_dyn_section("libChakraNodeApi.so", nodeapi_needed or []), ""
                if target == "ch":
                    return 0, fmt_dyn_section(None, ch_needed or []), ""
                if target == "GCStress":
                    return 0, fmt_dyn_section(None, gs_needed or []), ""
            if cmd[:3] == ["nm", "-D", "--defined-only"]:
                target = Path(cmd[3]).name
                if target == "libChakraCore.so":
                    return 0, fmt_nm_defined(so_refs + list(so_defined_extra)), ""
                if target == "ch":
                    return 0, fmt_nm_defined(ch_refs + list(ch_defined_extra)), ""
                if target == "GCStress":
                    return 0, fmt_nm_defined(["main"]), ""
                if target == "libChakraNodeApi.so":
                    return 0, fmt_nm_defined(nodeapi_refs), ""
            if cmd[:2] == ["nm", "-D"]:
                target = Path(cmd[2]).name
                if target == "libChakraCore.so":
                    return 0, fmt_nm_all(so_refs + list(so_defined_extra), so_dyn_syms or []), ""
                if target == "ch":
                    return 0, fmt_nm_all(ch_refs + list(ch_defined_extra), ch_dyn_syms or []), ""
                if target == "GCStress":
                    return 0, fmt_nm_all(["main"], gs_dyn_syms or []), ""
                if target == "libChakraNodeApi.so":
                    return 0, fmt_nm_all(nodeapi_refs, nodeapi_dyn_syms or []), ""
            if cmd[:3] == ["nm", "-g", "--defined-only"]:
                return 0, fmt_nm_defined(check_metadata_linux.REQUIRED_STATIC_JSRT_SYMBOLS), ""
            if cmd[:2] == ["nm", "-u"]:
                lines = ["0000-Pal.cpp.o:"]
                for sym in (archive_undef_syms or []):
                    lines.append(f"                 U {sym}")
                return 0, "\n".join(lines) + "\n", ""
            if cmd[:2] == ["ar", "t"]:
                rel = "lib/" + Path(cmd[2]).name
                cnt = archive_counts[rel]
                if rel == "lib/libChakraCoreStatic.a":
                    members = [f"{i:04d}-obj.o" for i in range(cnt - 1)] + ["zig_codec.o"]
                else:
                    members = [f"{i:04d}-obj.o" for i in range(cnt)]
                return 0, "\n".join(members) + "\n", ""
            raise AssertionError(f"unexpected command: {cmd!r}")

        stdout, stderr = io.StringIO(), io.StringIO()
        with mock.patch.object(common, "run_capture", side_effect=fake_run), \
                contextlib.redirect_stdout(stdout), \
                contextlib.redirect_stderr(stderr):
            rc = check_metadata_linux.main(["check_metadata_linux.py"] + list(args))
        return rc, stdout.getvalue(), stderr.getvalue()

    def test_sanitizer_metadata_end_to_end_and_negative_controls(self):
        icu_deps = ["libicuuc.so.74", "libicui18n.so.74", "libc.so.6"]
        with tempfile.TemporaryDirectory(prefix="linux-san-meta-") as tmp:
            root = Path(tmp)

            # 1. Non-sanitizer test build passes strictly and rejects libstdc++ / __asan_.
            p_test = root / "test"
            self._build_synthetic_linux_prefix(
                p_test, base_profile="test", marker_profile="test",
                jit=True, with_nodeapi=True)
            rc, out, err = self._run_linux_metadata_mocked(
                [str(p_test), "--profile", "test"],
                base_profile="test",
                so_needed=icu_deps,
                ch_needed=icu_deps + ["libChakraCore.so"],
                nodeapi_needed=["libChakraCore.so", "libc.so.6"],
                jit=True,
            )
            self.assertEqual(rc, 0, out + err)
            self.assertIn("check_metadata_linux: PASS:", out)

            rc_std, _, err_std = self._run_linux_metadata_mocked(
                [str(p_test), "--profile", "test"],
                base_profile="test",
                so_needed=icu_deps + ["libstdc++.so.6"],
                ch_needed=icu_deps + ["libChakraCore.so"],
                nodeapi_needed=["libChakraCore.so"],
                jit=True,
            )
            self.assertEqual(rc_std, 1)
            self.assertIn("carries C++ runtime", err_std)

            rc_leak_asan, _, err_leak_asan = self._run_linux_metadata_mocked(
                [str(p_test), "--profile", "test"],
                base_profile="test",
                so_needed=icu_deps,
                ch_needed=icu_deps + ["libChakraCore.so"],
                nodeapi_needed=["libChakraCore.so"],
                ch_dyn_syms=["0000000000003000 T __asan_init"],
                jit=True,
            )
            self.assertEqual(rc_leak_asan, 1)
            self.assertIn("unexpected sanitizer symbols", err_leak_asan)

            # 2. ASan test build (sanitize-address, libstdc++, static runtime + dynamic __asan_*).
            p_asan = root / "sanitize-address"
            self._build_synthetic_linux_prefix(
                p_asan, base_profile="test", marker_profile="sanitize-address",
                jit=False, with_nodeapi=True)
            rc_a, out_a, err_a = self._run_linux_metadata_mocked(
                [str(p_asan), "--profile", "sanitize-address",
                 "--sanitize", "address", "--no-jit"],
                base_profile="test",
                so_needed=icu_deps + ["libstdc++.so.6"],
                ch_needed=icu_deps + ["libChakraCore.so", "libstdc++.so.6"],
                gs_needed=["libstdc++.so.6", "libc.so.6"],
                nodeapi_needed=["libChakraCore.so", "libstdc++.so.6"],
                so_defined_extra=["__odr_asan_gen_x"],
                so_dyn_syms=["                 U __asan_report_load8"],
                ch_dyn_syms=[
                    "0000000000003000 T __asan_init",
                    "0000000000003010 T __ubsan_handle_add_overflow",
                ],
                gs_dyn_syms=["0000000000003000 T __asan_init"],
                nodeapi_dyn_syms=["                 U __asan_report_load8"],
                jit=False,
            )
            self.assertEqual(rc_a, 0, out_a + err_a)
            self.assertIn("profile=sanitize-address sanitize=address", out_a)

            # 3. UBSan test build with libc++ + dynamic libclang_rt.ubsan runtime.
            p_ubsan = root / "sanitize-undefined"
            self._build_synthetic_linux_prefix(
                p_ubsan, base_profile="test", marker_profile="sanitize-undefined",
                jit=True)
            rc_u, out_u, err_u = self._run_linux_metadata_mocked(
                [str(p_ubsan), "--profile", "sanitize-undefined"],
                base_profile="test",
                so_needed=icu_deps + ["libc++.so.1", "libclang_rt.ubsan_standalone-x86_64.so"],
                ch_needed=icu_deps + ["libChakraCore.so", "libc++.so.1", "libclang_rt.ubsan_standalone-x86_64.so"],
                gs_needed=["libc++.so.1", "libclang_rt.ubsan_standalone-x86_64.so"],
                so_dyn_syms=["                 U __ubsan_handle_type_mismatch_v1"],
                ch_dyn_syms=["                 U __ubsan_handle_type_mismatch_v1"],
                gs_dyn_syms=["                 U __ubsan_handle_type_mismatch_v1"],
                jit=True,
            )
            self.assertEqual(rc_u, 0, out_u + err_u)
            self.assertIn("profile=sanitize-undefined sanitize=undefined", out_u)

            # 4. Static debug-static + TSan (--profile debug-static --sanitize thread --no-jit).
            p_tsan = root / "sanitize-thread"
            self._build_synthetic_linux_prefix(
                p_tsan, base_profile="debug-static", marker_profile="sanitize-thread",
                jit=False)
            rc_t, out_t, err_t = self._run_linux_metadata_mocked(
                [str(p_tsan), "--profile", "debug-static",
                 "--sanitize", "thread", "--no-jit"],
                base_profile="debug-static",
                ch_needed=icu_deps + ["libstdc++.so.6"],
                gs_needed=["libstdc++.so.6", "libc.so.6"],
                ch_dyn_syms=["0000000000003000 T __tsan_init"],
                gs_dyn_syms=["0000000000003000 T __tsan_init"],
                archive_undef_syms=["__tsan_read8", "__tsan_func_entry"],
                jit=False,
            )
            self.assertEqual(rc_t, 0, out_t + err_t)
            self.assertIn("profile=sanitize-thread sanitize=thread", out_t)

            # 5. Negative: unsanitized binaries masquerading with sanitize-address .profile fail.
            rc_masq, _, err_masq = self._run_linux_metadata_mocked(
                [str(p_asan), "--profile", "sanitize-address", "--no-jit"],
                base_profile="test",
                so_needed=icu_deps,
                ch_needed=icu_deps + ["libChakraCore.so"],
                gs_needed=["libc.so.6"],
                nodeapi_needed=["libChakraCore.so"],
                jit=False,
            )
            self.assertEqual(rc_masq, 1)
            self.assertIn("lacks address sanitizer instrumentation", err_masq)

            # 6. Negative: non-sanitizer surplus export in libChakraCore.so fails under ASan.
            rc_bad_exp, _, err_bad_exp = self._run_linux_metadata_mocked(
                [str(p_asan), "--profile", "sanitize-address", "--no-jit"],
                base_profile="test",
                so_needed=icu_deps + ["libstdc++.so.6"],
                ch_needed=icu_deps + ["libChakraCore.so", "libstdc++.so.6"],
                gs_needed=["libstdc++.so.6"],
                nodeapi_needed=["libChakraCore.so", "libstdc++.so.6"],
                so_defined_extra=["zig_u8a_encode_hex"],
                so_dyn_syms=["                 U __asan_report_load8"],
                ch_dyn_syms=["0000000000003000 T __asan_init"],
                gs_dyn_syms=["0000000000003000 T __asan_init"],
                nodeapi_dyn_syms=["                 U __asan_report_load8"],
                jit=False,
            )
            self.assertEqual(rc_bad_exp, 1)
            self.assertIn("unexpected non-sanitizer exports", err_bad_exp)

            # 7. Negative: foreign sanitizer runtime or missing ICU still fails under ASan.
            rc_foreign, _, err_foreign = self._run_linux_metadata_mocked(
                [str(p_asan), "--profile", "sanitize-address", "--no-jit"],
                base_profile="test",
                so_needed=["libicuuc.so.74", "libstdc++.so.6", "libtsan.so.2"],
                ch_needed=icu_deps + ["libChakraCore.so", "libstdc++.so.6"],
                gs_needed=["libstdc++.so.6"],
                nodeapi_needed=["libChakraCore.so", "libstdc++.so.6"],
                so_dyn_syms=["                 U __asan_report_load8"],
                ch_dyn_syms=["0000000000003000 T __asan_init"],
                gs_dyn_syms=["0000000000003000 T __asan_init"],
                nodeapi_dyn_syms=["                 U __asan_report_load8"],
                jit=False,
            )
            self.assertEqual(rc_foreign, 1)
            self.assertIn("NEEDED lacks libicui18n.so.74", err_foreign)

            # 8. Negative: mismatched .profile fails loudly (simulates the old linux.zig:1587 bug).
            rc_prof, _, err_prof = self._run_linux_metadata_mocked(
                [str(p_asan), "--profile", "test", "--no-jit"],
                base_profile="test",
                so_needed=icu_deps,
                ch_needed=icu_deps + ["libChakraCore.so"],
                nodeapi_needed=["libChakraCore.so"],
                jit=False,
            )
            self.assertEqual(rc_prof, 1)
            self.assertIn(".profile reads 'sanitize-address\\n', want 'test\\n'", err_prof)

    def test_linux_zig_wires_metadata_args_for_sanitizer(self):
        lz = (HERE / "linux.zig").read_text()
        self.assertIn("metadataArgsForConfig(arena, profile, sanitize, icu.major, jit)", lz)
        self.assertIn('args.append(arena, "--sanitize")', lz)
        self.assertNotIn(
            'metadata.addArg("--profile");\n    metadata.addArg(profile.name());',
            lz,
        )


class StyleChecksPortableTests(unittest.TestCase):
    """Contracts for portable Python StyleChecks and vendored exclusions."""

    def test_self_test_exits_zero(self):
        script = ROOT / "tools/StyleChecks/check_style_portable.py"
        proc = subprocess.run(
            [sys.executable, str(script), "--self-test"],
            capture_output=True, text=True, timeout=30)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertIn("ALL NEGATIVE CONTROLS BEHAVE", proc.stdout)

    def test_copyright_excludes_vendored_nodeapi(self):
        sh_text = (ROOT / "tools/StyleChecks/check_copyright.sh").read_text()
        self.assertIn("include/nodeapi/", sh_text)
        self.assertIn("test/nodeapi/vendor/", sh_text)


class BuildZigBackendOrderTests(unittest.TestCase):
    """Pin Backend TU placement after Jsrt.Core and ch-nodeapi/check-wasm."""

    def test_backend_group_placed_after_jsrt_core(self):
        bz = (ROOT / "build.zig").read_text()
        self.assertIn("g == &tables.jsrt_core_group", bz)
        self.assertIn("const bg = &tables.backend_group;", bz)
        self.assertIn('b.step("check-wasm"', bz)
        self.assertIn('b.step("ch-nodeapi"', bz)


class Tier1GateAndSanitizerTests(unittest.TestCase):
    """Unit and negative-control tests for sanitizer lane and Tier 1 gates."""

    def test_wasm_arch_flag_selects_platform(self):
        with mock.patch.object(check_wasm_p1.sys, "platform", "darwin"), \
             mock.patch.object(check_wasm_p1.platform, "machine", return_value="arm64"):
            self.assertEqual(check_wasm_p1.runtests_arch_flag(), "--arm64")
        with mock.patch.object(check_wasm_p1.sys, "platform", "linux"), \
             mock.patch.object(check_wasm_p1.platform, "machine", return_value="x86_64"):
            self.assertEqual(check_wasm_p1.runtests_arch_flag(), "--x64")

    def test_install_profile_accepts_sanitize_profiles(self):
        for name in ("sanitize-address", "sanitize-undefined", "sanitize-thread"):
            self.assertIn(name, install_profile.VALID_PROFILES)
        with tempfile.TemporaryDirectory(prefix="install-sanitize-test-") as tmp:
            root = Path(tmp)
            src = root / "src_ch"
            src.write_bytes(b"fake-ch")
            (root / "tools/build").mkdir(parents=True)
            with mock.patch.object(install_profile, "__file__",
                                   str(root / "tools/build/install_profile.py")):
                rc = install_profile.main([
                    "install_profile.py",
                    "--profile", "sanitize-address",
                    "--dest", "out/sanitize-address",
                    "--map=bin/ch=" + str(src),
                ])
            dest = root / "out/sanitize-address"
            self.assertEqual(rc, 0)
            self.assertEqual((dest / ".profile").read_text(), "sanitize-address\n")
            self.assertEqual((dest / "bin/ch").read_bytes(), b"fake-ch")

    def test_check_gcstress_self_test_and_legs(self):
        legs = check_gcstress.build_legs("out/test/bin/GCStress")
        self.assertEqual(legs[0][0], "in-thread")
        self.assertIn("-off:ConcurrentCollect", legs[0][1])
        self.assertEqual(legs[1][0], "concurrent")
        self.assertNotIn("-off:ConcurrentCollect", legs[1][1])
        forced_rel_legs = check_gcstress.build_legs("out/test/bin/GCStress", release=True)
        self.assertEqual(len(forced_rel_legs), 1)
        self.assertEqual(forced_rel_legs[0][0], "concurrent")
        self.assertNotIn("-off:ConcurrentCollect", forced_rel_legs[0][1])
        self.assertEqual(check_gcstress.self_test(), 0)

    def test_check_fulljit_self_test_and_command_shape(self):
        self.assertEqual(check_fulljit.self_test(), 0)
        entry = {
            "folder": "/tmp/fake",
            "files": "foo.js",
            "compile_flags": ["-WER"],
            "baseline": None,
            "timeout": None,
            "tags": set(),
            "eol_os": None,
        }
        cmd = check_fulljit.build_test_cmd("/tmp/ch", entry)
        self.assertIn("-forceNative", cmd)
        self.assertIn("-off:simpleJit", cmd)
        self.assertIn("-bgJitDelay:0", cmd)
        self.assertFalse(any("-dynamicprofile" in a for a in cmd))
        self.assertEqual(check_fulljit.grade_test_output(0, b"pass\npass\n", None), None)
        self.assertIsNotNone(check_fulljit.grade_test_output(0, b"boom\n", None))

    def test_check_sanitize_self_test_and_env(self):
        self.assertEqual(check_sanitize.self_test(), 0)
        asan_env = check_sanitize.sanitizer_env("address")
        self.assertIn("detect_leaks=0", asan_env["ASAN_OPTIONS"])
        ubsan_env = check_sanitize.sanitizer_env("undefined")
        self.assertIn("halt_on_error=1", ubsan_env["UBSAN_OPTIONS"])
        self.assertIsNotNone(check_sanitize.find_sanitizer_diagnostic(
            "SUMMARY: UndefinedBehaviorSanitizer: runtime error"))

    def test_jit_debug_static_metadata_and_sanitize_contracts(self):
        self.assertEqual(check_metadata.self_test(), 0)
        self.assertEqual(check_metadata.WANT_STACK_BY_PROFILE["jit-debug"], 0)
        self.assertIn("jit-debug", check_metadata.STATIC_PROFILES)
        self.assertIn("jit-debug", check_sanitize.STATIC_PROFILES)
        self.assertNotIn("jit-debug", check_sanitize.SHARED_PROFILES)
        self.assertEqual(
            len(check_sanitize.expected_leg_names("jit-debug", True, True)),
            26,
        )

    def test_build_and_linux_zig_wire_tier1_targets(self):
        bz = (ROOT / "build.zig").read_text()
        lz = (ROOT / "tools/build/linux.zig").read_text()
        wz = (ROOT / "tools/build/windows.zig").read_text()
        for gate in ("check-gcstress", "check-fulljit", "check-sanitize", "check-wasm", "check-feature-suites"):
            self.assertIn(gate, bz, "missing in build.zig: " + gate)
            self.assertIn(gate, lz, "missing in linux.zig: " + gate)
        self.assertIn("check-feature-suites", wz)
        for script in ("check_gcstress.py", "check_fulljit.py", "check_sanitize.py", "check_feature_suites.py"):
            self.assertIn(script, bz)
            self.assertIn(script, lz)
        self.assertIn("check_feature_suites.py", wz)
        self.assertIn("check_wasm_p1.py", lz)
        self.assertIn("sanitize", bz)
        self.assertIn("sanitize", lz)


class WindowsToolsAndNodeApiPeTests(unittest.TestCase):
    """Cross-platform tests for Windows .def, PE32+ checkers, and installer paths."""

    def test_gen_nodeapi_exports_def_writes_exact_168_order(self):
        exports_path = HERE / "nodeapi_exports.txt"
        expected_syms = gen_nodeapi_exports.parse_exports_file(exports_path)
        self.assertEqual(len(expected_syms), 168)
        self.assertIn("chakra_nodeapi_drain_finalizers", expected_syms)
        with tempfile.TemporaryDirectory(prefix="def-gen-test-") as tmp:
            def_out = Path(tmp) / "sub" / "libChakraNodeApi.def"
            proc = subprocess.run(
                [sys.executable, str(HERE / "gen_nodeapi_exports.py"),
                 "--def", str(def_out)],
                capture_output=True, text=True, timeout=30)
            self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            lines = def_out.read_text(encoding="utf-8").splitlines()
            self.assertEqual(lines[0], "LIBRARY libChakraNodeApi")
            self.assertEqual(lines[1], "EXPORTS")
            self.assertEqual(lines[2:], expected_syms)

    def test_gen_nodeapi_exports_host_forward_def_writes_161_forwards(self):
        exports_path = HERE / "nodeapi_exports.txt"
        expected_syms = gen_nodeapi_exports.parse_exports_file(exports_path)
        napi_syms = [s for s in expected_syms if s.startswith(("napi_", "node_api_"))]
        self.assertEqual(len(napi_syms), 161)
        with tempfile.TemporaryDirectory(prefix="host-fwd-def-test-") as tmp:
            fwd_out = Path(tmp) / "sub" / "h1_nodeapi_forward.def"
            proc = subprocess.run(
                [sys.executable, str(HERE / "gen_nodeapi_exports.py"),
                 "--host-forward-def", str(fwd_out)],
                capture_output=True, text=True, timeout=30)
            self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            lines = fwd_out.read_text(encoding="utf-8").splitlines()
            self.assertEqual(lines[0], "EXPORTS")
            self.assertEqual(lines[1:], [f"{s} = libChakraNodeApi.{s}" for s in napi_syms])
            self.assertFalse(any("chakra_nodeapi_" in ln for ln in lines))
            self.assertIn(
                "node_api_create_buffer_from_arraybuffer = libChakraNodeApi.node_api_create_buffer_from_arraybuffer",
                lines)

            custom_out = Path(tmp) / "custom_forward.def"
            proc2 = subprocess.run(
                [sys.executable, str(HERE / "gen_nodeapi_exports.py"),
                 "--host-forward-def", str(custom_out),
                 "--forward-dll", "ChakraNodeApiHost"],
                capture_output=True, text=True, timeout=30)
            self.assertEqual(proc2.returncode, 0, proc2.stdout + proc2.stderr)
            lines2 = custom_out.read_text(encoding="utf-8").splitlines()
            self.assertEqual(lines2[0], "EXPORTS")
            self.assertEqual(lines2[1:], [f"{s} = ChakraNodeApiHost.{s}" for s in napi_syms])

    def test_gen_nodeapi_exports_host_forward_def_rejects_stale_and_bad_dll(self):
        with tempfile.TemporaryDirectory(prefix="fwd-stale-test-") as tmp:
            fake_root = Path(tmp) / "repo"
            (fake_root / "doc").mkdir(parents=True)
            (fake_root / "tools/build").mkdir(parents=True)
            shutil.copy2(ROOT / "doc/node-api-inventory.md",
                         fake_root / "doc/node-api-inventory.md")
            (fake_root / "tools/build/nodeapi_exports.txt").write_text(
                "napi_get_version\n", encoding="utf-8")
            fwd_out = Path(tmp) / "out.def"
            proc = subprocess.run(
                [sys.executable, str(HERE / "gen_nodeapi_exports.py"),
                 "--root", str(fake_root), "--host-forward-def", str(fwd_out)],
                capture_output=True, text=True, timeout=30)
            self.assertNotEqual(proc.returncode, 0)
            self.assertFalse(fwd_out.exists())

            bad_out = Path(tmp) / "bad.def"
            proc_bad = subprocess.run(
                [sys.executable, str(HERE / "gen_nodeapi_exports.py"),
                 "--host-forward-def", str(bad_out),
                 "--forward-dll", "bad.dll"],
                capture_output=True, text=True, timeout=30)
            self.assertNotEqual(proc_bad.returncode, 0)
            self.assertFalse(bad_out.exists())

    def test_gen_nodeapi_exports_def_rejects_stale_exports_file(self):
        with tempfile.TemporaryDirectory(prefix="def-stale-test-") as tmp:
            fake_root = Path(tmp) / "repo"
            (fake_root / "doc").mkdir(parents=True)
            (fake_root / "tools/build").mkdir(parents=True)
            shutil.copy2(ROOT / "doc/node-api-inventory.md",
                         fake_root / "doc/node-api-inventory.md")
            (fake_root / "tools/build/nodeapi_exports.txt").write_text(
                "napi_get_version\n", encoding="utf-8")
            def_out = Path(tmp) / "out.def"
            proc = subprocess.run(
                [sys.executable, str(HERE / "gen_nodeapi_exports.py"),
                 "--root", str(fake_root), "--def", str(def_out)],
                capture_output=True, text=True, timeout=30)
            self.assertNotEqual(proc.returncode, 0)
            self.assertFalse(def_out.exists())

    def test_check_nodeapi_synthetic_pe32plus_exports(self):
        expected_syms = gen_nodeapi_exports.parse_exports_file(
            HERE / "nodeapi_exports.txt")
        with tempfile.TemporaryDirectory(prefix="nodeapi-pe-test-") as tmp:
            dll_ok = Path(tmp) / "libChakraNodeApi.dll"
            dll_ok.write_bytes(check_metadata_windows.build_synthetic_pe(
                exports=expected_syms, is_dll=True))
            self.assertEqual(check_nodeapi.read_pe_exports(str(dll_ok)),
                             expected_syms)
            self.assertEqual(check_nodeapi.main([
                "check_nodeapi.py", "--dll", str(dll_ok),
                "--exports", str(HERE / "nodeapi_exports.txt"),
                "--inventory", str(ROOT / "doc/node-api-inventory.md"),
            ]), 0)

            # Missing one export fails.
            dll_missing = Path(tmp) / "missing.dll"
            dll_missing.write_bytes(check_metadata_windows.build_synthetic_pe(
                exports=expected_syms[:-1], is_dll=True))
            self.assertEqual(check_nodeapi.main([
                "check_nodeapi.py", "--dll", str(dll_missing),
                "--exports", str(HERE / "nodeapi_exports.txt"),
                "--inventory", str(ROOT / "doc/node-api-inventory.md"),
            ]), 1)

            # Leaked internal hook fails.
            dll_extra = Path(tmp) / "extra.dll"
            dll_extra.write_bytes(check_metadata_windows.build_synthetic_pe(
                exports=expected_syms + ["chakra_nodeapi_test_is_live"],
                is_dll=True))
            self.assertEqual(check_nodeapi.main([
                "check_nodeapi.py", "--dll", str(dll_extra),
                "--exports", str(HERE / "nodeapi_exports.txt"),
                "--inventory", str(ROOT / "doc/node-api-inventory.md"),
            ]), 1)

            # Corrupt PE fails loudly.
            bad_dll = Path(tmp) / "bad.dll"
            bad_dll.write_bytes(b"MZ" + b"\x00" * 128)
            with self.assertRaises(ValueError):
                check_nodeapi.read_pe_exports(str(bad_dll))
            self.assertEqual(check_nodeapi.main([
                "check_nodeapi.py", "--dll", str(bad_dll),
            ]), 1)

    def test_check_metadata_windows_self_test_and_cli(self):
        proc = subprocess.run(
            [sys.executable, str(HERE / "check_metadata_windows.py"),
             "--self-test"],
            capture_output=True, text=True, timeout=30)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertIn("ALL NEGATIVE CONTROLS BEHAVE", proc.stdout)

    def test_check_smoke_windows_self_test(self):
        proc = subprocess.run(
            [sys.executable, str(HERE / "check_smoke_windows.py"),
             "--self-test"],
            capture_output=True, text=True, timeout=30)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertIn("ALL NEGATIVE CONTROLS BEHAVE", proc.stdout)

    def test_install_profile_windows_paths_and_crlf_trailing_slash(self):
        with tempfile.TemporaryDirectory(prefix="install-win-paths-") as tmp:
            root = Path(tmp)
            (root / "tools/build").mkdir(parents=True)
            script = root / "tools/build/install_profile.py"
            script.write_text("# fixture\n")
            src_exe = root / "src/ch.exe"
            src_dll = root / "src/ChakraCore.dll"
            src_lib = root / "src/ChakraCore.lib"
            src_exe.parent.mkdir()
            for p, data in ((src_exe, b"MZexe"), (src_dll, b"MZdll"),
                            (src_lib, b"!<arch>\n")):
                p.write_bytes(data)

            # Trailing slash on --dest and CRLF pre-existing marker/manifest.
            dest = root / "out/release-shared"
            dest.mkdir(parents=True)
            (dest / ".profile").write_bytes(b"release-shared\r\n")
            (dest / ".manifest").write_bytes(b".profile\r\nbin/stale.exe\r\n")
            (dest / "bin").mkdir()
            (dest / "bin/stale.exe").write_bytes(b"stale")

            with mock.patch.object(install_profile, "__file__", str(script)):
                rc = install_profile.main([
                    "install_profile.py",
                    "--profile", "release-shared",
                    "--dest", "out/release-shared/",
                    "--map=bin/ch.exe=" + str(src_exe),
                    "--map=bin\\ChakraCore.dll=" + str(src_dll),
                    "--map=lib/ChakraCore.lib=" + str(src_lib),
                ])
            self.assertEqual(rc, 0)
            self.assertFalse((dest / "bin/stale.exe").exists())
            self.assertEqual((dest / "bin/ch.exe").read_bytes(), b"MZexe")
            self.assertEqual((dest / "bin/ChakraCore.dll").read_bytes(), b"MZdll")
            self.assertEqual((dest / "lib/ChakraCore.lib").read_bytes(), b"!<arch>\n")
            self.assertEqual((dest / ".profile").read_bytes(), b"release-shared\n")
            self.assertNotIn(b"\r\n", (dest / ".manifest").read_bytes())

            # Traversal via backslash or trailing slash on --map dest fails.
            with mock.patch.object(install_profile, "__file__", str(script)):
                rc_bad = install_profile.main([
                    "install_profile.py",
                    "--profile", "release-shared",
                    "--dest", "out/release-shared",
                    "--map=bin\\..\\escape.exe=" + str(src_exe),
                ])
            self.assertEqual(rc_bad, 1)
            with self.assertRaises(ValueError):
                install_profile.safe_rel("bin/ch.exe/", "dest")
            with self.assertRaises(ValueError):
                install_profile.safe_rel("C:foo.exe", "dest")


class WindowsGatePolishTests(unittest.TestCase):
    """Tests for Windows regression gate, PE check_jit/check_fulljit, and pipe GCStress."""

    def test_check_regression_windows_self_test_and_cli_matrix(self):
        proc = subprocess.run(
            [sys.executable, str(HERE / "check_regression_windows.py"),
             "--self-test"],
            capture_output=True, text=True, timeout=30)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertIn("ALL NEGATIVE CONTROLS BEHAVE", proc.stdout)

        with tempfile.TemporaryDirectory(prefix="reg-win-unit-") as tmp:
            rt = Path(tmp) / "test/runtests.py"
            ch = Path(tmp) / "out/debug-static/bin/ch.exe"
            rt.parent.mkdir(parents=True)
            ch.parent.mkdir(parents=True)
            rt.write_text("# stub\n")
            ch.write_bytes(b"MZ")

            cmd = check_regression_windows.build_runtests_cmd(
                str(rt), str(ch), "disable_jit", select="debug", no_icu=True)
            self.assertIn("--x64", cmd)
            self.assertIn("--debug", cmd)
            self.assertNotIn("--test", cmd)
            self.assertIn("--not-tag", cmd)
            self.assertEqual(cmd[cmd.index("--not-tag") + 1], "exclude_noicu")
            self.assertIn("--binary=" + os.path.abspath(str(ch)), cmd)
            self.assertIn("--variants=disable_jit", cmd)
            self.assertEqual(
                check_regression_windows.main([
                    "check_regression_windows.py", str(rt), str(ch),
                    "--variants=interpreted",
                ]),
                2,
            )

            self.assertTrue(all(v is not None and v[1] == 0
                                for v in check_regression_windows.RECORDED_BASELINE.values()),
                            "Windows regression baselines must be pinned with zero failures")
            saved = dict(check_regression_windows.RECORDED_BASELINE)
            try:
                for k in check_regression_windows.RECORDED_BASELINE:
                    check_regression_windows.RECORDED_BASELINE[k] = None
                v, d = check_regression_windows.grade_variant(
                    "test", "interpreted", 0, ["Total: passed 10, failed 0"])
                self.assertEqual(v, "FAIL")
                self.assertTrue(d.startswith("UNPINNED:"))
                v, d = check_regression_windows.grade_variant(
                    "test", "interpreted", 0, ["Total: passed 10, failed 0"],
                    allow_unpinned=True)
                self.assertEqual(v, "PASS")
                self.assertIn("(10, 0)", d)
                check_regression_windows.RECORDED_BASELINE[("test", "interpreted")] = (10, 0)
                self.assertEqual(
                    check_regression_windows.grade_variant(
                        "test", "interpreted", 0, ["Total: passed 12, failed 0"],
                        allow_higher=True)[0],
                    "PASS",
                )
                self.assertEqual(
                    check_regression_windows.grade_variant(
                        "test", "interpreted", 0, ["Total: passed 12, failed 0"],
                        allow_higher=False)[0],
                    "FAIL",
                )
            finally:
                check_regression_windows.RECORDED_BASELINE.clear()
                check_regression_windows.RECORDED_BASELINE.update(saved)

    def test_check_jit_pe32plus_and_backend_trace_probe(self):
        proc = subprocess.run(
            [sys.executable, str(HERE / "check_jit.py"), "--self-test"],
            capture_output=True, text=True, timeout=30)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertIn("ALL NEGATIVE CONTROLS BEHAVE", proc.stdout)

        with tempfile.TemporaryDirectory(prefix="check-jit-pe-unit-") as tmp:
            tdir = Path(tmp)
            ch = tdir / "ch.exe"
            dll = tdir / "ChakraCore.dll"
            ch.write_bytes(check_metadata_windows.build_synthetic_pe(is_dll=False))
            dll.write_bytes(check_metadata_windows.build_synthetic_pe(is_dll=True))
            self.assertTrue(check_jit._is_pe_binary(str(ch)))
            self.assertTrue(check_jit._is_native_binary(str(ch)))
            self.assertIsNone(check_jit.check_symbols(str(ch)))

            want_out = "\n".join(check_jit.WANT) + "\n"
            with mock.patch.object(
                common, "run_capture",
                side_effect=lambda cmd, **_kw: (
                    (0, "Usage: ch [flaglist]\n", "") if "-?" in cmd
                    else (0, "---BeginBackEnd: f---\n---EndBackEnd---\n" + want_out, "")
                    if "-trace:BackEnd" in cmd
                    else (0, want_out, "")
                ),
            ):
                self.assertEqual(check_jit.main(["check_jit.py", str(ch)]), 0)

            with mock.patch.object(
                common, "run_capture",
                side_effect=lambda cmd, **_kw: (
                    (0, "Usage: ch [flaglist]\n", "") if "-?" in cmd
                    else (0, want_out, "")
                ),
            ):
                self.assertEqual(check_jit.main(["check_jit.py", str(ch)]), 1)

    def test_check_fulljit_win32_tags_and_pe_backend_gate(self):
        arch, alias, not_tags = check_fulljit.resolve_platform_tags(
            select="test", plat="win32", machine="AMD64")
        self.assertEqual(arch, "x64")
        self.assertEqual(alias, "amd64")
        self.assertIn("exclude_windows", not_tags)
        self.assertNotIn("exclude_xplat", not_tags)
        self.assertNotIn("require_simd", not_tags)

        with tempfile.TemporaryDirectory(prefix="fulljit-pe-unit-") as tmp:
            ch = Path(tmp) / "ch.exe"
            ch.write_bytes(check_metadata_windows.build_synthetic_pe(is_dll=False))
            with mock.patch.object(
                common, "run_capture",
                side_effect=lambda cmd, **_kw: (
                    (0, "Usage: ch [flaglist]\n", "") if "-?" in cmd
                    else (0, "no trace here\n", "")
                ),
            ):
                err = check_fulljit.verify_jit_binary(str(ch))
                self.assertIsNotNone(err)
                self.assertIn("BeginBackEnd", err)

    def test_check_gcstress_non_pty_pipe_mode(self):
        with tempfile.TemporaryDirectory(prefix="gcstress-pipe-unit-") as tmp:
            good = Path(tmp) / "good.py"
            good.write_text(
                "import signal, sys, time\n"
                "signal.signal(signal.SIGTERM, lambda *a: sys.exit(0))\n"
                "print('Initialization complete', flush=True)\n"
                "for g in range(1, 4):\n"
                "    print('Full heap walk starting. Current generation: %d' % g, flush=True)\n"
                "    print('Full heap walk finished', flush=True)\n"
                "while True:\n"
                "    time.sleep(0.05)\n"
            )
            ok, detail, _ = check_gcstress.run_gcstress_leg(
                "pipe-good", [sys.executable, str(good)],
                timeout=5.0, min_walks=2, use_pty=False)
            self.assertTrue(ok, detail)

            early = Path(tmp) / "early.py"
            early.write_text(
                "import sys\n"
                "print('Initialization complete', flush=True)\n"
                "print('Full heap walk starting. Current generation: 1', flush=True)\n"
                "print('Full heap walk finished', flush=True)\n"
                "sys.exit(0)\n"
            )
            ok_e, detail_e, _ = check_gcstress.run_gcstress_leg(
                "pipe-early", [sys.executable, str(early)],
                timeout=5.0, min_walks=2, use_pty=False)
            self.assertFalse(ok_e, detail_e)


class GateIntegrityWave2Tests(unittest.TestCase):
    """Negative and positive controls for Wave 2 B-3, B-6, and B-8."""

    def test_fulljit_live_selection_matches_gate_counts_pin(self):
        with open(HERE / "gate_counts.json", encoding="utf-8") as f:
            data = json.load(f)
        self.assertEqual(data["fulljit"], {"passed": 707, "failed": 0})
        test_root = ROOT / "test"
        folder_tags = check_fulljit.load_folder_tags(str(test_root))
        for select, plat, machine, want in (
            ("test", "darwin", "arm64", data["fulljit"]["passed"]),
            ("test", "linux", "x86_64", data["fulljit"]["passed"]),
            ("debug", "darwin", "arm64", data["fulljit_variants"]["debug"]["passed"]),
            ("test", "win32", "AMD64", data["fulljit_variants"]["win32_test"]["passed"]),
            ("debug", "win32", "AMD64", data["fulljit_variants"]["win32_debug"]["passed"]),
        ):
            arch, alias, not_tags = check_fulljit.resolve_platform_tags(
                select=select, plat=plat, machine=machine)
            total = 0
            for suite in check_fulljit.DEFAULT_SUITES:
                ftags = folder_tags.get(suite.lower(), set())
                self.assertTrue(ftags.isdisjoint(not_tags), suite)
                entries = check_fulljit.parse_rlexe_suite(
                    str(test_root / suite), arch, alias)
                total += sum(
                    1 for e in entries if check_fulljit.should_run_test(e, not_tags))
            self.assertEqual(total, want, (select, plat, machine))

    @unittest.skipUnless(os.name == "posix", "uses POSIX stub scripts")
    def test_fulljit_expected_total_and_skipped_suite_fail_hard(self):
        with tempfile.TemporaryDirectory(prefix="fulljit-b6-test-") as tmp:
            troot = Path(tmp) / "test"
            s1 = troot / "S1"
            s2 = troot / "S2"
            s1.mkdir(parents=True)
            s2.mkdir(parents=True)
            (troot / "rlexedirs.xml").write_text(
                '<?xml version="1.0" encoding="utf-8"?><dirs>'
                '<test><default><files>S1</files></default></test>'
                '<test><default><files>S2</files><tags>exclude_dynapogo</tags></default></test>'
                '</dirs>\n')
            (s1 / "rlexe.xml").write_text(
                '<?xml version="1.0" encoding="utf-8"?><regress-exe>'
                '<test><default><files>a.js</files></default></test>'
                '</regress-exe>\n')
            (s2 / "rlexe.xml").write_text(
                '<?xml version="1.0" encoding="utf-8"?><regress-exe>'
                '<test><default><files>b.js</files></default></test>'
                '</regress-exe>\n')
            (s1 / "a.js").write_text("pass\n")
            (s2 / "b.js").write_text("pass\n")
            stub = Path(tmp) / "ch"
            stub.write_text("#!/bin/sh\necho pass\n")
            stub.chmod(0o755)

            out_buf, err_buf = io.StringIO(), io.StringIO()
            with contextlib.redirect_stdout(out_buf), \
                    contextlib.redirect_stderr(err_buf):
                rc, summary = check_fulljit.run_suites(
                    str(troot), str(stub), suites=("S1", "S2"), jobs=1,
                    skip_binary_probe=True, expected_total=2)
            self.assertEqual(rc, 1)
            self.assertEqual(summary["passed"], 1)
            self.assertEqual(summary["skipped_suites"], ["S2"])
            self.assertIn("SKIP suite S2", out_buf.getvalue())
            self.assertIn("count/suite mismatch", err_buf.getvalue())

            self.assertEqual(
                check_fulljit.main([
                    "check_fulljit.py", str(troot), str(stub),
                    "--expected-total", "0",
                ]),
                2,
            )

    def test_verify_jit_binary_rejects_non_pe_without_backend_trace(self):
        with tempfile.TemporaryDirectory(prefix="fulljit-nonpe-b8-") as tmp:
            for name, magic in (("ch.macho", b"\xcf\xfa\xed\xfe"),
                                ("ch.elf", b"\x7fELF")):
                ch = Path(tmp) / name
                ch.write_bytes(magic + b"\x00" * 60)

                def fake_nojit(cmd, **_kw):
                    if os.path.splitext(os.path.basename(cmd[0]))[0] == "nm":
                        return 0, "0000000000001000 T __ZN2Js19NativeCodeGeneratorC1Ev\n", ""
                    if "-?" in cmd:
                        return 0, "Usage: ch [flaglist]\n", ""
                    return 0, "no trace\n", ""

                def fake_jit(cmd, **_kw):
                    if os.path.splitext(os.path.basename(cmd[0]))[0] == "nm":
                        return 0, "0000000000001000 T __ZN2Js19NativeCodeGeneratorC1Ev\n", ""
                    if "-?" in cmd:
                        return 0, "Usage: ch [flaglist]\n", ""
                    return 0, "---BeginBackEnd: add---\n---EndBackEnd---\n", ""

                with mock.patch.object(common, "run_capture", side_effect=fake_nojit):
                    err = check_fulljit.verify_jit_binary(str(ch))
                    self.assertIsNotNone(err)
                    self.assertIn("BeginBackEnd", err)
                with mock.patch.object(common, "run_capture", side_effect=fake_jit):
                    self.assertIsNone(check_fulljit.verify_jit_binary(str(ch)))

    @unittest.skipUnless(os.name == "posix", "uses POSIX stub scripts")
    def test_check_sanitize_wasm_diag_missing_legs_and_truncated_verdict(self):
        # (c) Truncated leg list cannot report N/N PASS.
        out_buf, err_buf = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out_buf), contextlib.redirect_stderr(err_buf):
            rc = check_sanitize.grade_verdict(24, 32, [], [], "address")
        self.assertEqual(rc, 1)
        self.assertIn("24/32", err_buf.getvalue())
        self.assertNotIn("24/24 PASS", out_buf.getvalue())

        with tempfile.TemporaryDirectory(prefix="sanitize-b3-test-") as tmp:
            root = Path(tmp)
            fake_root = root / "repo"
            for rel in (
                "test/Basics/hello.js",
                "test/es7/weakref.js",
                "test/es7/weakref-gc.js",
                "test/Bugs/cdjs-mediumblock-interior-gc.js",
                "test/es7/s6-growable-cross-agent.js",
                "test/es7/regex-nonwritable-lastindex-jit.js",
                "test/es7/regexp-v-flag.js",
                "test/es7/regexp-modifiers.js",
                "test/es7/regexp-lookbehind.js",
                "test/UnifiedRegex/acid.js",
                "test/UnifiedRegex/acid.baseline",
                "test/es7/typedarray-oob-delete-and-bigint-locale.js",
                "test/es7/float16array.js",
                "test/es7/float16-jit-bounds.js",
                "test/typedarray/typedarray_at.js",
                "test/es7/setmethods.js",
                "test/es7/setmethods-groupby-warmed.js",
                "test/es7/number-formatting-exact.js",
                "test/es6/taggedTemplateCookedUndefined.js",
                "test/es6module/module-cycletdz.js",
                "test/es6module/module-cycletdz.baseline",
                "test/Temporal/temporal_t1_instant.js",
                "test/Temporal/temporal_t6_intl_dtf.js",
                "test/ZigCodec/d2_codecs.js",
                "test/wasm/polyinline.js",
                "test/nodeapi/probes/refs_probe.cpp",
                "test/nodeapi/probes/wrap_probe.cpp",
                "test/nodeapi/probes/v10_multi_addon_probe.cpp",
            ):
                p = fake_root / rel
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_text("PASS\n")

            pfx = root / "pfx"
            (pfx / "bin").mkdir(parents=True)
            (pfx / "lib/nodeapi-addons").mkdir(parents=True)
            ext = "dylib" if sys.platform == "darwin" else "so"

            ch = pfx / "bin/ch"
            ch.write_text(
                "#!/usr/bin/env python3\n"
                "import os, sys\n"
                "args = sys.argv[1:]\n"
                "if '-v' in args:\n"
                "    print('ch version 1.13.0.0-beta')\n"
                "    sys.exit(0)\n"
                "if os.path.basename(args[-1]) == 'wasm_probe.js':\n"
                "    mode = os.environ.get('UNIT_WASM', 'disabled')\n"
                "    if mode == 'asan':\n"
                "        print('==123==ERROR: AddressSanitizer: heap-buffer-overflow', file=sys.stderr)\n"
                "        sys.exit(1)\n"
                "    print('undefined')\n"
                "    print('wasm-disabled')\n"
                "    sys.exit(0)\n"
                "if os.path.basename(args[-1]) == 'smoke.js':\n"
                "    print('sanitize-smoke-ok 2')\n"
                "elif os.path.basename(args[-1]) == 'hello.js':\n"
                "    print('hello world')\n"
                "    print('PASS')\n"
                "else:\n"
                "    print('PASS')\n"
            )
            ch.chmod(0o755)

            # (a) WASM probe ASan output fails loudly instead of "WASM skipped".
            env = check_sanitize.sanitizer_env("address")
            env["UNIT_WASM"] = "asan"
            with self.assertRaises(check_sanitize.WasmProbeError):
                check_sanitize.probe_wasm_supported(str(ch), env, str(root))

            with mock.patch.dict(os.environ, {"UNIT_WASM": "asan"}):
                out_a, err_a = io.StringIO(), io.StringIO()
                with contextlib.redirect_stdout(out_a), contextlib.redirect_stderr(err_a):
                    rc_a = check_sanitize.run_all(
                        str(pfx), mode="address", profile="debug-static",
                        root=str(fake_root))
                self.assertEqual(rc_a, 1)
                self.assertNotIn("WASM skipped", out_a.getvalue())
                self.assertIn("24/25", err_a.getvalue())
                self.assertIn("AddressSanitizer", err_a.getvalue())

            # (b) Missing Node-API artifacts on shared profile fails with <passed>/<expected>.
            out_b, err_b = io.StringIO(), io.StringIO()
            with contextlib.redirect_stdout(out_b), contextlib.redirect_stderr(err_b):
                rc_b = check_sanitize.run_all(
                    str(pfx), mode="address", profile="test", root=str(fake_root))
            self.assertEqual(rc_b, 1)
            self.assertIn("24/32", err_b.getvalue())
            self.assertIn("missing expected leg(s) (8)", err_b.getvalue())

            # (c) --expect-wasm on disabled WASM fails loudly.
            out_w, err_w = io.StringIO(), io.StringIO()
            with contextlib.redirect_stdout(out_w), contextlib.redirect_stderr(err_w):
                rc_w = check_sanitize.run_all(
                    str(pfx), mode="address", profile="debug-static",
                    expect_wasm=True, root=str(fake_root))
            self.assertEqual(rc_w, 1)
            self.assertIn("24/26", err_w.getvalue())

            # (d) --expect-legs mismatch cannot report 24/24 PASS.
            out_t, err_t = io.StringIO(), io.StringIO()
            with contextlib.redirect_stdout(out_t), contextlib.redirect_stderr(err_t):
                rc_t = check_sanitize.run_all(
                    str(pfx), mode="address", profile="debug-static",
                    expect_legs=28, root=str(fake_root))
            self.assertEqual(rc_t, 1)
            self.assertIn("24/28", err_t.getvalue())

            # (e) Backward-compatible positional CLI (prefix_or_ch, mode) works.
            with mock.patch.object(check_sanitize, "run_all", return_value=0) as mocked:
                rc_cli = check_sanitize.main([
                    "check_sanitize.py", str(pfx), "undefined",
                    "--profile", "jit", "--expect-wasm",
                ])
            self.assertEqual(rc_cli, 0)
            mocked.assert_called_once_with(
                str(pfx), mode="undefined", cxx=None, sdk_path=None,
                timeout=check_sanitize.DEFAULT_TIMEOUT,
                profile="jit", expect_wasm=True, expect_legs=None,
            )


class CheckJitIsPeTargetTests(unittest.TestCase):
    @staticmethod
    def _write_pe(path: Path, machine: int = 0x8664) -> Path:
        import struct

        e_lfanew = 0x80
        buf = bytearray(0x100)
        buf[0:2] = b"MZ"
        struct.pack_into("<I", buf, 0x3C, e_lfanew)
        buf[e_lfanew : e_lfanew + 4] = b"PE\x00\x00"
        struct.pack_into("<H", buf, e_lfanew + 4, machine)
        path.write_bytes(bytes(buf))
        return path

    def test_pe32_and_pe32_plus_detected_on_all_platforms(self):
        from unittest import mock

        with tempfile.TemporaryDirectory(prefix="chkjit-pe-") as tmp:
            pe64 = self._write_pe(Path(tmp) / "ch64.exe", 0x8664)
            pe32 = self._write_pe(Path(tmp) / "ch32.exe", 0x014C)
            for plat in ("win32", "linux", "darwin"):
                with mock.patch.object(check_jit.sys, "platform", plat):
                    self.assertTrue(check_jit.is_pe_target(pe64), plat)
                    self.assertTrue(check_jit.is_pe_target(pe32), plat)

    def test_elf_and_macho_rejected_even_on_win32(self):
        from unittest import mock

        with tempfile.TemporaryDirectory(prefix="chkjit-nonpe-") as tmp:
            elf = Path(tmp) / "ch.elf"
            elf.write_bytes(b"\x7fELF" + b"\x00" * 64)
            macho = Path(tmp) / "ch.macho"
            macho.write_bytes(b"\xcf\xfa\xed\xfe" + b"\x00" * 64)
            corrupt_mz = Path(tmp) / "bad.exe"
            corrupt_mz.write_bytes(b"MZ" + b"\x00" * 128)
            with mock.patch.object(check_jit.sys, "platform", "win32"):
                self.assertFalse(check_jit.is_pe_target(elf))
                self.assertFalse(check_jit.is_pe_target(macho))
                self.assertFalse(check_jit.is_pe_target(corrupt_mz))

    def test_wrapper_script_uses_sibling_library_magic(self):
        from unittest import mock

        with tempfile.TemporaryDirectory(prefix="chkjit-wrap-pe-") as tmp:
            wrap = Path(tmp) / "ch.cmd"
            wrap.write_text("@echo off\n", encoding="utf-8")
            with mock.patch.object(check_jit.sys, "platform", "win32"):
                self.assertFalse(check_jit.is_pe_target(wrap))
                self._write_pe(Path(tmp) / "ChakraCore.dll")
                self.assertTrue(check_jit.is_pe_target(wrap))

        with tempfile.TemporaryDirectory(prefix="chkjit-wrap-elf-") as tmp:
            wrap = Path(tmp) / "ch"
            wrap.write_text("#!/bin/sh\n", encoding="utf-8")
            (Path(tmp) / "libChakraCore.so").write_bytes(b"\x7fELF" + b"\x00" * 64)
            with mock.patch.object(check_jit.sys, "platform", "win32"):
                self.assertFalse(check_jit.is_pe_target(wrap))


class CheckGcStressReleaseTests(unittest.TestCase):
    def test_is_release_binary_profile_marker(self):
        with tempfile.TemporaryDirectory(prefix="gcstress-prof-") as tmp:
            prefix = Path(tmp) / "out" / "custom"
            bin_dir = prefix / "bin"
            bin_dir.mkdir(parents=True)
            gc = bin_dir / "GCStress"
            gc.write_bytes(b"#!/bin/sh\n")
            (prefix / ".profile").write_text("release-shared\n", encoding="utf-8")
            self.assertTrue(check_gcstress.is_release_binary(gc))
            (prefix / ".profile").write_text("test\n", encoding="utf-8")
            self.assertFalse(check_gcstress.is_release_binary(gc))

    def test_is_release_binary_native_magic_fallback(self):
        marker = "ForceBlockingConcurrentCollect".encode("utf-16-le")
        with tempfile.TemporaryDirectory(prefix="gcstress-native-") as tmp:
            rel_macho = Path(tmp) / "GCStress.rel.macho"
            rel_macho.write_bytes(b"\xcf\xfa\xed\xfe" + b"\x00" * 128)
            self.assertTrue(check_gcstress.is_release_binary(rel_macho))

            dbg_macho = Path(tmp) / "GCStress.dbg.macho"
            dbg_macho.write_bytes(b"\xcf\xfa\xed\xfe" + b"\x00" * 32 + marker + b"\x00" * 32)
            self.assertFalse(check_gcstress.is_release_binary(dbg_macho))

            rel_elf = Path(tmp) / "GCStress.rel.elf"
            rel_elf.write_bytes(b"\x7fELF" + b"\x00" * 128)
            self.assertTrue(check_gcstress.is_release_binary(rel_elf))

            script = Path(tmp) / "GCStress.sh"
            script.write_text("#!/bin/sh\n", encoding="utf-8")
            self.assertFalse(check_gcstress.is_release_binary(script))

    def test_main_release_runs_concurrent_leg_only_and_checks_invalid_flag(self):
        from unittest import mock
        import contextlib
        import io

        with tempfile.TemporaryDirectory(prefix="gcstress-main-") as tmp:
            prefix = Path(tmp) / "rel"
            (prefix / "bin").mkdir(parents=True)
            (prefix / ".profile").write_text("release-shared\n", encoding="utf-8")
            gc = prefix / "bin" / "GCStress"
            gc.write_bytes(b"\xcf\xfa\xed\xfe" + b"\x00" * 64)

            seen_legs = []

            def fake_ok(label, cmd, **_kw):
                seen_legs.append((label, list(cmd)))
                return True, f"[{label}] bounded ok", ["ok"]

            buf = io.StringIO()
            with mock.patch.object(check_gcstress, "run_gcstress_leg", side_effect=fake_ok), \
                    contextlib.redirect_stdout(buf):
                rc = check_gcstress.main(["check_gcstress.py", str(gc)])
            self.assertEqual(rc, 0)
            self.assertEqual(len(seen_legs), 1)
            self.assertEqual(seen_legs[0][0], "concurrent")
            self.assertNotIn("-off:ConcurrentCollect", seen_legs[0][1])
            self.assertIn("check_gcstress: PASS", buf.getvalue())

            self.assertEqual(
                check_gcstress.find_error_marker(["Invalid Flag : -bogus"]),
                "Invalid Flag (Invalid Flag : -bogus)",
            )

            def fake_invflag(label, cmd, **_kw):
                return False, f"[{label}] error marker observed: Invalid Flag", ["Invalid Flag : -bogus"]

            err_buf = io.StringIO()
            with mock.patch.object(check_gcstress, "run_gcstress_leg", side_effect=fake_invflag), \
                    contextlib.redirect_stderr(err_buf):
                rc_bad = check_gcstress.main(["check_gcstress.py", str(gc)])
            self.assertEqual(rc_bad, 1)
            self.assertIn("Invalid Flag", err_buf.getvalue())


class CheckRegressionLinuxCleanupTests(unittest.TestCase):
    def test_cleanup_profile_dpl_runs_on_failure(self):
        from unittest import mock
        import check_regression_linux

        with tempfile.TemporaryDirectory(prefix="reg-linux-dpl-") as tmp:
            runtests = Path(tmp) / "runtests.py"
            runtests.write_text("# stub\n", encoding="utf-8")
            ch = Path(tmp) / "ch"
            ch.write_bytes(b"\x7fELF")
            suite = Path(tmp) / "Basics"
            suite.mkdir()
            dpl = suite / "profile.dpl.42"
            dpl.write_text("stale\n", encoding="utf-8")
            with mock.patch.object(
                check_regression_linux.common,
                "run_tee",
                return_value=(1, ["Total: passed 0, failed 1"]),
            ):
                rc = check_regression_linux.main(
                    ["check_regression_linux.py", str(runtests), str(ch)]
                )
            self.assertEqual(rc, 1)
            self.assertFalse(dpl.exists())


class WorkflowHardeningTests(unittest.TestCase):
    def test_ci_workflow_invariants(self):
        import re

        repo = Path(__file__).resolve().parents[2]
        workflows = repo / ".github" / "workflows"
        macos = (workflows / "zig-macos.yml").read_text(encoding="utf-8")
        linux = (workflows / "zig-linux.yml").read_text(encoding="utf-8")
        win = (workflows / "zig-windows.yml").read_text(encoding="utf-8")

        for name, text in (("zig-macos.yml", macos), ("zig-linux.yml", linux), ("zig-windows.yml", win)):
            self.assertRegex(
                text,
                r"record:[\s\S]*?if:\s*\$\{\{\s*!cancelled\(\)\s*\}\}",
                f"{name}: record job must run unless record itself is cancelled so final step handles upstream cancel/failure",
            )
            self.assertNotRegex(
                text,
                r"record:[\s\S]*?!contains\(needs\.\*\.result,\s*'cancelled'\)",
                f"{name}: record job if: must not skip on cancelled upstream deps",
            )
            self.assertIn(
                "contains(needs.*.result, 'failure') || contains(needs.*.result, 'cancelled')",
                text,
                f"{name}: record job must fail on upstream failure/cancellation",
            )
            self.assertIn("test_package_tools.py", text, f"{name}: missing test_package_tools.py")
            self.assertIn("tools/test262/test_run.py", text, f"{name}: missing tools/test262/test_run.py")

        for name, text in (("zig-macos.yml", macos), ("zig-linux.yml", linux)):
            self.assertIn("mkdir -p evidence-in", text, f"{name}: must create evidence-in before iterating")
            self.assertIn('[ -d "$d" ] || continue', text, f"{name}: must guard empty evidence-in glob")
            self.assertIn(
                "refresh_baseline.py self-test: OK",
                text,
                f"{name}: tally must verify refresh_baseline.py --self-test output",
            )

        self.assertIn("Test-Path evidence-in", win)
        self.assertNotRegex(
            linux,
            r"probe_count=\$\(\(probe_count \+ 1\)\)[\s\S]{0,80}?done\s+2>&1\s*\|\s*tee",
            "zig-linux.yml: nodeapi probe loop must not increment probe_count in a pipeline subshell",
        )
        self.assertRegex(linux, r"name:\s*nojit[\s\S]{0,200}?check-regression")
        self.assertRegex(linux, r"name:\s*debug-static[\s\S]{0,200}?check-regression")
        self.assertIn("check_regression_linux: PASS", linux)
        self.assertIn("check_regression: PASS:", linux)
        self.assertNotIn("-Dallow-unpinned-regression=true", win)
        self.assertIn("check-fulljit", win)
        self.assertIn("check-wasm", win)

    def test_linux_regression_tally_scripts_execute_against_repo_pins(self):
        import json
        import re
        import subprocess
        import textwrap
        import check_regression_linux

        repo = Path(__file__).resolve().parents[2]
        linux = (repo / ".github" / "workflows" / "zig-linux.yml").read_text(encoding="utf-8")
        heredocs = [
            textwrap.dedent(m.group(1))
            for m in re.finditer(r"python3 -[^\n]*<<'PY'\n(.*?)\n\s*PY", linux, re.S)
        ]
        zig_matches = [h for h in heredocs if "check_regression_linux" in h]
        variant_matches = [h for h in heredocs if "gate_counts.json" in h]
        self.assertEqual(len(zig_matches), 1)
        self.assertEqual(len(variant_matches), 1)
        zig_tally_py = zig_matches[0]
        variant_tally_py = variant_matches[0]

        gate_counts = json.loads((repo / "tools" / "build" / "gate_counts.json").read_text(encoding="utf-8"))

        with tempfile.TemporaryDirectory(prefix="linux-tally-exec-") as tmp:
            tmp_path = Path(tmp)
            shutil.copytree(repo / "tools" / "build", tmp_path / "tools" / "build")
            ev = tmp_path / "ci-evidence"
            ev.mkdir()

            # 1) zig job tally script against RECORDED_BASELINE (positive + negative)
            ok_lines = [
                f"check_regression_linux: [{v}] PASS: passed {p} / failed {f}"
                for v, (p, f) in check_regression_linux.RECORDED_BASELINE.items()
            ]
            (ev / "check.log").write_text("\n".join(ok_lines) + "\n", encoding="utf-8")
            res_ok = subprocess.run(
                [sys.executable, "-c", zig_tally_py],
                cwd=tmp_path,
                capture_output=True,
                text=True,
            )
            self.assertEqual(res_ok.returncode, 0, res_ok.stderr)

            (ev / "check.log").write_text("check_regression_linux: [interpreted] PASS: passed 1 / failed 0\n", encoding="utf-8")
            res_bad = subprocess.run(
                [sys.executable, "-c", zig_tally_py],
                cwd=tmp_path,
                capture_output=True,
                text=True,
            )
            self.assertNotEqual(res_bad.returncode, 0)

            # 2) zig-variants tally script against tools/build/gate_counts.json (positive + negative)
            for matrix_name, key in (("nojit", "test"), ("debug-static", "debug")):
                c = gate_counts[key]
                (ev / "checks.log").write_text(
                    f"check_regression: PASS: passed {c['passed']} / failed {c['failed']}\n",
                    encoding="utf-8",
                )
                v_ok = subprocess.run(
                    [sys.executable, "-c", variant_tally_py, matrix_name],
                    cwd=tmp_path,
                    capture_output=True,
                    text=True,
                )
                self.assertEqual(v_ok.returncode, 0, v_ok.stderr)

                (ev / "checks.log").write_text(
                    f"check_regression: PASS: passed {c['passed'] - 1} / failed 0\n",
                    encoding="utf-8",
                )
                v_bad = subprocess.run(
                    [sys.executable, "-c", variant_tally_py, matrix_name],
                    cwd=tmp_path,
                    capture_output=True,
                    text=True,
                )
                self.assertNotEqual(v_bad.returncode, 0)

    def test_wave_h1b_exports_wasm_pins_and_sdk_metadata(self):
        import check_wasm_p1

        repo = Path(__file__).resolve().parents[2]

        # 1. Option B WASM 2.0 P1 pins (398 -> 407, wasm.simd 14 -> 16)
        self.assertEqual(check_wasm_p1.EXPECTED_P1_TOTAL, 407)
        self.assertEqual(check_wasm_p1.EXPECTED_SIMD_TOTAL, 16)

        # 2. All canonical JsRT/Diag exports live in JsrtCommonExports.inc
        # (included by ChakraCore.def) and sorted linux_exports_so.txt.
        h1b_symbols = (
            "JsSetPromiseHook",
            "JsGetContinuationPreservedEmbedderData",
            "JsSetContinuationPreservedEmbedderData",
            "JsDiagGetHeapStatistics",
            "JsDiagTakeHeapSnapshot",
            "JsDiagStartCpuProfiler",
            "JsDiagStopCpuProfiler",
            "JsDiagSetAsyncStackTraceDepth",
            "JsDiagGetAsyncStackTrace",
            "JsCreateBigIntFromInt64",
            "JsCreateBigIntFromUint64",
            "JsCreateBigIntFromWords",
            "JsBigIntToInt64",
            "JsBigIntToUint64",
            "JsBigIntGetWordCount",
            "JsBigIntToWords",
            "JsCreateSyntheticModuleRecord",
            "JsSetSyntheticModuleExport",
            "JsGetVersion",
            "JsGetRuntimeCapabilities",
            "JsAdjustExternalMemory",
            "JsObjectFreeze",
            "JsObjectSeal",
            "JsResetTimeZoneCache",
        )
        def_text = (repo / "bin" / "ChakraCore" / "ChakraCore.def").read_text(encoding="utf-8")
        def_lines = {line.strip() for line in def_text.splitlines() if line.strip()}
        inc_lines = {
            line.strip()
            for line in (repo / "lib" / "Jsrt" / "JsrtCommonExports.inc").read_text(encoding="utf-8").splitlines()
            if line.strip() and not line.strip().startswith("#")
        }
        # ChakraCore.def includes JsrtCommonExports.inc; JsRT symbols belong in
        # the canonical include (not duplicated as ad-hoc .def tail entries).
        lin_lines = [
            line.strip()
            for line in (repo / "tools" / "build" / "linux_exports_so.txt").read_text(encoding="utf-8").splitlines()
            if line.strip()
        ]
        self.assertEqual(lin_lines, sorted(set(lin_lines)), "linux_exports_so.txt must be LC_ALL=C sorted and unique")
        self.assertEqual(len(lin_lines), 274, "linux_exports_so.txt must pin 274 symbols")
        self.assertEqual(sum(1 for s in lin_lines if s.startswith("Js")), 273)
        lin_set = set(lin_lines)
        h1_ergonomics_symbols = (
            "JsParseWithOffsets",
            "JsRunWithOffsets",
            "JsParseModuleSourceWithOffsets",
            "JsSetRuntimeOption",
            "JsGetRuntimeOption",
            "JsSetCrossAgentWakeupCallback",
            "JsProcessCrossAgentWakeups",
            "JsCreateExternalSharedArrayBuffer",
        )
        audit_p1_p2_symbols = (
            "JsGetPropertyIdSymbolToPrimitive",
            "JsIsDetachedArrayBuffer",
            "JsDeleteIndexedPropertyWithResult",
            "JsCreateImmutableArrayBuffer",
        )
        for sym in (*h1b_symbols, *h1_ergonomics_symbols, *audit_p1_p2_symbols):
            self.assertTrue(sym in def_lines or sym in inc_lines,
                            f"ChakraCore.def/JsrtCommonExports.inc missing {sym}")
            self.assertIn(sym, lin_set, f"linux_exports_so.txt missing {sym}")
        for sym in (*h1_ergonomics_symbols, *audit_p1_p2_symbols):
            self.assertIn(sym, inc_lines, f"JsrtCommonExports.inc missing {sym}")
            # Avoid duplicate .def definitions after moving symbols into the include.
            self.assertNotIn(sym + "\n", def_text, f"ChakraCore.def duplicates included {sym}")

        # 3. build.zig.zon + named lazy paths in build.zig (all 6 JsRT headers staged together)
        zon_text = (repo / "build.zig.zon").read_text(encoding="utf-8")
        self.assertIn(".name = .chakracore", zon_text)
        self.assertIn('.version = "1.13.0"', zon_text)
        self.assertIn('.minimum_zig_version = "0.17.0"', zon_text)
        build_zig = (repo / "build.zig").read_text(encoding="utf-8")
        self.assertIn('b.addNamedLazyPath("include", include_stage.getDirectory())', build_zig)
        self.assertIn('include_stage.addCopyFile(b.path("lib/Common/ChakraCoreVersion.h"), "ChakraCoreVersion.h")', build_zig)
        self.assertIn('b.addNamedLazyPath("nodeapi_include", b.path("include/nodeapi"))', build_zig)

        # 4. Linux static archive JsRT symbols match macOS (44 required
        # symbols: Wave H1-B 32 + Wave 5/7 8 + audit P1/P2 4) and Windows.
        macos_syms = tuple(s.lstrip("_") for s in check_metadata.REQUIRED_EXPORTS)
        self.assertEqual(check_metadata_linux.REQUIRED_STATIC_JSRT_SYMBOLS, macos_syms)
        self.assertEqual(check_metadata_windows.REQUIRED_EXPORTS, macos_syms)
        self.assertEqual(len(macos_syms), 44)
        for sym in (*h1_ergonomics_symbols, *audit_p1_p2_symbols):
            self.assertIn(sym, macos_syms)

        # 5. Windows static SDK metadata includes version, dbghelp, and cabinet
        sdk_meta = (repo / "tools" / "build" / "sdk_metadata.zig").read_text(encoding="utf-8")
        self.assertIn("-lversion -ldbghelp -lcabinet", sdk_meta)
        self.assertIn("version;dbghelp;cabinet", sdk_meta)

        # 6. Linux CI regression baseline & Node-API probe count parity
        self.assertEqual(
            check_regression_linux.RECORDED_BASELINE,
            {"interpreted": (3082, 0), "dynapogo": (2531, 0)},
        )
        zig_linux_yml = (repo / ".github" / "workflows" / "zig-linux.yml").read_text(encoding="utf-8")
        self.assertIn('test "$probe_count" -eq 22', zig_linux_yml)
        self.assertIn("probes=22/22", zig_linux_yml)
        rlexedirs = (repo / "test" / "rlexedirs.xml").read_text(encoding="utf-8")
        self.assertIn("<files>wasm.simd</files>\n    <tags>require_wasm,exclude_serialized,require_backend</tags>", rlexedirs)

    def test_check_chakracore_exports_self_test_and_hygiene(self):
        self.assertEqual(check_chakracore_exports.self_test(), 0)
        rc = subprocess.run(
            [sys.executable, str(HERE / "check_chakracore_exports.py"), "--self-test"],
            capture_output=True, text=True, check=False,
        )
        self.assertEqual(rc.returncode, 0, rc.stderr + rc.stdout)

        full_jsrt, release_jsrt = check_chakracore_exports.expected_jsrt_sets()
        self.assertEqual(len(full_jsrt), 273)
        self.assertEqual(len(release_jsrt), 270)
        self.assertTrue(
            all(s in full_jsrt
                for s in check_chakracore_exports.REQUIRED_JSRT_EXPORTS))
        base = [("T", s) for s in sorted(full_jsrt)]
        base.extend(("T", s) for s in sorted(check_chakracore_exports.RUNTIME_T_EXPORTS))
        base.extend([("T", "_DllMain"),
                     ("D", "___dso_handle"), ("D", "__mh_dylib_header")])
        info, failures = check_chakracore_exports.validate_entries(base)
        self.assertEqual(failures, [])
        self.assertEqual(info["leaked"], [])
        self.assertEqual(info["lifecycle"], {"_DllMain"})
        self.assertEqual(
            sum(len(info[k]) for k in ("jsrt", "lifecycle", "runtime", "bookkeeping")),
            288)

        sanitizer_base = [
            e for e in base
            if e[1] not in check_chakracore_exports.RUNTIME_T_EXPORTS
            and e[1] not in check_chakracore_exports.MACHO_BOOKKEEPING
        ]
        info_san, failures_san = check_chakracore_exports.validate_entries(
            sanitizer_base, sanitize="undefined")
        self.assertEqual(failures_san, [])
        self.assertEqual(len(info_san["jsrt"]), 273)
        self.assertEqual(info_san["runtime"], set())
        self.assertEqual(info_san["bookkeeping"], set())

        release_base = [
            e for e in base
            if e[1] not in check_chakracore_exports.RELEASE_ABSENT_JSRT_EXPORTS
        ]
        info_rel, failures_rel = check_chakracore_exports.validate_entries(release_base)
        self.assertEqual(failures_rel, [])
        self.assertEqual(len(info_rel["jsrt"]), 270)

        fake_base = [
            ("T", "_JsFakeStub") if e[1] == "_JsRun" else e
            for e in base
        ]
        _, fake_failures = check_chakracore_exports.validate_entries(fake_base)
        self.assertTrue(any("_JsFakeStub" in f for f in fake_failures), fake_failures)

        for leaked in (
            ("T", "_PAL_Initialize"),
            ("T", "_RtlCaptureContext"),
            ("T", "__ZN2Js13ScriptContext31ProfileModeDeferredParsingThunkEPNS_16RecyclableObjectENS_8CallInfoEz"),
            ("T", "_zig_u8a_encode"),
        ):
            _, fail_list = check_chakracore_exports.validate_entries(base + [leaked])
            self.assertTrue(any(leaked[1] in msg for msg in fail_list), fail_list)

        with tempfile.TemporaryDirectory(prefix="tbt-cc-exports-") as tmp:
            bad = Path(tmp) / "bad.dylib"
            bad.write_bytes(b"not-a-macho\n")
            rc2 = check_chakracore_exports.main([
                "check_chakracore_exports.py", "--dylib", str(bad),
            ])
            self.assertEqual(rc2, 1)

    def test_build_zig_wires_static_nodeapi_archive_and_check_exports(self):
        bz = (ROOT / "build.zig").read_text(encoding="utf-8")
        self.assertIn('createLibtoolArchive(b, "ChakraNodeApi", prov_objs.items)', bz)
        self.assertIn('lib/libChakraNodeApi.a', bz)
        self.assertIn('--map=lib/libChakraNodeApi.a=', bz)
        # check-exports must be registered in release_shared/release_jit, jit, and test branches.
        self.assertEqual(bz.count('b.step("check-exports",'), 3)


if __name__ == "__main__":
    unittest.main()
