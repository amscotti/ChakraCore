#!/bin/sh
#-------------------------------------------------------------------------------------------------------
# Copyright (c) ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
# Static-review OOM regression probe runner (Defects 3, 4, and TSFN release OOM).
#
# Builds static_review_oom_probe.cpp + the provider TUs against the test-profile
# engine shared library (using the system C++ compiler on Linux so libstdc++
# exercises allocating std::deque, and `zig c++` on macOS to avoid host ld64
# `___dso_handle` fixup errors) and runs it.
#
# Env overrides:
#   CC_GATE_LOCK=path  Optional gate-lock wrapper script (disabled by default)
#   SKIP_BUILD=1       reuse already-built engine dylibs (CI fast path)
#
# Usage (from the repo root; engines build first unless SKIP_BUILD=1):
#   sh test/nodeapi/probes/run_static_review_oom_probe.sh

set -eu

REPO=$(cd "$(dirname "$0")/../../.." && pwd)
cd "$REPO"

GATE=${CC_GATE_LOCK:-}

run_zig() {
  if [ -n "$GATE" ] && [ -x "$GATE" ]; then
    "$GATE" mise exec -- zig "$@"
  elif command -v mise >/dev/null 2>&1; then
    mise exec -- zig "$@"
  else
    zig "$@"
  fi
}

if [ "$(uname -s)" = "Linux" ]; then
  ENGINE_NAME="libChakraCore.so"
  ENGINE_TEST="zig-out/bin/libChakraCore.so"
  LINK_SYSTEM="-ldl -lpthread"
  RPATH_FLAG="-Wl,-rpath,\$ORIGIN"
  if command -v clang++ >/dev/null 2>&1; then
    CXX_BIN="clang++"
  elif command -v g++ >/dev/null 2>&1; then
    CXX_BIN="g++"
  else
    echo "run_static_review_oom_probe: no system C++ compiler found" >&2
    exit 1
  fi
  CXXFLAGS="-std=gnu++17 -O2 -g -Wno-date-time -DNAPI_VERSION=10 -DCHAKRA_NODEAPI_TEST_HOOKS -Ilib/Jsrt -Iinclude/nodeapi -Ilib/NodeApi"
  run_probe_cxx() { "$CXX_BIN" "$@"; }
elif [ "$(uname -s)" = "Darwin" ]; then
  ARCH=$(uname -m)
  case "$ARCH" in
    arm64|aarch64)
      ZIG_ARCH="aarch64"
      MCPU_FLAG="-mcpu=apple_m1"
      ;;
    x86_64)
      ZIG_ARCH="x86_64"
      MCPU_FLAG=""
      ;;
    *)
      echo "run_static_review_oom_probe: unsupported macOS architecture: $ARCH" >&2
      exit 1
      ;;
  esac
  MACOS_MAJOR=$(sw_vers -productVersion 2>/dev/null | cut -d. -f1 || true)
  if [ -z "$MACOS_MAJOR" ]; then
    MACOS_MAJOR=$(xcrun --show-sdk-version 2>/dev/null | cut -d. -f1 || true)
  fi
  if [ -z "$MACOS_MAJOR" ]; then
    MACOS_MAJOR="14"
  fi
  TARGET="${ZIG_ARCH}-macos.${MACOS_MAJOR}.0"
  SDK=$(xcrun --show-sdk-path 2>/dev/null || true)
  if [ -z "$SDK" ]; then
    echo "run_static_review_oom_probe: cannot locate macOS SDK (xcrun failed)" >&2
    exit 1
  fi
  ENGINE_NAME="libChakraCore.dylib"
  ENGINE_TEST="zig-out/bin/libChakraCore.dylib"
  LINK_SYSTEM="-framework CoreFoundation -framework Security"
  RPATH_FLAG="-Wl,-rpath,@executable_path"
  CXX_BIN="zig c++"
  CXXFLAGS="-target $TARGET -std=gnu++17 -O2 -g ${MCPU_FLAG:+$MCPU_FLAG }-Wno-date-time -DNAPI_VERSION=10 -DCHAKRA_NODEAPI_TEST_HOOKS -Ilib/Jsrt -Iinclude/nodeapi -Ilib/NodeApi -F/System/Library/Frameworks"
  run_probe_cxx() { run_zig c++ --sysroot "$SDK" -isystem "$SDK/usr/include" "$@"; }
else
  echo "run_static_review_oom_probe: unsupported OS: $(uname -s)" >&2
  exit 1
fi

run_profile() {
  profile="$1"
  engine_lib="$2"
  out_bin="$3"

  echo "===== profile: $profile (engine: $engine_lib, cxx: $CXX_BIN) ====="
  if [ ! -f "$engine_lib" ]; then
    echo "run_static_review_oom_probe: engine dylib missing for $profile: $engine_lib" >&2
    echo "hint: run it via: zig build libChakraNodeApi" >&2
    return 1
  fi
  # shellcheck disable=SC2086
  run_probe_cxx $CXXFLAGS \
    lib/NodeApi/NodeApiEnv.cpp \
    lib/NodeApi/NodeApiLifetime.cpp \
    lib/NodeApi/NodeApiRefs.cpp \
    lib/NodeApi/NodeApiScopes.cpp \
    lib/NodeApi/NodeApiValues.cpp \
    lib/NodeApi/NodeApiErrorsImpl.cpp \
    lib/NodeApi/NodeApiObjects.cpp \
    lib/NodeApi/NodeApiFunctions.cpp \
    lib/NodeApi/NodeApiBinary.cpp \
    lib/NodeApi/NodeApiPromise.cpp \
    lib/NodeApi/NodeApiScript.cpp \
    lib/NodeApi/NodeApiWrap.cpp \
    lib/NodeApi/NodeApiBuffers.cpp \
    lib/NodeApi/NodeApiAsync.cpp \
    lib/NodeApi/NodeApiAsyncContext.cpp \
    lib/NodeApi/NodeApiHost.cpp \
    test/nodeapi/probes/static_review_oom_probe.cpp \
    "$engine_lib" \
    $LINK_SYSTEM \
    $RPATH_FLAG \
    -o "$out_bin"
  cp "$engine_lib" "$(dirname "$out_bin")/$ENGINE_NAME"
  "$out_bin"
}

WORK=$(mktemp -d "${TMPDIR:-/tmp}/static-review-oom-probe.XXXXXX")
trap 'rm -rf "$WORK"' EXIT

if [ "${SKIP_BUILD:-0}" != "1" ]; then
  echo "===== building test-profile engine (zig build libChakraNodeApi) ====="
  run_zig build libChakraNodeApi
fi

rc=0
run_profile "test" "$REPO/$ENGINE_TEST" "$WORK/static-review-oom-probe-test" || rc=$?

if [ $rc -ne 0 ]; then
  echo "run_static_review_oom_probe: FAILED (see output above)" >&2
  exit 1
fi
echo "run_static_review_oom_probe: ALL PASS (test)"
