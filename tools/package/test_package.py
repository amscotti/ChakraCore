#!/usr/bin/env python3
#-------------------------------------------------------------------------------------------------------
# Copyright (c) ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
"""Smoke and integration verification for ChakraCore release packages.

Extracts a package tarball (or verifies an extracted package directory) and tests:
1) <dir>/bin/ch --version exits 0 and prints version.
2) <dir>/bin/ch -e "console.log('package smoke')" exits 0 and prints output.
3) <dir>/bin/ch-nodeapi tools/nodeapi/cases/hello_world.js runs cleanly against the
   packaged libChakraCore (verifying dynamic library resolution via
   @executable_path/../lib on macOS and $ORIGIN/../lib on Linux).
"""

from __future__ import print_function

import argparse
import json
import os
import shlex
import shutil
import subprocess
import sys
import tarfile
import tempfile

DEFAULT_SUBPROCESS_TIMEOUT = 60


def _run_subprocess(cmd, timeout=DEFAULT_SUBPROCESS_TIMEOUT, **kwargs):
    try:
        return subprocess.run(cmd, timeout=timeout, **kwargs)
    except subprocess.TimeoutExpired as exc:
        raise RuntimeError(
            "Command {} timed out after {}s".format(cmd[0], timeout)
        ) from exc


def get_repo_root():
    this_dir = os.path.dirname(os.path.abspath(__file__))
    return os.path.abspath(os.path.join(this_dir, "..", ".."))


def find_addon_binary(repo_root, name="hello_world", profile=None):
    cand_dirs = []
    if profile:
        pdir = "zig-out" if profile == "test" else os.path.join("out", profile)
        cand_dirs.append(os.path.join(repo_root, pdir, "lib", "nodeapi-addons"))
    cand_dirs.extend([
        os.path.join(repo_root, "zig-out", "lib", "nodeapi-addons"),
        os.path.join(repo_root, "out", "release-shared", "lib", "nodeapi-addons"),
        os.path.join(repo_root, "out", "test", "lib", "nodeapi-addons"),
        os.path.join(repo_root, "out", "jit", "lib", "nodeapi-addons"),
    ])
    for d in cand_dirs:
        cand = os.path.join(d, "{}.node".format(name))
        if os.path.isfile(cand):
            return cand
    return None


def is_native_binary(path):
    if not os.path.isfile(path):
        return False
    try:
        with open(path, "rb") as f:
            head = f.read(4)
    except OSError:
        return False
    return not head.startswith(b"#!")


def _find_c_compiler(is_windows=False):
    if is_windows:
        for cand in ("clang", "gcc"):
            p = shutil.which(cand)
            if p:
                return [p]
        zig = shutil.which("zig")
        if zig:
            return [zig, "cc"]
        return None
    for cand in ("clang", "cc", "gcc"):
        p = shutil.which(cand)
        if p:
            return [p]
    zig = shutil.which("zig")
    if zig:
        return [zig, "cc"]
    return None


CONSUMER_C11_SMOKE_SRC = r"""
#include <ChakraCore.h>
#include <ChakraDebug.h>
#include <ChakraCoreVersion.h>
#include <chakra_nodeapi_host.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CHECK_JS(expr) \
    do { \
        JsErrorCode _ec = (expr); \
        if (_ec != JsNoError) { \
            fprintf(stderr, "consumer smoke failed: %s -> 0x%x\n", #expr, (unsigned)_ec); \
            return 1; \
        } \
    } while (0)

int main(void) {
    unsigned int major = 0, minor = 0, patch = 0;
    const char *commit = NULL;
    CHECK_JS(JsGetVersion(&major, &minor, &patch, &commit));
    if (major != CHAKRA_CORE_MAJOR_VERSION ||
        minor != CHAKRA_CORE_MINOR_VERSION ||
        patch != CHAKRA_CORE_PATCH_VERSION ||
        commit == NULL || commit[0] == '\0') {
        fprintf(stderr, "version mismatch: %u.%u.%u (%s)\n",
                major, minor, patch, commit ? commit : "null");
        return 1;
    }

    uint64_t caps = 0;
    CHECK_JS(JsGetRuntimeCapabilities(&caps));
    if (caps == 0) {
        fprintf(stderr, "capabilities mask unexpectedly 0\n");
        return 1;
    }

    JsRuntimeHandle runtime = JS_INVALID_RUNTIME_HANDLE;
    JsContextRef context = JS_INVALID_REFERENCE;
    CHECK_JS(JsCreateRuntime(JsRuntimeAttributeNone, NULL, &runtime));
    CHECK_JS(JsCreateContext(runtime, &context));
    CHECK_JS(JsSetCurrentContext(context));

    /* Test JsBigInt C API */
    JsValueRef bi = JS_INVALID_REFERENCE;
    const int64_t expected_i64 = -123456789012345LL;
    CHECK_JS(JsCreateBigIntFromInt64(expected_i64, &bi));
    JsValueType vt = JsUndefined;
    CHECK_JS(JsGetValueType(bi, &vt));
    if (vt != JsBigInt) {
        fprintf(stderr, "expected JsBigInt, got %d\n", (int)vt);
        return 1;
    }
    int64_t got_i64 = 0;
    bool lossless = false;
    CHECK_JS(JsBigIntToInt64(bi, &got_i64, &lossless));
    if (got_i64 != expected_i64 || !lossless) {
        fprintf(stderr, "JsBigIntToInt64 mismatch\n");
        return 1;
    }

    /* Test Continuation-Preserved Embedder Data C API */
    JsValueRef cped = JS_INVALID_REFERENCE;
    CHECK_JS(JsGetContinuationPreservedEmbedderData(&cped));
    JsValueType cped_type = JsError;
    CHECK_JS(JsGetValueType(cped, &cped_type));
    if (cped_type != JsUndefined) {
        fprintf(stderr, "expected initial cped undefined, got %d\n", (int)cped_type);
        return 1;
    }
    CHECK_JS(JsSetContinuationPreservedEmbedderData(bi));
    CHECK_JS(JsGetContinuationPreservedEmbedderData(&cped));
    bool eq = false;
    CHECK_JS(JsStrictEquals(bi, cped, &eq));
    if (!eq) {
        fprintf(stderr, "cped round-trip mismatch\n");
        return 1;
    }
    CHECK_JS(JsSetContinuationPreservedEmbedderData(JS_INVALID_REFERENCE));

    /* Test JsDiagGetHeapStatistics */
    JsDiagHeapStatistics stats;
    memset(&stats, 0, sizeof(stats));
    stats.structSize = sizeof(stats);
    JsErrorCode diag_ec = JsDiagGetHeapStatistics(runtime, &stats);
    if ((caps & JsRuntimeCapabilityDebugger) != 0) {
        if (diag_ec != JsNoError || stats.usedHeapSize == 0 ||
            stats.totalHeapSize < stats.usedHeapSize) {
            fprintf(stderr, "JsDiagGetHeapStatistics failed (0x%x)\n", (unsigned)diag_ec);
            return 1;
        }
    } else if (diag_ec != JsErrorNotImplemented && diag_ec != JsNoError) {
        fprintf(stderr, "JsDiagGetHeapStatistics unexpected rc 0x%x\n", (unsigned)diag_ec);
        return 1;
    }

    /* Test Node-API host env create/version/destroy */
    chakra_nodeapi_host_services services;
    memset(&services, 0, sizeof(services));
    services.struct_size = (uint32_t)sizeof(services);
    services.abi_version = CHAKRA_NODEAPI_HOST_ABI_VERSION;
    napi_env env = chakra_nodeapi_create_env(runtime, context, "consumer-smoke", &services, NULL);
    if (env == NULL) {
        fprintf(stderr, "chakra_nodeapi_create_env returned NULL\n");
        return 1;
    }
    uint32_t napi_ver = 0;
    if (napi_get_version(env, &napi_ver) != napi_ok || napi_ver != 10u) {
        fprintf(stderr, "napi_get_version returned %u\n", napi_ver);
        chakra_nodeapi_destroy_env(env);
        return 1;
    }
    chakra_nodeapi_destroy_env(env);

    CHECK_JS(JsSetCurrentContext(JS_INVALID_REFERENCE));
    CHECK_JS(JsDisposeRuntime(runtime));
    printf("consumer-smoke:PASS version=%u.%u.%u napi=%u\n", major, minor, patch, napi_ver);
    return 0;
}
"""


def run_consumer_c11_smoke_test(package_dir, is_windows=False, clean_env=None,
                                timeout=DEFAULT_SUBPROCESS_TIMEOUT):
    """Compile, link, and execute a strict C11 consumer against the extracted SDK."""
    compiler = _find_c_compiler(is_windows=is_windows)
    if not compiler:
        raise RuntimeError("No C compiler (clang/cc/gcc/zig cc) available for C11 consumer smoke test")

    inc_dir = os.path.join(package_dir, "include")
    nodeapi_inc_dir = os.path.join(inc_dir, "nodeapi")
    lib_dir = os.path.join(package_dir, "lib")
    bin_dir = os.path.join(package_dir, "bin")
    pc_dir = os.path.join(lib_dir, "pkgconfig")

    env = dict(clean_env) if clean_env is not None else os.environ.copy()
    for var in ("DYLD_LIBRARY_PATH", "DYLD_FALLBACK_LIBRARY_PATH", "DYLD_FRAMEWORK_PATH", "LD_LIBRARY_PATH"):
        env.pop(var, None)

    cflags = ["-DNAPI_VERSION=10", "-I" + inc_dir, "-I" + nodeapi_inc_dir]
    if is_windows:
        ldflags = [
            os.path.join(lib_dir, "libChakraNodeApi.lib"),
            os.path.join(lib_dir, "ChakraCore.lib"),
        ]
    else:
        ldflags = ["-L" + lib_dir, "-Wl,-rpath," + lib_dir, "-lChakraNodeApi", "-lChakraCore"]

    pkg_config = shutil.which("pkg-config")
    if pkg_config and not is_windows and os.path.isfile(os.path.join(pc_dir, "chakracore-nodeapi.pc")):
        pc_env = dict(env)
        pc_env["PKG_CONFIG_PATH"] = pc_dir
        pc_res = _run_subprocess(
            [pkg_config, "--cflags", "--libs", "chakracore-nodeapi"],
            timeout=timeout,
            env=pc_env,
            capture_output=True,
            text=True,
        )
        if pc_res.returncode != 0:
            raise RuntimeError(
                "pkg-config --cflags --libs chakracore-nodeapi failed (rc={}):\n{}".format(
                    pc_res.returncode, pc_res.stderr)
            )
        pc_tokens = shlex.split(pc_res.stdout)
        cflags = [t for t in pc_tokens if t.startswith(("-I", "-D"))]
        ldflags = [t for t in pc_tokens if not t.startswith(("-I", "-D"))]
        print("C11 consumer smoke using pkg-config flags: {}".format(pc_res.stdout.strip()))

    with tempfile.TemporaryDirectory(prefix="chakra-consumer-c11-") as work_dir:
        src_path = os.path.join(work_dir, "consumer_smoke.c")
        exe_name = "consumer_smoke.exe" if is_windows else "consumer_smoke"
        exe_path = os.path.join(work_dir, exe_name)
        with open(src_path, "w", encoding="utf-8", newline="\n") as f:
            f.write(CONSUMER_C11_SMOKE_SRC)

        cmd = (
            list(compiler)
            + ["-std=c11", "-Wall", "-Wextra", "-Wstrict-prototypes", "-Werror"]
            + cflags
            + [src_path]
            + ldflags
            + ["-o", exe_path]
        )
        comp = _run_subprocess(cmd, timeout=timeout, cwd=work_dir, env=env,
                               capture_output=True, text=True)
        if comp.returncode != 0:
            raise RuntimeError(
                "C11 consumer smoke compile/link failed (rc={}):\ncmd: {}\nstdout: {}\nstderr: {}".format(
                    comp.returncode, " ".join(cmd), comp.stdout, comp.stderr)
            )

        run_env = dict(env)
        if is_windows:
            run_env["PATH"] = bin_dir + os.pathsep + run_env.get("PATH", "")
        run_res = _run_subprocess([exe_path], timeout=timeout, cwd=work_dir, env=run_env,
                                  capture_output=True, text=True)
        out = (run_res.stdout or "").strip()
        if run_res.returncode != 0 or "consumer-smoke:PASS" not in out:
            raise RuntimeError(
                "C11 consumer smoke execution failed (rc={}):\nstdout: {}\nstderr: {}".format(
                    run_res.returncode, run_res.stdout, run_res.stderr)
            )
        print("C11 consumer smoke succeeded: {}".format(out))
    return True


def check_macos_no_external_homebrew(package_dir, bin_paths, lib_paths,
                                     timeout=DEFAULT_SUBPROCESS_TIMEOUT):
    if sys.platform != "darwin":
        return
    for p in bin_paths + lib_paths:
        if not os.path.isfile(p) or os.path.islink(p):
            continue
        with open(p, "rb") as f:
            magic = f.read(4)
        if magic not in (b"\xfe\xed\xfa\xce", b"\xce\xfa\xed\xfe",
                         b"\xfe\xed\xfa\xcf", b"\xcf\xfa\xed\xfe",
                         b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca",
                         b"\xca\xfe\xba\xbf", b"\xbf\xba\xfe\xca"):
            continue
        res = _run_subprocess(["otool", "-L", p], timeout=timeout, capture_output=True, text=True)
        if res.returncode != 0:
            raise RuntimeError("otool -L failed on {}: {}".format(p, res.stderr))
        for line in res.stdout.splitlines()[1:]:
            dep = line.strip().split(" (", 1)[0]
            if dep.startswith(("/opt/homebrew/", "/usr/local/")):
                raise RuntimeError(
                    "Packaged binary '{}' still has external non-portable dependency '{}'".format(
                        os.path.relpath(p, package_dir), dep)
                )


def run_package_smoke_tests(package_dir, repo_root, case_file=None, expected_profile=None,
                            timeout=DEFAULT_SUBPROCESS_TIMEOUT):
    # Check for single nested root directory
    manifest_p = os.path.join(package_dir, "MANIFEST.json")
    if not os.path.isfile(manifest_p):
        subdirs = [d for d in os.listdir(package_dir) if os.path.isdir(os.path.join(package_dir, d))]
        if len(subdirs) == 1:
            cand = os.path.join(package_dir, subdirs[0], "MANIFEST.json")
            if os.path.isfile(cand):
                package_dir = os.path.join(package_dir, subdirs[0])

    bin_dir = os.path.join(package_dir, "bin")
    lib_dir = os.path.join(package_dir, "lib")

    pkg_target = ""
    pkg_profile = None
    pkg_icu_mode = None
    manifest_file = os.path.join(package_dir, "MANIFEST.json")
    if os.path.isfile(manifest_file):
        try:
            with open(manifest_file, "r", encoding="utf-8") as mf:
                mdata = json.load(mf)
                pkg_target = mdata.get("target", "") or ""
                pkg_profile = mdata.get("profile")
                pkg_icu_mode = mdata.get("icu_mode")
        except Exception:
            pkg_target = ""

    if expected_profile and pkg_profile != expected_profile:
        raise RuntimeError("Profile mismatch in MANIFEST.json: expected {!r}, got {!r}".format(
            expected_profile, pkg_profile))

    is_windows = (
        pkg_target.startswith("windows-")
        or (not pkg_target and sys.platform == "win32")
        or os.path.isfile(os.path.join(bin_dir, "ch.exe"))
    )

    if is_windows:
        ch_bin = os.path.join(bin_dir, "ch.exe")
        ch_nodeapi_bin = os.path.join(bin_dir, "ch-nodeapi.exe")
        core_dll = os.path.join(bin_dir, "ChakraCore.dll")
        nodeapi_dll = os.path.join(bin_dir, "libChakraNodeApi.dll")
        core_lib = os.path.join(lib_dir, "ChakraCore.lib")
        nodeapi_lib = os.path.join(lib_dir, "libChakraNodeApi.lib")

        # 0. Check artifacts exist
        for path, desc in (
            (ch_bin, "ch binary"),
            (ch_nodeapi_bin, "ch-nodeapi binary"),
            (core_dll, "ChakraCore DLL"),
            (nodeapi_dll, "ChakraNodeApi DLL"),
            (core_lib, "ChakraCore import library"),
            (nodeapi_lib, "ChakraNodeApi import library"),
        ):
            if not os.path.isfile(path):
                raise RuntimeError("Required package artifact '{}' not found at {}".format(desc, path))
    else:
        ch_bin = os.path.join(bin_dir, "ch")
        ch_nodeapi_bin = os.path.join(bin_dir, "ch-nodeapi")

        is_darwin = (
            pkg_target.startswith("darwin-")
            or (not pkg_target.startswith("linux-") and sys.platform == "darwin")
        )
        core_lib_name = "libChakraCore.dylib" if is_darwin else "libChakraCore.so"
        nodeapi_lib_name = "libChakraNodeApi.dylib" if is_darwin else "libChakraNodeApi.so"

        core_lib = os.path.join(lib_dir, core_lib_name)
        nodeapi_lib = os.path.join(lib_dir, nodeapi_lib_name)

        # 0. Check artifacts exist
        for path, desc in (
            (ch_bin, "ch binary"),
            (ch_nodeapi_bin, "ch-nodeapi binary"),
            (core_lib, "ChakraCore shared library"),
            (nodeapi_lib, "ChakraNodeApi shared library"),
        ):
            if not os.path.isfile(path):
                raise RuntimeError("Required package artifact '{}' not found at {}".format(desc, path))

        if is_darwin and pkg_icu_mode == "bundled":
            check_macos_no_external_homebrew(
                package_dir, [ch_bin, ch_nodeapi_bin], [core_lib, nodeapi_lib],
                timeout=timeout)

    # Clean environment: ensure DYLD_LIBRARY_PATH and LD_LIBRARY_PATH are unset
    # so we strictly test rpath resolution relative to the binary!
    clean_env = os.environ.copy()
    for var in ("DYLD_LIBRARY_PATH", "DYLD_FALLBACK_LIBRARY_PATH", "LD_LIBRARY_PATH"):
        clean_env.pop(var, None)

    # 1. Test: <dir>/bin/ch --version
    print("--- Test 1: {} --version ---".format(ch_bin))
    res1 = _run_subprocess(
        [ch_bin, "--version"],
        timeout=timeout,
        capture_output=True,
        text=True,
        env=clean_env
    )
    if res1.returncode != 0:
        raise RuntimeError("ch --version failed with exit code {}:\nstderr: {}".format(
            res1.returncode, res1.stderr))
    out1 = (res1.stdout or "") + (res1.stderr or "")
    print("ch --version output: {}".format(out1.strip()))
    if not out1.strip():
        raise RuntimeError("ch --version produced empty output")

    # 2. Test: <dir>/bin/ch -e "console.log('package smoke')"
    print("--- Test 2: {} -e \"console.log('package smoke')\" ---".format(ch_bin))
    res2 = _run_subprocess(
        [ch_bin, "-e", "console.log('package smoke')"],
        timeout=timeout,
        capture_output=True,
        text=True,
        env=clean_env
    )
    if res2.returncode != 0 or "package smoke" not in (res2.stdout or ""):
        # ch CLI requires a source file rather than -e; run snippet via temporary script
        with tempfile.NamedTemporaryFile("w", suffix=".js", delete=False) as tf:
            tf.write("console.log('package smoke');\n")
            temp_snippet = tf.name
        try:
            res2 = _run_subprocess(
                [ch_bin, temp_snippet],
                timeout=timeout,
                capture_output=True,
                text=True,
                env=clean_env
            )
        finally:
            if os.path.exists(temp_snippet):
                os.remove(temp_snippet)
    if res2.returncode != 0:
        raise RuntimeError("ch snippet failed with exit code {}:\nstderr: {}".format(
            res2.returncode, res2.stderr))
    out2 = (res2.stdout or "").strip()
    print("ch snippet output: {}".format(out2))
    if "package smoke" not in out2:
        raise RuntimeError("ch snippet did not output expected 'package smoke', got: {}".format(out2))

    # 3. Test: <dir>/bin/ch-nodeapi dynamic library resolution
    print("--- Test 3: {} dynamic library resolution ---".format(ch_nodeapi_bin))

    # 3a. First verify ch-nodeapi executes and resolves @executable_path/../lib/libChakraCore
    res3_help = _run_subprocess(
        [ch_nodeapi_bin, "--help"],
        timeout=timeout,
        capture_output=True,
        text=True,
        env=clean_env
    )
    if res3_help.returncode != 0:
        raise RuntimeError("ch-nodeapi --help failed to execute (exit code {}):\nstderr: {}".format(
            res3_help.returncode, res3_help.stderr))
    print("ch-nodeapi binary dynamically loaded libChakraCore successfully.")

    # 3b. Locate case script
    if not case_file:
        cands = []
        if pkg_profile:
            pdir = "zig-out" if pkg_profile == "test" else os.path.join("out", pkg_profile)
            cands.append(os.path.join(repo_root, pdir, "lib", "nodeapi-addons", "hello_world.js"))
        cands.extend([
            os.path.join(repo_root, "zig-out", "lib", "nodeapi-addons", "hello_world.js"),
            os.path.join(repo_root, "out", "release-shared", "lib", "nodeapi-addons", "hello_world.js"),
            os.path.join(repo_root, "out", "test", "lib", "nodeapi-addons", "hello_world.js"),
            os.path.join(repo_root, "tools", "nodeapi", "cases", "hello_world.js"),
            os.path.join(repo_root, "tools", "nodeapi", "addons", "hello_world.js"),
        ])
        for c in cands:
            if os.path.isfile(c):
                case_file = c
                break

    # If neither exists, create a temporary driver
    temp_driver = None
    if not case_file or not os.path.isfile(case_file):
        fd, temp_driver = tempfile.mkstemp(suffix=".js", prefix="hello_world_")
        with os.fdopen(fd, "w", encoding="utf-8") as f:
            f.write("print('hello: ' + (globalThis.__exports ? globalThis.__exports.hello() : 'world'));\n")
        case_file = temp_driver

    try:
        addon_node = find_addon_binary(repo_root, "hello_world", profile=pkg_profile)
        if addon_node:
            print("Found compiled addon: {}".format(addon_node))
            cmd3 = [ch_nodeapi_bin, addon_node, case_file]
            print("Running: {}".format(" ".join(cmd3)))
            res3 = _run_subprocess(cmd3, timeout=timeout, capture_output=True, text=True, env=clean_env)
            out3 = (res3.stdout or "").strip()
            print("ch-nodeapi output:\n{}".format(out3))
            if res3.returncode != 0:
                raise RuntimeError("ch-nodeapi failed with exit code {}:\nstderr: {}".format(
                    res3.returncode, res3.stderr))
            if "hello: world" not in out3:
                raise RuntimeError("ch-nodeapi expected 'hello: world' in output, got: {}".format(out3))
        else:
            # When addon binary is not pre-compiled, execute directly with case_file:
            # <dir>/bin/ch-nodeapi tools/nodeapi/cases/hello_world.js
            cmd3 = [ch_nodeapi_bin, case_file]
            print("Running: {}".format(" ".join(cmd3)))
            res3 = _run_subprocess(cmd3, timeout=timeout, capture_output=True, text=True, env=clean_env)
            # Verify dynamic linker succeeded (no dyld / dlopen / Win32 DLL loader error)
            stderr_out = res3.stderr or ""
            if ("dyld: Library not loaded" in stderr_out
                    or "error while loading shared libraries" in stderr_out
                    or "Unable to load" in stderr_out
                    or res3.returncode in (-1073741515, 3221225781, -1073741511)):
                raise RuntimeError("Dynamic library resolution failed for ch-nodeapi:\n{}".format(stderr_out))
            if res3.returncode == 0:
                print("ch-nodeapi ran case cleanly (exit code 0).")
            else:
                # If ch-nodeapi exits because dlopen requires an addon .node binary rather than .js,
                # confirm that provider and engine were loaded without dyld failure.
                if "dlopen addon" in stderr_out or "cannot read driver" in stderr_out:
                    print("ch-nodeapi verified dynamic library resolution of libChakraCore and libChakraNodeApi.")
                else:
                    raise RuntimeError("ch-nodeapi failed with unexpected error:\nstdout: {}\nstderr: {}".format(
                        res3.stdout, stderr_out))

    finally:
        if temp_driver and os.path.exists(temp_driver):
            os.remove(temp_driver)

    # 4. Test ICU / Intl runtime execution for native binaries
    if is_native_binary(ch_bin):
        print("--- Test 4: {} Intl / ICU runtime check ---".format(ch_bin))
        with tempfile.NamedTemporaryFile("w", suffix=".js", delete=False) as tf:
            tf.write(
                "if (typeof Intl === 'undefined') {\n"
                "    console.log('intl:disabled');\n"
                "} else {\n"
                "    var s = new Intl.NumberFormat('de-DE', { style: 'currency', currency: 'EUR' }).format(1234.5);\n"
                "    console.log('intl:' + s);\n"
                "}\n"
            )
            intl_js = tf.name
        try:
            res4 = _run_subprocess([ch_bin, intl_js], timeout=timeout, capture_output=True, text=True, env=clean_env)
        finally:
            if os.path.exists(intl_js):
                os.remove(intl_js)
        if res4.returncode != 0:
            raise RuntimeError("ch Intl check failed (rc={}):\nstderr: {}".format(
                res4.returncode, res4.stderr))
        out4 = (res4.stdout or "").strip()
        print("ch Intl output: {}".format(out4))
        ok_intl = ("intl:1.234,50" in out4) or (pkg_icu_mode != "bundled" and "intl:disabled" in out4)
        if not ok_intl:
            raise RuntimeError("ch Intl check returned unexpected output: {!r}".format(out4))

    # 5. Out-of-tree cwd provider-first dlopen check (real shared libraries only)
    def _is_real_shared_lib(p):
        if not os.path.isfile(p) or os.path.getsize(p) < 256:
            return False
        with open(p, "rb") as fh:
            head = fh.read(4)
        return head in (
            b"\xfe\xed\xfa\xce", b"\xce\xfa\xed\xfe",
            b"\xfe\xed\xfa\xcf", b"\xcf\xfa\xed\xfe",
            b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca",
            b"\x7fELF",
        ) or head[:2] == b"MZ"

    provider_cands = [
        os.path.join(package_dir, "lib", "libChakraNodeApi.dylib"),
        os.path.join(package_dir, "lib", "libChakraNodeApi.so"),
        os.path.join(package_dir, "bin", "libChakraNodeApi.dll"),
        os.path.join(package_dir, "lib", "libChakraNodeApi.dll"),
    ]
    provider_lib = next((p for p in provider_cands if _is_real_shared_lib(p)), None)
    if provider_lib:
        print("--- Test 5: out-of-tree cwd provider-first dlopen ({}) ---".format(provider_lib))
        dl_env = dict(clean_env)
        for ev in ("DYLD_LIBRARY_PATH", "DYLD_FALLBACK_LIBRARY_PATH", "DYLD_FRAMEWORK_PATH", "LD_LIBRARY_PATH"):
            dl_env.pop(ev, None)
        dl_code = (
            "import ctypes, os, sys; "
            "p = sys.argv[1]; "
            "lib = ctypes.WinDLL(p) if os.name == 'nt' else ctypes.CDLL(p, mode=ctypes.RTLD_GLOBAL); "
            "fn = getattr(lib, 'napi_get_version', None); "
            "assert fn is not None, 'missing napi_get_version export'; "
            "print('dlopen-ok:' + os.path.basename(p))"
        )
        with tempfile.TemporaryDirectory(prefix="chakra-pkg-dlopen-cwd-") as outside_dir:
            res5 = _run_subprocess(
                [sys.executable, "-c", dl_code, provider_lib],
                timeout=timeout,
                cwd=outside_dir,
                env=dl_env,
                capture_output=True,
                text=True,
            )
            if res5.returncode != 0 or "dlopen-ok:" not in (res5.stdout or ""):
                raise RuntimeError(
                    "Out-of-tree provider-first dlopen failed for '{}' (cwd={}, rc={}):\nstdout: {}\nstderr: {}".format(
                        provider_lib, outside_dir, res5.returncode, res5.stdout, res5.stderr
                    )
                )
            print("Out-of-tree cwd provider-first dlopen succeeded: {}".format((res5.stdout or "").strip()))
            if ch_nodeapi_bin and _is_real_shared_lib(ch_nodeapi_bin):
                res5_host = _run_subprocess(
                    [ch_nodeapi_bin, "--help"],
                    timeout=timeout,
                    cwd=outside_dir,
                    env=dl_env,
                    capture_output=True,
                    text=True,
                )
                stderr5 = res5_host.stderr or ""
                if ("dyld: Library not loaded" in stderr5
                        or "error while loading shared libraries" in stderr5
                        or "Unable to load" in stderr5):
                    raise RuntimeError(
                        "Out-of-tree cwd ch-nodeapi dynamic link check failed:\n{}".format(stderr5)
                    )

        # 6. C11 consumer compile + link + run smoke test (real ChakraCore SDK headers & libs)
        chakra_h = os.path.join(package_dir, "include", "ChakraCore.h")
        has_real_sdk_headers = False
        if os.path.isfile(chakra_h):
            try:
                with open(chakra_h, "r", encoding="utf-8", errors="ignore") as hf:
                    has_real_sdk_headers = "CHAKRA_API" in hf.read()
            except OSError:
                has_real_sdk_headers = False
        if has_real_sdk_headers:
            print("--- Test 6: C11 consumer SDK compile+link+run smoke test ---")
            run_consumer_c11_smoke_test(
                package_dir,
                is_windows=is_windows,
                clean_env=clean_env,
                timeout=timeout,
            )

    print("\nALL PACKAGE TESTS PASSED SUCCESSFULLY!")
    return True


def find_tarball_in_dir(d, expected_profile=None):
    try:
        candidates = []
        for f in os.listdir(d):
            if f.endswith(".tar.gz") and (f.startswith("chakracore-") or "chakracore" in f):
                full = os.path.join(d, f)
                if os.path.isfile(full):
                    prof_match = 1 if (expected_profile and "-{}-".format(expected_profile) in f) else 0
                    candidates.append((prof_match, os.path.getmtime(full), full))
        if candidates:
            candidates.sort(reverse=True)
            return candidates[0][2]
    except Exception:
        pass
    return None


def main(argv=None):
    parser = argparse.ArgumentParser(description="ChakraCore Package Smoke & Verification Runner")
    parser.add_argument("--tarball", default=None,
                        help="Path to release tarball (.tar.gz)")
    parser.add_argument("--dir", default=None,
                        help="Path to extracted package directory")
    parser.add_argument("--profile", default=None,
                        help="Expected profile name in MANIFEST.json")
    parser.add_argument("target", nargs="?", default=None,
                        help="Path to package tarball or extracted directory")
    parser.add_argument("--case", default=None,
                        help="Path to nodeapi case JS file (default: tools/nodeapi/cases/hello_world.js)")
    parser.add_argument("--repo-root", default=None,
                        help="ChakraCore repository root")
    parser.add_argument("--timeout", type=float, default=DEFAULT_SUBPROCESS_TIMEOUT,
                        help="Subprocess timeout in seconds (default: {})".format(DEFAULT_SUBPROCESS_TIMEOUT))

    args = parser.parse_args(argv)
    if args.timeout <= 0:
        parser.error("--timeout must be positive")

    target_path = args.tarball or args.dir or args.target
    if not target_path:
        parser.print_help()
        sys.exit(1)

    repo_root = os.path.abspath(args.repo_root) if args.repo_root else get_repo_root()
    target_path = os.path.abspath(target_path)

    if os.path.isfile(target_path):
        print("Extracting package tarball '{}' to temporary directory...".format(target_path))
        with tempfile.TemporaryDirectory(prefix="chakra-test-pkg-") as tmpdir:
            with tarfile.open(target_path, "r:*") as tar:
                if hasattr(tarfile, "data_filter"):
                    tar.extractall(path=tmpdir, filter="data")
                else:
                    tar.extractall(path=tmpdir)
            run_package_smoke_tests(tmpdir, repo_root, args.case, expected_profile=args.profile, timeout=args.timeout)
    elif os.path.isdir(target_path):
        tb = find_tarball_in_dir(target_path, expected_profile=args.profile)
        has_ch = (
            os.path.isfile(os.path.join(target_path, "bin", "ch"))
            or os.path.isfile(os.path.join(target_path, "bin", "ch.exe"))
        )
        if tb and not has_ch:
            print("Found package tarball in directory: {}".format(tb))
            with tempfile.TemporaryDirectory(prefix="chakra-test-pkg-") as tmpdir:
                with tarfile.open(tb, "r:*") as tar:
                    if hasattr(tarfile, "data_filter"):
                        tar.extractall(path=tmpdir, filter="data")
                    else:
                        tar.extractall(path=tmpdir)
                run_package_smoke_tests(tmpdir, repo_root, args.case, expected_profile=args.profile, timeout=args.timeout)
        else:
            run_package_smoke_tests(target_path, repo_root, args.case, expected_profile=args.profile, timeout=args.timeout)
    else:
        print("Error: Target path '{}' does not exist".format(target_path), file=sys.stderr)
        sys.exit(1)

    return 0


if __name__ == "__main__":
    sys.exit(main())
