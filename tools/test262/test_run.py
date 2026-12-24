#-------------------------------------------------------------------------------------------------------
# Copyright (C) Microsoft. All rights reserved.
# Copyright (c) ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
"""Unit tests for tools/test262/run.py pattern selection and --intl402 opt-in."""

from pathlib import Path
import sys
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import run  # noqa: E402


class TestRunPatterns(unittest.TestCase):
    def test_default_patterns_exclude_intl402_by_default(self):
        args = run.build_parser().parse_args(["--binary", "zig-out/bin/ch"])
        self.assertFalse(args.intl402)
        patterns = run.resolve_patterns(args.patterns, args.intl402)
        self.assertEqual(
            patterns,
            [
                "test/language/**/*.js",
                "test/built-ins/**/*.js",
                "test/annexB/**/*.js",
            ],
        )
        self.assertNotIn("test/intl402/**/*.js", patterns)

    def test_intl402_flag_appends_to_default_patterns(self):
        args = run.build_parser().parse_args(["--binary", "zig-out/bin/ch", "--intl402"])
        self.assertTrue(args.intl402)
        patterns = run.resolve_patterns(args.patterns, args.intl402)
        self.assertEqual(
            patterns,
            [
                "test/language/**/*.js",
                "test/built-ins/**/*.js",
                "test/annexB/**/*.js",
                "test/intl402/**/*.js",
            ],
        )

    def test_explicit_patterns_override_defaults_without_duplication(self):
        args_plain = run.build_parser().parse_args(
            ["--binary", "zig-out/bin/ch", "test/intl402/Locale/**/*.js"]
        )
        self.assertEqual(
            run.resolve_patterns(args_plain.patterns, args_plain.intl402),
            ["test/intl402/Locale/**/*.js"],
        )

        args_flag = run.build_parser().parse_args(
            ["--binary", "zig-out/bin/ch", "--intl402", "test/intl402/**/*.js"]
        )
        self.assertEqual(
            run.resolve_patterns(args_flag.patterns, args_flag.intl402),
            ["test/intl402/**/*.js"],
        )

    def test_run_timeout_default_and_kill_on_hang(self):
        import subprocess
        import tempfile
        import types

        args = run.build_parser().parse_args(["--binary", "zig-out/bin/ch"])
        self.assertEqual(args.run_timeout, run.DEFAULT_RUN_TIMEOUT)

        args_custom = run.build_parser().parse_args(
            ["--binary", "zig-out/bin/ch", "--run-timeout", "45"]
        )
        self.assertEqual(args_custom.run_timeout, 45)

        class FakeProc:
            def __init__(self):
                self.killed = False
                self.waits = 0
                self.stdout = []

            def wait(self, timeout=None):
                self.waits += 1
                raise subprocess.TimeoutExpired(["fake"], timeout or 1)

            def kill(self):
                self.killed = True

        with tempfile.TemporaryDirectory() as td:
            out_dir = Path(td)
            fake_args = types.SimpleNamespace(
                node=sys.executable,
                host_flags="",
                checkout=out_dir,
                jobs=1,
                timeout=100,
                run_timeout=1,
            )
            fake = FakeProc()
            orig_popen = subprocess.Popen
            subprocess.Popen = lambda *a, **kw: fake
            try:
                with self.assertRaises(subprocess.TimeoutExpired):
                    run.harness(out_dir / "ch", out_dir, ["test/**/*.js"], out_dir / "out.json", fake_args)
            finally:
                subprocess.Popen = orig_popen
            self.assertTrue(fake.killed)

    def test_harness_set_timeout_shim(self):
        import shutil
        import subprocess
        harness_path = Path(__file__).with_name("harness.js")
        src = harness_path.read_text(encoding="utf-8")
        start = src.index("if (typeof globalThis.setTimeout === 'undefined'")
        end = src.index("$262.detachArrayBuffer =")
        snippet = src[start:end]
        self.assertIn("WScript.SetTimeout", snippet)
        self.assertIn("WScript.ClearTimeout", snippet)
        node = shutil.which("node")
        if node is not None:
            script = (
                "const calls = []; const cleared = [];\n"
                "const WScript = {\n"
                "  SetTimeout(fn, ms) { calls.push([fn, ms]); return 77; },\n"
                "  ClearTimeout(id) { cleared.push(id); },\n"
                "};\n"
                "const g = {};\n"
                "const globalThis = g;\n"
                + snippet + "\n"
                "let gotArgs = null;\n"
                "const id1 = g.setTimeout(function(a, b) { gotArgs = [a, b]; });\n"
                "if (id1 !== 77 || calls[0][1] !== 0) throw new Error('default delay');\n"
                "const id2 = g.setTimeout(function(a, b) { gotArgs = [a, b]; }, 12, 'x', 42);\n"
                "if (id2 !== 77 || calls[1][1] !== 12) throw new Error('extra args delay');\n"
                "calls[1][0]();\n"
                "if (gotArgs[0] !== 'x' || gotArgs[1] !== 42) throw new Error('extra args pass');\n"
                "g.clearTimeout(undefined);\n"
                "g.clearTimeout(77);\n"
                "if (cleared.length !== 1 || cleared[0] !== 77) throw new Error('clearTimeout');\n"
                "console.log('HARNESS_TIMER_SHIM_OK');\n"
            )
            proc = subprocess.run([node, "-e", script], capture_output=True, text=True, check=True)
            self.assertIn("HARNESS_TIMER_SHIM_OK", proc.stdout)

    def test_crlf_negative_phase_markers_and_harness_normalize(self):
        rec = {
            "attrs": {"negative": {"phase": "runtime"}},
            "rawResult": {
                "stdout": "ok\r\n",
                "stderr": "CH_NEGATIVE_PHASE: runtime\r\nTypeError: boom\r\n",
                "error": {"stack": [{"source": "\tat Global code (a.js:1:1)"}]},
            },
        }
        marker, state = run.marker_evidence(rec)
        self.assertEqual((marker, state), ("runtime", "line1"))
        ok, ev = run.negative_phase_judgement(rec)
        self.assertTrue(ok)
        self.assertEqual(ev["judged_by"], "marker")

        rec_loader = {
            "attrs": {"negative": {"phase": "resolution"}},
            "rawResult": {
                "stdout": "",
                "stderr": "CH_NEGATIVE_PHASE: resolution\r\nthrown at mod.js:\r\n",
                "error": {"stack": []},
            },
        }
        self.assertEqual(run.phase_evidence(rec_loader), "loader-prefix")

        import shutil
        import subprocess
        harness_path = Path(__file__).with_name("harness.js")
        src = harness_path.read_text(encoding="utf-8")
        start = src.index("const origNormalizeResult =")
        end = src.index("const validatorPath =")
        snippet = src[start:end]
        node = shutil.which("node")
        if node is not None:
            script = (
                "function ChakraAgent() {}\n"
                "let origCalled = false;\n"
                "ChakraAgent.prototype.normalizeResult = function(res) { origCalled = true; return { ...res, extra: 42 }; };\n"
                + snippet + "\n"
                "const r = new ChakraAgent().normalizeResult({stdout: 'a\\r\\nb\\n', stderr: 'x\\r\\ny'});\n"
                "if (!origCalled || r.extra !== 42) throw new Error('original normalizeResult not wrapped');\n"
                "if (r.stdout !== 'a\\nb\\n' || r.stderr !== 'x\\ny') throw new Error('CRLF normalize failed');\n"
                "console.log('NORMALIZE_CRLF_OK');\n"
            )
            proc = subprocess.run([node, "-e", script], capture_output=True, text=True, check=True)
            self.assertIn("NORMALIZE_CRLF_OK", proc.stdout)

    def test_shared_library_paths_includes_windows_dll(self):
        import tempfile
        with tempfile.TemporaryDirectory() as td:
            d = Path(td)
            exe = d / "ch.exe"
            exe.write_bytes(b"")
            dll = d / "ChakraCore.dll"
            dll.write_bytes(b"")
            dylib = d / "libChakraCore.dylib"
            dylib.write_bytes(b"")
            so = d / "libChakraCore.so"
            so.write_bytes(b"")
            other = d / "unrelated.dll"
            other.write_bytes(b"")
            found = {p.name for p in run.shared_library_paths(exe)}
            self.assertEqual(found, {"ChakraCore.dll", "libChakraCore.dylib", "libChakraCore.so"})

    def test_harness_module_globals_loader(self):
        import shutil
        import subprocess
        harness_path = Path(__file__).with_name("harness.js")
        src = harness_path.read_text(encoding="utf-8")
        start = src.index("function makeModuleGlobalsLoaderSource(")
        end = src.index("const { rawSource } =")
        snippet = src[start:end]
        self.assertIn("__t262_harness_globals.js", src)
        self.assertIn("--includes-dir=", src)
        self.assertIn("arg === '--includes-dir'", src)
        import re
        regex_match = re.search(r"/((?:\\/|[^/\n])*\\bfrom\\s\*(?:\\/|[^/\n])*)/\.test\(code\.contents\)", src)
        self.assertIsNotNone(regex_match, "relative import detection regex missing from harness.js")
        node = shutil.which("node")
        if node is not None:
            script = (
                snippet + "\n"
                "let loaded = null;\n"
                "const WScript = { LoadScript(s) { loaded = s; } };\n"
                "const globalThis = {};\n"
                "const code = makeModuleGlobalsLoaderSource('function assert(){} // \"q\"\\nline2');\n"
                "new Function('globalThis', 'WScript', code)(globalThis, WScript);\n"
                "if (loaded !== 'function assert(){} // \"q\"\\nline2') throw new Error('unexpected prelude: ' + loaded);\n"
                "loaded = null;\n"
                "globalThis.assert = () => {};\n"
                "new Function('globalThis', 'WScript', code)(globalThis, WScript);\n"
                "if (loaded !== null) throw new Error('should not reload when assert already defined');\n"
                "const reMatch = /" + regex_match.group(1) + "/;\n"
                "if (!reMatch.test('import {\\n  a\\n} from \"./fixture.js\";')) throw new Error('missed multiline import');\n"
                "if (!reMatch.test('import { a } from \"../parent.js\";')) throw new Error('missed parent-relative import');\n"
                "if (!reMatch.test('import(\"./dyn.js\");')) throw new Error('missed dynamic import');\n"
                "console.log('MODULE_GLOBALS_LOADER_OK');\n"
            )
            proc = subprocess.run([node, "-e", script], capture_output=True, text=True, check=True)
            self.assertIn("MODULE_GLOBALS_LOADER_OK", proc.stdout)


if __name__ == "__main__":
    unittest.main()
