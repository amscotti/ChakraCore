#!/usr/bin/env python3
#-------------------------------------------------------------------------------------------------------
# Copyright (c) ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
"""Standalone feature-suite verification gate (Temporal, ZigCodec, WASM review).

Runs standalone feature regression suites that live outside test/rlexedirs.xml
(avoiding churn in test/rlexe.xml and tools/build/gate_counts.json):
  - All discovered test/Temporal/temporal_*.js scripts:
      * default flags (always)
      * -CollectGarbage (non-release profiles)
      * -intl- (non-release profiles with ICU enabled)
  - test/ZigCodec/d2_codecs.js:
      * default flags (always)
      * -CollectGarbage (non-release profiles)
      * -ForceNative (non-release profiles when --jit is passed)
  - test/wasm/wasm2_review_fixes.js (when --wasm is passed):
      * default flags (always)
      * -NoNative, -ForceNative, -CollectGarbage (non-release profiles)

Every case asserts BOTH exit code 0 AND exact final stdout line "PASS"
(normalized for CRLF on Windows).

Usage: check_feature_suites.py <ch> [--jit] [--wasm] [--release] [--no-icu]
       [--root DIR] [--timeout SECS] [--self-test]
Exit code: 0 iff every planned case passes.
"""

import glob
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
DEFAULT_TIMEOUT = 120.0


def discover_temporal_scripts(root):
    """Return sorted relative paths of test/Temporal/temporal_*.js scripts."""
    pattern = os.path.join(root, "test", "Temporal", "temporal_*.js")
    matches = sorted(glob.glob(pattern))
    if not matches:
        raise ValueError("no Temporal scripts found matching %s" % pattern)
    return [os.path.relpath(p, root) for p in matches]


def plan_cases(root, jit=False, wasm=False, release=False, no_icu=False):
    """Return ordered list of (label, script_rel_path, extra_flags)."""
    cases = []

    for rel in discover_temporal_scripts(root):
        stem = os.path.splitext(os.path.basename(rel))[0]
        cases.append(("temporal:%s[default]" % stem, rel, ()))
        if not release:
            cases.append(("temporal:%s[gc]" % stem, rel, ("-CollectGarbage",)))
            if not no_icu:
                cases.append(("temporal:%s[no-intl]" % stem, rel, ("-intl-",)))

    d2_rel = os.path.join("test", "ZigCodec", "d2_codecs.js")
    if not os.path.isfile(os.path.join(root, d2_rel)):
        raise ValueError("missing required suite: %s" % os.path.join(root, d2_rel))
    cases.append(("zigcodec:d2_codecs[default]", d2_rel, ()))
    if not release:
        cases.append(("zigcodec:d2_codecs[gc]", d2_rel, ("-CollectGarbage",)))
        if jit:
            cases.append(("zigcodec:d2_codecs[force-native]", d2_rel, ("-ForceNative",)))

    if wasm:
        wasm_rel = os.path.join("test", "wasm", "wasm2_review_fixes.js")
        if not os.path.isfile(os.path.join(root, wasm_rel)):
            raise ValueError("missing required WASM suite: %s" % os.path.join(root, wasm_rel))
        cases.append(("wasm:wasm2_review_fixes[default]", wasm_rel, ()))
        if not release:
            cases.append(("wasm:wasm2_review_fixes[no-native]", wasm_rel, ("-NoNative",)))
            cases.append(("wasm:wasm2_review_fixes[force-native]", wasm_rel, ("-ForceNative",)))
            cases.append(("wasm:wasm2_review_fixes[gc]", wasm_rel, ("-CollectGarbage",)))

    return cases


def grade_case(rc, stdout, stderr):
    """Return None on PASS or a diagnostic failure string."""
    if rc != 0:
        detail = (stderr or stdout or "").strip().splitlines()
        tail = detail[-1][:200] if detail else "no output"
        return "exited with code %d (%s)" % (rc, tail)
    norm = stdout.replace("\r\n", "\n").replace("\r", "\n")
    lines = [ln.strip() for ln in norm.splitlines() if ln.strip()]
    if not lines:
        return "empty stdout (expected final line 'PASS')"
    if lines[-1] != "PASS":
        return "final stdout line was %r, expected 'PASS'" % lines[-1][:120]
    return None


def run_suite(ch, root=ROOT, jit=False, wasm=False, release=False,
              no_icu=False, timeout=DEFAULT_TIMEOUT):
    """Execute all planned feature-suite cases. Returns 0 on full PASS."""
    ch_abs = os.path.abspath(ch)
    root_abs = os.path.abspath(root)
    if not os.path.isfile(ch_abs):
        print("check_feature_suites: missing binary: %s" % ch, file=sys.stderr)
        return 2
    try:
        cases = plan_cases(root_abs, jit=jit, wasm=wasm, release=release, no_icu=no_icu)
    except ValueError as exc:
        print("check_feature_suites: FAIL: %s" % exc, file=sys.stderr)
        return 1

    print("check_feature_suites: running %d case(s) against %s (jit=%s wasm=%s release=%s no_icu=%s)"
          % (len(cases), ch_abs, jit, wasm, release, no_icu))
    sys.stdout.flush()

    failures = []
    passed = 0
    for label, rel, flags in cases:
        script_path = os.path.join(root_abs, rel)
        cmd = [ch_abs] + list(flags) + [script_path]
        try:
            proc = subprocess.run(
                cmd,
                cwd=os.path.dirname(script_path),
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=timeout,
            )
            err = grade_case(proc.returncode, proc.stdout, proc.stderr)
        except subprocess.TimeoutExpired:
            err = "timed out after %.1fs" % timeout
        except OSError as exc:
            err = "failed to spawn %s: %s" % (ch, exc)

        if err is None:
            passed += 1
            print("check_feature_suites: PASS %s" % label)
        else:
            print("check_feature_suites: FAIL %s: %s" % (label, err), file=sys.stderr)
            failures.append((label, err))
        sys.stdout.flush()

    if failures:
        print("check_feature_suites: FAIL (%d/%d passed, %d failed)"
              % (passed, len(cases), len(failures)), file=sys.stderr)
        return 1
    print("check_feature_suites: PASS (%d/%d cases)" % (passed, len(cases)))
    return 0


def self_test():
    """Negative controls proving the gate rejects failures and plans cleanly."""
    bad = 0

    def report(name, cond):
        print("self-test %-42s -> %s" % (name, "PASS" if cond else "FAIL"))
        return 0 if cond else 1

    # 1. grade_case unit controls
    bad += report("rc=0 + PASS accepted",
                  grade_case(0, "PASS\n", "") is None)
    bad += report("rc=0 + CRLF PASS accepted",
                  grade_case(0, "info\r\nPASS\r\n", "") is None)
    bad += report("rc=1 + PASS rejected",
                  grade_case(1, "PASS\n", "boom") is not None)
    bad += report("rc=0 + empty stdout rejected",
                  grade_case(0, "", "") is not None)
    bad += report("rc=0 + wrong final line rejected",
                  grade_case(0, "PASS\nFAIL\n", "") is not None)
    bad += report("rc=0 + substring PASSED rejected",
                  grade_case(0, "PASSED\n", "") is not None)

    # 2. Planning & end-to-end execution controls on a synthetic tree
    tmp = tempfile.mkdtemp(prefix="check-feature-suites-selftest-")
    try:
        for rel in (
            os.path.join("test", "Temporal", "temporal_a.js"),
            os.path.join("test", "Temporal", "temporal_b.js"),
            os.path.join("test", "ZigCodec", "d2_codecs.js"),
            os.path.join("test", "wasm", "wasm2_review_fixes.js"),
        ):
            p = os.path.join(tmp, rel)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "w", encoding="utf-8") as f:
                f.write('print("PASS");\n')

        c_default = plan_cases(tmp)
        c_jit_wasm = plan_cases(tmp, jit=True, wasm=True)
        c_release = plan_cases(tmp, jit=True, wasm=True, release=True)
        c_noicu = plan_cases(tmp, no_icu=True)

        # 2 temporal * 3 + 1 d2 * 2 = 8
        bad += report("plan default count (8)", len(c_default) == 8)
        # 2 temporal * 3 + 1 d2 * 3 + 1 wasm * 4 = 13
        bad += report("plan jit+wasm count (13)", len(c_jit_wasm) == 13)
        # release: default flags only -> 2 temporal + 1 d2 + 1 wasm = 4
        bad += report("plan release jit+wasm count (4)", len(c_release) == 4)
        # no-icu: 2 temporal * 2 + 1 d2 * 2 = 6
        bad += report("plan no-icu count (6)", len(c_noicu) == 6)

        # Missing temporal scripts must raise
        empty_root = os.path.join(tmp, "empty")
        os.makedirs(empty_root, exist_ok=True)
        try:
            plan_cases(empty_root)
            raised_empty = False
        except ValueError:
            raised_empty = True
        bad += report("missing Temporal scripts rejected", raised_empty)

        # Missing WASM script when wasm=True must raise
        os.remove(os.path.join(tmp, "test", "wasm", "wasm2_review_fixes.js"))
        try:
            plan_cases(tmp, wasm=True)
            raised_wasm = False
        except ValueError:
            raised_wasm = True
        bad += report("missing WASM review script rejected", raised_wasm)

        # End-to-end positive & negative stub execution (POSIX/Windows safe)
        if os.name == "posix":
            stub_ok = os.path.join(tmp, "ch_ok")
            with open(stub_ok, "w", encoding="utf-8") as f:
                f.write("#!/bin/sh\necho PASS\n")
            os.chmod(stub_ok, 0o755)
            bad += report("stub ch PASS returns 0",
                          run_suite(stub_ok, root=tmp) == 0)
            bad += report("relative stub ch PASS returns 0",
                          run_suite(os.path.relpath(stub_ok), root=tmp) == 0)

            stub_bad = os.path.join(tmp, "ch_bad")
            with open(stub_bad, "w", encoding="utf-8") as f:
                f.write("#!/bin/sh\necho OOPS\n")
            os.chmod(stub_bad, 0o755)
            bad += report("stub ch non-PASS stdout returns 1",
                          run_suite(stub_bad, root=tmp) == 1)

            stub_fail = os.path.join(tmp, "ch_fail")
            with open(stub_fail, "w", encoding="utf-8") as f:
                f.write("#!/bin/sh\necho PASS\nexit 1\n")
            os.chmod(stub_fail, 0o755)
            bad += report("stub ch rc=1 returns 1",
                          run_suite(stub_fail, root=tmp) == 1)

        bad += report("missing binary returns 2",
                      run_suite(os.path.join(tmp, "no-such-ch"), root=tmp) == 2)
    finally:
        import shutil
        shutil.rmtree(tmp, ignore_errors=True)

    # 3. Verify real repo discovers Temporal + ZigCodec + WASM suites cleanly
    real_cases = plan_cases(ROOT, jit=True, wasm=True)
    bad += report("real repo discovers >=6 Temporal + d2 + wasm",
                  len(real_cases) >= 6 * 3 + 3 + 4)

    print("check_feature_suites self-test: %s"
          % ("ALL NEGATIVE CONTROLS BEHAVE" if bad == 0
             else "%d CONTROL(S) MISBEHAVE" % bad))
    return 1 if bad else 0


def main(argv):
    args = list(argv[1:])
    if "--self-test" in args:
        return self_test()

    jit = False
    wasm = False
    release = False
    no_icu = False
    root = ROOT
    timeout = DEFAULT_TIMEOUT
    positional = []

    i = 0
    while i < len(args):
        a = args[i]
        if a == "--jit":
            jit = True
            i += 1
        elif a == "--wasm":
            wasm = True
            i += 1
        elif a == "--release":
            release = True
            i += 1
        elif a == "--no-icu":
            no_icu = True
            i += 1
        elif a == "--root":
            if i + 1 >= len(args):
                print("check_feature_suites: --root requires a value", file=sys.stderr)
                return 2
            root = args[i + 1]
            i += 2
        elif a == "--timeout":
            if i + 1 >= len(args):
                print("check_feature_suites: --timeout requires a value", file=sys.stderr)
                return 2
            try:
                timeout = float(args[i + 1])
            except ValueError:
                print("check_feature_suites: bad --timeout %r" % args[i + 1], file=sys.stderr)
                return 2
            i += 2
        elif a.startswith("--"):
            print("check_feature_suites: unknown option %r" % a, file=sys.stderr)
            return 2
        else:
            positional.append(a)
            i += 1

    if len(positional) != 1:
        print("usage: check_feature_suites.py <ch> [--jit] [--wasm] [--release] "
              "[--no-icu] [--root DIR] [--timeout SECS] [--self-test]",
              file=sys.stderr)
        return 2

    return run_suite(
        positional[0],
        root=root,
        jit=jit,
        wasm=wasm,
        release=release,
        no_icu=no_icu,
        timeout=timeout,
    )


if __name__ == "__main__":
    sys.exit(main(sys.argv))
