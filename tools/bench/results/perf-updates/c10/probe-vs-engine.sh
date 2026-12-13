#!/bin/sh
#-------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
# Compiles one version of coerce_probe.cpp against one engine library and runs it.
# Usage: probe-vs-engine.sh <probe.cpp> <libChakraCore.dylib> <label>
set -eu
REPO=$(cd "$(dirname "$0")/../../.." && pwd); cd "$REPO"
eval "$(sed '/^WORK=/,$d' test/nodeapi/probes/run_coerce_probe.sh)"
W=$(mktemp -d "${TMPDIR:-/tmp}/coerce-probe-x.XXXXXX"); trap 'rm -rf "$W"' EXIT
run_zig c++ $CXXFLAGS lib/NodeApi/NodeApiEnv.cpp lib/NodeApi/NodeApiLifetime.cpp lib/NodeApi/NodeApiRefs.cpp lib/NodeApi/NodeApiScopes.cpp lib/NodeApi/NodeApiBinary.cpp lib/NodeApi/NodeApiPromise.cpp lib/NodeApi/NodeApiScript.cpp lib/NodeApi/NodeApiWrap.cpp lib/NodeApi/NodeApiAsyncContext.cpp lib/NodeApi/NodeApiValues.cpp lib/NodeApi/NodeApiObjects.cpp lib/NodeApi/NodeApiFunctions.cpp lib/NodeApi/NodeApiErrorsImpl.cpp "$1" "$2" $LINK_SYSTEM $RPATH_FLAG -o "$W/probe" > "$W/build.log" 2>&1
cp "$2" "$W/libChakraCore.dylib"
set +e; "$W/probe" > "$W/run.log" 2>&1; rc=$?; set -e
echo "== $3: exit $rc"; grep -E "symbol NULL-desc: description|COERCE_PROBE" "$W/run.log" | cut -c1-140
