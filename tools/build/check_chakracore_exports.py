#!/usr/bin/env python3
#-------------------------------------------------------------------------------------------------------
# Copyright (c) ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
"""Verify libChakraCore.dylib exact symbol export hygiene on macOS (P-P1-4 / BT-6).

Inspects `nm -gU` on libChakraCore.dylib and verifies that its exported set
matches the committed export contract exactly:
  1. Public JsRT exports (`_Js*`, type `T`): exact allowlist derived from
     the committed `tools/build/linux_exports_so.txt` manifest (274 symbols =
     `DllMain` + 273 `Js*`). Release profiles may omit exactly the three
     debug-only `JsPrivate*` APIs (release builds export 270 `_Js*` and
     285 total symbols).
  2. DLL lifecycle: `_DllMain` required; `_DllCanUnloadNow` optional.
  3. Exact documented 12 Zig static libc++ replaceable `operator new/delete`
     symbols (`__Z(dl|da|n|na)...`, type `T`).
  4. Exact Mach-O linker bookkeeping (`___dso_handle`, `__mh_dylib_header`,
     type `D`).

Test/JIT profiles therefore export exactly 288 symbols (273 _Js*, 1
lifecycle, 12 runtime new/delete, 2 Mach-O) and release profiles 285
(270 _Js*). Any leaked PAL (`_PAL_*`), Win32 (`_Rtl*`, `_CONTEXT_*`),
internal C++ (`__ZN2Js...`), Zig codec (`_zig_*`), missing, extra, or
renamed export fails loudly.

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
REQUIRED_LIFECYCLE_EXPORTS = frozenset({"_DllMain"})

# Exact Zig static libc++ replaceable operator new/delete exports.
RUNTIME_T_EXPORTS = frozenset({
    "__ZdaPv",
    "__ZdaPvm",
    "__ZdaPvmSt11align_val_t",
    "__ZdaPvSt11align_val_t",
    "__ZdlPv",
    "__ZdlPvm",
    "__ZdlPvmSt11align_val_t",
    "__ZdlPvSt11align_val_t",
    "__Znam",
    "__ZnamSt11align_val_t",
    "__Znwm",
    "__ZnwmSt11align_val_t",
})

# Committed platform export manifest. Linux pins its exact `.so` set; macOS
# shares the same `Js*` export surface, so the gate derives its exact
# allowlist from the manifest instead of a loose count floor.
EXPORT_MANIFEST = os.path.join(
    os.path.dirname(os.path.abspath(__file__)), "linux_exports_so.txt")
EXPECTED_MANIFEST_TOTAL = 274
EXPECTED_JSRT_COUNT = 273
EXPECTED_JSRT_TOTAL = 288
EXPECTED_RELEASE_JSRT_TOTAL = 285

# Non-test release profiles compile without ENABLE_DEBUG_CONFIG_OPTIONS.
RELEASE_ABSENT_JSRT_EXPORTS = frozenset({
    "_JsPrivateCollectGarbageSkipStack",
    "_JsPrivateDetachArrayBuffer",
    "_JsPrivateFreeDetachedArrayBuffer",
})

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
    "_JsCreateExternalSharedArrayBuffer",
    "_JsGetPropertyIdSymbolToPrimitive",
    "_JsIsDetachedArrayBuffer",
    "_JsDeleteIndexedPropertyWithResult",
    "_JsCreateImmutableArrayBuffer",
)

_manifest_cache = None


def manifest_symbols():
    """Return the validated committed export manifest as a tuple."""
    global _manifest_cache
    if _manifest_cache is not None:
        return _manifest_cache
    try:
        with open(EXPORT_MANIFEST, encoding="utf-8") as f:
            lines = [line.strip() for line in f
                     if line.strip() and not line.lstrip().startswith("#")]
    except OSError as e:
        raise RuntimeError("cannot read export manifest %s: %s"
                           % (EXPORT_MANIFEST, e))
    if len(lines) != len(set(lines)):
        raise RuntimeError("%s: duplicate export entries" % EXPORT_MANIFEST)
    if len(lines) != EXPECTED_MANIFEST_TOTAL:
        raise RuntimeError("%s: %d entries, require exact %d"
                           % (EXPORT_MANIFEST, len(lines),
                              EXPECTED_MANIFEST_TOTAL))
    if "DllMain" not in lines:
        raise RuntimeError("%s: missing DllMain" % EXPORT_MANIFEST)
    jsrt_lines = [s for s in lines if s.startswith("Js")]
    if len(jsrt_lines) != EXPECTED_JSRT_COUNT:
        raise RuntimeError("%s: %d Js* entries, require exact %d"
                           % (EXPORT_MANIFEST, len(jsrt_lines),
                              EXPECTED_JSRT_COUNT))
    _manifest_cache = tuple(lines)
    return _manifest_cache


def expected_jsrt_sets():
    """Return `(full_allowlist, release_allowlist)` Mach-O `_Js*` names."""
    full = frozenset("_" + s for s in manifest_symbols()
                     if s.startswith("Js"))
    return full, full - RELEASE_ABSENT_JSRT_EXPORTS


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
    try:
        full, release = expected_jsrt_sets()
    except RuntimeError as e:
        failures.append(str(e))
        full = release = frozenset()

    jsrt = info["jsrt"]
    if full and jsrt not in (full, release):
        best = min((full, release),
                   key=lambda allowed: (len(jsrt ^ allowed), len(allowed)))
        missing = sorted(best - jsrt)
        unexpected = sorted(jsrt - best)
        failures.append(
            "JsRT export allowlist mismatch: got %d _Js* exports "
            "(want 273 full or 270 release): missing=%s unexpected=%s"
            % (len(jsrt), missing[:20], unexpected[:20]))
    missing_req = [s for s in REQUIRED_JSRT_EXPORTS if s not in jsrt]
    if missing_req:
        failures.append("missing required JsRT symbol(s): %s"
                        % ", ".join(missing_req))

    missing_runtime = sorted(RUNTIME_T_EXPORTS - info["runtime"])
    extra_runtime = sorted(info["runtime"] - RUNTIME_T_EXPORTS)
    if missing_runtime or extra_runtime:
        failures.append(
            "runtime new/delete export set mismatch: missing=%s unexpected=%s"
            % (missing_runtime, extra_runtime))
    if info["bookkeeping"] != MACHO_BOOKKEEPING:
        failures.append(
            "Mach-O bookkeeping export mismatch: missing=%s unexpected=%s"
            % (sorted(MACHO_BOOKKEEPING - info["bookkeeping"]),
               sorted(info["bookkeeping"] - MACHO_BOOKKEEPING)))
    missing_lifecycle = sorted(REQUIRED_LIFECYCLE_EXPORTS - info["lifecycle"])
    if missing_lifecycle:
        failures.append("missing lifecycle export(s): %s"
                        % ", ".join(missing_lifecycle))

    if full and jsrt in (full, release):
        actual_total = (len(info["jsrt"]) + len(info["lifecycle"]) +
                        len(info["runtime"]) + len(info["bookkeeping"]) +
                        len(info["leaked"]))
        expected_total = (len(jsrt) + len(info["lifecycle"]) +
                          len(RUNTIME_T_EXPORTS) + len(MACHO_BOOKKEEPING))
        if actual_total != expected_total:
            failures.append("export count mismatch: got %d, require exact %d"
                            % (actual_total, expected_total))
    return info, failures


def check_dylib(dylib: str) -> tuple:
    """Inspect `dylib` and return `(info, failures)`."""
    entries = exported_symbols(dylib)
    return validate_entries(entries)


def self_test() -> int:
    bad = 0

    def report(name, cond, detail=""):
        print("self-test %-56s -> %s%s"
              % (name, "PASS" if cond else "FAIL",
                 (" (" + detail + ")") if detail else ""))
        return 0 if cond else 1

    full, release = expected_jsrt_sets()
    bad += report("manifest pins exact 274 symbols (273 Js*)",
                  len(manifest_symbols()) == EXPECTED_MANIFEST_TOTAL
                  and len(full) == EXPECTED_JSRT_COUNT
                  and len(release) == EXPECTED_JSRT_COUNT - 3
                  and all(s in full for s in REQUIRED_JSRT_EXPORTS))
    jsrt_entries = [("T", s) for s in sorted(full)]
    lifecycle_entries = [("T", "_DllMain")]
    runtime_entries = [("T", s) for s in sorted(RUNTIME_T_EXPORTS)]
    bookkeeping_entries = [("D", s) for s in sorted(MACHO_BOOKKEEPING)]
    clean_entries = (jsrt_entries + lifecycle_entries + runtime_entries +
                     bookkeeping_entries)
    info, failures = validate_entries(clean_entries)
    bad += report("exact 288-symbol allowlist passes",
                  failures == [] and
                  len(info["jsrt"]) == EXPECTED_JSRT_COUNT and
                  len(info["runtime"]) == len(RUNTIME_T_EXPORTS) and
                  info["lifecycle"] == {"_DllMain"})

    with_unload = clean_entries + [("T", "_DllCanUnloadNow")]
    _, failures = validate_entries(with_unload)
    bad += report("optional _DllCanUnloadNow accepted", failures == [])

    release_entries = [
        e for e in clean_entries
        if e[1] not in RELEASE_ABSENT_JSRT_EXPORTS
    ]
    info_rel, failures = validate_entries(release_entries)
    bad += report("release allowlist (270 _Js*, 285 total) passes",
                  failures == [] and len(info_rel["jsrt"]) == 270)

    partial_release = [
        e for e in release_entries
        if e[1] != "_JsPrivateDetachArrayBuffer"
    ]
    _, failures = validate_entries(
        partial_release + [("T", "_JsPrivateDetachArrayBuffer")])
    bad += report("partial release omission rejected",
                  any("allowlist mismatch" in f for f in failures),
                  "; ".join(failures))

    # Exact membership: replacing one export with an equally sized fake stub
    # must fail (a pure count floor would accept this).
    swapped = [
        ("T", "_JsStubReplacement") if e[1] == "_JsRun" else e
        for e in clean_entries
    ]
    _, failures = validate_entries(swapped)
    bad += report("same-count fake stub replacement rejected",
                  any("_JsStubReplacement" in f and "missing=" in f
                      for f in failures), "; ".join(failures))

    for label, leaked_entry in (
        ("leaked PAL symbol rejected", ("T", "_PAL_Initialize")),
        ("leaked Win32 symbol rejected", ("T", "_RtlCaptureContext")),
        ("leaked Js: C++ symbol rejected",
         ("T", "__ZN2Js13ScriptContext31ProfileModeDeferredParsingThunkEPNS_16RecyclableObjectENS_8CallInfoEz")),
        ("leaked Zig codec symbol rejected", ("T", "_zig_u8a_encode")),
        ("leaked internal Jsrt helper rejected",
         ("T", "_RunScriptWithParserStateCore")),
        ("leaked data symbol rejected", ("D", "_g_internalGlobal")),
    ):
        _, failures = validate_entries(clean_entries + [leaked_entry])
        bad += report(label,
                      any(leaked_entry[1] in msg and "leaked" in msg
                          for msg in failures), "; ".join(failures))

    missing_entries = [e for e in clean_entries
                       if e[1] != "_JsSetRuntimeOption"]
    _, failures = validate_entries(missing_entries)
    bad += report("missing required JsRT symbol rejected",
                  any("_JsSetRuntimeOption" in msg
                      for msg in failures), "; ".join(failures))

    missing_runtime = [e for e in clean_entries if e[1] != "__Znwm"]
    _, failures = validate_entries(missing_runtime)
    bad += report("missing runtime new/delete export rejected",
                  any("__Znwm" in msg for msg in failures), "; ".join(failures))

    extra_runtime = clean_entries + [("T", "__ZdlPv_not_expected")]
    _, failures = validate_entries(extra_runtime)
    bad += report("unexpected runtime new/delete export rejected",
                  any("__ZdlPv_not_expected" in msg
                      for msg in failures), "; ".join(failures))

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
