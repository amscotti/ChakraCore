//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Regression test for Defect 5: partially constructed ArrayBuffer must free
// its backing buffer and reverse its Recycler external-memory charge when
// RefCountedBuffer allocation fails.
//
// Build (Linux against zig-out/bin/libChakraCore.so):
//   clang++ -std=gnu++17 -O2 -Ilib/Jsrt \
//     test/native-tests/test-arraybuffer-partial-oom.cpp \
//     zig-out/bin/libChakraCore.so -ldl -lpthread -Wl,-rpath,$PWD/zig-out/bin \
//     -o /tmp/test-arraybuffer-partial-oom

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "ChakraCore.h"

#include <cstddef>
#include <cstdio>
#include <cstring>

#if defined(__linux__) && defined(__GLIBC__)

extern "C" void* __libc_malloc(size_t size);
extern "C" void __libc_free(void* ptr);

namespace {

bool g_armed = false;
size_t g_watch_size = 0;
void* g_backing_ptr = nullptr;
bool g_fail_next_small = false;
bool g_failed_small = false;
bool g_backing_freed = false;

int RunCase(JsRuntimeHandle rt, const char* name, const char* script, size_t sz) {
  JsValueRef src = JS_INVALID_REFERENCE;
  JsValueRef url = JS_INVALID_REFERENCE;
  JsValueRef res = JS_INVALID_REFERENCE;
  if (JsCreateString(script, std::strlen(script), &src) != JsNoError ||
      JsCreateString(name, std::strlen(name), &url) != JsNoError) {
    std::printf("FAIL: %s string create\n", name);
    return 1;
  }

  // Warm up script and GC heap pages, then drop the warmup result before measuring.
  (void)JsRun(src, JS_SOURCE_CONTEXT_NONE, url, JsParseScriptAttributeNone, &res);
  res = JS_INVALID_REFERENCE;
  (void)JsCollectGarbage(rt);
  (void)JsCollectGarbage(rt);

  size_t m0 = 0;
  (void)JsGetRuntimeMemoryUsage(rt, &m0);

  const int kIters = 10;
  int failed_iters = 0;
  int freed_iters = 0;
  for (int i = 0; i < kIters; ++i) {
    g_backing_ptr = nullptr;
    g_backing_freed = false;
    g_failed_small = false;
    g_fail_next_small = false;
    g_watch_size = sz;
    g_armed = true;
    (void)JsRun(src, JS_SOURCE_CONTEXT_NONE, url, JsParseScriptAttributeNone, &res);
    g_armed = false;
    g_fail_next_small = false;
    bool has_exc = false;
    (void)JsHasException(&has_exc);
    if (has_exc) {
      JsValueRef exc = JS_INVALID_REFERENCE;
      (void)JsGetAndClearException(&exc);
    }
    if (g_failed_small) failed_iters++;
    if (g_backing_freed) freed_iters++;
  }

  res = JS_INVALID_REFERENCE;
  (void)JsCollectGarbage(rt);
  size_t m1 = 0;
  (void)JsGetRuntimeMemoryUsage(rt, &m1);
  long long delta = static_cast<long long>(m1) - static_cast<long long>(m0);
  std::printf("%s: iters=%d failed_small=%d freed=%d mem_delta=%lld\n",
              name, kIters, failed_iters, freed_iters, delta);

  if (failed_iters != kIters || freed_iters != kIters || delta >= static_cast<long long>(sz)) {
    std::printf("FAIL: %s\n", name);
    return 1;
  }
  return 0;
}

}  // namespace

extern "C" void* malloc(size_t size) {
  if (g_armed && g_fail_next_small && size > 0 && size <= 64) {
    g_fail_next_small = false;
    g_failed_small = true;
    return nullptr;
  }
  void* ptr = __libc_malloc(size);
  if (g_armed && g_backing_ptr == nullptr && size == g_watch_size && ptr != nullptr) {
    g_backing_ptr = ptr;
    g_fail_next_small = true;
  }
  return ptr;
}

extern "C" void free(void* ptr) {
  if (g_backing_ptr != nullptr && ptr == g_backing_ptr) {
    g_backing_freed = true;
  }
  __libc_free(ptr);
}

int main() {
  JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
  JsContextRef ctx = JS_INVALID_REFERENCE;
  if (JsCreateRuntime(JsRuntimeAttributeDisableFatalOnOOM, nullptr, &rt) != JsNoError ||
      JsCreateContext(rt, &ctx) != JsNoError ||
      JsSetCurrentContext(ctx) != JsNoError) {
    std::printf("FAIL: runtime setup\n");
    return 1;
  }

  constexpr size_t kSize = 3000000;
  int fails = 0;
  fails += RunCase(rt, "fixed_ab_3mb",
                   "try { new ArrayBuffer(3000000); } catch (e) { 'caught'; }",
                   kSize);
  fails += RunCase(rt, "resizable_ab_3mb",
                   "try { new ArrayBuffer(1024, { maxByteLength: 3000000 }); } catch (e) { 'caught'; }",
                   kSize);

  (void)JsSetCurrentContext(JS_INVALID_REFERENCE);
  (void)JsDisposeRuntime(rt);
  std::printf("TEST_ARRAYBUFFER_PARTIAL_OOM: %s (%d failures)\n",
              fails == 0 ? "PASS" : "FAIL", fails);
  return fails == 0 ? 0 : 1;
}

#else

int main() {
  std::printf("TEST_ARRAYBUFFER_PARTIAL_OOM: SKIP (requires glibc)\n");
  return 0;
}

#endif
