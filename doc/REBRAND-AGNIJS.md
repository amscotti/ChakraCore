# AgniJS `0.1.0` Rebrand Guide

This document records the complete rename from the pre-rebrand `ChakraCore`
names to **AgniJS `0.1.0`** on branch `rebrand/agnijs` (branched from
`modernize/baseline` @ `f17d2f690`, PR #4).

> **Independence & License Notice:** AgniJS is an independent, modernized
> ES2025/ES2026 + WebAssembly 2.0 JavaScript JIT engine forked from the retired
> Microsoft ChakraCore project. It is **not affiliated with or endorsed by
> Microsoft**. All original MIT License terms and copyright attributions
> (`Copyright (c) Microsoft Corporation`, `Copyright (c) ChakraCore Project
> Contributors`) are preserved verbatim in [LICENSE.txt](../LICENSE.txt),
> [THIRD-PARTY-NOTICES.txt](../THIRD-PARTY-NOTICES.txt), and per-file headers.

## 1. Why the Rebrand Happened

1. **Clear independence from Microsoft:** Upstream ChakraCore 1.11 has been
   retired since March 2021. After extensive ES2025/ES2026, ECMA-402, `Temporal`,
   WebAssembly 2.0, Zig build/codec, Node-API v10, and 3-OS certification work,
   keeping the `ChakraCore` / `ch` brand risked implying Microsoft affiliation
   or binary compatibility with the retired 1.11 line.
2. **Clean pre-1.0 SemVer start (`0.1.0`):** Starting at `0.1.0` locks down a
   clean, consistent public header, macro, library, CLI, and SDK contract
   *before* downstream runtimes (such as Hearth and Kiln) take hard package
   dependencies on it.
3. **Minimal, low-risk ABI surface:** Public JsRT function names (`Js*`) and
   standard Node-API exports (`napi_*`, `node_api_*`) stay unchanged, keeping
   the rebrand mechanical and preserving full functional parity with the
   certified `f17d2f690` baseline.

## 2. Old -> New Mapping Table

### 2.1 Project Identity & Versioning

| Item | Old (`ChakraCore`) | New (`AgniJS 0.1.0`) |
|---|---|---|
| Project / Brand | `ChakraCore` | `AgniJS` |
| Version | `1.13.0` (`1.13.0.0`) | `0.1.0` (`0.1.0.0`) |
| Version macros (`AgniJSVersion.h`) | `CHAKRA_CORE_MAJOR_VERSION=1`, `MINOR=13`, `PATCH=0`, `CHAKRA_VERSION_RELEASE=1` | `AGNI_MAJOR_VERSION=0`, `AGNI_MINOR_VERSION=1`, `AGNI_PATCH_VERSION=0`, `AGNI_VERSION_RELEASE=1`, `AGNI_VERSION_PRERELEASE=0` |
| Build macro | `_CHAKRACOREBUILD` | `_AGNIJSBUILD` |
| Bytecode cache GUID | pre-rebrand GUID | fresh GUID in `lib/Runtime/ByteCode/ByteCodeCacheReleaseFileVersion.h` |

### 2.2 Public JsRT, Version, and Internal ICU Headers

| Old Path | New Path |
|---|---|
| `lib/Jsrt/ChakraCore.h` | `lib/Jsrt/AgniJS.h` |
| `lib/Jsrt/ChakraCommon.h` | `lib/Jsrt/AgniCommon.h` |
| `lib/Jsrt/ChakraCommonWindows.h` | `lib/Jsrt/AgniCommonWindows.h` |
| `lib/Jsrt/ChakraCoreWindows.h` | `lib/Jsrt/AgniJSWindows.h` |
| `lib/Jsrt/ChakraDebug.h` | `lib/Jsrt/AgniDebug.h` |
| `lib/Common/ChakraCoreVersion.h` | `lib/Common/AgniJSVersion.h` |
| `lib/Runtime/PlatformAgnostic/ChakraICU.h` (internal) | `lib/Runtime/PlatformAgnostic/AgniICU.h` (internal) |

### 2.3 Public Macros & Internal Loader Hook Symbol

| Old | New |
|---|---|
| `CHAKRA_API` | `AGNI_API` |
| `CHAKRA_CALLBACK` | `AGNI_CALLBACK` |
| `_CHAKRACOREBUILD` | `_AGNIJSBUILD` |
| `OnChakraCoreLoadedEntry` (internal loader hook) | `OnAgniJSLoadedEntry` |

### 2.4 Node-API Host Header, Macros, Env Var & C API

| Old | New |
|---|---|
| `include/nodeapi/chakra_nodeapi_host.h` | `include/nodeapi/agni_nodeapi_host.h` |
| `CHAKRA_NODEAPI_HOST_H_` | `AGNI_NODEAPI_HOST_H_` |
| `CHAKRA_NODEAPI_HOST_ABI_VERSION` | `AGNI_NODEAPI_HOST_ABI_VERSION` |
| `CHAKRA_NODEAPI_HOST_EXPORT` | `AGNI_NODEAPI_HOST_EXPORT` |
| `CHAKRA_NODEAPI_BUILDING_PROVIDER` | `AGNI_NODEAPI_BUILDING_PROVIDER` |
| `CHAKRA_NODEAPI_HOST` (env var) | `AGNI_NODEAPI_HOST` |
| `chakra_nodeapi_*` (types, functions, structs) | `agni_nodeapi_*` |

### 2.5 Directories, Source Entry Points & Gate Scripts

| Old Path | New Path |
|---|---|
| `bin/ChakraCore/` | `bin/AgniJS/` (with `AgniJS.def` declaring `LIBRARY agnijs`) |
| `bin/ch/` | `bin/agni/` |
| `tools/nodeapi/ch-nodeapi.cpp` | `tools/nodeapi/agni-nodeapi.cpp` |
| `tools/build/check_chakracore_exports.py` | `tools/build/check_agnijs_exports.py` |
| `tools/build/linux_exports_ch.txt` | `tools/build/linux_exports_agni.txt` |

### 2.6 CLI Binaries & Version Banners (lowercase)

| Old | New |
|---|---|
| `ch` (`ch.exe`) | `agni` (`agni.exe`) |
| `ch version 1.13.0.0` | `agni version 0.1.0.0` (`agni.exe version 0.1.0.0`) |
| `ch-nodeapi` (`ch-nodeapi.exe`) | `agni-nodeapi` (`agni-nodeapi.exe`) |

### 2.7 Library Filenames (Option B -- Unix lowercase)

| Artifact | Old | New |
|---|---|---|
| macOS shared engine | `libChakraCore.dylib` | `libagnijs.dylib` (`@rpath/libagnijs.dylib`); versioned `libagnijs.0.1.0.dylib` with symlinks `libagnijs.dylib -> libagnijs.0.dylib -> libagnijs.0.1.0.dylib` |
| Linux shared engine | `libChakraCore.so` | `libagnijs.so` (SONAME `libagnijs.so`) |
| Windows shared engine | `ChakraCore.dll` + `ChakraCore.lib` | `agnijs.dll` + `agnijs.lib` |
| Static engine (macOS / Linux) | `libChakraCoreStatic.a` | `libagnijs_static.a` |
| Static engine (Windows) | `ChakraCoreStatic.lib` | `agnijs_static.lib` |
| Node-API provider (shared) | `libChakraNodeApi.{dylib,so,dll}` + `.lib` | `libagni_nodeapi.{dylib,so,dll}` + `libagni_nodeapi.lib` |
| Node-API provider (static) | `libChakraNodeApi.a` | `libagni_nodeapi.a` |
| Node-API stub provider | `libChakraNodeApiStub.{dylib,so,dll}` | `libagni_nodeapi_stub.{dylib,so,dll}` |

### 2.8 SDK Metadata, Packaging & Zig Build Steps

| Surface | Old | New |
|---|---|---|
| `build.zig.zon` | `.chakracore`, `"1.13.0"` | `.agnijs`, `"0.1.0"` |
| `pkg-config` (JsRT) | `lib/pkgconfig/chakracore.pc` (`-lChakraCore`) | `lib/pkgconfig/agnijs.pc` (`-lagnijs`) |
| `pkg-config` (Node-API) | `lib/pkgconfig/chakracore-nodeapi.pc` (`-lChakraNodeApi`) | `lib/pkgconfig/agnijs-nodeapi.pc` (`-lagni_nodeapi`) |
| CMake config & targets | `lib/cmake/ChakraCore/ChakraCoreConfig.cmake` (`ChakraCore::ChakraCore`, `ChakraCore::NodeApi`) | `lib/cmake/AgniJS/AgniJSConfig.cmake` (`AgniJS::AgniJS`, `AgniJS::NodeApi`) |
| Release tarballs | `chakracore-1.13.0-<profile>-<os>-<arch>.tar.gz` | `agnijs-0.1.0-<profile>-<os>-<arch>.tar.gz` |
| Zig steps | `libChakraNodeApi`, `ch-nodeapi`, `check-exports` | `libagni_nodeapi`, `agni-nodeapi`, `check-agnijs-exports` |

## 3. Intentionally Kept Unchanged

The following items are **deliberately unchanged** by the AgniJS `0.1.0` rebrand:

1. **Public JsRT C functions:** All `Js*` entry points (`JsCreateRuntime`,
   `JsRun`, `JsDiag*`, `JsTTD*`, etc.) and enums keep their exact names and ABI.
2. **Standard Node-API headers & exports:** `js_native_api.h`,
   `js_native_api_types.h`, `node_api.h`, `node_api_types.h`, and all `napi_*`
   / `node_api_*` exported symbols remain unchanged.
3. **MIT License & copyright attributions:** `LICENSE.txt`,
   `THIRD-PARTY-NOTICES.txt`, `lib/wabt/LICENSE`, and per-file MIT copyright
   headers preserving `Microsoft Corporation` and `ChakraCore Project
   Contributors` are untouched.
4. **Historical evidence logs & dated receipts:** Immutable receipts such as
   [b4-linux-run.md](b4-linux-run.md), [b6-windows-run.md](b6-windows-run.md),
   `doc/evidence/*`, and dated milestone entries in
   [open-cards.md](open-cards.md), [modernization-plan.md](modernization-plan.md),
   [vision-and-roadmap.md](vision-and-roadmap.md), [build.md](build.md), and
   [current-state.md](current-state.md) retain the pre-rebrand `ChakraCore` /
   `ch` / `1.13.0` names as recorded at the time.
5. **Legacy upstream build files:** CMake/MSBuild files retained solely for
   historical upstream comparison are not part of the AgniJS `0.1.0` Zig build
   contract.

## 4. Validation Checklist

Run these checks sequentially (never run concurrent `zig build` invocations)
before promoting `rebrand/agnijs` and cutting `v0.1.0`:

- [ ] **Residual reference audit:** `git grep` across active code, headers,
      build scripts, gates, packaging, workflows, and `README.md` for
      `ChakraCore.h`, `ChakraCommon.h`, `ChakraCommonWindows.h`,
      `ChakraCoreWindows.h`, `ChakraDebug.h`, `ChakraCoreVersion.h`,
      `ChakraICU.h`, `chakra_nodeapi`, `CHAKRA_NODEAPI`, `CHAKRA_API`,
      `CHAKRA_CALLBACK`, `_CHAKRACOREBUILD`, `CHAKRA_CORE_`,
      `CHAKRA_VERSION_RELEASE`, `libChakraCore`, `libChakraNodeApi`,
      `ChakraCore.dll`, `ChakraCore.lib`, `chakracore.pc`,
      `chakracore-nodeapi.pc`, `ChakraCoreConfig`, `ch-nodeapi`,
      `OnChakraCoreLoadedEntry`, `bin/ChakraCore`, and `bin/ch/`.
- [ ] **MIT & legal verification:** Confirm `LICENSE.txt`,
      `THIRD-PARTY-NOTICES.txt`, `lib/wabt/LICENSE`, and per-file copyright
      headers are intact.
- [ ] **Style, YAML & unit tests:** Parse `.github/workflows/zig-{macos,linux,windows}.yml`,
      run `check_style_portable.py --self-test`, `check_ascii.sh`,
      `check_tabs.sh`, `check_eol.sh`, `check_copyright.sh`, `git diff --check`,
      `test_build_tools.py`, `test_package_tools.py`, `test_bench_tools.py`,
      `tools/test262/{test_run,test_edition_policy}.py`,
      `zig test tools/linux-gate-tests.zig`,
      `zig test tools/windows-gate-tests.zig`, and
      `zig test lib/ZigCodec/zig_codec.zig`.
- [ ] **macOS ARM64 build & gates:**
  - `zig build && zig build check && zig build check-selftest` (confirm
    `zig-out/bin/agni --version` prints `agni version 0.1.0.0`,
    `check-agnijs-exports` passes with `0` leaked, `verify-bytecode`,
    `check-metadata`, `check-native` pass).
  - `zig build -Dprofile=jit -Dwasm=true && zig build -Dprofile=jit -Dwasm=true check-smoke check-jit check-native check-metadata check-gcstress check-fulljit`.
  - `zig build -Dprofile=debug-static && zig build -Dprofile=debug-static check-native`.
- [ ] **Node-API provider & matrices:**
  - `zig build libagni_nodeapi agni-nodeapi check-nodeapi` (on `test` and `jit`).
  - `SKIP_BUILD=1 bash tools/nodeapi/run_probe.sh` and `test/nodeapi/probes/run_*.sh`.
  - `AGNI_NODEAPI_HOST="$PWD/zig-out/bin/agni-nodeapi" python3 test/nodeapi/run_matrix.py --suite all --host agni-nodeapi`.
- [ ] **Packaging & C11 SDK consumer smoke:**
  - `zig build -Dprofile=release-shared check-package` (verify
    `agnijs-0.1.0-release-shared-darwin-arm64.tar.gz`, `MANIFEST.json`,
    relocatable `agnijs.pc` / `agnijs-nodeapi.pc` / `AgniJSConfig.cmake`, and
    Test 6 strict-C11 out-of-tree consumer compile+link+run).
- [ ] **Hosted CI green on all 3 OSes:** `zig-macos.yml`, `zig-linux.yml`, and
      `zig-windows.yml` (including `-Dicu={windows,none}` on Windows).

## 5. GitHub Repository Rename & `v0.1.0` Release Cutover

1. Merge `rebrand/agnijs` into the default branch (`modernize/baseline` or
   `master`) only after all validation gates and hosted 3-OS CI pass.
2. Rename the GitHub repository to `AgniJS` (GitHub keeps automatic redirects
   from the old URL, though updating local remotes and CI badges is recommended).
3. Update repository description to match the tagline:
   *"An independent, modernized ES2025/ES2026 + WebAssembly 2.0 JavaScript JIT engine forked from the retired Microsoft ChakraCore project. Not affiliated with or endorsed by Microsoft."*
4. Create and push the annotated release tag `v0.1.0` on the merged commit.
5. Publish the GitHub `v0.1.0` release with:
   - Deterministic `agnijs-0.1.0-<profile>-<os>-<arch>.tar.gz` archives and
     SHA-256 checksums for macOS ARM64, Linux x86_64, and Windows x64.
   - Explicit non-affiliation notice and MIT attribution to Microsoft Corporation
     and ChakraCore Project Contributors.
   - Link to this document (`doc/REBRAND-AGNIJS.md`) as the migration guide.
6. Update downstream runtimes (Hearth, Kiln, and any other consumers) to fetch
   `.agnijs` `0.1.0`, include `<AgniJS.h>` / `<agni_nodeapi_host.h>`, and link
   `-lagnijs` / `-lagni_nodeapi` (or `AgniJS::AgniJS` / `AgniJS::NodeApi`).
