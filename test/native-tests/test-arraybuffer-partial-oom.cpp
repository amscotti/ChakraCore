//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Regression test for Defect 5 and WebAssembly memory.grow(0) OOM safety:
//   - Partially constructed fixed/resizable ArrayBuffer must free its backing
//     buffer and reverse its Recycler external-memory charge when
//     RefCountedBuffer allocation fails.
//   - Failed RefCountedBuffer allocation in the raw-buffer constructor during
//     WebAssembly.Memory.prototype.grow(0) must NOT free the buffer still
//     owned by the live memory object (no UAF or double-free) and must roll
//     back the Recycler external-memory charge.
//
// Build (Linux against zig-out/bin/libChakraCore.so):
//   clang++ -std=c++11 -O2 -Ilib/Jsrt \
//     test/native-tests/test-arraybuffer-partial-oom.cpp \
//     zig-out/bin/libChakraCore.so -ldl -lpthread -Wl,-rpath,$PWD/zig-out/bin \
//     -o /tmp/test-arraybuffer-partial-oom

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "ChakraCore.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(__linux__) && defined(__GLIBC__)

extern "C" void* __libc_malloc(size_t size);
extern "C" void __libc_free(void* ptr);

namespace {

// Injection flags are thread-local and scoped strictly to the owner thread
// (with JsRuntimeAttributeDisableBackgroundWork enabled). Watch pointers and
// observed-free booleans are atomic so any thread calling free() is visible
// without data races.
thread_local bool g_is_owner_thread = false;
thread_local bool g_armed = false;
thread_local size_t g_watch_size = 0;
thread_local bool g_fail_next_small = false;
thread_local bool g_failed_small = false;
thread_local bool g_fail_one_small = false;
thread_local bool g_one_small_fired = false;

std::atomic<void*> g_backing_ptr{nullptr};
std::atomic<bool> g_backing_freed{false};
std::atomic<void*> g_protected_ptr{nullptr};
std::atomic<bool> g_protected_freed{false};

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
    g_backing_ptr.store(nullptr, std::memory_order_release);
    g_backing_freed.store(false, std::memory_order_release);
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
    if (g_backing_freed.load(std::memory_order_acquire)) freed_iters++;
  }
  g_backing_ptr.store(nullptr, std::memory_order_release);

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

bool EvalBool(const char* name, const char* script, bool* out) {
  JsValueRef src = JS_INVALID_REFERENCE;
  JsValueRef url = JS_INVALID_REFERENCE;
  JsValueRef res = JS_INVALID_REFERENCE;
  if (JsCreateString(script, std::strlen(script), &src) != JsNoError ||
      JsCreateString(name, std::strlen(name), &url) != JsNoError ||
      JsRun(src, JS_SOURCE_CONTEXT_NONE, url, JsParseScriptAttributeNone, &res) != JsNoError) {
    bool has_exc = false;
    (void)JsHasException(&has_exc);
    if (has_exc) {
      JsValueRef exc = JS_INVALID_REFERENCE;
      (void)JsGetAndClearException(&exc);
    }
    return false;
  }
  return JsBooleanToBool(res, out) == JsNoError;
}

int RunWasmGrowZeroCase(JsRuntimeHandle rt) {
  bool has_wasm = false;
  if (!EvalBool("check-wasm", "typeof WebAssembly === 'object' && typeof WebAssembly.Memory === 'function'", &has_wasm) ||
      !has_wasm) {
    std::printf("wasm_grow_zero: SKIP (WebAssembly unavailable)\n");
    return 0;
  }

  // Pre-parse and warm up __doGrow so calling it via JsCallFunction hits the
  // raw-buffer constructor's RefCountedBuffer allocation directly.
  const size_t kWasmBytes = 16u * 65536u;  // 1 MiB
  const char* setup =
      "var __m = new WebAssembly.Memory({ initial: 16, maximum: 20 });"
      "new Uint8Array(__m.buffer).fill(65);"
      "function __doGrow() {"
      "  try { __m.grow(0); return 'grew'; }"
      "  catch (e) { return (e instanceof RangeError) ? 'range' : ('other:' + e); }"
      "}"
      "__doGrow();"
      "__m = new WebAssembly.Memory({ initial: 16, maximum: 20 });"
      "new Uint8Array(__m.buffer).fill(65);"
      "__m.buffer;";
  JsValueRef src = JS_INVALID_REFERENCE;
  JsValueRef url = JS_INVALID_REFERENCE;
  JsValueRef ab = JS_INVALID_REFERENCE;
  if (JsCreateString(setup, std::strlen(setup), &src) != JsNoError ||
      JsCreateString("wasm-setup", 10, &url) != JsNoError ||
      JsRun(src, JS_SOURCE_CONTEXT_NONE, url, JsParseScriptAttributeNone, &ab) != JsNoError) {
    std::printf("FAIL: wasm_grow_zero setup\n");
    return 1;
  }

  uint8_t* data = nullptr;
  unsigned int len = 0;
  if (JsGetArrayBufferStorage(ab, &data, &len) != JsNoError || data == nullptr || len != kWasmBytes) {
    std::printf("FAIL: wasm_grow_zero storage (len=%u)\n", len);
    return 1;
  }

  JsValueRef global = JS_INVALID_REFERENCE;
  JsPropertyIdRef id = JS_INVALID_REFERENCE;
  JsValueRef fn = JS_INVALID_REFERENCE;
  if (JsGetGlobalObject(&global) != JsNoError ||
      JsCreatePropertyId("__doGrow", 8, &id) != JsNoError ||
      JsGetProperty(global, id, &fn) != JsNoError) {
    std::printf("FAIL: wasm_grow_zero get __doGrow\n");
    return 1;
  }

  (void)JsCollectGarbage(rt);
  (void)JsCollectGarbage(rt);
  size_t m0 = 0;
  (void)JsGetRuntimeMemoryUsage(rt, &m0);

  const int kIters = 10;
  int fired_iters = 0;
  int range_iters = 0;
  for (int i = 0; i < kIters; ++i) {
    g_protected_freed.store(false, std::memory_order_release);
    g_protected_ptr.store(data, std::memory_order_release);
    g_one_small_fired = false;
    g_fail_one_small = true;
    JsValueRef res = JS_INVALID_REFERENCE;
    JsErrorCode err = JsCallFunction(fn, &global, 1, &res);
    g_fail_one_small = false;

    // Stop the isolated process immediately without reading the buffer or
    // disposing the runtime (which could double-free if the bug returned).
    if (g_protected_freed.load(std::memory_order_acquire)) {
      g_protected_ptr.store(nullptr, std::memory_order_release);
      std::printf("FAIL: wasm_grow_zero protected storage freed at iter %d\n", i);
      std::fflush(stdout);
      std::_Exit(1);
    }

    if (err != JsNoError) {
      std::printf("FAIL: wasm_grow_zero iter %d JsCallFunction err=%d\n",
                  i, static_cast<int>(err));
      g_protected_ptr.store(nullptr, std::memory_order_release);
      return 1;
    }

    char tag[32]{};
    size_t tag_len = 0;
    (void)JsCopyString(res, tag, sizeof(tag) - 1, &tag_len);
    tag[tag_len] = '\0';

    if (g_one_small_fired) fired_iters++;
    if (std::strcmp(tag, "range") == 0) range_iters++;
  }
  g_protected_ptr.store(nullptr, std::memory_order_release);

  const char* verify_script =
      "(function() {"
      "  var u = new Uint8Array(__m.buffer);"
      "  if (u.length !== 1048576) return false;"
      "  for (var i = 0; i < u.length; i++) { if (u[i] !== 65) return false; }"
      "  return true;"
      "})()";
  bool bytes_ok = false;
  if (!EvalBool("wasm-verify", verify_script, &bytes_ok)) {
    bytes_ok = false;
  }

  (void)JsCollectGarbage(rt);
  size_t m1 = 0;
  (void)JsGetRuntimeMemoryUsage(rt, &m1);
  long long delta = static_cast<long long>(m1) - static_cast<long long>(m0);

  std::printf("wasm_grow_zero: iters=%d fired=%d range=%d freed_live=0 bytes_ok=%d mem_delta=%lld\n",
              kIters, fired_iters, range_iters, bytes_ok ? 1 : 0, delta);
  if (fired_iters != kIters || range_iters != kIters || !bytes_ok ||
      delta >= static_cast<long long>(kWasmBytes)) {
    std::printf("FAIL: wasm_grow_zero\n");
    return 1;
  }
  return 0;
}

}  // namespace

extern "C" void* malloc(size_t size) {
  if (g_is_owner_thread) {
    if (g_fail_one_small && size > 0 && size <= 64) {
      g_fail_one_small = false;
      g_one_small_fired = true;
      return nullptr;
    }
    if (g_armed && g_fail_next_small && size > 0 && size <= 64) {
      g_fail_next_small = false;
      g_failed_small = true;
      return nullptr;
    }
  }
  void* ptr = __libc_malloc(size);
  if (g_is_owner_thread && g_armed &&
      g_backing_ptr.load(std::memory_order_relaxed) == nullptr &&
      size == g_watch_size && ptr != nullptr) {
    g_backing_ptr.store(ptr, std::memory_order_release);
    g_fail_next_small = true;
  }
  return ptr;
}

extern "C" void free(void* ptr) {
  if (ptr != nullptr) {
    if (ptr == g_backing_ptr.load(std::memory_order_acquire)) {
      g_backing_freed.store(true, std::memory_order_release);
    }
    if (ptr == g_protected_ptr.load(std::memory_order_acquire)) {
      g_protected_freed.store(true, std::memory_order_release);
    }
  }
  __libc_free(ptr);
}

int main() {
  JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
  JsContextRef ctx = JS_INVALID_REFERENCE;
  const JsRuntimeAttributes attrs = static_cast<JsRuntimeAttributes>(
      JsRuntimeAttributeDisableFatalOnOOM | JsRuntimeAttributeDisableBackgroundWork);
  if (JsCreateRuntime(attrs, nullptr, &rt) != JsNoError ||
      JsCreateContext(rt, &ctx) != JsNoError ||
      JsSetCurrentContext(ctx) != JsNoError) {
    std::printf("FAIL: runtime setup\n");
    return 1;
  }

  g_is_owner_thread = true;
  const size_t kSize = 3000000;
  int fails = 0;
  fails += RunCase(rt, "fixed_ab_3mb",
                   "try { new ArrayBuffer(3000000); } catch (e) { 'caught'; }",
                   kSize);
  fails += RunCase(rt, "resizable_ab_3mb",
                   "try { new ArrayBuffer(1024, { maxByteLength: 3000000 }); } catch (e) { 'caught'; }",
                   kSize);
  fails += RunWasmGrowZeroCase(rt);
  g_is_owner_thread = false;

  (void)JsSetCurrentContext(JS_INVALID_REFERENCE);
  (void)JsDisposeRuntime(rt);
  std::printf("TEST_ARRAYBUFFER_PARTIAL_OOM: %s (%d failures)\n",
              fails == 0 ? "PASS" : "FAIL", fails);
  return fails == 0 ? 0 : 1;
}

#else

int main() {
  std::printf("TEST_ARRAYBUFFER_PARTIAL_OOM: PASS (SKIP: requires glibc)\n");
  return 0;
}

#endif
