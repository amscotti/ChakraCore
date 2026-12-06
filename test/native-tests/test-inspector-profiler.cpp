//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Focused C++ JsRT regression tests for Wave H1-B2 Inspector Profiler & Async Stack Trace hooks:
// 1. JsDiagGetHeapStatistics (structSize validation, allocation growth, GC shrink, external memory).
// 2. JsDiagTakeHeapSnapshot (DevTools .heapsnapshot JSON schema, zero getter/Proxy side effects,
//    reentrancy rejection, bounded chunks, and clean early callback abort).
// 3. JsDiagStartCpuProfiler / JsDiagStopCpuProfiler (DevTools Profiler.Profile JSON, hot function
//    samples/timeDeltas, start+dispose without explicit stop).
// 4. JsDiagSetAsyncStackTraceDepth / JsDiagGetAsyncStackTrace (3-level nested async/await chain,
//    depth capping, bounded await-loop retention, and depth=0 disable).

#include "jsrt_inspector_profiler_tests.h"
#include <stdio.h>

int main()
{
    JsrtInspectorProfilerTests::ScrubStack();
    if (JsrtInspectorProfilerTests::RunAll() != 0)
    {
        return 1;
    }
    printf("PASS\n");
    return 0;
}
