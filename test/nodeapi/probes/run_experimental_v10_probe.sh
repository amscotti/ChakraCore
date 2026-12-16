#!/bin/sh
#-------------------------------------------------------------------------------------------------------
# Copyright (c) ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
# N-P1-5 experimental v10 Node-API probe runner (pure C11 against exported
# libChakraNodeApi + libChakraCore).
#
# Usage (from repo root; builds engines/providers unless SKIP_BUILD=1):
#   sh test/nodeapi/probes/run_experimental_v10_probe.sh
#   SKIP_BUILD=1 sh test/nodeapi/probes/run_experimental_v10_probe.sh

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
  TARGET="x86_64-linux-gnu"
  ENGINE_NAME="libChakraCore.so"
  NODEAPI_NAME="libChakraNodeApi.so"
  ENGINE_TEST="zig-out/lib/libChakraCore.so"
  NODEAPI_TEST="zig-out/lib/libChakraNodeApi.so"
  LINK_SYSTEM="-ldl -lpthread"
  RPATH_FLAG="-Wl,-rpath,\$ORIGIN"
  CFLAGS="-target $TARGET -std=c11 -O2 -g -Wall -Wextra -Werror -DNAPI_VERSION=10 -Iinclude/nodeapi -Ilib/Jsrt -isystem /usr/include"
else
  TARGET="aarch64-macos.26.0"
  SDK="${NODEAPI_SDK:-$(xcrun --show-sdk-path 2>/dev/null || true)}"
  if [ -z "$SDK" ]; then
    echo "run_experimental_v10_probe: cannot locate macOS SDK (xcrun failed)" >&2
    exit 1
  fi
  ENGINE_NAME="libChakraCore.dylib"
  NODEAPI_NAME="libChakraNodeApi.dylib"
  ENGINE_TEST="zig-out/lib/libChakraCore.dylib"
  NODEAPI_TEST="zig-out/lib/libChakraNodeApi.dylib"
  LINK_SYSTEM="-framework CoreFoundation -framework Security"
  RPATH_FLAG="-Wl,-rpath,@executable_path"
  CFLAGS="-target $TARGET --sysroot $SDK -std=c11 -O2 -g -mcpu=apple_m1 -Wall -Wextra -Werror -DNAPI_VERSION=10 -Iinclude/nodeapi -Ilib/Jsrt -isystem $SDK/usr/include -F/System/Library/Frameworks"
fi

run_profile() {
  profile="$1"
  engine_lib="$2"
  nodeapi_lib="$3"
  out_bin="$4"

  echo "===== profile: $profile (provider: $nodeapi_lib, engine: $engine_lib) ====="
  if [ ! -f "$engine_lib" ] || [ ! -f "$nodeapi_lib" ]; then
    echo "run_experimental_v10_probe: missing dylib for $profile" >&2
    return 1
  fi
  # shellcheck disable=SC2086
  run_zig cc $CFLAGS \
    test/nodeapi/probes/experimental_v10_probe.c \
    "$nodeapi_lib" \
    "$engine_lib" \
    $LINK_SYSTEM \
    $RPATH_FLAG \
    -o "$out_bin"
  out_dir=$(dirname "$out_bin")
  cp "$engine_lib" "$out_dir/$ENGINE_NAME"
  if [ "$(uname -s)" = "Darwin" ]; then
    cp "$engine_lib" "$out_dir/libChakraCore.1.dylib" 2>/dev/null || true
    cp "$engine_lib" "$out_dir/libChakraCore.1.0.0.dylib" 2>/dev/null || true
  fi
  cp "$nodeapi_lib" "$out_dir/$NODEAPI_NAME"
  "$out_bin"
}

WORK=$(mktemp -d "${TMPDIR:-/tmp}/experimental-v10-probe.XXXXXX")
trap 'rm -rf "$WORK"' EXIT

if [ "${SKIP_BUILD:-0}" != "1" ]; then
  echo "===== building test-profile install + libChakraNodeApi ====="
  if [ "$(uname -s)" = "Darwin" ]; then
    run_zig build install libChakraNodeApi -Dsdk-path="$SDK"
    if [ "${TEST_ONLY:-0}" != "1" ]; then
      echo "===== building jit-profile install + libChakraNodeApi ====="
      run_zig build -Dprofile=jit --prefix out/jit install libChakraNodeApi -Dsdk-path="$SDK"
    fi
  else
    run_zig build install libChakraNodeApi
  fi
fi

rc=0
run_profile "test" "$REPO/$ENGINE_TEST" "$REPO/$NODEAPI_TEST" "$WORK/experimental-v10-probe-test" || rc=$?
if [ "$(uname -s)" != "Linux" ] && [ "${TEST_ONLY:-0}" != "1" ]; then
  JIT_ENGINE="$REPO/out/jit/lib/libChakraCore.dylib"
  if [ ! -f "$JIT_ENGINE" ] && [ -f "$REPO/out/jit/bin/libChakraCore.dylib" ]; then
    JIT_ENGINE="$REPO/out/jit/bin/libChakraCore.dylib"
  fi
  run_profile "jit" "$JIT_ENGINE" "$REPO/out/jit/lib/libChakraNodeApi.dylib" "$WORK/experimental-v10-probe-jit" || rc=$?
fi

if [ $rc -ne 0 ]; then
  echo "run_experimental_v10_probe: FAILED (see output above)" >&2
  exit 1
fi
if [ "$(uname -s)" = "Linux" ] || [ "${TEST_ONLY:-0}" = "1" ]; then
  echo "run_experimental_v10_probe: ALL PASS (test)"
else
  echo "run_experimental_v10_probe: ALL PASS (test + jit)"
fi
