# B6: Windows x64 Native Certification Receipt

Status: **complete on Windows Server 2022 x64 -- 3-OS certification baseline recorded on `041a161be`, all surfaced gaps fixed and merged in PR #2 (`820bf54c9`) and PR #3 (`c48b65c02`).**

Host: **Windows Server 2022 x64** (`x86_64-windows-msvc`), Zig `0.17.0`, ICU `79.1`, Node `v26.5.0`, Test262 corpus `2e0a5676`.
Companion docs: [windows-handoff.md](windows-handoff.md), [b4-linux-run.md](b4-linux-run.md), [open-cards.md](open-cards.md), [modernization-plan.md](modernization-plan.md).

## 1. `041a161be` Native Certification Results

| Gate | Result | Notes |
|---|---|---|
| Test262 Broad | **92,936 / 93,141 (99.78%)** | Corpus `2e0a5676`; lower than macOS mainly due to 48 `Atomics.wait`/timeout failures (fixed in PR #3) |
| Test262 ES2025 | **80,349 / 80,544 (99.76%)** | Negative-phase audit: **8,752 / 8,752 (`0` suspects)** |
| Test262 `intl402` | **6,742 / 6,764 (99.67%)** | Matches macOS ARM64 ICU `79.1` |
| Regression (`interpreted`) | **3,080 / 0** | `zig build check-regression` |
| Regression (`dynapogo`) | **2,526 / 0** | `zig build check-regression` |
| WebAssembly P1 | **407 / 407** | `check-wasm` |
| FullJit | **706 / 706** | `check-fulljit` |
| Node-API | **168 / 168** | `check-nodeapi` export allowlist |
| Perf Smoke | **8 / 8** | `check-perf-smoke` |
| Benchmarks (JIT) | **65 / 65** | `tools/bench/run.py` |
| Benchmarks (Interpreter) | **62 / 65** | Timeouts on `Octane/zlib.js`, `JetStream/container.cpp.js`, `JetStream/gcc-loops.cpp.js` (same 3 as Linux) |

### Shared Known Failures (All 3 OSes on `041a161be`)

- Proper tail calls (`E11-1`): `34` scenarios (deferred/non-goal)
- Decorator `yield` syntax (`decorators`, `post-ES2025-proposal`): `6` scenarios (intentional ECMA-262 11.2.2 strict-mode compliance from `3B-4`)
- Non-extensible private fields (`P-8`, `nonextensible-applies-to-private`, Stage-1 `post-ES2025-proposal`): `2` scenarios
- Ambiguous-export module test (`ambiguous-export-bindings`): `1` scenario (Test262 `-module` global harness prelude issue; addressed in Phase B)

## 2. Gaps Surfaced on `041a161be` and Closed in PR #2 / PR #3

1. **48 `Atomics.wait`/timeout failures** (`PR #2` `820bf54c9`, `PR #3` `c48b65c02`):
   - `bin/ch/MessageQueue.h`: split Win32 waits `> 0xFFFFFFFE` ms so `Sleep(INFINITE)` is never passed for finite delays, and switched deadlines from 15.625 ms `GetTickCount64()` to `std::chrono::steady_clock` microseconds with early-wake re-sleep.
   - `bin/ch/RuntimeThreadData.cpp`: switched `NextDueTime()` delta math to microseconds matching `MessageQueue.h`.
   - `lib/Runtime/Library/SharedArrayBuffer.cpp`: added QPC monotonic deadline loop with 1-day slicing in Win32 `WaiterList::AddAndSuspendWaiter`.
   - `bin/ch/WScriptTest262Agents.h`: switched `BroadcastCallback` and `MonotonicNowCallback` to `std::chrono::steady_clock`, added `<cmath>`, clamped huge finite `SleepCallback` durations to `1.0e15` us, and re-slept until the monotonic deadline passed.
   - `tools/test262/harness.js`: shimmed `globalThis.setTimeout`/`clearTimeout` onto `WScript.SetTimeout`/`WScript.ClearTimeout` (clearing microtask starvation in `waitAsync`).
2. **`-Dicu=windows` and `-Dicu=none` compile/link failures** (`PR #3` `c48b65c02`):
   - Moved `#endif` past `FormatBigIntWithNumberFormat` in `lib/Runtime/Library/IntlEngineInterfaceExtensionObject.cpp`.
   - Guarded ICU 62+/64+/68+ `ScopedU*` typedefs under `INTL_ICU` in `lib/Runtime/PlatformAgnostic/ChakraICU.h`.
   - Wrapped WinRT string inline helpers in `lib/Runtime/Runtime.h` inside `namespace Js` and qualified `Js::Windows*` call sites.
   - Removed invalid `::` qualification on `ITimeZoneOnCalendar`/`ICalendar` in `lib/Runtime/Base/WindowsGlobalizationAdapter.cpp`.
   - Guarded `JsResetTimeZoneCache` ICU block and `ChangeStringLinguisticCaseForLocale` under `INTL_ICU`; switched `JavascriptString::ToCaseCore` to `HAS_ICU`.
   - Added `#ifndef INTL_ICU` stubs in `lib/Parser/RegexUnicodeProperty.h`.
   - Added `-Wno-extern-c-compat` in `tools/build/tables_windows.zig` for `winrt/roapi.h` and linked `-lruntimeobject` for `icu != .icu4c` in `tools/build/windows.zig` (mirrored in `tools/build/sdk_metadata.zig` and `tools/windows-gate-tests.zig`).
3. **Unmodified Test262 CRLF & `cp1252` failures** (`PR #3` `c48b65c02`):
   - Chained `ChakraAgent.prototype.normalizeResult` in `tools/test262/harness.js` to normalize `\r\n` -> `\n`.
   - Accepted optional `\r` in `MARKER_PATTERN`, added explicit `encoding="utf-8"` across `run.py`/`analyze.py`/`refresh_baseline.py`, passed `-c core.autocrlf=false` on corpus checkout, and tracked `ChakraCore.dll` in `shared_library_paths`.
4. **Windows Node-API matrix scripts** (`PR #3` `c48b65c02`):
   - Updated `test/nodeapi/run_matrix.py` and `test/nodeapi/run_node_addon_api_matrix.py` with `.exe` host lookup, isolated `find_provider` / `find_windows_provider_lib` / `find_windows_node_lib`, `-nostdlib++`, per-host (`ch-nodeapi` vs `node-direct`) Windows addon build caches, `PATH` prepending, and explicit `win32`/`darwin`/`linux` branches (no `xcrun` outside macOS).
5. **Windows bench self-test stubs** (`PR #3` `c48b65c02`):
   - Updated `tools/bench/check_perf_smoke.py` and `tools/bench/test_bench_tools.py` to emit `.cmd` wrappers with `newline=""` CRLF on `win32`, mocked `os.access` for the non-executable test on `win32`, and added explicit UTF-8 output in `tools/bench/run.py`.
