//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Regression test for static-review Defects 3, 4, TSFN release OOM,
// scope-open failure cleanup ordering, and env teardown under OOM:
//   - External ArrayBuffer finalizer record must queue while OOM is active,
//     fire once on explicit drain, and not fire again at destroy.
//   - No std::bad_alloc may escape chakra_nodeapi_create_env,
//     chakra_nodeapi_destroy_env, or napi_release_threadsafe_function
//     (especially under libstdc++, where empty std::deque allocates).
//   - If an accepted TSFN payload cannot open its implicit delivery scope,
//     call_js_cb(NULL, NULL, context, data) runs before thread_finalize_cb.
//   - Env teardown finalizes remaining live TSFNs even when allocations fail.
//
// Build (Linux, system clang++/libstdc++ against zig-out/bin/libChakraCore.so):
//   clang++ -std=gnu++17 -O2 -DNAPI_VERSION=10 -DCHAKRA_NODEAPI_TEST_HOOKS \
//     -Ilib/Jsrt -Iinclude/nodeapi -Ilib/NodeApi \
//     lib/NodeApi/NodeApi*.cpp test/nodeapi/probes/static_review_oom_probe.cpp \
//     zig-out/bin/libChakraCore.so -ldl -lpthread -Wl,-rpath,$PWD/zig-out/bin \
//     -o /tmp/static_review_oom_probe

#include "NodeApiAsync.h"
#include "NodeApiBinary.h"
#include "NodeApiEnv.h"
#include "NodeApiHostApi.h"
#include "NodeApiPromise.h"
#include "ChakraCommon.h"
#include "ChakraCore.h"
#include "js_native_api.h"
#include "node_api.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

namespace {

thread_local bool g_inject_throw_new = false;
thread_local int g_fail_new_countdown = -1;
thread_local int g_injected_count = 0;

int g_failures = 0;

void Check(bool cond, const char* msg) {
  if (!cond) {
    g_failures++;
    std::printf("FAIL: %s\n", msg);
  }
}

__attribute__((noinline))
void ScrubStack() {
  volatile uintptr_t buf[1024];
  for (size_t i = 0; i < 1024; ++i) buf[i] = 0;
}

__attribute__((noinline))
JsErrorCode CreateUnrootedExternalAb(napi_env env, void* data,
                                     node_api_basic_finalize cb, void* hint) {
  napi_handle_scope sc = nullptr;
  napi_status s = napi_open_handle_scope(env, &sc);
  if (s != napi_ok) return JsErrorInvalidArgument;
  napi_value ab = nullptr;
  s = napi_create_external_arraybuffer(env, data, 64, cb, hint, &ab);
  (void)napi_close_handle_scope(env, sc);
  return s == napi_ok ? JsNoError : JsErrorInvalidArgument;
}

struct ExtFinState {
  int calls = 0;
  unsigned char buf[64]{};
};

void ExtFinCb(napi_env, void*, void* hint) {
  auto* st = static_cast<ExtFinState*>(hint);
  if (st != nullptr) st->calls++;
}

bool RefusingPostTask(void*, void (*)(void*), void*) { return false; }
bool RefusingPostWork(void*, void (*)(void*), void (*)(void*), void*) { return false; }

struct MiniTask {
  void (*fn)(void*) = nullptr;
  void* arg = nullptr;
};

struct MiniHost {
  MiniTask tasks[8]{};
  int task_head = 0;
  int task_tail = 0;
  bool refuse_post_task = false;
  int ref_calls = 0;
  int unref_calls = 0;
};

bool MiniPostTask(void* ctx, void (*fn)(void*), void* arg) {
  auto* h = static_cast<MiniHost*>(ctx);
  if (h->refuse_post_task || h->task_tail >= 8) return false;
  h->tasks[h->task_tail++] = MiniTask{fn, arg};
  return true;
}

void MiniRefLoop(void* ctx) { static_cast<MiniHost*>(ctx)->ref_calls++; }
void MiniUnrefLoop(void* ctx) { static_cast<MiniHost*>(ctx)->unref_calls++; }

void MiniPump(MiniHost* h) {
  while (h->task_head < h->task_tail) {
    MiniTask t = h->tasks[h->task_head++];
    if (t.fn != nullptr) t.fn(t.arg);
  }
}

void TestExternalAbQueueOom(JsRuntimeHandle rt, JsContextRef ctx) {
  (void)JsSetCurrentContext(ctx);
  napi_env env = chakra_nodeapi_create_env(rt, ctx, "d3", nullptr, nullptr);
  Check(env != nullptr, "d3: create_env");
  if (!env) return;

  ExtFinState st;
  size_t live0 = NodeApiBinary_ExternalLiveCount();
  Check(CreateUnrootedExternalAb(env, st.buf, ExtFinCb, &st) == JsNoError,
        "d3: create external AB");
  Check(NodeApiBinary_ExternalLiveCount() == live0 + 1,
        "d3: live record incremented");

  g_injected_count = 0;
  g_inject_throw_new = true;
  for (int i = 0; i < 8 && NodeApiBinary_ExternalQueuedCount() == 0; ++i) {
    ScrubStack();
    (void)JsCollectGarbage(rt);
  }
  const size_t queued_before_disarm = NodeApiBinary_ExternalQueuedCount();
  g_inject_throw_new = false;

  Check(queued_before_disarm == 1, "d3: external record queued while OOM active");
  Check(st.calls == 0, "d3: callback not yet invoked before drain");

  (void)chakra_nodeapi_drain_finalizers(env);
  Check(st.calls == 1, "d3: finalizer fired once after explicit drain");
  Check(NodeApiBinary_ExternalQueuedCount() == 0, "d3: queue empty after drain");

  chakra_nodeapi_destroy_env(env);
  Check(st.calls == 1, "d3: no extra callback at destroy");
  Check(NodeApiBinary_ExternalLiveCount() == live0, "d3: no leaked live record");
  Check(NodeApiBinary_ExternalQueuedCount() == 0, "d3: no stranded queued record");
}

void TestEnvBoundaryNoThrow(JsRuntimeHandle rt, JsContextRef ctx) {
  (void)JsSetCurrentContext(ctx);

  bool create_escaped = false;
  for (int n = 0; n < 32; ++n) {
    g_injected_count = 0;
    g_fail_new_countdown = n;
    napi_env env = nullptr;
    try {
      env = chakra_nodeapi_create_env(rt, ctx, "d4-create", nullptr, nullptr);
    } catch (...) {
      create_escaped = true;
      g_fail_new_countdown = -1;
      break;
    }
    g_fail_new_countdown = -1;
    if (env != nullptr) {
      chakra_nodeapi_destroy_env(env);
    }
  }
  Check(!create_escaped, "d4: no exception escaped chakra_nodeapi_create_env");

  bool destroy_escaped = false;
  for (int n = 0; n < 32; ++n) {
    napi_env env = chakra_nodeapi_create_env(rt, ctx, "d4-destroy", nullptr, nullptr);
    if (env == nullptr) continue;
    g_injected_count = 0;
    g_fail_new_countdown = n;
    try {
      chakra_nodeapi_destroy_env(env);
    } catch (...) {
      destroy_escaped = true;
      g_fail_new_countdown = -1;
      break;
    }
    g_fail_new_countdown = -1;
  }
  Check(!destroy_escaped, "d4: no exception escaped chakra_nodeapi_destroy_env");
}

void TestTsfnReleaseNoThrow(JsRuntimeHandle rt, JsContextRef ctx) {
  (void)JsSetCurrentContext(ctx);
  chakra_nodeapi_host_services svc{};
  svc.struct_size = sizeof(svc);
  svc.abi_version = CHAKRA_NODEAPI_HOST_ABI_VERSION;
  svc.post_task = &RefusingPostTask;
  svc.post_work = &RefusingPostWork;

  bool release_escaped = false;
  for (int n = 0; n < 16; ++n) {
    napi_env env = chakra_nodeapi_create_env(rt, ctx, "tsfn-oom", &svc, nullptr);
    Check(env != nullptr, "tsfn-oom: create_env");
    if (env == nullptr) continue;
    napi_handle_scope sc = nullptr;
    Check(napi_open_handle_scope(env, &sc) == napi_ok, "tsfn-oom: open scope");
    napi_value name = nullptr;
    Check(napi_create_string_utf8(env, "t", NAPI_AUTO_LENGTH, &name) == napi_ok,
          "tsfn-oom: create name");
    JsValueRef src = JS_INVALID_REFERENCE;
    JsValueRef url = JS_INVALID_REFERENCE;
    JsValueRef fn = JS_INVALID_REFERENCE;
    Check(JsCreateString("(function(){})", 14, &src) == JsNoError, "tsfn-oom: src");
    Check(JsCreateString("t.js", 4, &url) == JsNoError, "tsfn-oom: url");
    Check(JsRun(src, JS_SOURCE_CONTEXT_NONE, url, JsParseScriptAttributeNone, &fn) == JsNoError,
          "tsfn-oom: JsRun");
    napi_threadsafe_function tsfn = nullptr;
    Check(napi_create_threadsafe_function(
              env, reinterpret_cast<napi_value>(fn), nullptr, name, 0, 1,
              nullptr, nullptr, nullptr, nullptr, &tsfn) == napi_ok &&
              tsfn != nullptr,
          "tsfn-oom: create tsfn");
    (void)napi_close_handle_scope(env, sc);

    g_injected_count = 0;
    g_fail_new_countdown = n;
    napi_status rel = napi_ok;
    try {
      rel = napi_release_threadsafe_function(tsfn, napi_tsfn_release);
    } catch (...) {
      release_escaped = true;
      g_fail_new_countdown = -1;
      chakra_nodeapi_destroy_env(env);
      break;
    }
    g_fail_new_countdown = -1;
    Check(rel == napi_generic_failure,
          "tsfn-oom: refused finalize post returns generic_failure");
    chakra_nodeapi_destroy_env(env);
  }
  Check(!release_escaped, "tsfn-oom: no exception escaped napi_release_threadsafe_function");
}

struct OrderState {
  int events[4]{};  // 1 = normal call, 2 = null-env abort, 3 = finalize
  int count = 0;
  void Push(int ev) {
    if (count < 4) events[count++] = ev;
  }
};

void OrderCallJs(napi_env env, napi_value js_cb, void* ctx, void*) {
  auto* st = static_cast<OrderState*>(ctx);
  st->Push((env == nullptr || js_cb == nullptr) ? 2 : 1);
}

void OrderFinalize(napi_env, void*, void* hint) {
  static_cast<OrderState*>(hint)->Push(3);
}

void TestTsfnScopeFailureOrdersAbortBeforeFinalize(JsRuntimeHandle rt, JsContextRef ctx) {
  (void)JsSetCurrentContext(ctx);
  MiniHost host;
  chakra_nodeapi_host_services svc{};
  svc.struct_size = sizeof(svc);
  svc.abi_version = CHAKRA_NODEAPI_HOST_ABI_VERSION;
  svc.post_task = &MiniPostTask;
  svc.post_work = &RefusingPostWork;
  svc.ref_loop = &MiniRefLoop;
  svc.unref_loop = &MiniUnrefLoop;

  napi_env env = chakra_nodeapi_create_env(rt, ctx, "tsfn-scope-oom", &svc, &host);
  Check(env != nullptr, "scope-oom: create_env");
  if (!env) return;

  napi_handle_scope sc = nullptr;
  Check(napi_open_handle_scope(env, &sc) == napi_ok, "scope-oom: open scope");
  napi_value name = nullptr;
  Check(napi_create_string_utf8(env, "s", NAPI_AUTO_LENGTH, &name) == napi_ok,
        "scope-oom: create name");
  JsValueRef src = JS_INVALID_REFERENCE;
  JsValueRef url = JS_INVALID_REFERENCE;
  JsValueRef fn = JS_INVALID_REFERENCE;
  Check(JsCreateString("(function(){})", 14, &src) == JsNoError, "scope-oom: src");
  Check(JsCreateString("s.js", 4, &url) == JsNoError, "scope-oom: url");
  Check(JsRun(src, JS_SOURCE_CONTEXT_NONE, url, JsParseScriptAttributeNone, &fn) == JsNoError,
        "scope-oom: JsRun");

  OrderState ord;
  napi_threadsafe_function tsfn = nullptr;
  Check(napi_create_threadsafe_function(
            env, reinterpret_cast<napi_value>(fn), nullptr, name, 0, 1,
            &ord, &OrderFinalize, &ord, &OrderCallJs, &tsfn) == napi_ok &&
            tsfn != nullptr,
        "scope-oom: create tsfn");
  (void)napi_close_handle_scope(env, sc);

  Check(napi_call_threadsafe_function(tsfn, reinterpret_cast<void*>(1),
                                      napi_tsfn_nonblocking) == napi_ok,
        "scope-oom: call ok");
  // Refuse the finalize post so the accepted drain claims finalization via
  // drain_finalize_handoff and returns napi_ok.
  host.refuse_post_task = true;
  Check(napi_release_threadsafe_function(tsfn, napi_tsfn_release) == napi_ok,
        "scope-oom: release ok via accepted drain");
  host.refuse_post_task = false;

  // Fail every allocation during drain so NodeApiScopes_OpenImplicit fails.
  g_injected_count = 0;
  g_inject_throw_new = true;
  MiniPump(&host);
  g_inject_throw_new = false;

  Check(ord.count == 2 && ord.events[0] == 2 && ord.events[1] == 3,
        "scope-oom: null-env abort runs before finalize when scope open fails");
  Check(host.ref_calls == host.unref_calls, "scope-oom: balanced loop refs");
  chakra_nodeapi_destroy_env(env);
  Check(ord.count == 2, "scope-oom: no duplicate callbacks at destroy");
}

void TestDestroyEnvWithLiveTsfnUnderOom(JsRuntimeHandle rt, JsContextRef ctx) {
  (void)JsSetCurrentContext(ctx);
  MiniHost host;
  chakra_nodeapi_host_services svc{};
  svc.struct_size = sizeof(svc);
  svc.abi_version = CHAKRA_NODEAPI_HOST_ABI_VERSION;
  svc.post_task = &MiniPostTask;
  svc.post_work = &RefusingPostWork;
  svc.ref_loop = &MiniRefLoop;
  svc.unref_loop = &MiniUnrefLoop;

  napi_env env = chakra_nodeapi_create_env(rt, ctx, "tsfn-destroy-oom", &svc, &host);
  Check(env != nullptr, "destroy-oom: create_env");
  if (!env) return;

  napi_handle_scope sc = nullptr;
  Check(napi_open_handle_scope(env, &sc) == napi_ok, "destroy-oom: open scope");
  napi_value name = nullptr;
  Check(napi_create_string_utf8(env, "d", NAPI_AUTO_LENGTH, &name) == napi_ok,
        "destroy-oom: create name");
  JsValueRef src = JS_INVALID_REFERENCE;
  JsValueRef url = JS_INVALID_REFERENCE;
  JsValueRef fn = JS_INVALID_REFERENCE;
  Check(JsCreateString("(function(){})", 14, &src) == JsNoError, "destroy-oom: src");
  Check(JsCreateString("d.js", 4, &url) == JsNoError, "destroy-oom: url");
  Check(JsRun(src, JS_SOURCE_CONTEXT_NONE, url, JsParseScriptAttributeNone, &fn) == JsNoError,
        "destroy-oom: JsRun");

  OrderState ord;
  napi_threadsafe_function tsfn = nullptr;
  Check(napi_create_threadsafe_function(
            env, reinterpret_cast<napi_value>(fn), nullptr, name, 0, 1,
            &ord, &OrderFinalize, &ord, &OrderCallJs, &tsfn) == napi_ok &&
            tsfn != nullptr,
        "destroy-oom: create tsfn");
  (void)napi_close_handle_scope(env, sc);

  // Leave both a queued item and the live TSFN outstanding (do not pump/release).
  Check(napi_call_threadsafe_function(tsfn, reinterpret_cast<void*>(1),
                                      napi_tsfn_nonblocking) == napi_ok,
        "destroy-oom: enqueue item");

  bool escaped = false;
  g_injected_count = 0;
  g_inject_throw_new = true;
  try {
    chakra_nodeapi_destroy_env(env);
  } catch (...) {
    escaped = true;
  }
  g_inject_throw_new = false;

  Check(!escaped, "destroy-oom: no exception escaped destroy_env");
  Check(ord.count == 2 && ord.events[0] == 2 && ord.events[1] == 3,
        "destroy-oom: queued item aborted then live TSFN finalized under OOM");
  Check(host.ref_calls == host.unref_calls, "destroy-oom: balanced loop refs");
  // Pump the accepted stale drain task so its TsfnTaskArg is freed cleanly.
  MiniPump(&host);
  Check(ord.count == 2, "destroy-oom: stale drain task adds no callbacks");
}

}  // namespace

void* operator new(std::size_t size) {
  if (g_inject_throw_new) {
    g_injected_count++;
    throw std::bad_alloc();
  }
  if (g_fail_new_countdown >= 0) {
    if (g_fail_new_countdown == 0) {
      g_fail_new_countdown = -1;
      g_injected_count++;
      throw std::bad_alloc();
    }
    g_fail_new_countdown--;
  }
  if (size == 0) size = 1;
  void* p = std::malloc(size);
  if (!p) throw std::bad_alloc();
  return p;
}

void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

int main() {
  JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
  JsContextRef ctx = JS_INVALID_REFERENCE;
  if (JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt) != JsNoError ||
      JsCreateContext(rt, &ctx) != JsNoError ||
      JsSetCurrentContext(ctx) != JsNoError) {
    std::printf("FAIL: runtime setup\n");
    return 1;
  }

  TestExternalAbQueueOom(rt, ctx);
  TestEnvBoundaryNoThrow(rt, ctx);
  TestTsfnReleaseNoThrow(rt, ctx);
  TestTsfnScopeFailureOrdersAbortBeforeFinalize(rt, ctx);
  TestDestroyEnvWithLiveTsfnUnderOom(rt, ctx);

  (void)JsSetCurrentContext(JS_INVALID_REFERENCE);
  (void)JsDisposeRuntime(rt);
  std::printf("STATIC_REVIEW_OOM_PROBE: %s (%d failures)\n",
              g_failures == 0 ? "PASS" : "FAIL", g_failures);
  return g_failures == 0 ? 0 : 1;
}
