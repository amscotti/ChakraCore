# B5: Release Packaging and Verification (`b5-package`)

This document records the architecture, directory structure, manifest schema,
deterministic archive generation, and verification tooling for ChakraCore release
packages (Wave 2 Slice B / Tier 5).

> **Status (`modernize/baseline`):** Tier 5 + Wave H1-B SDK packaging are complete and verified on macOS ARM64 (`zig build package` / `check-package` across shared profiles, bundled Homebrew ICU dylibs rewritten to `@rpath`, strict ad-hoc codesigning, relocatable `pkg-config` `.pc` + `ChakraCoreConfig.cmake`, root `build.zig.zon` + named header lazy paths, strict C11 consumer compile+link+run smoke test in `test_package.py`, `test_package_tools.py` `22/22` PASS). Packaging is wired in `build.zig`, `tools/build/linux.zig`, and `tools/build/windows.zig` (`out/package/<profile>` with `--icu-mode auto` bundling ICU on macOS and Windows); Linux x64 and Windows x64 `package` + `check-package` runs are tracked in [linux-handoff.md](linux-handoff.md) §0A and [windows-handoff.md](windows-handoff.md).

## 1. Overview and Architecture

The release packaging pipeline packages ChakraCore into self-contained, reproducible
tarballs ready for distribution on macOS, Linux, and Windows. It packages the core engine,
the Node-API provider and test host launcher, standard public headers, optional bundled ICU
shared libraries (`--icu-mode`), license/notice files, and a cryptographically verified
`MANIFEST.json`.

Release packages are created from built installation prefixes (such as
`out/release-shared`, `out/release-jit`, `out/jit`, or `zig-out`) into
`out/package/<profile>/` and validated end-to-end via manifest checksum validation,
binary rpath/portability checks, and real runtime execution of the packaged binaries.

### Supported Profiles and Targets

- **Supported Profiles**: `release-shared`, `release-jit`, `test`, `jit` (profiles providing shared dynamic libraries).
- **Rejected Profiles**: `debug-static`, `jit-debug` (static archive builds have no shared `libChakraCore` or Node-API provider; `package` and `check-package` fail immediately with a descriptive error).
- **Supported Platforms**: macOS ARM64 / x86_64 (`darwin-arm64`, `darwin-x64`), Linux x86_64 / ARM64 ELF (`linux-x64`, `linux-arm64`), and Windows x86_64 (`windows-x64`).

---

## 2. Directory and Staging Layout

The staged package directory adheres to standard UNIX prefix conventions on macOS and
Linux (and the corresponding `bin/` + `lib/` + `include/` layout on `windows-x64`):

```text
chakracore-<version>[-<profile>]-<target>/
|-- bin/
|   |-- ch                          # Standalone ChakraCore engine CLI launcher (mode 0755)
|   |-- ch-nodeapi                  # Node-API host CLI launcher (mode 0755)
|   +-- libChakraCore.dylib (.so)   # Symlink -> ../lib/libChakraCore.dylib (.so)
|-- lib/
|   |-- libChakraCore.dylib (.so)   # ChakraCore shared dynamic library (mode 0755)
|   |-- libChakraNodeApi.dylib (.so)# Node-API provider dynamic library (mode 0755)
|   |-- libicu*.dylib (.so)         # Optional bundled ICU libraries when icu_mode=bundled (mode 0755)
|   |-- pkgconfig/
|   |   |-- chakracore.pc           # Relocatable pkg-config file for JsRT C ABI (mode 0644)
|   |   +-- chakracore-nodeapi.pc   # Relocatable pkg-config file for Node-API v10 (-DNAPI_VERSION=10) (mode 0644)
|   +-- cmake/
|       +-- ChakraCore/
|           +-- ChakraCoreConfig.cmake # Relocatable CMake config (ChakraCore::ChakraCore, ChakraCore::NodeApi) (mode 0644)
|-- include/
|   |-- ChakraCore.h                # Public JsRT C/C++ API header (mode 0644)
|   |-- ChakraCommon.h              # Public JsRT common type definitions (mode 0644)
|   |-- ChakraCommonWindows.h       # Public JsRT Windows common header (mode 0644)
|   |-- ChakraCoreWindows.h         # Public JsRT Windows extensions header (mode 0644)
|   |-- ChakraDebug.h               # Public JsRT debugger/TTD header (mode 0644)
|   |-- ChakraCoreVersion.h         # ChakraCore version constants header (mode 0644)
|   +-- nodeapi/
|       |-- chakra_nodeapi_host.h   # Public Node-API host embedder header (mode 0644)
|       |-- js_native_api.h         # Standard Node-API / JS native API header (mode 0644)
|       |-- js_native_api_types.h   # Standard Node-API types header (mode 0644)
|       |-- node_api.h              # Standard Node-API main header (mode 0644)
|       +-- node_api_types.h        # Standard Node-API types header (mode 0644)
|-- LICENSE.txt                     # Project MIT License (mode 0644)
|-- THIRD-PARTY-NOTICES.txt         # Third-party notices (mode 0644)
|-- README.md                       # Project README (mode 0644)
+-- MANIFEST.json                   # Cryptographic manifest and metadata (mode 0644)
```

On `windows-x64`, `bin/` holds `ch.exe`, `ch-nodeapi.exe`, `ChakraCore.dll`,
`libChakraNodeApi.dll`, and (when `icu_mode=bundled`) `icu{uc,in,dt}*.dll`, while `lib/`
holds the import libraries `ChakraCore.lib` and `libChakraNodeApi.lib`.

### Co-Location Resolution, Bundled ICU, and RPATH Hygiene

The `ch` launcher dynamically loads `libChakraCore` via `GetBinaryPathWithFileNameA`
which probes the directory of the executable itself (`bin/`). To satisfy both standard
FHS layout (`lib/libChakraCore.*`) and out-of-the-box execution of `<dir>/bin/ch` without
requiring manual `DYLD_LIBRARY_PATH` or `LD_LIBRARY_PATH` overrides, UNIX packages include
a relative symlink `bin/libChakraCore.* -> ../lib/libChakraCore.*`.

For `ch-nodeapi`, binaries use `@executable_path/../lib` on macOS and `$ORIGIN/../lib` on
Linux, while shared libraries use `@loader_path` (macOS) and `$ORIGIN:$ORIGIN/../lib`
(Linux). Under `--icu-mode=auto` (the default), `build_package.py` automatically bundles
Homebrew/local `libicu{data,i18n,uc}.*.dylib` into `lib/` on macOS (rewriting
`LC_LOAD_DYLIB` to `@rpath/libicu*.dylib`, setting `@rpath` install names, and ad-hoc
codesigning all Mach-O binaries) and bundles `icu*.dll` into `bin/` on Windows; Linux
defaults to `icu_mode=external` under `auto` unless `--icu-mode=bundled` is requested.

---

## 3. Manifest Schema (`MANIFEST.json`)

Every package root includes a `MANIFEST.json` recording build metadata and the exact
file inventory with cryptographic checksums:

```json
{
  "commit": "2e691ea63...",
  "files": [
    {
      "path": "bin/ch",
      "sha256": "4b3e8e...",
      "size": 258432
    },
    {
      "path": "include/ChakraCore.h",
      "sha256": "9c12f0...",
      "size": 84120
    },
    {
      "path": "include/ChakraCoreVersion.h",
      "sha256": "1d4c9a...",
      "size": 1024
    },
    {
      "path": "include/ChakraDebug.h",
      "sha256": "5e8a3b...",
      "size": 31200
    },
    {
      "path": "lib/libChakraCore.dylib",
      "sha256": "a3b94c...",
      "size": 15420160
    },
    {
      "path": "lib/libChakraNodeApi.dylib",
      "sha256": "d4e21a...",
      "size": 384512
    }
  ],
  "git_commit": "2e691ea63...",
  "icu_libraries": [
    "libicudata.79.dylib",
    "libicui18n.79.dylib",
    "libicuuc.79.dylib"
  ],
  "icu_mode": "bundled",
  "platform": "darwin-arm64",
  "profile": "release-shared",
  "target": "darwin-arm64",
  "timestamp": "2026-01-01T00:00:00+00:00",
  "version": "2e691ea63"
}
```

The fields are:
- `version`: Engine release or build version (from `CHAKRA_CORE_VERSION`, `git describe --tags --always`, or `ChakraCoreVersion.h`).
- `target` / `platform`: Target tuple (`<os>-<arch>`, e.g. `darwin-arm64`, `linux-x64`, `windows-x64`).
- `profile` *(optional)*: Build profile name (when `--profile` is passed, e.g. `release-shared`, `release-jit`, `test`, `jit`).
- `git_commit` / `commit`: Full git commit hash of the source tree.
- `timestamp`: ISO-8601 UTC timestamp (derived deterministically from `SOURCE_DATE_EPOCH`).
- `icu_mode`: Effective ICU packaging mode (`"bundled"` or `"external"`).
- `icu_libraries` *(optional, present when `icu_mode == "bundled"`)*: Sorted list of bundled ICU shared library filenames.
- `files`: Sorted array of file records containing `path` (forward-slash normalized relative path), `size` (bytes), and `sha256` (hex-encoded SHA-256 digest).

---

## 4. Deterministic Tarball Generation

Packages are generated as gzip-compressed GNU tarballs: `chakracore-<version>-<target>.tar.gz`
(or `chakracore-<version>-<profile>-<target>.tar.gz` when `--profile` is specified).
Deterministic reproducibility across runs and environments is achieved by:

1. **Deterministic Ordering**: All files and directories are added sorted alphabetically by relative path.
2. **Fixed Source Epoch**: Tar headers and `MANIFEST.json` timestamps use `SOURCE_DATE_EPOCH` (or the pinned default epoch `1767225600`, `2026-01-01T00:00:00Z`) rather than the build wall-clock time.
3. **Normalized Ownership**: User ID `0`, Group ID `0`, user name `"root"`, group name `"root"`.
4. **Standardized File Modes**: `0755` for directories, executable binaries, and shared libraries; `0644` for headers, `pkg-config` (`.pc`) and CMake (`.cmake`) metadata, text files, and the manifest.
5. **Gzip Header Normalization**: Gzip mtime clamped to `SOURCE_DATE_EPOCH`, empty embedded header filename.
6. **Symlink Preservation**: Staged relative symlinks are added as `SYMTYPE` entries without dereferencing or duplicating target byte blocks.

Independent runs with identical inputs produce bit-for-bit identical SHA-256 archive digests.

---

## 5. Tooling (`tools/package/`)

### 5.1 `build_package.py`

Constructs the staging directory, computes the manifest, and packs the deterministic tarball.

```bash
python3 tools/package/build_package.py --prefix <install_prefix> [--profile <profile>] [--out-dir out/package/<profile>] [--icu-mode auto|bundled|external] [--version <ver>] [--target <target>]
```

Options:
- `--prefix`: Source directory containing built artifacts (e.g. `zig-out`, `out/release-shared`, or `out/release-jit`; required unless `--profile` is given -- cross-prefix fallbacks are disabled).
- `--profile`: Build profile name (recorded in `MANIFEST.json`, archive name, and default `out/package/<profile>` output directory).
- `--out-dir`: Destination directory for the generated tarball and staged package (defaults to `out/package/<profile>` when `--profile` is set, else `out/package`).
- `--icu-mode`: ICU packaging policy (`auto` [default: bundles local ICU on macOS and Windows, `external` on Linux], `bundled`, or `external`).
- `--version`: Package version string (auto-detected if omitted).
- `--target`: Target platform identifier (auto-detected if omitted, e.g. `darwin-arm64`, `linux-x64`, `windows-x64`).

### 5.2 `verify_package.py`

Validates a package directory or tarball against its `MANIFEST.json`.

```bash
python3 tools/package/verify_package.py out/package
# OR directly against a tarball:
python3 tools/package/verify_package.py out/package/chakracore-1.13.0.0-beta-darwin-arm64.tar.gz
```

Verification assertions:
- Complete `MANIFEST.json` schema validation.
- Every manifest file exists in the package.
- File size matches manifest bytes exactly.
- File SHA-256 matches manifest digest exactly.
- Executable permissions (`0755`) are enforced on binaries in `bin/` and shared libraries in `lib/`; SDK metadata files (`lib/pkgconfig/*.pc`, `lib/cmake/ChakraCore/ChakraCoreConfig.cmake`) are enforced non-executable (`0644`) with relocatable `${prefix}`/`${pcfiledir}`/`${CMAKE_CURRENT_LIST_DIR}` paths, `-DNAPI_VERSION=10`, `Libs.private:` link closures, and zero hardcoded host paths.
- No missing files and no unexpected extraneous files.

### 5.3 `test_package.py`

Performs end-to-end integration and smoke execution of the packaged binaries extracted into an isolated temporary directory with `DYLD_LIBRARY_PATH` and `LD_LIBRARY_PATH` explicitly unset:

```bash
python3 tools/package/test_package.py out/package
```

Tests performed:
1. `<dir>/bin/ch --version`: Exits 0 and outputs the ChakraCore version string.
2. `<dir>/bin/ch` snippet execution: Runs `console.log('package smoke')`, asserting exit code 0 and stdout content.
3. `<dir>/bin/ch-nodeapi` dynamic resolution: Executes `ch-nodeapi` with the compiled Node-API addon (`hello_world.node`) and driver script (`hello_world.js`), verifying dynamic loading of `libChakraCore` and `libChakraNodeApi` via `@executable_path/../lib` on macOS and `$ORIGIN/../lib` on Linux without dynamic linker failures.
4. `<dir>/bin/ch` `Intl` / ICU runtime check: Formats a localized currency string (`Intl.NumberFormat('de-DE', ...)`), verifying bundled/external ICU loads cleanly.
5. Out-of-tree CWD provider-first `dlopen`: Loads `libChakraNodeApi` from an unrelated temp CWD with `DYLD_*`/`LD_LIBRARY_PATH` unset, confirming `@loader_path` / `$ORIGIN` resolution.
6. **C11 consumer SDK compile + link + run smoke test:** Compiles a strict C11 consumer program (`-std=c11 -Wall -Wextra -Wstrict-prototypes -Werror`) against extracted `include/` + `include/nodeapi/` + `lib/` using `pkg-config --cflags --libs chakracore-nodeapi` (when `pkg-config` is installed), links `libChakraCore` + `libChakraNodeApi`, and runs the resulting binary out-of-tree to verify `JsGetVersion`, `JsGetRuntimeCapabilities`, `JsBigInt`, `JsGetContinuationPreservedEmbedderData`/`JsSetContinuationPreservedEmbedderData`, `JsDiagGetHeapStatistics`, and `chakra_nodeapi_create_env`/`napi_get_version == 10`/`chakra_nodeapi_destroy_env`.

### 5.4 `test_package_tools.py`

Hermetic unit test suite verifying packaging logic and negative controls:
- Staging directory structure and permission modes.
- Manifest schema validation and entry sorting.
- Deterministic archive bit-reproducibility across runs.
- Detection of corrupted or tampered file hashes.
- Detection of corrupted file sizes.
- Detection of missing files.
- Detection of unexpected/extraneous files.
- Detection of incorrect permission bits.
- End-to-end CLI roundtrip and smoke runner execution.

Run unit tests via:
```bash
python3 tools/package/test_package_tools.py
```

---

## 6. Build Integration (`build.zig`, `build.zig.zon`, `tools/build/linux.zig`, and `tools/build/windows.zig`)

### Build Steps and Downstream Discovery

- `zig build` installs `lib/pkgconfig/chakracore.pc`, `lib/pkgconfig/chakracore-nodeapi.pc`, and `lib/cmake/ChakraCore/ChakraCoreConfig.cmake` alongside `include/` (6 JsRT headers + 5 Node-API headers including `chakra_nodeapi_host.h`) into every prefix (`zig-out/` and `out/<profile>/`).
- Root `build.zig.zon` (Zig `0.17.0`, `.name = .chakracore`, `.version = "1.13.0"`) and named lazy paths in `build.zig` (`b.addNamedLazyPath("include", b.path("lib/Jsrt"))`, `b.addNamedLazyPath("nodeapi_include", b.path("include/nodeapi"))`) expose the public headers cleanly to downstream Zig packages.
- `zig build package`: Builds the runtime, Node-API provider, and test host, then generates the release package in `out/package/<profile>`.
- `zig build check-package`: Builds and packages artifacts, verifies the archive against `MANIFEST.json` (plus Mach-O/ELF rpath, codesign, and `.pc`/CMake metadata hygiene), and executes end-to-end smoke + C11 consumer compile/link/run tests on the extracted package.

### Running the Steps

```bash
# Package the default profile (test -> out/package/test)
mise exec -- zig build package

# Run package build + manifest verification + smoke tests
mise exec -- zig build check-package

# Package and check release-shared or release-jit profiles
mise exec -- zig build -Dprofile=release-shared check-package
mise exec -- zig build -Dprofile=release-jit check-package

# Verification on debug-static fails cleanly as expected:
mise exec -- zig build -Dprofile=debug-static check-package
# error: check-package requires a shared profile (test, release-shared, jit, or release-jit) with dynamic libraries
```
