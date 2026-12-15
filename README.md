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

### macOS ARM64 results (2026-12-14, Waves 1-4 on `modernize/baseline`)

Compared with `fcbfe1834` (`modernize/baseline` pre-Wave 1) and Wave 3b (`8ea5aee09`, with Wave 1 building on `989480b1a`) on the same machine:

| Check | Result |
|---|---|
| Regression suites (2026-12-14) | 2,202 `test`, 2,254 `debug-static` and 1,007 FullJIT (`jit -Dwasm=true` `--all-jit-suites`; 694 default pin) tests passed; `check-gcstress` and `check-nodeapi` (`162/162`) passed |
| Release and sanitizer checks (2026-12-14) | `release-shared` and `release-jit -Dwasm=true` `check` passed (`check_perf_smoke` 8/8). ASan and UBSan each passed 35/35 `test` and 37/37 `jit -Dwasm=true` checks (plus 3/3 native C++ suites linked against sanitized `libChakraCore.dylib`). |
| Test262 (`-nonative` & JIT, 2026-12-14) | `-nonative` full corpus: 92,326 passed, 815 failed, 902 skipped (99.12% broad; 80,377/80,544 = 99.79% ES2025 edition, 0 non-`waitAsync` regressions vs Wave 3b). Full JIT: 92,332 passed, 809 failed (99.13% broad; 80,383/80,544 = 99.80% ES2025, 0 non-`waitAsync` diffs vs `-nonative`). `intl402`: 6,740/6,764 broad (99.65%), 2,548/2,552 ES2025 (99.84%). |
| WebAssembly P1 (2026-12-14) | 407/407 interpreter and 280/407 JIT (including `jit-debug` with 0 assertions, resolving `IR.cpp:1472 IsValidBailOutKindAndBits`), plus Wave 4 `W7-JIT` IRBuilder multi-value return capture & ARM64 JIT tier-up |
| Benchmarks (2026-12-14) | `check_perf_smoke` 8/8 PASS and `tools/bench/run.py --tier jit` 64/64 applicable suites PASS on `release-jit`. Wave 3b `release-jit` A/B vs `8a8314719` (190 ops): `0.7490` geomean (`-25.1%`, 0 checksum mismatches); Wave 3b cross-engine vs Node `v26.5.0`: SunSpider 150.0 ms (`0.783x` Node), Kraken 950.0 ms (`0.479x` Node), Octane 634,823 (`0.486x` Node), JetStream 3,431.7 (`0.419x` Node), Micro `1.800x` Node (`46/190 <= Node`, `89/190 <= 1.5x Node`). |

Five-pair interleaved microbenchmarks vs `modernize/baseline` (`989480b1a`, 2026-12-13) measured a `-30.7%` geometric mean across `172` ops and `-39.4%` across `18` number-formatting ops (e.g. `-44.3%` integer `join`, `-94.0%` `Int32Array.slice`, `-82.7%` `toFixed(2)`). The post-review array spread fix reduced `[...a]` (`arr.spread.copy`, 15 isolated pairs) from `+4.2%` to `-0.1%` (`89.48` -> `89.38` ms, `0.999x`).

These measurements reflect Waves 1-4 integration on `modernize/baseline` (superseding the
[earlier ES2025 edition result](doc/q3-es2026-wave3.md) of 80,195/80,544 = 99.57%
at `Q3`, and building on the [integrated working tree](doc/performance-updates.md#integrated-results)).
**Native Linux x64 and Windows x64 verification are pending.** See the
[verification matrix](doc/open-cards.md#37-waves-1-4-final-integration--macos-arm64-certification-2026-12-14),
[reproduction steps](doc/performance-updates.md#reproducing-the-checks),
[Linux runbook](doc/linux-handoff.md) and [Windows runbook](doc/windows-handoff.md).

## Project Direction: The Embeddable JIT Sweet Spot

This fork pairs a C++ engine, multi-tier ARM64 and x64 JITs and a concurrent
Recycler garbage collector with a Zig build and a small set of Zig codecs.
Its focus is embedding: hosts control module loading, scheduling and native
services through C interfaces.

- **JavaScript:** [Explicit resource management](doc/c31-explicit-resource-management.md),
  iterator helpers, `Array.fromAsync`, `Math.sumPrecise`, raw JSON and
  `Uint8Array` Base64/hex conversions.
- **Internationalization and time:** Native ICU-backed `Intl` and `Temporal`,
  including calendars, time zones and date/time formatting.
- **WebAssembly:** Bulk memory, multi-value returns, BigInt/i64 integration,
  fixed-width SIMD, reference types, tail calls and extended constants.
- **Embedding and packaging:** JsRT BigInt and synthetic modules, promise
  hooks, inspector profiling, heap snapshots, a [Node-API provider](#node-api-provider-libchakranodeapi)
  and [relocatable SDK packages](doc/b5-package.md) for CMake, pkg-config and Zig.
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
| **macOS ARM64** | `aarch64-macos.26.0`, Xcode 26.5 SDK, Homebrew `icu4c` | `zig-out/` (`out/<profile>/`) | [Waves 1-4 results](#macos-arm64-results-2026-12-14-waves-1-4-on-modernizebaseline); CI [.github/workflows/zig-macos.yml](.github/workflows/zig-macos.yml) |
| **Linux x64** | `x86_64-linux-gnu` (Ubuntu 24.04: `glibc 2.39`, `ICU 74`, `clang` for sanitizers) | `zig-out/` (`out/<profile>/`) | Native verification pending; [Linux runbook](doc/linux-handoff.md) §0A; CI [.github/workflows/zig-linux.yml](.github/workflows/zig-linux.yml) |
| **Windows x64** | `x86_64-windows-msvc`, VS 2022 Build Tools + Win10/11 SDK (`ml64.exe` only; no `midl.exe`/`mc.exe`), `vcpkg` `icu:x64-windows` | `zig-out\` (`out\<profile>\`) | `B6` bring-up + `VS_VERSION_INFO`/`debug-static` fixes landed, awaiting native certification; runbook [doc/windows-handoff.md](doc/windows-handoff.md); CI [.github/workflows/zig-windows.yml](.github/workflows/zig-windows.yml) |

### macOS ARM64

```sh
mise exec -- zig build                              # default (test) profile -> zig-out/
mise exec -- zig build check                        # regression (2202/0) + bytecode + native + smoke + metadata + selftest
mise exec -- zig build -Dprofile=debug-static check # static Debug archive + 8/8 native suites (2254/0)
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
zig build -Dallow-unpinned-regression=true check    # first-run B6 bootstrap before pinning RECORDED_BASELINE
zig build -Djit=false check-smoke check-metadata verify-bytecode check-gcstress
zig build -Dprofile=debug-static check-smoke check-metadata verify-bytecode check-gcstress
zig build -Dprofile=release-shared check-metadata check-jit libChakraNodeApi ch-nodeapi check-nodeapi check-smoke check-package
zig build check-wasm check-fulljit check-gcstress
```

Windows x64 options: `-Dprofile=test|debug-static|release-shared` (`test` -> `zig-out/`, `debug-static` -> `out/debug-static/`, `release-shared` -> `out/release-shared/`), `-Djit=true|false` (`false` sets `-DDISABLE_JIT=1`), `-Dicu=icu4c|windows|none` (default `icu4c` for full `I1`/`I2`/`I3` ECMA-402 parity; `windows` selects `WINDOWS10_ICU`; `none` omits ICU), `-Dicu-include=<dir>`, `-Dicu-libdir=<dir>`, `-Dml64=<path>`, `-Dwin-sdk-um=<dir>`, and `-Dallow-unpinned-regression=true|false` (first-run `B6` bootstrap for `check-regression`/`check` before pinning `RECORDED_BASELINE` in `tools/build/check_regression_windows.py`).

> **Legacy MSBuild & CMake (Historical Reference):** Legacy `Build\Chakra.Core.sln` (`test\ci.buildone.cmd`) on Windows and `build.sh` / `cmake` on Unix remain in the tree solely as historical references for upstream comparisons (see [doc/build.md](doc/build.md); legacy scripts do not build `libChakraNodeApi` or `ch-nodeapi` and do not include all Phase-4 Zig tooling).

## Using ChakraCore

Once built, you have a few options for how you can use ChakraCore:

* Run JavaScript directly with the `ch` (`ch.exe` on Windows) host binary in `zig-out/bin/ch` (or `out/<profile>/bin/ch`), for example `zig-out/bin/ch hello.js` (with `print()` available for console output).
* Embed ChakraCore via the flat `JsRT` C API (`zig-out/include/ChakraCore.h` and `ChakraCommon.h`) — see [Embedding ChakraCore](https://github.com/chakra-core/ChakraCore/wiki/Embedding-ChakraCore) and [API Reference](https://github.com/chakra-core/ChakraCore/wiki/JavaScript-Runtime-%28JSRT%29-Reference).
* Note: ChakraCore is a JavaScript and WebAssembly engine, not a browser or Node.js runtime; DOM APIs (`document.write()`) and Node built-ins are not provided by the engine.

## Node-API provider (`libChakraNodeApi`)

ChakraCore on this branch can host multiple Node-API addons in one
process through a separate shared library, `libChakraNodeApi`,
implemented on ChakraCore's JsRT C API. The provider **implements the
Node-API v10 engine surface (`js_native_api.h`, 123 symbols) plus the
plan §4 Table B functions (`node_api.h`, 32 symbols) under the §3.2 host
contract**. This does not provide a Node.js runtime: there is no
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
- `NAPI_EXPERIMENTAL` declarations from Node `26.5.0` headers
  (`node_api_post_finalizer`, `node_api_set_prototype`,
  `node_api_create_object_with_properties`, and
  `node_api_{create,is,create_external}_sharedarraybuffer`) are not
  exported at `NAPI_VERSION=10`. (All stable typed-array types --
  including `Float16Array` via `napi_float16_array`, `BigInt64Array`,
  and `BigUint64Array` -- are wired directly through Phase-3 JsRT.)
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

Build and gate the provider (`libChakraNodeApi` + `ch-nodeapi` + `check-nodeapi` verifying exactly `155` `napi_*`/`node_api_*` + `7` host = `162` exports on shared profiles `test`, `jit`, and `release-shared`):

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
