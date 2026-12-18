#!/usr/bin/env python3
#-------------------------------------------------------------------------------------------------------
# Copyright (c) ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
"""B2.3 check gate (5): artifact metadata assertions.

Sub-checks against the install prefix (zig-out for test,
out/<profile> for non-test profiles via --profile; B3.4 side
prefixes, doc/b3-profiles.md section 10):

  1. macOS minimum 26.0 on ch, GCStress and (shared profiles)
     libChakraCore.dylib (parsed from `otool -l` LC_BUILD_VERSION,
     cross-checked with `vtool -show-build`). Legacy stamps minos
     11.0 (Apple ld floor from -mmacosx-version-min=10.9); 26.0 is
     our declared floor (it matches the Homebrew ICU dylib
     minimum), a deliberate B2-established deviation.
  2. LC_MAIN stacksize on ch and GCStress: 8 MiB (8388608) for
     shared profiles (doc/build.md section 14 stack contract), 0
     for static debug profiles (debug-static, jit-debug) — the
     U-B3.1-2 pin (legacy-exact: a nonzero
     LC_MAIN stacksize makes RLIMIT_STACK immutable on macOS, so
     PAL_Initialize's lowering fails and the Debug _ASSERTE
     aborts; this assertion goes red if the abort recurs, in ANY
     shell, without needing the 32MB-limit repro environment).
     Release-shared asserts its own 8 MiB by DIRECT otool reads of
     the release binaries — the 8MiB-via-shared-path assumption is
     observed, never inferred from the test profile.
  3. The 6 staged public headers present, nonempty and byte-identical
     to their lib/ sources in <prefix>/include.
  4. Shared profiles: JsCreateRuntime plus key JsRT exports present
     as dynamic text symbols (`nm -gU`: `T _Js...`) in
     libChakraCore.dylib, with a sanity floor on the total
     exported-symbol count. Static profiles: no dylib beside ch or
     in lib/; libChakraCoreStatic.a present with the expected
     member count (default 551 for debug-static; --static-members N for
     JIT static profiles) and the key JsRT text symbols (`nm -g`); ch links
     no libChakraCore (self-contained static executable).
  5. The `.profile` marker names this profile (B3.4 isolation pin:
     a prefix holding another profile's artifacts fails here, not
     silently downstream).

Every sub-check fails loudly with diagnostics on mismatch.

Usage: check_metadata.py <prefix> [--profile <name>] [--static-members N]
       [--self-test]
Defaults: --profile test (the B2 assertions, unchanged).
Supported profiles: test, debug-static, release-shared, jit, jit-debug,
release-jit, and sanitizer side profiles <base>-sanitize-<mode> where
<mode> is address, undefined, or thread (validating artifacts against
<base> while requiring `.profile` to equal exact <base>-sanitize-<mode>).
Exit code: 0 iff every sub-check passes.
"""

import hashlib
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common

WANT_MINOS = "26.0"
WANT_STACK = 8388608
MIN_EXPORTS = 100
# Per-profile LC_MAIN stacksize contract (see module docstring §2).
# Shared profiles (test, release-shared, jit, release-jit) require 8 MiB;
# debug static profiles (debug-static, jit-debug) require 0.
WANT_STACK_BY_PROFILE = {
    "test": 8388608,
    "debug-static": 0,
    "release-shared": 8388608,
    "jit": 8388608,
    "jit-debug": 0,
    "release-jit": 8388608,
}
STATIC_PROFILES = frozenset({"debug-static", "jit-debug"})
SANITIZE_MODES = ("address", "undefined", "thread")


def resolve_profile(profile):
    """Return (base_profile, sanitize_mode_or_None) or raise ValueError."""
    if profile in WANT_STACK_BY_PROFILE:
        return profile, None
    for mode in SANITIZE_MODES:
        suffix = "-sanitize-%s" % mode
        if profile.endswith(suffix):
            base = profile[:-len(suffix)]
            if base in WANT_STACK_BY_PROFILE:
                return base, mode
    raise ValueError(
        "bad --profile %r: expected one of %s or <base>-sanitize-<%s>"
        % (profile, ", ".join(sorted(WANT_STACK_BY_PROFILE)),
           "|".join(SANITIZE_MODES)))
# Static archive member count, legacy-exact on both sides
# (ar t: 524 members in build-legacy-debug and out/debug-static at the
# B3 baseline; C2-S13 added 2 TUs; I1 added 6 TUs; I2 added 2 TUs; C3.1 added 1 TU;
# Q3 added 2 TUs; I3.1 added IntlCollator.cpp; I3.2 added IntlPluralRules.cpp; I3.3 added IntlNumberFormat.cpp; I3.4 added IntlDateTimeFormat.cpp; T1 added TemporalShared.cpp + TemporalInstant.cpp; T2 added TemporalDuration.cpp + TemporalPlainTime.cpp; T3 added TemporalCalendar.cpp + TemporalPlainDate.cpp; T4 added TemporalPlainDateTime.cpp; T5 added TemporalZonedDateTime.cpp; Wave 7 ShadowRealm added JavascriptShadowRealm.cpp => 550 C/C++ + 1 Z1 Zig codec object = 551).
WANT_STATIC_MEMBERS = 551
STATIC_ARCHIVE = "lib/libChakraCoreStatic.a"

EXECUTABLES = ("bin/ch", "bin/GCStress")
DYLIBS = ("bin/libChakraCore.dylib", "lib/libChakraCore.dylib")
HEADERS = (
    ("include/ChakraCore.h", "lib/Jsrt/ChakraCore.h"),
    ("include/ChakraCommon.h", "lib/Jsrt/ChakraCommon.h"),
    ("include/ChakraCommonWindows.h", "lib/Jsrt/ChakraCommonWindows.h"),
    ("include/ChakraCoreWindows.h", "lib/Jsrt/ChakraCoreWindows.h"),
    ("include/ChakraDebug.h", "lib/Jsrt/ChakraDebug.h"),
    ("include/ChakraCoreVersion.h", "lib/Common/ChakraCoreVersion.h"),
)
REQUIRED_EXPORTS = (
    "_JsCreateRuntime",
    "_JsCreateContext",
    "_JsRunScriptWithParserState",
    "_JsDisposeRuntime",
    "_JsSetCurrentContext",
    "_JsGetCurrentContext",
    "_JsIdle",
    "_JsCollectGarbage",
    "_JsSetPromiseHook",
    "_JsGetContinuationPreservedEmbedderData",
    "_JsSetContinuationPreservedEmbedderData",
    "_JsDiagGetHeapStatistics",
    "_JsDiagTakeHeapSnapshot",
    "_JsDiagStartCpuProfiler",
    "_JsDiagStopCpuProfiler",
    "_JsDiagSetAsyncStackTraceDepth",
    "_JsDiagGetAsyncStackTrace",
    "_JsCreateBigIntFromInt64",
    "_JsCreateBigIntFromUint64",
    "_JsCreateBigIntFromWords",
    "_JsBigIntToInt64",
    "_JsBigIntToUint64",
    "_JsBigIntGetWordCount",
    "_JsBigIntToWords",
    "_JsCreateSyntheticModuleRecord",
    "_JsSetSyntheticModuleExport",
    "_JsGetVersion",
    "_JsGetRuntimeCapabilities",
    "_JsAdjustExternalMemory",
    "_JsObjectFreeze",
    "_JsObjectSeal",
    "_JsResetTimeZoneCache",
    "_JsParseWithOffsets",
    "_JsRunWithOffsets",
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


def parse_load_commands(otool_out):
    """Return (minos, stacksize): LC_BUILD_VERSION minos, LC_MAIN stacksize.

    Either is None when the corresponding load command is absent
    (dylibs have no LC_MAIN; static archives have neither).
    """
    minos, stack, cmd = None, None, None
    for raw in otool_out.splitlines():
        line = raw.strip()
        if line.startswith("cmd "):
            cmd = line[4:]
        elif cmd == "LC_BUILD_VERSION" and line.startswith("minos "):
            minos = line.split()[1]
        elif cmd == "LC_MAIN" and line.startswith("stacksize "):
            stack = int(line.split()[1])
    return minos, stack


def check_minos(path):
    rc, out, err = common.run_capture(["otool", "-l", path])
    if rc != 0:
        return "otool -l failed (rc=%d err=%r)" % (rc, err)
    minos, _ = parse_load_commands(out)
    print("check_metadata: minos %s -> %r" % (path, minos))
    if minos != WANT_MINOS:
        return "%s: minos %r, require %s" % (path, minos, WANT_MINOS)
    rc, vout, verr = common.run_capture(["vtool", "-show-build", path])
    if rc != 0:
        return "vtool -show-build failed (rc=%d err=%r)" % (rc, verr)
    if ("minos %s" % WANT_MINOS) not in vout or "platform MACOS" not in vout:
        return ("%s: vtool cross-check failed (want 'minos %s' + "
                "'platform MACOS', got %r)" % (path, WANT_MINOS, vout))
    return None


def check_stack(path, want_stack=WANT_STACK):
    rc, out, err = common.run_capture(["otool", "-l", path])
    if rc != 0:
        return "otool -l failed (rc=%d err=%r)" % (rc, err)
    _, stack = parse_load_commands(out)
    print("check_metadata: stack %s -> %r" % (path, stack))
    if stack != want_stack:
        return "%s: LC_MAIN stacksize %r, require %d" % (path, stack, want_stack)
    return None


def check_headers(prefix, root):
    failures = []
    for staged_rel, src_rel in HEADERS:
        staged = os.path.join(prefix, staged_rel)
        src = os.path.join(root, src_rel)
        if not os.path.isfile(staged):
            failures.append("%s: missing staged header" % staged_rel)
            continue
        with open(staged, "rb") as f:
            staged_bytes = f.read()
        if not staged_bytes:
            failures.append("%s: staged header is empty" % staged_rel)
            continue
        with open(src, "rb") as f:
            src_bytes = f.read()
        md5 = hashlib.md5(staged_bytes).hexdigest()[:12]
        print("check_metadata: header %s -> %d bytes md5=%s %s"
              % (staged_rel, len(staged_bytes), md5,
                 "byte-identical" if staged_bytes == src_bytes
                 else "DIFFERS FROM SOURCE"))
        if staged_bytes != src_bytes:
            failures.append("%s: staged bytes differ from %s"
                            % (staged_rel, src_rel))
    return failures


def exported_text_symbols(dylib):
    """Return the set of `T` symbol names from `nm -gU`."""
    rc, out, err = common.run_capture(["nm", "-gU", dylib])
    if rc != 0:
        raise RuntimeError("nm -gU failed (rc=%d err=%r)" % (rc, err))
    syms = set()
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[1] == "T":
            syms.add(parts[2])
    return syms


FORBIDDEN_EXPORT_PREFIXES = ("_zig_u8a_", "_zig_strtod_", "_zig_utf8_", "_zig_uri_")


def check_exports(dylib):
    try:
        syms = exported_text_symbols(dylib)
    except RuntimeError as e:
        return ["%s: %s" % (dylib, e)]
    missing = [s for s in REQUIRED_EXPORTS if s not in syms]
    leaked = sorted(s for s in syms if s.startswith(FORBIDDEN_EXPORT_PREFIXES))
    print("check_metadata: exports %s -> %d T symbols, "
          "required %d/%d present, leaked_zig=%d"
          % (dylib, len(syms), len(REQUIRED_EXPORTS) - len(missing),
             len(REQUIRED_EXPORTS), len(leaked)))
    failures = []
    if missing:
        failures.append("%s: missing exports: %s"
                        % (dylib, ", ".join(missing)))
    if len(syms) < MIN_EXPORTS:
        failures.append("%s: only %d exported text symbols, floor is %d"
                        % (dylib, len(syms), MIN_EXPORTS))
    if leaked:
        failures.append("%s: leaked internal Zig codec exports: %s"
                        % (dylib, ", ".join(leaked)))
    return failures


def check_no_dylib(prefix):
    """Static profiles must ship no libChakraCore dylib anywhere."""
    failures = []
    for rel in DYLIBS:
        if os.path.exists(os.path.join(prefix, rel)):
            failures.append("%s: dylib present in a static profile" % rel)
    return failures


def check_static_archive(path, want_static_members=WANT_STATIC_MEMBERS):
    """The static archive: expected member count + JsRT symbols."""
    failures = []
    if not os.path.isfile(path):
        return ["%s: missing static archive" % STATIC_ARCHIVE]
    size = os.path.getsize(path)
    print("check_metadata: archive %s -> %d bytes" % (STATIC_ARCHIVE, size))
    if size == 0:
        return ["%s: static archive is empty" % STATIC_ARCHIVE]
    rc, out, err = common.run_capture(["ar", "t", path])
    if rc != 0:
        return ["ar t failed on %s (rc=%d err=%r)"
                % (STATIC_ARCHIVE, rc, err[:200])]
    members = [line for line in out.splitlines() if line.strip()]
    print("check_metadata: archive members -> %d" % len(members))
    if len(members) != want_static_members:
        failures.append("%s: %d members, require %d"
                        % (STATIC_ARCHIVE, len(members),
                           want_static_members))
    rc, out, err = common.run_capture(["nm", "-g", path])
    if rc != 0:
        failures.append("nm -g failed on %s (rc=%d err=%r)"
                        % (STATIC_ARCHIVE, rc, err[:200]))
        return failures
    syms = set()
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[1] == "T":
            syms.add(parts[2])
    missing = [s for s in REQUIRED_EXPORTS if s not in syms]
    print("check_metadata: archive %s -> %d T symbols, required %d/%d"
          % (STATIC_ARCHIVE, len(syms),
             len(REQUIRED_EXPORTS) - len(missing), len(REQUIRED_EXPORTS)))
    if missing:
        failures.append("%s: missing JsRT text symbols: %s"
                        % (STATIC_ARCHIVE, ", ".join(missing)))
    js_syms = sum(1 for s in syms if s.startswith("_Js"))
    if js_syms < MIN_EXPORTS:
        failures.append("%s: only %d _Js text symbols, floor is %d"
                        % (STATIC_ARCHIVE, js_syms, MIN_EXPORTS))
    return failures


def check_profile_marker(prefix, profile):
    """The .profile marker must name this profile (B3.4 pin)."""
    path = os.path.join(prefix, ".profile")
    if not os.path.isfile(path):
        return ".profile: missing marker (want %r)" % profile
    with open(path) as f:
        got = f.read().strip()
    print("check_metadata: marker %s -> %r" % (path, got))
    if got != profile:
        return (".profile holds %r, require %r: this prefix was built "
                "for another profile" % (got, profile))
    return None


def check_self_contained(ch_path):
    """A static ch must not link any libChakraCore (otool -L)."""
    rc, out, err = common.run_capture(["otool", "-L", ch_path])
    if rc != 0:
        return "otool -L failed on %s (rc=%d err=%r)" % (ch_path, rc, err)
    # otool -L exits 0 on garbage ("<path>: is not an object file"),
    # so the marker — not the exit code — proves a real header read.
    if "is not an object file" in out:
        return "otool -L on %s: not an object file" % ch_path
    print("check_metadata: linked libs for %s:\n%s"
          % (ch_path, "\n".join("   " + line for line in out.splitlines())))
    hits = [line.strip() for line in out.splitlines()
            if "libChakraCore" in line]
    if hits:
        return "%s: links libChakraCore (not self-contained): %r" % (ch_path, hits)
    return None


def self_test():
    """Negative controls: every gate must fail against tampered victims."""
    bad = 0

    def report(name, cond):
        print("self-test %-52s -> %s"
              % (name, "PASS" if cond else "FAIL"))
        return 0 if cond else 1

    # Hermetic tampered victim: synthetic garbage bytes (no host
    # binary — /bin/ls's minos/stack values drift with the host OS).
    # otool/nm reject the garbage, so every gate fails loudly.
    tmp = tempfile.mkdtemp(prefix="check-metadata-selftest-")
    try:
        src = os.path.join(tmp, "garbage.dylib")
        with open(src, "wb") as f:
            f.write(b"not a mach-o file, just tampered bytes\n" * 16)
        if sys.platform == "darwin":
            bad += report("garbage victim fails minos gate",
                          check_minos(src) is not None)
            bad += report("garbage victim fails stack gate",
                          check_stack(src) is not None)
            bad += report("garbage victim fails exports gate",
                          check_exports(src) != [])
            bad += report("garbage victim fails static-archive gate",
                          check_static_archive(src) != [])
            bad += report("garbage victim fails self-contained gate",
                          check_self_contained(src) is not None)
        # A prefix containing a dylib fails the static no-dylib gate.
        os.makedirs(os.path.join(tmp, "bin"))
        with open(os.path.join(tmp, "bin", "libChakraCore.dylib"),
                  "wb") as f:
            f.write(b"decoy\n")
        bad += report("dylib present fails static no-dylib gate",
                      check_no_dylib(tmp) != [])
        # Empty include dir fails the header gate.
        root = os.path.dirname(os.path.dirname(
            os.path.dirname(os.path.abspath(__file__))))
        bad += report("empty dir fails header gate (%d missing)" % len(HEADERS),
                      len(check_headers(tmp, root)) == len(HEADERS))
        # .profile marker controls (B3.4 isolation pin).
        bad += report("missing marker fails marker gate",
                      check_profile_marker(tmp, "test") is not None)
        with open(os.path.join(tmp, ".profile"), "w") as f:
            f.write("debug-static\n")
        bad += report("own marker passes marker gate",
                      check_profile_marker(tmp, "debug-static") is None)
        bad += report("foreign marker fails marker gate",
                      check_profile_marker(tmp, "test") is not None)
        # Parser unit checks on doctored otool text.
        doctored = ("      cmd LC_BUILD_VERSION\n    minos 99.99\n"
                    "      cmd LC_MAIN\n stacksize 1234\n")
        bad += report("parser reads doctored minos/stack",
                      parse_load_commands(doctored) == ("99.99", 1234))
        bad += report("parser yields None on garbage",
                      parse_load_commands("not mach-o\n") == (None, None))
        # Profile-contract pins (pure table checks, hermetic).
        bad += report("debug-static wants stacksize 0",
                      WANT_STACK_BY_PROFILE.get("debug-static") == 0)
        bad += report("test wants stacksize 8388608",
                      WANT_STACK_BY_PROFILE.get("test") == 8388608)
        bad += report("release-shared wants stacksize 8388608",
                      WANT_STACK_BY_PROFILE.get("release-shared")
                      == 8388608)
        bad += report("jit wants stacksize 8388608",
                      WANT_STACK_BY_PROFILE.get("jit") == 8388608)
        bad += report("jit-debug wants stacksize 0",
                      WANT_STACK_BY_PROFILE.get("jit-debug") == 0)
        bad += report("jit-debug is in STATIC_PROFILES",
                      "jit-debug" in STATIC_PROFILES)
        bad += report("release-jit wants stacksize 8388608",
                      WANT_STACK_BY_PROFILE.get("release-jit") == 8388608)
        bad += report("static archive wants 551 members",
                      WANT_STATIC_MEMBERS == 551)
        if sys.platform == "darwin":
            bad += report("garbage victim fails static-archive gate with custom count",
                          check_static_archive(src, want_static_members=683) != [])

        # Sanitizer side-profile resolution + exact marker controls (B-5/B-7/B-9).
        bad += report("resolve jit -> (jit, None)",
                      resolve_profile("jit") == ("jit", None))
        bad += report("resolve test-sanitize-address -> (test, address)",
                      resolve_profile("test-sanitize-address")
                      == ("test", "address"))
        bad += report("resolve debug-static-sanitize-address",
                      resolve_profile("debug-static-sanitize-address")
                      == ("debug-static", "address"))
        bad += report("resolve jit-sanitize-undefined",
                      resolve_profile("jit-sanitize-undefined")
                      == ("jit", "undefined"))
        bad += report("resolve jit-debug-sanitize-undefined",
                      resolve_profile("jit-debug-sanitize-undefined")
                      == ("jit-debug", "undefined"))
        for bad_prof in ("sanitize-address", "bogus-sanitize-address",
                         "test-sanitize-bogus", "unknown"):
            rejected = False
            try:
                resolve_profile(bad_prof)
            except ValueError:
                rejected = True
            bad += report("rejects bad profile %r" % bad_prof, rejected)

        with open(os.path.join(tmp, ".profile"), "w") as f:
            f.write("test-sanitize-address\n")
        bad += report("sanitize marker passes own profile",
                      check_profile_marker(tmp, "test-sanitize-address") is None)
        bad += report("sanitize marker fails plain base profile",
                      check_profile_marker(tmp, "test") is not None)
        bad += report("sanitize marker fails other base sanitize profile",
                      check_profile_marker(tmp, "jit-sanitize-address") is not None)

        with open(os.path.join(tmp, ".profile"), "w") as f:
            f.write("debug-static-sanitize-address\n")
        bad += report("debug-static-sanitize marker passes own profile",
                      check_profile_marker(
                          tmp, "debug-static-sanitize-address") is None)
        bad += report("debug-static-sanitize marker fails debug-static",
                      check_profile_marker(tmp, "debug-static") is not None)

        bad += report("CLI rejects unknown --profile with rc=2",
                      main(["check_metadata.py", tmp, "--profile", "bogus"]) == 2)
        bad += report("CLI rejects bare sanitize-address with rc=2",
                      main(["check_metadata.py", tmp,
                            "--profile", "sanitize-address"]) == 2)
        bad += report("CLI rejects non-positive --static-members with rc=2",
                      main(["check_metadata.py", tmp,
                            "--static-members", "0"]) == 2)
        bad += report("CLI rejects non-numeric --static-members with rc=2",
                      main(["check_metadata.py", tmp,
                            "--static-members=abc"]) == 2)
    finally:
        import shutil
        shutil.rmtree(tmp, ignore_errors=True)

    bad += report("per-member catches single unsanitized C++ member",
                  check_archive_members_sanitizer_symbols(
                      "fake.a",
                      {"a.cpp.o": {"___asan_init"}, "b.cpp.o": {"_malloc"}, "Thunks.S.o": set(), "zig_codec.o": set()},
                      sanitize="address",
                      member_all={"zig_codec.o": {"_debug.panicExtra__func_0"}},
                  ) is not None)
    bad += report("per-member catches unsanitized zig_codec.o",
                  check_archive_members_sanitizer_symbols(
                      "fake.a",
                      {"a.cpp.o": {"___asan_init"}, "Thunks.S.o": set(), "zig_codec.o": set()},
                      sanitize="address",
                      member_all={"zig_codec.o": {"_zig_u8a_encode_hex"}},
                  ) is not None)
    bad += report("per-member allows .S.o and debug zig_codec.o",
                  check_archive_members_sanitizer_symbols(
                      "fake.a",
                      {"a.cpp.o": {"___asan_init"}, "Thunks.S.o": set(), "zig_codec.o": set()},
                      sanitize="address",
                      member_all={"zig_codec.o": {"_debug.panicExtra__func_0"}},
                  ) is None)
    bad += report("non-sanitizer catches single member sanitizer leak",
                  check_archive_members_sanitizer_symbols(
                      "fake.a",
                      {"a.cpp.o": {"_malloc"}, "zig_codec.o": {"___asan_init"}},
                      sanitize=None,
                  ) is not None)

    print("check_metadata self-test: %s"
          % ("ALL NEGATIVE CONTROLS BEHAVE" if bad == 0
             else "%d CONTROL(S) MISBEHAVE" % bad))
    return 1 if bad else 0


_SAN_ALL_PREFIXES = ("___asan_", "__asan_", "___ubsan_", "__ubsan_", "___tsan_", "__tsan_", "___msan_", "__msan_")
_SAN_REQ_PREFIXES = {
    "address": ("___asan_", "__asan_"),
    "undefined": ("___ubsan_", "__ubsan_"),
    "thread": ("___tsan_", "__tsan_"),
}
_SAN_FORBID_PREFIXES = {
    "address": ("___tsan_", "__tsan_", "___msan_", "__msan_"),
    "undefined": ("___asan_", "__asan_", "___tsan_", "__tsan_", "___msan_", "__msan_"),
    "thread": ("___asan_", "__asan_", "___ubsan_", "__ubsan_", "___msan_", "__msan_"),
}
_SAN_DYLIB_NEEDLE = {
    "address": "libclang_rt.asan_osx_dynamic.dylib",
    "undefined": "libclang_rt.ubsan_osx_dynamic.dylib",
    "thread": "libclang_rt.tsan_osx_dynamic.dylib",
}


def _run_tool(cmd):
    res = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
    return res.returncode, res.stdout, res.stderr


def parse_nm_archive_members(out):
    """Parse per-member symbol sets from macOS/LLVM `nm` archive output."""
    members = {}
    current = None
    for raw in out.splitlines():
        line = raw.strip()
        if not line or line.startswith(("nm:", "llvm-nm:")):
            continue
        if line.endswith(":"):
            header = line[:-1]
            if header.endswith(")") and "(" in header:
                header = header.rsplit("(", 1)[1][:-1]
            member = os.path.basename(header.strip())
            if member and not member.startswith("__.SYMDEF"):
                current = member
                members.setdefault(current, set())
            else:
                current = None
            continue
        if current is None:
            continue
        toks = line.split()
        if not toks:
            continue
        if len(toks) == 1:
            sym = toks[0]
        elif toks[0] in ("U", "u", "w", "W"):
            sym = toks[1]
        elif len(toks) >= 3 and toks[1] in ("U", "u", "w", "W", "T", "t", "D", "d", "B", "b", "R", "r", "S", "s"):
            sym = toks[2]
        else:
            sym = toks[-1]
        members[current].add(sym)
    return members


def _is_real_ar_archive(path):
    try:
        if os.path.getsize(path) < 128:
            return False
        with open(path, "rb") as f:
            return f.read(8) == b"!<arch>\n"
    except OSError:
        return False


def check_archive_members_sanitizer_symbols(path, member_undefs, sanitize=None, member_all=None):
    """Audit per-member sanitizer coverage (C/C++, .S.o, and Zig zig_codec.o)."""
    if not member_undefs:
        return "%s: archive yielded no object members" % path
    if sanitize is None:
        for member, names in sorted(member_undefs.items()):
            hits = sorted({n for n in names if n.startswith(_SAN_ALL_PREFIXES)})
            if hits:
                return "%s(%s): carries unexpected sanitizer symbols: %r" % (path, member, hits[:8])
        return None
    if sanitize not in _SAN_REQ_PREFIXES:
        raise ValueError("invalid sanitize mode %r" % sanitize)
    req = _SAN_REQ_PREFIXES[sanitize]
    forbid = _SAN_FORBID_PREFIXES[sanitize]
    all_names = set()
    for names in member_undefs.values():
        all_names.update(names)
    if not any(n.startswith(req) for n in all_names):
        return "%s: lacks %s sanitizer instrumentation symbols (%s)" % (path, sanitize, ", ".join(req))
    for member, names in sorted(member_undefs.items()):
        label = "%s(%s)" % (path, member)
        foreign = sorted({n for n in names if n.startswith(forbid)})
        if foreign:
            return "%s: carries foreign sanitizer symbols for %s: %r" % (label, sanitize, foreign[:8])
        if os.path.basename(member).lower().endswith(".s.o"):
            continue
        if any(n.startswith(req) for n in names):
            continue
        if os.path.basename(member) == "zig_codec.o":
            if member_all is None and _is_real_ar_archive(path):
                rc_a, out_a, _ = _run_tool(["nm", path])
                member_all = parse_nm_archive_members(out_a) if rc_a == 0 else {}
            all_u8a = (member_all or {}).get(member, set()) | set(names)
            if any("debug.panic" in s or "zig_probe_stack" in s for s in all_u8a):
                continue
            return "%s: lacks %s sanitizer or Zig safety-check symbols" % (label, sanitize)
        if sanitize in ("address", "thread"):
            return "%s: lacks %s sanitizer instrumentation symbols (%s)" % (label, sanitize, ", ".join(req))
    return None


def check_archive_sanitizer_symbols(path, sanitize=None):
    rc, out, err = _run_tool(["nm", "-u", path])
    if rc != 0:
        return "nm -u %s failed (rc=%d err=%r)" % (path, rc, err)
    members = parse_nm_archive_members(out)
    if _is_real_ar_archive(path):
        ar_rc, ar_out, _ = _run_tool(["ar", "t", path])
        if ar_rc == 0:
            for raw in ar_out.splitlines():
                m = os.path.basename(raw.strip())
                if m and m != "/" and not m.startswith("__.SYMDEF"):
                    members.setdefault(m, set())
    return check_archive_members_sanitizer_symbols(path, members, sanitize=sanitize)


def check_macho_sanitizer(path, sanitize=None):
    rc_u, out_u, err_u = _run_tool(["nm", "-u", path])
    if rc_u != 0:
        return "nm -u %s failed (rc=%d err=%r)" % (path, rc_u, err_u)
    undefs = {line.strip().split()[-1] for line in out_u.splitlines() if line.strip()}
    rc_l, out_l, err_l = _run_tool(["otool", "-L", path])
    if rc_l != 0:
        return "otool -L %s failed (rc=%d err=%r)" % (path, rc_l, err_l)
    if sanitize is None:
        hits = sorted({n for n in undefs if n.startswith(_SAN_ALL_PREFIXES)})
        if hits:
            return "%s: non-sanitizer Mach-O carries sanitizer symbols: %r" % (path, hits[:8])
        for needle in _SAN_DYLIB_NEEDLE.values():
            if needle in out_l:
                return "%s: non-sanitizer Mach-O links %s" % (path, needle)
        return None
    req = _SAN_REQ_PREFIXES[sanitize]
    forbid = _SAN_FORBID_PREFIXES[sanitize]
    foreign = sorted({n for n in undefs if n.startswith(forbid)})
    if foreign:
        return "%s: carries foreign sanitizer symbols for %s: %r" % (path, sanitize, foreign[:8])
    want_rt = _SAN_DYLIB_NEEDLE[sanitize]
    if want_rt not in out_l and not any(n.startswith(req) for n in undefs):
        return "%s: lacks %s runtime (%s) or sanitizer symbols" % (path, sanitize, want_rt)
    return None


def main(argv):
    args = list(argv[1:])
    if "--self-test" in args:
        return self_test()
    profile = "test"
    static_members = WANT_STATIC_MEMBERS
    static_archive_override = None
    rest = []
    i = 0
    while i < len(args):
        if args[i] == "--profile":
            if i + 1 >= len(args):
                print("check_metadata: --profile needs a value",
                      file=sys.stderr)
                return 2
            profile = args[i + 1]
            i += 2
        elif args[i].startswith("--profile="):
            profile = args[i].split("=", 1)[1]
            i += 1
        elif args[i] == "--static-members":
            if i + 1 >= len(args):
                print("check_metadata: --static-members needs a value",
                      file=sys.stderr)
                return 2
            try:
                static_members = int(args[i + 1])
            except ValueError:
                print("check_metadata: bad --static-members %r" % args[i + 1],
                      file=sys.stderr)
                return 2
            if static_members <= 0:
                print("check_metadata: --static-members must be > 0, got %d"
                      % static_members, file=sys.stderr)
                return 2
            i += 2
        elif args[i].startswith("--static-members="):
            raw_m = args[i].split("=", 1)[1]
            try:
                static_members = int(raw_m)
            except ValueError:
                print("check_metadata: bad --static-members %r" % raw_m,
                      file=sys.stderr)
                return 2
            if static_members <= 0:
                print("check_metadata: --static-members must be > 0, got %d"
                      % static_members, file=sys.stderr)
                return 2
            i += 1
        elif args[i] == "--static-archive":
            if i + 1 >= len(args):
                print("check_metadata: --static-archive needs a path",
                      file=sys.stderr)
                return 2
            static_archive_override = args[i + 1]
            i += 2
        elif args[i].startswith("--static-archive="):
            static_archive_override = args[i].split("=", 1)[1]
            i += 1
        else:
            rest.append(args[i])
            i += 1
    try:
        base_profile, sanitize_mode = resolve_profile(profile)
    except ValueError as e:
        print("check_metadata: %s" % e, file=sys.stderr)
        return 2
    if len(rest) != 1:
        print("usage: check_metadata.py <prefix> "
              "[--profile <name>] [--static-members N] [--static-archive PATH]",
              file=sys.stderr)
        return 2
    prefix = os.path.abspath(rest[0])
    root = os.path.dirname(os.path.dirname(
        os.path.dirname(os.path.abspath(__file__))))
    failures = []
    want_stack = WANT_STACK_BY_PROFILE[base_profile]
    is_static = base_profile in STATIC_PROFILES

    err = check_profile_marker(prefix, profile)
    if err is not None:
        failures.append(err)

    try:
        minos_targets = EXECUTABLES if is_static else EXECUTABLES + DYLIBS
        for rel in minos_targets:
            path = os.path.join(prefix, rel)
            if not os.path.exists(path):
                failures.append("%s: missing artifact" % rel)
                continue
            err = check_minos(path if not os.path.islink(path)
                              else os.path.realpath(path))
            if err is not None:
                failures.append(err)
        for rel in EXECUTABLES:
            path = os.path.join(prefix, rel)
            if not os.path.exists(path):
                continue  # already reported above
            err = check_stack(path, want_stack)
            if err is not None:
                failures.append(err)
        failures.extend(check_headers(prefix, root))
        if is_static:
            failures.extend(check_no_dylib(prefix))
            failures.extend(check_static_archive(
                os.path.join(prefix, STATIC_ARCHIVE),
                want_static_members=static_members))
            ch_path = os.path.join(prefix, EXECUTABLES[0])
            if os.path.exists(ch_path):
                err = check_self_contained(ch_path)
                if err is not None:
                    failures.append(err)
        else:
            dylib = os.path.join(prefix, DYLIBS[0])
            if os.path.exists(dylib):
                failures.extend(check_exports(os.path.realpath(dylib)))
        for rel in EXECUTABLES + (() if is_static else DYLIBS):
            p = os.path.join(prefix, rel)
            if os.path.exists(p):
                err_s = check_macho_sanitizer(os.path.realpath(p), sanitize=sanitize_mode)
                if err_s is not None:
                    failures.append(err_s)
        arch_to_check = static_archive_override or (
            os.path.join(prefix, STATIC_ARCHIVE)
            if os.path.exists(os.path.join(prefix, STATIC_ARCHIVE)) else None
        )
        if arch_to_check is not None and not is_static:
            err_a = check_archive_sanitizer_symbols(arch_to_check, sanitize=sanitize_mode)
            if err_a is not None:
                failures.append(err_a)
        elif is_static:
            arch_p = os.path.join(prefix, STATIC_ARCHIVE)
            if os.path.exists(arch_p):
                err_a = check_archive_sanitizer_symbols(arch_p, sanitize=sanitize_mode)
                if err_a is not None:
                    failures.append(err_a)
    except subprocess.TimeoutExpired as e:
        failures.append("probe exceeded the %ds ceiling: %s"
                        % (e.timeout, " ".join(e.cmd)))

    if failures:
        print("check_metadata: FAIL:", file=sys.stderr)
        for f in failures:
            print("check_metadata: FAIL: %s" % f, file=sys.stderr)
        return 1
    if is_static:
        print("check_metadata: PASS: minos 26.0 (otool+vtool), stacksize 0, "
              "%d headers byte-identical, no dylib, static archive %d "
              "members + %d JsRT symbols, ch self-contained"
              % (len(HEADERS), static_members, len(REQUIRED_EXPORTS)))
    else:
        print("check_metadata: PASS: minos 26.0 (otool+vtool), 8MiB stacks, "
              "%d headers byte-identical, %d JsRT exports present"
              % (len(HEADERS), len(REQUIRED_EXPORTS)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
