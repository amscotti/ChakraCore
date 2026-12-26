<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/agnijs-banner-dark.png">
    <source media="(prefers-color-scheme: light)" srcset="assets/agnijs-banner-light.png">
    <img alt="AgniJS" src="assets/agnijs-banner-dark.png" width="600">
  </picture>
</p>

<p align="center">
  <a href="LICENSE.txt"><img alt="Licensed under the MIT License" src="https://img.shields.io/badge/License-MIT-blue.svg"></a>
  <a href="doc/REBRAND-AGNIJS.md"><img alt="Version 0.1.0" src="https://img.shields.io/badge/Version-0.1.0-orange.svg"></a>
</p>

**AgniJS** is an independent, modernized ES2025/ES2026 + WebAssembly 2.0
JavaScript JIT engine continued from the retired Microsoft ChakraCore project.
Not affiliated with or endorsed by Microsoft.

Run scripts with the `agni` command-line host, embed the engine through its
flat JsRT C API (`AgniJS.h`), or load native addons through the separate
Node-API v10 provider (`libagni_nodeapi` / `agni_nodeapi_host.h`). The engine
does not include a browser DOM or a Node.js runtime.

[Why AgniJS?](#why-agnijs) | [Modernization](#what-changed-in-modernization) | [Target space](#target-space-the-embeddable-jit-sweet-spot) | [Status](#status-and-3-os-certification-010) | [Build and test](#build-and-test) | [Embedding](#using-agnijs) | [Node-API](#node-api-provider-libagni_nodeapi) | [Documentation](doc/README.md)

## Why AgniJS?

### The Name

**Agni** is the Sanskrit word for *fire*, *spark*, and *ignition*. It pays
homage to the Sanskrit origin of *Chakra* while establishing an unmistakable,
independent identity for this engine.

Fire describes the engine's role cleanly: AgniJS is the execution core -- the
parser, multi-tier JIT compiler, concurrent garbage collector, and standard
library -- that powers whatever host or runtime wraps it. Because the engine
stays focused on JavaScript and WebAssembly execution, downstream runtimes
that supply an event loop, I/O, and host APIs remain free to adopt their own
separate names while AgniJS sits at the center.

### A Continuation of ChakraCore

Microsoft retired upstream ChakraCore 1.11 after March 2021. AgniJS is an
independent continuation built on that MIT-licensed foundation -- preserving
its multi-tier JIT architecture, concurrent Recycler garbage collector, and
flat JsRT C API -- while bringing the language, WebAssembly, tooling, and
platform support up to modern standards.

- **Independent project:** Not affiliated with, sponsored by, or endorsed by
  Microsoft. All original `Copyright (c) Microsoft Corporation` and
  `Copyright (c) ChakraCore Project Contributors` notices are preserved under
  the MIT License.
- **Why `0.1.0`:** AgniJS starts a fresh pre-1.0 SemVer line and renames its
  public headers (`AgniJS.h`, `agni_nodeapi_host.h`), libraries (`libagnijs`,
  `libagni_nodeapi`), CLI tools (`agni`, `agni-nodeapi`), and SDK metadata
  (`agnijs.pc`, `AgniJSConfig.cmake`, `build.zig.zon`) *before* downstream
  software takes hard package dependencies on the API surface. Existing JsRT
  function names (`Js*`) and standard Node-API exports (`napi_*`,
  `node_api_*`) stay unchanged.

See [doc/REBRAND-AGNIJS.md](doc/REBRAND-AGNIJS.md) for the complete old-to-new
mapping table and [Upstream Lineage](#upstream-lineage) below.

## What Changed in Modernization

From upstream ChakraCore 1.11 to AgniJS `0.1.0`, the major engineering leaps
cover language conformance, native internationalization and time, WebAssembly
2.0, ARM64 performance, build simplicity, and embedding hygiene:

- **Modern JavaScript (ES2025 / ES2026):** **99.82%** broad (`92,975 / 93,141`)
  and **99.80%** ES2025 (`80,386 / 80,544`) Test262 conformance on macOS ARM64,
  with **8,752 / 8,752 (`0` suspects)** negative-phase audit across all three
  OSes. Adds Explicit Resource Management (`using` / `await using`,
  `DisposableStack`, `AsyncDisposableStack`, `SuppressedError`), Stage 3
  Decorators + `Symbol.metadata` + `accessor`, `ShadowRealm`, `import defer`,
  `import source` / `%AbstractModuleSource%`, `import` `text`/`bytes` modules,
  `Error.prototype.stack` / `Error.captureStackTrace`, Iterator Helpers and
  ES2026 combinators (`Iterator.concat`, `zip`/`zipKeyed`, `chunks`/`windows`,
  `Promise.allKeyed`/`allSettledKeyed`), `Array.fromAsync`, `Math.sumPrecise`,
  `Map`/`WeakMap` `getOrInsert*`, `JSON.rawJSON` / reviver `context.source`,
  `Float16Array`, and `Uint8Array` Base64/hex conversions.
- **Native `Intl` (ECMA-402) and `Temporal`:** Retired legacy self-hosted
  `Intl.js` constructors in favor of native C++ over C ICU4C APIs (**99.67%**
  `intl402` on ICU 79.1), adding `Intl.{Locale,ListFormat,RelativeTimeFormat,DisplayNames,Segmenter,DurationFormat,supportedValuesOf}`
  and full native ES2026 `Temporal` (`9,210 / 9,210` `built-ins/Temporal`).
  Non-`INTL_ICU` Windows builds (`-Dicu=windows`, `-Dicu=none`) also support
  RegExp Unicode property escapes cleanly.
- **WebAssembly 2.0 + WASM JIT:** Extended constants, bulk memory, multi-value
  returns, BigInt/i64 integration, fixed-width SIMD, reference types, and tail
  calls (`407/407` interpreter, `280/407` JIT-eligible passing on ARM64).
- **Apple Silicon ARM64 JIT and Performance:** Native 3-tier ARM64 JIT
  alongside the x64 JIT, ARM64 software write-barrier and bailout fixes,
  freestanding Dragonbox double-to-`char16` formatting, `__uint128_t` BigInt
  Karatsuba, NEON/SSE2 string and codec SIMD, and `Array`/`TypedArray`/`Map`/`Set`/`Object`/`Promise`
  fast paths (`-30.7%` geometric mean across `172` micro-ops vs pre-rebrand
  baseline; `1.3336x` geomean vs Node `v26.5.0` across `190` micro-ops with
  `60/190 <= Node`).
- **Unified Zig `0.17.0` Build and ZigCodec:** A single hermetic `zig build`
  front end owns macOS ARM64, Linux x86_64, and Windows x64 builds, tests,
  sanitizers, and packaging (removing the `midl.exe` and `mc.exe` dependency
  on Windows). [ZigCodec](lib/ZigCodec/zig_codec.zig) provides freestanding
  C-ABI codecs for binary64 parsing, Base64/hex, UTF-8/CESU-8, and URI
  conversion.
- **Embedding, Node-API v10, and SDK Packaging:** Modernized JsRT
  (`AgniJS.h`) with BigInt, synthetic modules, promise hooks,
  continuation-preserved embedder data, CPU profiling, and heap snapshots under
  `-fvisibility=hidden` (`288` exports, `273` `_Js*`, `0` leaked); standalone
  Node-API v10 provider (`libagni_nodeapi`, `168` exports, zero `v8.h` shims);
  and relocatable SDK packages (`agnijs.pc`, `agnijs-nodeapi.pc`,
  `lib/cmake/AgniJS/AgniJSConfig.cmake`, `build.zig.zon`).
- **Quality and 3-OS Certification:** ASan/UBSan sanitizer suites (`37/37`
  clean on macOS and Linux), multi-pass security and memory-safety audits, and
  3-OS validation across macOS ARM64, Ubuntu 24.04 x86_64, and Windows Server
  2022 x64 (including PR #5 `rebrand/agnijs` at `9d33b841c`).

## Target Space: The Embeddable JIT Sweet Spot

JavaScript engines tend to sit at two extremes:

- **Lightweight interpreter-only engines** (`QuickJS-NG`, `Boa`,
  `JerryScript`, `MuJS`) are compact and easy to embed, but pay an interpreter
  tax on compute-heavy JavaScript and WebAssembly.
- **Heavyweight browser engines** (`V8`, `JavaScriptCore`, `SpiderMonkey`)
  lead peak throughput, but ship in multi-tens-of-megabyte binaries, require
  heavy multi-step build toolchains, and expose large, rapidly shifting C++
  APIs.

AgniJS targets the middle ground -- **the embeddable JIT sweet spot**:
compact artifacts (`~5.5 MB` with external ICU or `~18.5 MB` self-contained
tarball), fast hermetic `zig build` compilation, a 3-tier JIT with concurrent
GC, and two stable flat C ABIs (`AgniJS.h` and `libagni_nodeapi`).

### Intended Use Cases

- **Embedded scripting** in C, C++, Zig, or Rust applications, developer tools,
  games, and plugin hosts that need real JIT and WASM performance without
  dragging in a browser engine.
- **Custom standalone JS runtimes** where the host owns the event loop, I/O,
  module loader, scheduling, and security boundary.
- **Hosting Node-API native addons** (`.node` / `node-addon-api`) directly
  through `libagni_nodeapi` with zero `v8.h` compatibility shims.

### Explicit Non-Goals

- **No browser DOM** or web-platform APIs.
- **Not a drop-in Node.js runtime** on its own (no `require`, `process`,
  timers, Node built-ins, `node` executable, or npm).
- **No `v8.h` compatibility shim** and no fork of upstream `nodejs/node`.
- **No full C++-to-Zig rewrite** of the core engine (parser, JIT tiers, and
  Recycler GC stay C++; Zig owns the build system, host tooling, and narrow
  C-ABI codec leaves).

See the [vision and roadmap](doc/vision-and-roadmap.md) and
[modernization plan](doc/modernization-plan.md#active-next-up-execution-queue-modernizebaseline)
for strategy and the execution queue, and [doc/open-cards.md](doc/open-cards.md)
for milestones, test results, and outstanding work.

## Status and 3-OS Certification (`0.1.0`)

PR #5 (`rebrand/agnijs` @ `9d33b841c`) passed Linux CI (`9/9`), Windows CI
(`8/8`), independent Linux and Windows cloud validation with zero fixes needed,
and full local macOS ARM64 PR + nightly gates (hosted `macos-26` CI runner
capacity was unavailable at merge time).

### Verified 3-OS Baseline Tallies (pre-rebrand base `f17d2f690`, PR #4)

Natively certified across macOS ARM64, Ubuntu 24.04 x86_64, and Windows Server
2022 x64 on `041a161be` (Test262 `2e0a5676`, Zig `0.17.0`, Node `v26.5.0`),
followed by PR #2 (`820bf54c9`), PR #3 (`c48b65c02`), Phases A-D + 5-track
audit remediation (`605cbce89`), and PR #4 (`f17d2f690`):

| Host | Test262 Broad | ES2025 | `intl402` | Regression / FullJit / WASM | Node-API & Extras |
|---|---|---|---|---|---|
| **macOS ARM64** (ICU 79.1) | **92,975 / 93,141 (99.82%)** | **80,386 / 80,544 (99.80%)** | **6,742 / 6,764 (99.67%)** | B1 14/14, FullJit `1,024/0`, WASM `407/407`, ASan/UBSan `37/37` | `168` exports, `22/22` probes, matrix `43/27/0`, `Atomics` `--jobs 1` `352/352`, JIT bench `65/65` |
| **Linux x86_64** (glibc 2.39, ICU 74.2) | **92,741 / 93,141 (99.57%)** | **80,152 / 80,544 (99.51%)** | 6,534 / 6,764 (96.60%) | `3,082/0` interp, `2,531/0` dynapogo, FullJit `707/0`, WASM `407/407`, ASan/UBSan `37/37` | `168/168` exports, `22/22` probes, pkg `6/6`, JIT bench `65/65`, interp `62/65` |
| **Windows Server 2022 x64** (ICU 79.1) | **92,936 / 93,141 (99.78%)** | **80,349 / 80,544 (99.76%)** | **6,742 / 6,764 (99.67%)** | `3,080/0` interp, `2,526/0` dynapogo, FullJit `706/706`, WASM `407/407` | `168/168` exports, perf smoke `8/8`, JIT bench `65/65`, interp `62/65` |

- Negative-phase audit passed **8,752 / 8,752 (`0` suspects)** on all three hosts.
- **PR #2 (`820bf54c9`)** and **PR #3 (`c48b65c02`)** closed all 6 surfaced certification gaps: Linux TSan `zig_codec.o` relocation, Windows `-Dicu={windows,none}` builds, `Atomics` monotonic wait precision, unmodified Test262 CRLF/UTF-8, Windows Node-API matrices, and Windows bench stubs.
- **PR #4 (`f17d2f690`)** fixed non-`INTL_ICU` RegExp Unicode property escapes (exact `Any`/`ASCII` for `-Dicu=none`, inbox `uset_*` UCD properties for `-Dicu=windows`), restored Windows CI setup (`unzip`) and WinRT/WinGlob Intl initialization, restored Node-API finalizer drain on `allowPending` APIs (except exception queries), allowed concurrent GC completion in `JsDiagTakeHeapSnapshot` and `JsDiagStopCpuProfiler`, serialized macOS PR CI jobs, and removed the legacy CLA workflow.
- **Historical receipts:** Detailed dated logs retain their pre-rebrand `ChakraCore` / `ch` names as recorded at the time; see [doc/open-cards.md sec. 39-41](doc/open-cards.md#39-3-os-native-certification-pr-2-review--pr-3-cert-gap-closeout-2026-12-20-to-2026-12-23), [doc/b4-linux-run.md](doc/b4-linux-run.md), and [doc/b6-windows-run.md](doc/b6-windows-run.md).

### Prior Performance and Conformance Highlights (macOS ARM64)

- Wave 10 full Test262 (`out/jit/bin/agni`, historically `ch`): `92,974 / 93,141` (**99.82%** broad), `80,379 / 80,544` (**99.80%** ES2025), `--intl402` `99,724 / 99,905` (**99.82%**; `intl402` slice `6,742 / 6,764` `99.67%`, ES2025 `2,550 / 2,552` `99.92%`, `0` genuine engine defects). Wave 12 focused Test262: **441/0**.
- Regression & exports (pre-rebrand `d3393ca36`): `2,242` `test`, `2,294` `debug-static`, `1,024` FullJIT (`jit -Dwasm=true --all-jit-suites`; `707` default pin, `726` `jit-debug`), `168` Node-API symbols, `288` shared library exports (`273` `_Js*`, `0` leaked under `-fvisibility=hidden`), and `37/37` ASan/UBSan legs.
- `release-jit` vs Node `v26.5.0`: Wave 10 190-op micro geomean **1.3336x** (`50_array` **0.9429x**, `60/190 <= Node`, `102/190 <= 1.5x Node`); macro suites SunSpider `152.0 ms` (`0.752x`), Kraken `937.0 ms` (`0.496x`), Octane `643,553` (`0.507x`), JetStream `3,395.0` (`0.428x`).
- Five-pair interleaved microbenchmarks vs pre-rebrand `989480b1a` measured `-30.7%` geometric mean across `172` ops and `-39.4%` across `18` number-formatting ops (e.g. `-44.3%` integer `join`, `-94.0%` `Int32Array.slice`, `-82.7%` `toFixed(2)`). See [doc/performance-updates.md](doc/performance-updates.md#integrated-results).

## Naming and Public Surface (`0.1.0`)

| Surface | AgniJS `0.1.0` |
|---|---|
| Public JsRT & version headers | `AgniJS.h`, `AgniCommon.h`, `AgniCommonWindows.h`, `AgniJSWindows.h`, `AgniDebug.h`, `AgniJSVersion.h` |
| Public macros | `AGNI_API`, `AGNI_CALLBACK`, `_AGNIJSBUILD`, `AGNI_MAJOR_VERSION=0`, `AGNI_MINOR_VERSION=1`, `AGNI_PATCH_VERSION=0` |
| JsRT C functions | Unchanged (`JsCreateRuntime`, `JsRun`, `JsDiag*`, `JsTTD*`, all `Js*`) |
| Node-API host header & C API | `include/nodeapi/agni_nodeapi_host.h`, `agni_nodeapi_*`, `AGNI_NODEAPI_HOST` (standard `napi_*`/`node_api_*` unchanged) |
| CLI binaries | `agni` (`agni version 0.1.0.0`), `agni-nodeapi` |
| Shared engine libraries | `libagnijs.dylib` (versioned `libagnijs.0.1.0.dylib`), `libagnijs.so`, `agnijs.dll` + `agnijs.lib` |
| Static engine archives | `libagnijs_static.a` (macOS/Linux), `agnijs_static.lib` (Windows) |
| Node-API libraries | `libagni_nodeapi.{dylib,so,dll}` + `libagni_nodeapi.lib` + `libagni_nodeapi.a`; stub `libagni_nodeapi_stub.{dylib,so,dll}` |
| SDK metadata & tarballs | `build.zig.zon` (`.agnijs`, `"0.1.0"`), `agnijs.pc` (`-lagnijs`), `agnijs-nodeapi.pc` (`-lagni_nodeapi`), `lib/cmake/AgniJS/AgniJSConfig.cmake` (`AgniJS::AgniJS`, `AgniJS::NodeApi`), `agnijs-0.1.0-<profile>-<os>-<arch>.tar.gz` |
| Zig steps | `libagni_nodeapi`, `agni-nodeapi`, `check-agnijs-exports` |

See [doc/REBRAND-AGNIJS.md](doc/REBRAND-AGNIJS.md) for the complete old-to-new
mapping table, unchanged symbols, and release cutover checklist.

## Build and test

All active platform builds use the Zig `0.17.0` front end pinned in
[mise.toml](mise.toml) (`zig` on `PATH` or `mise exec -- zig ...`).

| Platform | Target / Toolchain | Default Install | Verification & Handoff |
|---|---|---|---|
| **macOS ARM64** | `aarch64-macos.26.0`, Xcode 26.5 SDK, Homebrew `icu4c` | `zig-out/` (`out/<profile>/`) | Certified (`c48b65c02` / PR #4 `f17d2f690` / PR #5 `9d33b841c`); CI [.github/workflows/zig-macos.yml](.github/workflows/zig-macos.yml) |
| **Linux x64** | `x86_64-linux-gnu` (Ubuntu 24.04: `glibc 2.39`, `ICU 74`, `clang` for sanitizers) | `zig-out/` (`out/<profile>/`) | Certified (`c48b65c02` / PR #4 `f17d2f690` / PR #5 `9d33b841c`); [receipt](doc/b4-linux-run.md), [runbook](doc/linux-handoff.md) sec. 0A; CI [.github/workflows/zig-linux.yml](.github/workflows/zig-linux.yml) |
| **Windows x64** | `x86_64-windows-msvc`, VS 2022 Build Tools + Win10/11 SDK (`ml64.exe` only; no `midl.exe`/`mc.exe`), `vcpkg` `icu:x64-windows` | `zig-out\` (`out\<profile>\`) | Certified (`c48b65c02` / PR #4 `f17d2f690` / PR #5 `9d33b841c`); [receipt](doc/b6-windows-run.md), [runbook](doc/windows-handoff.md); CI [.github/workflows/zig-windows.yml](.github/workflows/zig-windows.yml) |

### macOS ARM64

```sh
mise exec -- zig build                              # default (test) profile -> zig-out/
mise exec -- zig build check                        # regression + bytecode + native + smoke + metadata + selftest
mise exec -- zig build check-agnijs-exports         # shared library export hygiene check
mise exec -- zig build -Dprofile=debug-static check # static Debug archive + 8/8 native suites
mise exec -- zig build -Dprofile=release-shared check
mise exec -- zig build -Dprofile=release-jit -Dwasm=true check
mise exec -- zig build -Dprofile=release-shared check-package
mise exec -- zig build -Dprofile=jit -Dwasm=true check check-wasm check-wasm-jit check-fulljit check-gcstress
mise exec -- zig build -Dsanitize=address check-sanitize
mise exec -- zig build -Dsanitize=undefined check-sanitize
```

### Linux x64

See [doc/linux-handoff.md](doc/linux-handoff.md) sec. 0A for the Phase-4
(`G0-phase4`) runbook and non-Ubuntu-24.04 override flags (`-Dglibc=<M.m>`,
`-Dicu-major=<N>`, `-Dicu-include=<dir>`, `-Dicu-libdir=<dir>`):

```sh
mise exec -- zig build                              # default (test) profile w/ x64 JIT + WASM
mise exec -- zig build check                        # regression + bytecode + native + smoke + jit + metadata + selftest
mise exec -- zig build check-agnijs-exports         # shared library export hygiene check
mise exec -- zig build -Djit=false check-smoke check-metadata verify-bytecode check-native
mise exec -- zig build -Dprofile=debug-static check
mise exec -- zig build -Dprofile=release-shared check-smoke package check-package
mise exec -- zig build check-fulljit check-wasm check-gcstress
mise exec -- zig build -Dsanitize=address check-sanitize   # also undefined, thread
mise exec -- zig build libagni_nodeapi agni-nodeapi check-nodeapi
```

### Windows x64 (`x86_64-windows-msvc`)

Run from an **x64 Native Tools Command Prompt for VS 2022** with Zig `0.17.0`
and `vcpkg` `icu:x64-windows` (`VCPKG_ROOT` or `CHAKRA_ICU_DIR`, with its `bin`
directory on `PATH`). The Windows graph passes `-DENABLE_OOP_NATIVE_CODEGEN=0`
(no `midl.exe`) and `-DDISABLE_JS_ETW` (no `mc.exe`), leaving `ml64.exe` as
the sole external MSVC binary required by `zig build`. See
[doc/windows-handoff.md](doc/windows-handoff.md) for prerequisites and
troubleshooting:

```powershell
zig test tools/windows-gate-tests.zig
zig build                                           # agnijs.dll/.lib + agni.exe + GCStress.exe -> zig-out\
zig build check-smoke check-metadata verify-bytecode check-jit check-selftest
zig build check                                     # Windows regression baselines pinned in check_regression_windows.py
zig build -Djit=false check-smoke check-metadata verify-bytecode check-gcstress
zig build -Dprofile=debug-static check-smoke check-metadata verify-bytecode check-gcstress
zig build -Dprofile=release-shared check-metadata check-jit libagni_nodeapi agni-nodeapi check-nodeapi check-smoke check-package
zig build check-wasm check-fulljit check-gcstress
```

Windows x64 options: `-Dprofile=test|debug-static|release-shared` (`test` ->
`zig-out/`, `debug-static` -> `out/debug-static/`, `release-shared` ->
`out/release-shared/`), `-Djit=true|false` (`false` sets `-DDISABLE_JIT=1`),
`-Dicu=icu4c|windows|none` (default `icu4c` with ICU4C 68+ for full ECMA-402
parity; `windows` selects inbox `WINDOWS10_ICU` and routes Intl to legacy
`INTL_WINGLOB`; `none` omits ICU and uses legacy `INTL_WINGLOB` Intl),
`-Dicu-include=<dir>`, `-Dicu-libdir=<dir>`, `-Dml64=<path>`,
`-Dwin-sdk-um=<dir>`, and `-Dallow-unpinned-regression=true|false` (local
troubleshooting only; CI never enables unpinned mode).

> **Legacy MSBuild & CMake (Historical Reference):** Legacy `Build\Chakra.Core.sln`
> and `build.sh` / `cmake` remain in the tree solely as historical references
> for upstream comparisons (see [doc/build.md](doc/build.md)); they do not
> build `libagni_nodeapi` or `agni-nodeapi` and do not include the active Zig
> tooling or AgniJS `0.1.0` packaging contract.

## Using AgniJS

Once built:

- Run JavaScript directly with `agni` (`agni.exe` on Windows):
  ```sh
  zig-out/bin/agni --version    # prints: agni version 0.1.0.0
  zig-out/bin/agni hello.js     # print() is available for console output
  ```
- Embed AgniJS via the flat `JsRT` C API:
  ```c
  #include <AgniJS.h>
  /* AgniJS.h includes AgniCommon.h and AgniDebug.h; link with -lagnijs */
  ```
  Via `pkg-config` or CMake from an installed prefix or extracted tarball:
  ```sh
  pkg-config --cflags --libs agnijs
  # or CMake: find_package(AgniJS REQUIRED) -> target_link_libraries(app PRIVATE AgniJS::AgniJS)
  ```
  Via Zig (`build.zig.zon`): package name `.agnijs`, version `"0.1.0"`.
- Note: AgniJS is a JavaScript and WebAssembly engine, not a browser or Node.js
  runtime; DOM APIs and Node built-ins are not provided by the engine.

## Node-API provider (`libagni_nodeapi`)

AgniJS can host multiple Node-API addons in one process through a separate
shared library, `libagni_nodeapi`, implemented on AgniJS's JsRT C API (plus a
static `libagni_nodeapi.a` archive on Unix and stub
`libagni_nodeapi_stub.{dylib,so,dll}`). The provider **implements the Node-API
v10 engine surface (`js_native_api.h`, 123 symbols), the plan sec. 4 Table B
functions (`node_api.h`, 32 symbols), and 6 `NAPI_EXPERIMENTAL` v10 symbols
under the sec. 3.2 host contract** (`168` total exports). This does not
provide a Node.js runtime: there is no `require`/CommonJS resolution, `process`,
Node built-ins, timers, a `node` executable, or npm. Addons requesting
`NAPI_VERSION` > 10 (including `NAPI_VERSION_EXPERIMENTAL`) are rejected at load.

Known non-conformances (see [doc/node-api-receipt.md](doc/node-api-receipt.md)
for the probe-backed record):

- No JS `Buffer` global. Provider Buffers are `Uint8Array` views marked by a
  per-context provider-private symbol (shared across coexisting `napi_env`
  instances on the same `(runtime, context)` so cross-addon `napi_is_buffer`
  checks pass); `typeof Buffer === 'undefined'`.
- Selected `NAPI_EXPERIMENTAL` declarations from Node `26.5.0` headers
  (`node_api_post_finalizer`, `node_api_set_prototype`,
  `node_api_create_object_with_properties`, and
  `node_api_{create,is,create_external}_sharedarraybuffer`) are exported as part
  of the `168`-symbol provider ABI; all stable typed-array types (including
  `Float16Array` via `napi_float16_array`, `BigInt64Array`, and `BigUint64Array`)
  are wired directly through Phase-3 JsRT.
- External Latin-1 / UTF-16 string creation
  (`node_api_create_external_string_{latin1,utf16}`) always copies into the
  Recycler string heap (`*copied = true`) and invokes the finalizer
  synchronously.
- Async work / thread-safe functions / `napi_get_uv_event_loop` return
  `napi_generic_failure` unless the host injects the sec. 3.2 scheduling/uv
  services (the `agni-nodeapi` test host built from
  `tools/nodeapi/agni-nodeapi.cpp` injects
  `post_task`/`post_work`/`cancel_work`/`ref_loop`/`unref_loop`, with
  `uv_loop = NULL` so `napi_get_uv_event_loop` still fails cleanly).
- `napi_async_init`/`napi_async_destroy` and
  `napi_open_callback_scope`/`napi_close_callback_scope` forward to optional
  host callbacks in `agni_nodeapi_host_services` (`async_init`, `async_destroy`,
  `open_callback_scope`, `close_callback_scope`) when provided by the host (and
  operate as safe bookkeeping otherwise), complementing native JsRT
  `JsGet/SetContinuationPreservedEmbedderData` and `JsSetPromiseHook`.

Build and gate the provider (`libagni_nodeapi` + `agni-nodeapi` +
`check-nodeapi` verifying `161` `napi_*`/`node_api_*` + `7` `agni_nodeapi_*`
host exports = `168` total exports on shared profiles `test`, `jit`, and
`release-shared`):

```sh
mise exec -- zig build libagni_nodeapi agni-nodeapi check-nodeapi
# installs lib/libagni_nodeapi.{dylib,so} (or bin/libagni_nodeapi.dll + lib/libagni_nodeapi.lib on Windows)
# plus include/nodeapi/{js_native_api,js_native_api_types,node_api,node_api_types,agni_nodeapi_host}.h
# and lib/pkgconfig/{agnijs,agnijs-nodeapi}.pc + lib/cmake/AgniJS/AgniJSConfig.cmake
```

Use `AGNI_NODEAPI_HOST="$PWD/zig-out/bin/agni-nodeapi"` when running the
Node-API matrices directly. A from-scratch consumer
(`zig cc -DNAPI_VERSION=10 -I<installed>/include/nodeapi`, linking `-lagni_nodeapi`
and run through `agni-nodeapi`; note upstream `include/nodeapi/js_native_api_types.h`
defaults `NAPI_VERSION` to `8` when `-DNAPI_VERSION=...` is omitted) is the
packaging proof (`agnijs-nodeapi.pc` and `AgniJSConfig.cmake` propagate
`-DNAPI_VERSION=10`). macOS ARM64 v10 verification (`22/22` probes, stress,
`43/27/0` C matrix parity with Node `26.5.0`, `52/61/6` `node-addon-api` matrix)
is recorded in [doc/node-api-receipt.md](doc/node-api-receipt.md) sec. 14 and
[doc/open-cards.md](doc/open-cards.md) sec. 27 & sec. 39; Linux x64 and Windows
x64 receipts live in [doc/b4-linux-run.md](doc/b4-linux-run.md) sec. 14 and
[doc/b6-windows-run.md](doc/b6-windows-run.md).

## Upstream Lineage

AgniJS is forked from Microsoft's retired **ChakraCore** project. Microsoft
stopped actively maintaining upstream ChakraCore 1.11 after March 2021, and
AgniJS is maintained independently with no affiliation with or endorsement by
Microsoft. All original Microsoft Corporation and ChakraCore Project
Contributors copyright notices are preserved under the MIT License.

For historical upstream context, see the retired
[ChakraCore 1.11 repository](https://github.com/microsoft/ChakraCore).

## Documentation

- [Rebrand Guide & Mapping Table (`doc/REBRAND-AGNIJS.md`)](doc/REBRAND-AGNIJS.md)
- [Documentation Index (`doc/README.md`)](doc/README.md)
- [Modernization Plan (`doc/modernization-plan.md`)](doc/modernization-plan.md)
- [Vision & Roadmap (`doc/vision-and-roadmap.md`)](doc/vision-and-roadmap.md)
- [Open Cards & Historical Receipts (`doc/open-cards.md`)](doc/open-cards.md)
- [Memory Management & Ownership Guide (`doc/memory-management.md`)](doc/memory-management.md)
- [Contribution Guidelines (`CONTRIBUTING.md`)](CONTRIBUTING.md)

## Security

Do not report AgniJS security issues to Microsoft; AgniJS is independent and
not affiliated with Microsoft. Report vulnerabilities privately to the AgniJS
maintainers via the repository's security advisory channel.

## License

Code is licensed under the [MIT License](LICENSE.txt).

- Original engine heritage: `Copyright (c) Microsoft Corporation.` All rights reserved.
- Community and modernization contributions: `Copyright (c) ChakraCore Project Contributors.` All rights reserved.
- AgniJS contributions: `Copyright (c) AgniJS Project Contributors.` All rights reserved.
- Third-party notices are preserved in [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt).
