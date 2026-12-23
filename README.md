# ChakraCore

[![Discord Chat](https://img.shields.io/discord/695166668967510077?label=Discord&logo=Discord)](https://discord.gg/dgRawPdNuC)
[![Licensed under the MIT License](https://img.shields.io/badge/License-MIT-blue.svg)](https://github.com/Microsoft/ChakraCore/blob/master/LICENSE.txt)
[![PR's Welcome](https://img.shields.io/badge/PRs%20-welcome-brightgreen.svg)](#contribute)

ChakraCore is an embeddable JavaScript and WebAssembly engine. Run scripts
with the `ch` command-line host, embed the engine through its JsRT C API, or
load native addons through the separate Node-API v10 provider. The engine
does not include a browser DOM or the Node.js runtime.

[Build and test](#build-and-test) · [Embedding](#using-chakracore) · [Documentation](doc/README.md) · [Roadmap](doc/vision-and-roadmap.md)

## Recent runtime updates

The `modernize/performance-updates` branch improves decimal formatting,
JSON string escaping, integer array joins and typed-array search, slice
and copy operations. It also corrects observable ECMAScript behavior:

- `String(Math.LOG2E)` and JSON now agree on `1.4426950408889634` in release
  and test builds. Shortest decimal strings can differ from older releases.
- Array joins read holes without calling a proxy's `has` trap. Spread respects
  custom iterators and rejects out-of-bounds typed-array views when using
  the built-in iterator.
- Proxy calls and construction, inherited typed-array writes, Symbol
  descriptions and method names, and cross-realm constructors now cover
  additional edge cases. Text snapshot replay accepts older Symbol and Proxy
  records [with limitations](doc/performance-updates.md#runtime-behavior-after-c13).

### 3-OS Native Certification Results (2026-12-23, `modernize/baseline` @ `c48b65c02`)

Natively certified across macOS ARM64, Ubuntu 24.04 x86_64, and Windows Server 2022 x64 on `041a161be` (Test262 `2e0a5676`, Zig `0.17.0`, Node `v26.5.0`), followed by PR #2 (`820bf54c9`) and PR #3 (`c48b65c02`) closing all 6 surfaced certification gaps (Linux TSan `zig_codec.o` relocation, Windows `-Dicu={windows,none}` builds, `Atomics` monotonic wait precision, unmodified Test262 CRLF/UTF-8, Windows Node-API matrices, and Windows bench stubs):

| Host | Test262 Broad | ES2025 | `intl402` | Regression / FullJit / WASM | Node-API & Extras |
|---|---|---|---|---|---|
| **macOS ARM64** (ICU 79.1) | **92,975 / 93,141 (99.82%)** | **80,386 / 80,544 (99.80%)** | **6,742 / 6,764 (99.67%)** | B1 14/14, FullJit `1,024/0`, WASM `407/407`, ASan/UBSan `37/37` | `168` exports, `22/22` probes, matrix `43/27/0`, `Atomics` `--jobs 1` `352/352`, JIT bench `64/64` |
| **Linux x86_64** (glibc 2.39, ICU 74.2) | **92,741 / 93,141 (99.57%)** | **80,152 / 80,544 (99.51%)** | 6,534 / 6,764 (96.60%) | `3,082/0` interp, `2,531/0` dynapogo, FullJit `707/0`, WASM `407/407`, ASan/UBSan `37/37` | `168/168` exports, `22/22` probes, pkg `6/6`, JIT bench `65/65`, interp `62/65` |
| **Windows Server 2022 x64** (ICU 79.1) | **92,936 / 93,141 (99.78%)** | **80,349 / 80,544 (99.76%)** | **6,742 / 6,764 (99.67%)** | `3,080/0` interp, `2,526/0` dynapogo, FullJit `706/706`, WASM `407/407` | `168/168` exports, perf smoke `8/8`, JIT bench `65/65`, interp `62/65` |

Negative-phase audit passed **8,752 / 8,752 (`0` suspects)** on all three hosts. See [doc/open-cards.md §39](doc/open-cards.md#39-3-os-native-certification-pr-2-review--pr-3-cert-gap-closeout-2026-12-20-to-2026-12-23), [doc/b4-linux-run.md](doc/b4-linux-run.md), and [doc/b6-windows-run.md](doc/b6-windows-run.md).

### macOS ARM64 Wave 5-12 Historical Results (2026-12-19, `d3393ca36`)

Certified on `modernize/baseline` at `d3393ca36` (Waves 1-12, including independent multi-model audit remediation Passes 1-3B and the deepseek-fixes audit closeout `d43822ab4`; full Test262 and cross-engine benchmark sweeps measured at Wave 10 `a7dd0c828` with focused Wave 12 Test262 `441/0` and `release-jit` smoke `8/8`):

| Check | Result |
|---|---|
| Regression & exports (2026-12-19, `d3393ca36`) | 2,242 `test`, 2,294 `debug-static`, 1,024 FullJIT (`jit -Dwasm=true` `--all-jit-suites`; 707 default pin, 726 `jit-debug`), 168 Node-API symbols, and 288 `libChakraCore.dylib` exports (273 `_Js*`, `0` leaked under `-fvisibility=hidden`) passed |
| Hosted CI (2026-12-19) | Linux workflow **9/9 jobs** and Windows workflow **6/6 jobs** green; macOS closeout accepts the 274-symbol sanitizer dylib shape and supports single-profile Node-API probe runs |
| Release, package & sanitizers | `release-jit` passed `check-perf-smoke` (`8/8`, `j++/++j 1.00x`) and `check-package` (`6/6`). ASan & UBSan passed 37/37 `jit -Dwasm=true` checks at Wave 11 (`4e1d3fa8b`). |
| Test262 (JIT `out/jit/bin/ch`) | Wave 10 full corpus: `92,974 / 93,141` (**99.82%** broad), `80,379 / 80,544` (**99.80%** ES2025), `--intl402` `99,724 / 99,905` (**99.82%**; `intl402` slice `6,742 / 6,764` `99.67%`, ES2025 `2,550 / 2,552` `99.92%`, `0` genuine engine defects). Wave 12 focused Test262 (decorators, `import-defer`, `source-phase-imports`, `AbstractModuleSource`, `ShadowRealm`, `Error`): **441/0**. |
| WebAssembly P1 (2026-12-17) | 407/407 interpreter and 280/407 JIT (`0` `jit-debug` assertions), including ARM64 WASM multi-value JIT capture and Linux/Windows portability hardening |
| Benchmarks (`release-jit` vs Node `v26.5.0`) | Wave 10 190-op micro geomean: **1.3336x** (`50_array` **0.9429x**, `60/190 <= Node`, `102/190 <= 1.5x Node`); Wave 11 spot check `1.3677x`. Wave 10 macro suites vs Node: SunSpider 152.0 ms (`0.752x`), Kraken 937.0 ms (`0.496x`), Octane 643,553 (`0.507x`), JetStream 3,395.0 (`0.428x`). |

Five-pair interleaved microbenchmarks vs `modernize/baseline` (`989480b1a`, 2026-12-13) measured a `-30.7%` geometric mean across `172` ops and `-39.4%` across `18` number-formatting ops (e.g. `-44.3%` integer `join`, `-94.0%` `Int32Array.slice`, `-82.7%` `toFixed(2)`). The post-review array spread fix reduced `[...a]` (`arr.spread.copy`, 15 isolated pairs) from `+4.2%` to `-0.1%` (`89.48` -> `89.38` ms, `0.999x`).

These measurements reflect Waves 1-4 integration on `modernize/baseline` (superseding the
[earlier ES2025 edition result](doc/q3-es2026-wave3.md) of 80,195/80,544 = 99.57%
at `Q3`, and building on the [integrated working tree](doc/performance-updates.md#integrated-results)).
Hosted Linux and Windows CI are green and **all three platforms (macOS ARM64, Linux x86_64, Windows Server 2022 x64) are now natively certified.** See the
[3-OS certification & PR #2/#3 closeout](doc/open-cards.md#39-3-os-native-certification-pr-2-review--pr-3-cert-gap-closeout-2026-12-20-to-2026-12-23),
[Linux receipt](doc/b4-linux-run.md), [Windows receipt](doc/b6-windows-run.md),
[reproduction steps](doc/performance-updates.md#reproducing-the-checks),
[Linux runbook](doc/linux-handoff.md) and [Windows runbook](doc/windows-handoff.md).

## Project Direction: The Embeddable JIT Sweet Spot

This fork pairs a C++ engine, multi-tier ARM64 and x64 JITs and a concurrent
Recycler garbage collector with a Zig build and a small set of Zig codecs.
Its focus is embedding: hosts control module loading, scheduling and native
services through C interfaces.

- **JavaScript:** [Explicit resource management](doc/c31-explicit-resource-management.md),
  Stage 3 Decorators + `Symbol.metadata` + `accessor`, `ShadowRealm`,
  `import defer`, `import source` / `%AbstractModuleSource%`, `import` `text`/`bytes`
  modules, `Error.prototype.stack` / `Error.captureStackTrace`, iterator
  helpers, `Array.fromAsync`, `Math.sumPrecise`, raw JSON and `Uint8Array`
  Base64/hex conversions.
- **Internationalization and time:** Native ICU-backed `Intl` and `Temporal`,
  including calendars, time zones and date/time formatting.
- **Runtime & Math:** Freestanding Dragonbox double-to-`char16` formatting,
  `__uint128_t` BigInt Karatsuba, NEON/SSE2 string search/case SIMD, and
  `Array`/`TypedArray`/`Map`/`Set`/`Object`/`Promise` fast paths.
- **WebAssembly:** Bulk memory, multi-value returns, BigInt/i64 integration,
  fixed-width SIMD, reference types, tail calls and extended constants.
- **Embedding and packaging:** JsRT BigInt and synthetic modules, promise
  hooks, inspector profiling, heap snapshots, `-fvisibility=hidden` export
  hygiene (`288` exports, `0` leaked), a [Node-API provider](#node-api-provider-libchakranodeapi)
  (`libChakraNodeApi` + static `libChakraNodeApi.a`) and
  [relocatable SDK packages](doc/b5-package.md) for CMake, pkg-config and Zig.
- **Codecs:** [ZigCodec](lib/ZigCodec/zig_codec.zig) handles binary64 parsing,
  Base64/hex, UTF-8/CESU-8 and URI conversion behind C interfaces.

See the [modernization plan](doc/modernization-plan.md#active-next-up-execution-queue-modernizebaseline)
for the execution queue and the [status register](doc/open-cards.md) for
milestones, test results and outstanding work.

## Upstream History

As you may have heard Microsoft Edge no longer uses Chakra. Microsoft stopped actively maintaining upstream ChakraCore 1.11 after March 2021.

ChakraCore is planned to continue as a community project targeted primarily at embedded use cases. We hope to produce future releases with new features and enhancements to support such use cases. We also would like to invite any interested parties to be involved in this project. For further details please see the following draft planning documents:
[Overall plan](https://github.com/chakra-core/org/blob/master/ChakraCore%20Future%20Plan.md)
[Version 1.12 plan](https://github.com/chakra-core/org/blob/master/Release%201.12%20plan.md)

Also see discussion in issue [#6384](https://github.com/microsoft/ChakraCore/issues/6384)

If you'd like to contact the community team please either open an issue or join the Discord chat linked above.

## Security

If you believe you have found a security issue in ChakraCore 1.11, please share it with Microsoft privately following the guidance at the Microsoft [Security TechCenter](https://technet.microsoft.com/en-us/security/ff852094). Reporting it via this channel helps minimize risk to projects built with ChakraCore.

If you find a security issue in the Master branch of Chakracore but not in 1.11 please join our Discord server and private message one of the Core team members.

## Documentation

* [ChakraCore Architecture](https://github.com/chakra-core/ChakraCore/wiki/Architecture-Overview)
* [Quickstart Embedding ChakraCore](https://github.com/chakra-core/ChakraCore/wiki/Embedding-ChakraCore)
* [API Reference](https://github.com/chakra-core/ChakraCore/wiki/JavaScript-Runtime-%28JSRT%29-Reference)
* [Contribution guidelines](CONTRIBUTING.md)
* [Blogs, talks and other resources](https://github.com/chakra-core/ChakraCore/wiki/Resources)
* [Modernization documentation and verified baselines](doc/README.md)

## Build and test

All active platform builds use the Zig `0.17.0` front end pinned in [mise.toml](mise.toml) (`zig` on `PATH` or `mise exec -- zig ...`).

| Platform | Target / Toolchain | Default Install | Verification & Handoff |
|---|---|---|---|
| **macOS ARM64** | `aarch64-macos.26.0`, Xcode 26.5 SDK, Homebrew `icu4c` | `zig-out/` (`out/<profile>/`) | Certified (`c48b65c02`); [results](#3-os-native-certification-results-2026-12-23-modernizebaseline--c48b65c02); CI [.github/workflows/zig-macos.yml](.github/workflows/zig-macos.yml) |
| **Linux x64** | `x86_64-linux-gnu` (Ubuntu 24.04: `glibc 2.39`, `ICU 74`, `clang` for sanitizers) | `zig-out/` (`out/<profile>/`) | Certified (`c48b65c02`); [receipt](doc/b4-linux-run.md), [runbook](doc/linux-handoff.md) §0A; CI [.github/workflows/zig-linux.yml](.github/workflows/zig-linux.yml) |
| **Windows x64** | `x86_64-windows-msvc`, VS 2022 Build Tools + Win10/11 SDK (`ml64.exe` only; no `midl.exe`/`mc.exe`), `vcpkg` `icu:x64-windows` | `zig-out\` (`out\<profile>\`) | Certified (`c48b65c02`); [receipt](doc/b6-windows-run.md), [runbook](doc/windows-handoff.md); CI [.github/workflows/zig-windows.yml](.github/workflows/zig-windows.yml) |

### macOS ARM64

```sh
mise exec -- zig build                              # default (test) profile -> zig-out/
mise exec -- zig build check                        # regression (2242/0) + bytecode + native + smoke + metadata + selftest
mise exec -- zig build -Dprofile=debug-static check # static Debug archive + 8/8 native suites (2294/0)
mise exec -- zig build -Dprofile=release-shared check
mise exec -- zig build -Dprofile=release-jit -Dwasm=true check
mise exec -- zig build -Dprofile=release-shared check-package
mise exec -- zig build -Dprofile=jit -Dwasm=true check check-wasm check-wasm-jit check-fulljit check-gcstress
mise exec -- zig build -Dsanitize=address check-sanitize
mise exec -- zig build -Dsanitize=undefined check-sanitize
```

### Linux x64

See [doc/linux-handoff.md](doc/linux-handoff.md) §0A for the Phase-4 (`G0-phase4`) 10-step revalidation runbook and non-Ubuntu-24.04 override flags (`-Dglibc=<M.m>`, `-Dicu-major=<N>`, `-Dicu-include=<dir>`, `-Dicu-libdir=<dir>`):

```sh
mise exec -- zig build                              # default (test) profile w/ x64 JIT + WASM
mise exec -- zig build check                        # regression + bytecode + native + smoke + jit + metadata + selftest
mise exec -- zig build -Djit=false check-smoke check-metadata verify-bytecode check-native
mise exec -- zig build -Dprofile=debug-static check
mise exec -- zig build -Dprofile=release-shared check-smoke package check-package
mise exec -- zig build check-fulljit check-wasm check-gcstress
mise exec -- zig build -Dsanitize=address check-sanitize   # also undefined, thread
mise exec -- zig build libChakraNodeApi ch-nodeapi check-nodeapi
```

### Windows x64 (`x86_64-windows-msvc`)

Run from an **x64 Native Tools Command Prompt for VS 2022** with Zig `0.17.0` and `vcpkg` `icu:x64-windows` (`VCPKG_ROOT` or `CHAKRA_ICU_DIR`, with its `bin` directory on `PATH`). The Windows graph passes `-DENABLE_OOP_NATIVE_CODEGEN=0` (no `midl.exe`) and `-DDISABLE_JS_ETW` (no `mc.exe`), leaving `ml64.exe` as the sole external MSVC binary required by `zig build`. See [doc/windows-handoff.md](doc/windows-handoff.md) for prerequisites, the 10-step bring-up runbook, and troubleshooting:

```powershell
zig test tools/windows-gate-tests.zig
zig build                                           # ChakraCore.dll/.lib + ch.exe + GCStress.exe -> zig-out\
zig build check-smoke check-metadata verify-bytecode check-jit check-selftest
zig build check    # Windows regression baselines are pinned in check_regression_windows.py
zig build -Djit=false check-smoke check-metadata verify-bytecode check-gcstress
zig build -Dprofile=debug-static check-smoke check-metadata verify-bytecode check-gcstress
zig build -Dprofile=release-shared check-metadata check-jit libChakraNodeApi ch-nodeapi check-nodeapi check-smoke check-package
zig build check-wasm check-fulljit check-gcstress
```

Windows x64 options: `-Dprofile=test|debug-static|release-shared` (`test` -> `zig-out/`, `debug-static` -> `out/debug-static/`, `release-shared` -> `out/release-shared/`), `-Djit=true|false` (`false` sets `-DDISABLE_JIT=1`), `-Dicu=icu4c|windows|none` (default `icu4c` with ICU4C 68+ for full `I1`/`I2`/`I3` ECMA-402 parity; `windows` selects inbox `WINDOWS10_ICU` for Unicode normalization/case mapping and routes Intl to legacy `INTL_WINGLOB`; `none` omits ICU and uses legacy `INTL_WINGLOB` Intl), `-Dicu-include=<dir>`, `-Dicu-libdir=<dir>`, `-Dml64=<path>`, `-Dwin-sdk-um=<dir>`, and `-Dallow-unpinned-regression=true|false` (local troubleshooting only; `RECORDED_BASELINE` is pinned in `tools/build/check_regression_windows.py` and CI never enables unpinned mode).

> **Legacy MSBuild & CMake (Historical Reference):** Legacy `Build\Chakra.Core.sln` (`test\ci.buildone.cmd`) on Windows and `build.sh` / `cmake` on Unix remain in the tree solely as historical references for upstream comparisons (see [doc/build.md](doc/build.md); legacy scripts do not build `libChakraNodeApi` or `ch-nodeapi` and do not include all Phase-4 Zig tooling).

## Using ChakraCore

Once built, you have a few options for how you can use ChakraCore:

* Run JavaScript directly with the `ch` (`ch.exe` on Windows) host binary in `zig-out/bin/ch` (or `out/<profile>/bin/ch`), for example `zig-out/bin/ch hello.js` (with `print()` available for console output).
* Embed ChakraCore via the flat `JsRT` C API (`zig-out/include/ChakraCore.h` and `ChakraCommon.h`) — see [Embedding ChakraCore](https://github.com/chakra-core/ChakraCore/wiki/Embedding-ChakraCore) and [API Reference](https://github.com/chakra-core/ChakraCore/wiki/JavaScript-Runtime-%28JSRT%29-Reference).
* Note: ChakraCore is a JavaScript and WebAssembly engine, not a browser or Node.js runtime; DOM APIs (`document.write()`) and Node built-ins are not provided by the engine.

## Node-API provider (`libChakraNodeApi`)

ChakraCore on this branch can host multiple Node-API addons in one
process through a separate shared library, `libChakraNodeApi`,
implemented on ChakraCore's JsRT C API (plus a static `libChakraNodeApi.a`
archive on Unix). The provider **implements the
Node-API v10 engine surface (`js_native_api.h`, 123 symbols), the
plan §4 Table B functions (`node_api.h`, 32 symbols), and the 6
`NAPI_EXPERIMENTAL` v10 symbols under the §3.2 host
contract** (`168` total exports). This does not provide a Node.js runtime: there is no
`require`/CommonJS resolution, `process`, Node built-ins, timers, a
`node` executable, or npm, and the provider must never be described as
Node runtime compatibility. Addons requesting `NAPI_VERSION` >
10 (including `NAPI_VERSION_EXPERIMENTAL`) are rejected at load.
(`Q1.1` additive `NAPI_VERSION=9/10` exports and multi-addon registry
support promoted into `modernize/baseline`; a separate Zig + `libuv` host
runtime [`H1`] is documented in
[doc/vision-and-roadmap.md](doc/vision-and-roadmap.md).)

Known non-conformances (see [doc/node-api-receipt.md](doc/node-api-receipt.md) for the
probe-backed record):

- No JS `Buffer` global. Provider Buffers are `Uint8Array` views
  marked by a per-context provider-private symbol (shared across
  coexisting `napi_env` instances on the same `(runtime, context)` so
  cross-addon `napi_is_buffer` checks pass); `typeof Buffer ===
  'undefined'`.
- Selected `NAPI_EXPERIMENTAL` declarations from Node `26.5.0` headers
  (`node_api_post_finalizer`, `node_api_set_prototype`,
  `node_api_create_object_with_properties`, and
  `node_api_{create,is,create_external}_sharedarraybuffer`) are exported
  as part of the `168`-symbol provider ABI; all stable typed-array types
  (including `Float16Array` via `napi_float16_array`, `BigInt64Array`,
  and `BigUint64Array`) are wired directly through Phase-3 JsRT.
- External Latin-1 / UTF-16 string creation
  (`node_api_create_external_string_{latin1,utf16}`) always copies into
  ChakraCore's Recycler string heap (`*copied = true`) and invokes the
  finalizer synchronously.
- Async work / thread-safe functions / `napi_get_uv_event_loop`
  return `napi_generic_failure` unless the host injects the §3.2
  scheduling/uv services (the `ch-nodeapi` test host built from `tools/nodeapi/ch-nodeapi.cpp`
  injects `post_task`/`post_work`/`cancel_work`/`ref_loop`/`unref_loop`,
  with `uv_loop = NULL` so `napi_get_uv_event_loop` still fails cleanly).
- `napi_async_init`/`napi_async_destroy` and
  `napi_open_callback_scope`/`napi_close_callback_scope` forward to optional
  host callbacks in `chakra_nodeapi_host_services` (`async_init`,
  `async_destroy`, `open_callback_scope`, `close_callback_scope`) when
  provided by the host (and operate as safe bookkeeping otherwise), complementing
  native JsRT `JsGet/SetContinuationPreservedEmbedderData` and `JsSetPromiseHook`.

Build and gate the provider (`libChakraNodeApi` + `ch-nodeapi` + `check-nodeapi` verifying exactly `161` `napi_*`/`node_api_*` + `7` host = `168` exports on shared profiles `test`, `jit`, and `release-shared`):

```sh
mise exec -- zig build libChakraNodeApi ch-nodeapi check-nodeapi
# installs lib/libChakraNodeApi.{dylib,so} (or bin/libChakraNodeApi.dll + lib/libChakraNodeApi.lib on Windows)
# plus include/nodeapi/{js_native_api,js_native_api_types,node_api,node_api_types,chakra_nodeapi_host}.h
# and lib/pkgconfig/{chakracore,chakracore-nodeapi}.pc + lib/cmake/ChakraCore/ChakraCoreConfig.cmake
```

The exports gate (`check-nodeapi`) stays separate from `zig build check` so engine regression pins in `tools/build/gate_counts.json` remain decoupled. A from-scratch consumer (`zig cc -DNAPI_VERSION=10 -I<installed>/include/nodeapi`, linking the built provider, run through `ch-nodeapi` (`tools/nodeapi/ch-nodeapi.cpp`) -- no Node executable; note upstream `include/nodeapi/js_native_api_types.h` defaults `NAPI_VERSION` to `8` when `-DNAPI_VERSION=...` is omitted) is the packaging proof. macOS ARM64 v10 verification (`20/20` probes, stress, `43/27/0` C matrix parity with Node `26.5.0` [historically `52/17/0` on Node `22.22.3`], `52/61/6` `node-addon-api` matrix) is recorded in [doc/node-api-receipt.md](doc/node-api-receipt.md) §14 and [doc/open-cards.md](doc/open-cards.md) §27; Linux x64 (`G0-phase4`) and Windows x64 (`B6`) validation queues live in [doc/linux-handoff.md](doc/linux-handoff.md) §0A and [doc/windows-handoff.md](doc/windows-handoff.md).

## Contribute

Contributions to ChakraCore are welcome.  Here is how you can contribute to ChakraCore:

* [Submit bugs](https://github.com/chakra-core/ChakraCore/issues) and help us verify fixes.
* [Submit pull requests](https://github.com/chakra-core/ChakraCore/pulls) for bug fixes and features and discuss existing proposals

Please refer to [Contribution Guidelines](CONTRIBUTING.md) for more details.

## License

Code licensed under the [MIT License](https://github.com/chakra-core/ChakraCore/blob/master/LICENSE.txt).

## Contact Us

If you have questions about ChakraCore, or you would like to reach out to us about an issue you're having or for development advice as you work on a ChakraCore issue, you can reach us as follows:

* Open an [issue](https://github.com/chakra-core/ChakraCore/issues/new) and prefix the issue title with [Question]. See [Question](https://github.com/chakra-core/ChakraCore/issues?q=label%3AQuestion) tag for already-opened questions.
* Discuss ChakraCore with the team and the community via the Discord link above
