#!/usr/bin/env python3
#-------------------------------------------------------------------------------------------------------
# Copyright (c) ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
"""Verify libChakraCore.dylib symbol export hygiene on macOS (P-P1-4).

Inspects `nm -gU` on libChakraCore.dylib and verifies that every global
defined symbol belongs strictly to:
  1. Public JsRT exports (`_Js*`, type `T`)
  2. Optional DLL lifecycle entry points (`_DllMain`, `_DllCanUnloadNow`, type `T`)
  3. Documented Zig static libc++ replaceable `operator new/delete` (`__Z(dl|da|n|na)...`, type `T`)
  4. Documented Mach-O linker bookkeeping (`___dso_handle`, `__mh_dylib_header`, type `D`)

Any leaked PAL (`_PAL_*`), Win32 (`_Rtl*`, `_CONTEXT_*`), internal C++ (`__ZN2Js...`),
or Zig codec (`_zig_*`) symbol fails loudly.

Usage:
  python3 tools/build/check_chakracore_exports.py --dylib <libChakraCore.dylib>
  python3 tools/build/check_chakracore_exports.py --self-test
"""

import argparse
import os
import re
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common

RUNTIME_T_RE = re.compile(r"^__Z(dl|da|n|na)")
MACHO_BOOKKEEPING = frozenset({"___dso_handle", "__mh_dylib_header"})
ALLOWED_LIFECYCLE_EXPORTS = frozenset({"_DllMain", "_DllCanUnloadNow"})

MIN_JSRT_EXPORTS = 260

REQUIRED_JSRT_EXPORTS = (
    "_JsCreateRuntime",
    "_JsDisposeRuntime",
    "_JsCreateContext",
    "_JsSetCurrentContext",
    "_JsRun",
    "_JsParse",
    "_JsRunWithOffsets",
    "_JsParseWithOffsets",
    "_JsParseModuleSource",
    "_JsParseModuleSourceWithOffsets",
    "_JsSetRuntimeOption",
    "_JsGetRuntimeOption",
    "_JsSetCrossAgentWakeupCallback",
    "_JsProcessCrossAgentWakeups",
)


def parse_nm_exports(nm_output: str) -> list:
    """Parse `(sym_type, sym_name)` tuples from `nm -gU` output."""
    entries = []
    for raw in nm_output.splitlines():
        parts = raw.split()
        if len(parts) == 3:
            entries.append((parts[1], parts[2]))
    return entries


def exported_symbols(dylib: str) -> list:
    """Run `nm -gU` on a Mach-O dylib and return `(sym_type, sym_name)` pairs."""
    try:
        rc, out, err = common.run_capture(["nm", "-gU", dylib])
    except OSError as e:
        raise RuntimeError("nm failed: %s" % e)
    if rc != 0:
        raise RuntimeError("nm -gU failed (rc=%d err=%r)" % (rc, err[:200]))
    return parse_nm_exports(out)


def classify_exports(entries: list) -> dict:
    """Classify exported `(type, name)` entries and collect any unexpected leaks."""
    jsrt = set()
    lifecycle = set()
    runtime = set()
    bookkeeping = set()
    leaked = []

    for sym_type, name in entries:
        if name in MACHO_BOOKKEEPING:
            bookkeeping.add(name)
        elif sym_type == "T" and RUNTIME_T_RE.match(name):
            runtime.add(name)
        elif sym_type == "T" and name.startswith("_Js"):
            jsrt.add(name)
        elif sym_type == "T" and name in ALLOWED_LIFECYCLE_EXPORTS:
            lifecycle.add(name)
        else:
            leaked.append("%s %s" % (sym_type, name))

    return {
        "jsrt": jsrt,
        "lifecycle": lifecycle,
        "runtime": runtime,
        "bookkeeping": bookkeeping,
        "leaked": sorted(leaked),
    }


def validate_entries(entries: list) -> tuple:
    """Validate parsed nm entries; return `(info, failures)`."""
    info = classify_exports(entries)
    failures = []
    if info["leaked"]:
        sample = ", ".join(info["leaked"][:20])
        suffix = (" (+%d more)" % (len(info["leaked"]) - 20)
                  if len(info["leaked"]) > 20 else "")
        failures.append("leaked non-JsRT symbol(s): %s%s" % (sample, suffix))
    missing = [s for s in REQUIRED_JSRT_EXPORTS if s not in info["jsrt"]]
    if missing:
        failures.append("missing required JsRT symbol(s): %s" % ", ".join(missing))
    if len(info["jsrt"]) < MIN_JSRT_EXPORTS:
        failures.append("only %d _Js* exports, require >= %d"
                        % (len(info["jsrt"]), MIN_JSRT_EXPORTS))
    return info, failures


def check_dylib(dylib: str) -> tuple:
    """Inspect `dylib` and return `(info, failures)`."""
    entries = exported_symbols(dylib)
    return validate_entries(entries)


def self_test() -> int:
    bad = 0

    def report(name, cond):
        print("self-test %-56s -> %s" % (name, "PASS" if cond else "FAIL"))
        return 0 if cond else 1

    base_jsrt = [("T", s) for s in REQUIRED_JSRT_EXPORTS]
    base_jsrt.extend(("T", "_JsStub%03d" % i) for i in range(MIN_JSRT_EXPORTS))
    clean_entries = base_jsrt + [
        ("T", "_DllMain"),
        ("T", "__Znwm"),
        ("T", "__ZdlPv"),
        ("D", "___dso_handle"),
        ("D", "__mh_dylib_header"),
    ]
    info, failures = validate_entries(clean_entries)
    bad += report("clean exports + DllMain + runtime pass",
                  failures == [] and len(info["runtime"]) == 2 and "_DllMain" in info["lifecycle"])

    with_unload = clean_entries + [("T", "_DllCanUnloadNow")]
    _, failures = validate_entries(with_unload)
    bad += report("optional _DllCanUnloadNow accepted", failures == [])

    for label, leaked_entry in (
        ("leaked PAL symbol rejected", ("T", "_PAL_Initialize")),
        ("leaked Win32 symbol rejected", ("T", "_RtlCaptureContext")),
        ("leaked Js:: C++ symbol rejected", ("T", "__ZN2Js13ScriptContext31ProfileModeDeferredParsingThunkEPNS_16RecyclableObjectENS_8CallInfoEz")),
        ("leaked Zig codec symbol rejected", ("T", "_zig_u8a_encode")),
        ("leaked internal Jsrt helper rejected", ("T", "_RunScriptWithParserStateCore")),
        ("leaked data symbol rejected", ("D", "_g_internalGlobal")),
    ):
        _, failures = validate_entries(clean_entries + [leaked_entry])
        bad += report(label, len(failures) == 1 and leaked_entry[1] in failures[0])

    missing_entries = [e for e in clean_entries if e[1] != "_JsSetRuntimeOption"]
    _, failures = validate_entries(missing_entries)
    bad += report("missing required JsRT symbol rejected",
                  len(failures) == 1 and "_JsSetRuntimeOption" in failures[0])

    too_few = [("T", s) for s in REQUIRED_JSRT_EXPORTS]
    _, failures = validate_entries(too_few)
    bad += report("below MIN_JSRT_EXPORTS floor rejected",
                  len(failures) == 1 and "require >=" in failures[0])

    tmp = tempfile.mkdtemp(prefix="check-chakracore-exports-selftest-")
    try:
        garbage = os.path.join(tmp, "garbage.dylib")
        with open(garbage, "wb") as f:
            f.write(b"not a mach-o file\n" * 8)
        raised = False
        try:
            exported_symbols(garbage)
        except RuntimeError:
            raised = True
        bad += report("garbage non-Mach-O dylib rejected", raised)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    print("check_chakracore_exports self-test: %s"
          % ("ALL NEGATIVE CONTROLS BEHAVE" if bad == 0
             else "%d CONTROL(S) MISBEHAVE" % bad))
    return 1 if bad else 0


def main(argv) -> int:
    args = list(argv[1:])
    if "--self-test" in args:
        return self_test()
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--dylib", required=True, help="Path to libChakraCore.dylib")
    ns = ap.parse_args(args)
    try:
        info, failures = check_dylib(ns.dylib)
    except RuntimeError as e:
        print("check_chakracore_exports: FAIL: %s" % e, file=sys.stderr)
        return 1
    total = (len(info["jsrt"]) + len(info["lifecycle"]) +
             len(info["runtime"]) + len(info["bookkeeping"]) + len(info["leaked"]))
    print("check_chakracore_exports: %s -> %d exports "
          "(%d _Js*, %d lifecycle, %d runtime new/delete, %d mach-o, %d leaked)"
          % (ns.dylib, total, len(info["jsrt"]), len(info["lifecycle"]),
             len(info["runtime"]), len(info["bookkeeping"]), len(info["leaked"])))
    if failures:
        for f in failures:
            print("check_chakracore_exports: FAIL: %s" % f, file=sys.stderr)
        return 1
    print("check_chakracore_exports: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
