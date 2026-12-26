# Contributing to AgniJS

AgniJS is an independent, MIT-licensed ES2025/ES2026 + WebAssembly 2.0 JavaScript JIT engine forked from the retired Microsoft ChakraCore project. It is not affiliated with or endorsed by Microsoft.

## Reporting Bugs & Proposing Features

- **Bug fixes:** Open or link a tracking issue describing the defect, reproducer, and expected behavior. Include a focused regression test that fails without your fix.
- **Features:** Open a discussion or issue before implementing large features or public API changes. Changes are evaluated against spec conformance, memory/GC safety, performance, and maintenance scope.
- **Security issues:** Please report suspected security vulnerabilities privately via GitHub Security Advisories rather than opening a public issue.

## Memory & Runtime Guidelines

Before changing allocation, ownership, retained pointers, C++/Zig/JsRT/Node-API boundaries, callbacks, async jobs, GC tracing/barriers, or memory accounting, read [doc/memory-management.md](doc/memory-management.md) and establish the allocation domain, owner/transfer point, invalidation events, and permitted thread/context from actual source and callers.

## Pull Request Checklist

Your pull request should:

- Include a clear description of what changed and why.
- Branch cleanly from the integration branch (`main` / `modernize/baseline`).
- Follow surrounding code style (strict ASCII, LF line endings, no literal tabs in C++/Zig/Python/YAML, and MIT copyright headers — verified by `tools/StyleChecks/`).
- Avoid unrelated reformatting.
- Include focused tests and report the exact verification coverage actually run.

## Building & Running Tests

AgniJS builds across macOS ARM64, Linux x86_64, and Windows x64 using the single Zig `0.17.0` front end pinned in [mise.toml](mise.toml) (see [README.md](README.md) for all profile quickstarts).

### Linux or macOS

- `mise exec -- zig build` (default `test` profile -> `zig-out/bin/agni`)
- `mise exec -- zig build check` (regression suite, bytecode verification, native embedding tests, smoke checks, metadata, export hygiene, and selftests)
- `mise exec -- zig build -Dprofile=debug-static check` (static Debug archive + native suites)
- `mise exec -- zig build -Dprofile=jit -Dwasm=true check-wasm check-wasm-jit check-fulljit` (JIT + P1 WASM checks)
- `mise exec -- zig build libagni_nodeapi agni-nodeapi check-nodeapi` (Node-API v10 provider + host + export gate)

Alternatively, run `test/runtests.py` directly against a Zig-built binary, e.g. `python3 test/runtests.py -t --binary=zig-out/bin/agni` (or `out/debug-static/bin/agni` with `-d`).

### Windows x64

From an **x64 Native Tools Command Prompt for VS 2022** with `vcpkg` `icu:x64-windows` (see [README.md](README.md) and [doc/windows-handoff.md](doc/windows-handoff.md)):

- `zig build`
- `zig build check-smoke check-metadata verify-bytecode check-jit check-selftest`

Legacy `Build\Chakra.Core.sln`, `build.sh`, `CMakeLists.txt`, and `test\runtests.cmd` remain in the tree solely as historical references and do not build `lib/ZigCodec` or `libagni_nodeapi`.

## License

Contributions are submitted under the repository's [MIT License](LICENSE.txt). Existing Microsoft and ChakraCore Project Contributors copyright notices must remain intact.
