//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
//
// Wave H1-A1 Node-API Host-Readiness P0 Verification Probe.
//
// Directly includes the public C11 embedder header `chakra_nodeapi_host.h`
// and verifies EVERY P0 fix from Wave H1-A1:
//   1. chakra_nodeapi_host_services struct_size / abi_version compatibility
//      (full size, zeroed legacy, smaller prefix, invalid size/version reject)
//      and services.node_version owned copy override.
//   2. services.pump_async_cleanup driving deferred async cleanup hooks
//      during destroy_env + cancel_work invoked even when host_ctx == NULL.
//   3. services.drain_microtasks invoked inside napi_make_callback when
//      host_manages_promise_queue == true (normal + throwing microtask).
//   4. chakra_nodeapi_drain_finalizers(env) + deduped lease-safe GC post_task
//      wakeup for BOTH NodeApiWrap AND NodeApiBinary (external ArrayBuffer).
//   5. services.buffer_ops (prototype + recognizer) + standard Uint8Array
//      Buffer interop.
//   6. ALL 3 TSFN P0 fixes:
//      - 6a: thread_finalize_cb receives hint == context (both async & sync)
//      - 6b: direct call (call_js_cb == NULL) passes 0 args, never casts data
//      - 6c: napi_tsfn_abort and env teardown drain queued items via
//            call_js_cb(NULL, NULL, context, data) BEFORE thread_finalize_cb
//      - P2: graceful release (thread_count -> 0) wakes blocked callers via cv
//   7. Live napi_create_external_arraybuffer teardown backstop (finalized
//      once during Closing with instance data accessible; zero leak and zero
//      double-free across subsequent GC and JsDisposeRuntime).
//   8. Multi-worker concurrent napi_module_register thread-local isolation
//      and bounded consumption (no cross-thread contamination, no stale replay).
//   9. 2-env + Host (both non-null & null state) shared-object
//      ObjectBeforeCollectCallback non-clobber across remove_wrap,
//      napi_delete_reference, and destroy_env.

#include "chakra_nodeapi_host.h"
#include "NodeApiAsync.h"
#include "NodeApiBinary.h"
#include "NodeApiEnv.h"
#include "NodeApiScopes.h"
#include "node_api.h"
#include "ChakraCommon.h"
#include "ChakraCore.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

#if defined(__clang__)
#define H1_NOINLINE_OPTNONE __attribute__((noinline, optnone))
#elif defined(__GNUC__)
#define H1_NOINLINE_OPTNONE __attribute__((noinline, optimize("O0")))
#else
#define H1_NOINLINE_OPTNONE
#endif

int g_pass = 0;
int g_total = 0;

void Check(bool cond, const char* what) {
  g_total++;
  if (cond) {
    g_pass++;
  } else {
    std::fprintf(stderr, "FAIL: %s\n", what);
  }
}

void CheckStatus(napi_status got, napi_status want, const char* what) {
  g_total++;
  if (got == want) {
    g_pass++;
  } else {
    std::fprintf(stderr, "FAIL: %s (got=%d want=%d)\n", what, (int)got,
                 (int)want);
  }
}

H1_NOINLINE_OPTNONE void ClearStack() {
  volatile uint64_t pad[256];
  for (int i = 0; i < 256; ++i) pad[i] = 0;
  (void)pad[0];
}

void ForceCollect(JsRuntimeHandle rt) {
  for (int i = 0; i < 4; ++i) {
    ClearStack();
    (void)JsCollectGarbage(rt);
  }
}

JsValueRef EvalRaw(const char* src) {
  JsValueRef s = JS_INVALID_REFERENCE;
  JsValueRef u = JS_INVALID_REFERENCE;
  JsValueRef res = JS_INVALID_REFERENCE;
  if (JsCreateString(src, std::strlen(src), &s) != JsNoError) {
    return JS_INVALID_REFERENCE;
  }
  if (JsCreateString("h1_probe.js", 11, &u) != JsNoError) {
    return JS_INVALID_REFERENCE;
  }
  if (JsRun(s, JS_SOURCE_CONTEXT_NONE, u, JsParseScriptAttributeNone, &res) !=
      JsNoError) {
    return JS_INVALID_REFERENCE;
  }
  return res;
}

bool GetGlobalDouble(const char* name, double* out) {
  JsValueRef g = JS_INVALID_REFERENCE;
  if (JsGetGlobalObject(&g) != JsNoError) return false;
  JsPropertyIdRef pid = JS_INVALID_REFERENCE;
  if (JsCreatePropertyId(name, std::strlen(name), &pid) != JsNoError)
    return false;
  JsValueRef v = JS_INVALID_REFERENCE;
  if (JsGetProperty(g, pid, &v) != JsNoError) return false;
  return JsNumberToDouble(v, out) == JsNoError;
}

bool GetGlobalString(const char* name, std::string* out) {
  JsValueRef g = JS_INVALID_REFERENCE;
  if (JsGetGlobalObject(&g) != JsNoError) return false;
  JsPropertyIdRef pid = JS_INVALID_REFERENCE;
  if (JsCreatePropertyId(name, std::strlen(name), &pid) != JsNoError)
    return false;
  JsValueRef v = JS_INVALID_REFERENCE;
  if (JsGetProperty(g, pid, &v) != JsNoError) return false;
  size_t len = 0;
  if (JsCopyString(v, nullptr, 0, &len) != JsNoError) return false;
  std::string s(len + 1, '\0');
  size_t written = 0;
  if (JsCopyString(v, &s[0], s.size(), &written) != JsNoError) return false;
  s.resize(written);
  *out = std::move(s);
  return true;
}

struct TaskEntry {
  void (*fn)(void*) = nullptr;
  void* arg = nullptr;
};

struct MiniHost {
  std::mutex mu;
  std::deque<TaskEntry> tasks;
  std::atomic<int> post_task_count{0};
  std::atomic<int> post_work_count{0};
  std::atomic<int> cancel_work_count{0};
  std::atomic<int> pump_cleanup_calls{0};
  std::atomic<int> drain_microtasks_calls{0};
  bool fail_post_task = false;
  std::vector<JsValueRef> microtasks;

  static bool PostTask(void* ctx, void (*fn)(void*), void* arg) {
    auto* h = static_cast<MiniHost*>(ctx);
    h->post_task_count.fetch_add(1, std::memory_order_relaxed);
    if (h->fail_post_task) return false;
    std::lock_guard<std::mutex> lk(h->mu);
    h->tasks.push_back(TaskEntry{fn, arg});
    return true;
  }

  static bool PostWork(void* ctx, void (*execute)(void*),
                       void (*complete)(void*), void* arg) {
    (void)execute;
    (void)complete;
    (void)arg;
    auto* h = static_cast<MiniHost*>(ctx);
    h->post_work_count.fetch_add(1, std::memory_order_relaxed);
    return true; /* intentionally held for cancel_work / TSFN unit tests */
  }

  static void CancelWork(void* ctx, void* arg) {
    (void)arg;
    if (ctx != nullptr) {
      static_cast<MiniHost*>(ctx)->cancel_work_count.fetch_add(
          1, std::memory_order_relaxed);
    }
  }

  static void PromiseCont(JsValueRef task, void* state) {
    auto* h = static_cast<MiniHost*>(state);
    if (task != JS_INVALID_REFERENCE && JsAddRef(task, nullptr) == JsNoError) {
      h->microtasks.push_back(task);
    }
  }

  static void DrainMicrotasks(void* ctx) {
    auto* h = static_cast<MiniHost*>(ctx);
    h->drain_microtasks_calls.fetch_add(1, std::memory_order_relaxed);
    while (!h->microtasks.empty()) {
      JsValueRef t = h->microtasks.front();
      h->microtasks.erase(h->microtasks.begin());
      JsValueRef undef = JS_INVALID_REFERENCE;
      (void)JsGetUndefinedValue(&undef);
      JsValueRef args[1] = {undef};
      JsValueRef res = JS_INVALID_REFERENCE;
      JsErrorCode ec = JsCallFunction(t, args, 1, &res);
      (void)JsRelease(t, nullptr);
      if (ec != JsNoError) {
        /* Leave pending exception for napi_make_callback to observe. */
        break;
      }
    }
  }

  int DrainTasks() {
    int ran = 0;
    for (;;) {
      TaskEntry t{};
      {
        std::lock_guard<std::mutex> lk(mu);
        if (tasks.empty()) break;
        t = tasks.front();
        tasks.pop_front();
      }
      if (t.fn != nullptr) t.fn(t.arg);
      ran++;
    }
    return ran;
  }

  void ReleaseMicrotasks() {
    for (JsValueRef t : microtasks) {
      (void)JsRelease(t, nullptr);
    }
    microtasks.clear();
  }
};

/* Null-host_ctx cancel_work test counter (#676 P1 #10). */
std::atomic<int> g_null_ctx_cancel_calls{0};
bool NullCtxPostTask(void*, void (*)(void*), void*) { return true; }
bool NullCtxPostWork(void*, void (*)(void*), void (*)(void*), void*) {
  return true; /* stays queued so destroy_env cancels it */
}
void NullCtxCancelWork(void* ctx, void* arg) {
  (void)arg;
  if (ctx == nullptr) {
    g_null_ctx_cancel_calls.fetch_add(1, std::memory_order_relaxed);
  }
}

/* Host buffer_ops test state. */
struct HostBufferState {
  JsValueRef proto = JS_INVALID_REFERENCE;
  JsPropertyIdRef brand_pid = JS_INVALID_REFERENCE;
  int get_proto_calls = 0;
  int is_buf_calls = 0;

  static JsValueRef GetProto(void* ctx, JsContextRef) {
    auto* s = static_cast<HostBufferState*>(ctx);
    s->get_proto_calls++;
    return s->proto;
  }

  static bool IsBuf(void* ctx, JsContextRef, JsValueRef value) {
    auto* s = static_cast<HostBufferState*>(ctx);
    s->is_buf_calls++;
    JsValueRef v = JS_INVALID_REFERENCE;
    if (JsGetProperty(value, s->brand_pid, &v) != JsNoError ||
        v == JS_INVALID_REFERENCE) {
      return false;
    }
    bool b = false;
    return JsBooleanToBool(v, &b) == JsNoError && b;
  }
};

/* Thread-local napi_module_register multi-worker test helpers. */
std::atomic<int> g_worker_reg_hits[4];

template <int Id>
napi_value WorkerRegFn(napi_env env, napi_value exports) {
  g_worker_reg_hits[Id].fetch_add(1, std::memory_order_relaxed);
  napi_value num = nullptr;
  if (napi_create_int32(env, Id + 100, &num) == napi_ok) {
    (void)napi_set_named_property(env, exports, "workerId", num);
  }
  return exports;
}

napi_addon_register_func kWorkerRegFns[4] = {
    WorkerRegFn<0>, WorkerRegFn<1>, WorkerRegFn<2>, WorkerRegFn<3>,
};

} /* namespace */

int main() {
  JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
  JsContextRef ctx = JS_INVALID_REFERENCE;
  if (JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt) != JsNoError ||
      JsCreateContext(rt, &ctx) != JsNoError ||
      JsSetCurrentContext(ctx) != JsNoError) {
    std::fprintf(stderr, "FATAL: failed to initialize ChakraCore runtime\n");
    return 2;
  }

  /* ================================================================== */
  /* Phase 1: struct_size / abi_version compat & node_version override   */
  /* ================================================================== */
  {
    /* 1a. Invalid tiny struct_size and unsupported future abi_version */
    chakra_nodeapi_host_services bad_sz{};
    bad_sz.struct_size = 2;
    Check(chakra_nodeapi_create_env(rt, ctx, "bad_sz", &bad_sz, nullptr) ==
              nullptr,
          "1: tiny struct_size rejected");

    chakra_nodeapi_host_services bad_abi{};
    bad_abi.struct_size = static_cast<uint32_t>(sizeof(bad_abi));
    bad_abi.abi_version = CHAKRA_NODEAPI_HOST_ABI_VERSION + 1;
    Check(chakra_nodeapi_create_env(rt, ctx, "bad_abi", &bad_abi, nullptr) ==
              nullptr,
          "1: future abi_version rejected");

    /* 1b. Smaller prefix struct_size safely zero-fills tail fields */
    chakra_nodeapi_host_services prefix_svc{};
    prefix_svc.struct_size =
        static_cast<uint32_t>(offsetof(chakra_nodeapi_host_services,
                                       pump_async_cleanup));
    prefix_svc.abi_version = CHAKRA_NODEAPI_HOST_ABI_VERSION;
    napi_node_version ignored_ver{99, 9, 9, "should-be-ignored"};
    prefix_svc.node_version = &ignored_ver; /* lies past struct_size */
    napi_env env_prefix =
        chakra_nodeapi_create_env(rt, ctx, "prefix", &prefix_svc, nullptr);
    Check(env_prefix != nullptr, "1: smaller prefix struct_size accepted");
    const napi_node_version* got_ver = nullptr;
    CheckStatus(napi_get_node_version(env_prefix, &got_ver), napi_ok,
                "1: get_node_version on prefix env ok");
    Check(got_ver != nullptr && got_ver->major == 1 &&
              std::strcmp(got_ver->release, "libChakraNodeApi/1.0.0") == 0,
          "1: prefix struct_size ignored tail node_version field");
    chakra_nodeapi_destroy_env(env_prefix);

    /* 1c. Full struct_size + stack-local node_version override (copied!) */
    char rel_buf[32];
    std::strcpy(rel_buf, "h1-runtime");
    napi_node_version custom_ver{26, 5, 0, rel_buf};
    chakra_nodeapi_host_services ver_svc{};
    ver_svc.struct_size = static_cast<uint32_t>(sizeof(ver_svc));
    ver_svc.abi_version = CHAKRA_NODEAPI_HOST_ABI_VERSION;
    ver_svc.node_version = &custom_ver;
    napi_env env_ver =
        chakra_nodeapi_create_env(rt, ctx, "ver", &ver_svc, nullptr);
    Check(env_ver != nullptr, "1: full struct_size env created");
    /* Overwrite stack buffers to prove provider made an owned copy. */
    std::strcpy(rel_buf, "SMASHED!!!");
    custom_ver.major = 0;
    const napi_node_version* got_custom = nullptr;
    CheckStatus(napi_get_node_version(env_ver, &got_custom), napi_ok,
                "1: get_node_version custom ok");
    Check(got_custom != nullptr && got_custom->major == 26 &&
              got_custom->minor == 5 && got_custom->patch == 0 &&
              std::strcmp(got_custom->release, "h1-runtime") == 0,
          "1: custom node_version owned copy preserved");
    chakra_nodeapi_destroy_env(env_ver);
  }

  /* ================================================================== */
  /* Phase 2: services.pump_async_cleanup + cancel_work(host_ctx==NULL)  */
  /* ================================================================== */
  {
    struct CleanupCtx {
      napi_async_cleanup_hook_handle pending_handle = nullptr;
      int countdown = 0;
      int hook_fired = 0;
      int pump_calls = 0;
      int removed_ok = 0;
    } cctx;

    auto async_hook = [](napi_async_cleanup_hook_handle h, void* data) {
      auto* c = static_cast<CleanupCtx*>(data);
      c->hook_fired++;
      c->pending_handle = h;
      c->countdown = 3;
    };
    auto host_pump = [](void* host_ctx) {
      auto* c = static_cast<CleanupCtx*>(host_ctx);
      c->pump_calls++;
      if (c->pending_handle != nullptr && c->countdown > 0) {
        c->countdown--;
        if (c->countdown == 0) {
          napi_async_cleanup_hook_handle h = c->pending_handle;
          c->pending_handle = nullptr;
          if (napi_remove_async_cleanup_hook(h) == napi_ok) {
            c->removed_ok++;
          }
        }
      }
    };

    chakra_nodeapi_host_services svc{};
    svc.struct_size = static_cast<uint32_t>(sizeof(svc));
    svc.abi_version = CHAKRA_NODEAPI_HOST_ABI_VERSION;
    svc.pump_async_cleanup = host_pump;
    napi_env env = chakra_nodeapi_create_env(rt, ctx, "pump_cleanup", &svc, &cctx);
    Check(env != nullptr, "2: create env with pump_async_cleanup");
    napi_async_cleanup_hook_handle h = nullptr;
    CheckStatus(napi_add_async_cleanup_hook(env, async_hook, &cctx, &h),
                napi_ok, "2: add async cleanup hook");
    chakra_nodeapi_destroy_env(env);
    Check(cctx.hook_fired == 1, "2: async cleanup hook fired once");
    Check(cctx.pump_calls == 3, "2: services.pump_async_cleanup called 3 times");
    Check(cctx.removed_ok == 1, "2: deferred hook self-removed via host pump");

    /* #676 P1 #10: cancel_work invoked during destroy even if host_ctx == NULL */
    g_null_ctx_cancel_calls.store(0);
    chakra_nodeapi_host_services null_ctx_svc{};
    null_ctx_svc.struct_size = static_cast<uint32_t>(sizeof(null_ctx_svc));
    null_ctx_svc.abi_version = CHAKRA_NODEAPI_HOST_ABI_VERSION;
    null_ctx_svc.post_task = NullCtxPostTask;
    null_ctx_svc.post_work = NullCtxPostWork;
    null_ctx_svc.cancel_work = NullCtxCancelWork;
    napi_env env_nc =
        chakra_nodeapi_create_env(rt, ctx, "null_ctx_cancel", &null_ctx_svc,
                                  nullptr);
    Check(env_nc != nullptr, "2: create env with null host_ctx");
    napi_handle_scope sc = nullptr;
    CheckStatus(napi_open_handle_scope(env_nc, &sc), napi_ok, "2: open scope");
    napi_value rname = nullptr;
    CheckStatus(napi_create_string_utf8(env_nc, "w", 1, &rname), napi_ok,
                "2: resource name");
    napi_async_work work = nullptr;
    auto dummy_exec = [](napi_env, void*) {};
    auto dummy_comp = [](napi_env, napi_status, void*) {};
    CheckStatus(napi_create_async_work(env_nc, nullptr, rname, dummy_exec,
                                       dummy_comp, nullptr, &work),
                napi_ok, "2: create async work");
    CheckStatus(napi_queue_async_work(env_nc, work), napi_ok,
                "2: queue async work");
    CheckStatus(napi_close_handle_scope(env_nc, sc), napi_ok, "2: close scope");
    chakra_nodeapi_destroy_env(env_nc);
    Check(g_null_ctx_cancel_calls.load() == 1,
          "2: AsyncCleanupHook called cancel_work with host_ctx == NULL");
  }

  /* ================================================================== */
  /* Phase 3: services.drain_microtasks inside napi_make_callback        */
  /* ================================================================== */
  {
    MiniHost host;
    Check(JsSetPromiseContinuationCallback(MiniHost::PromiseCont, &host) ==
              JsNoError,
          "3: install host promise continuation");
    chakra_nodeapi_host_services svc{};
    svc.struct_size = static_cast<uint32_t>(sizeof(svc));
    svc.abi_version = CHAKRA_NODEAPI_HOST_ABI_VERSION;
    svc.host_manages_promise_queue = true;
    svc.drain_microtasks = MiniHost::DrainMicrotasks;

    napi_env env = chakra_nodeapi_create_env(rt, ctx, "microtasks", &svc, &host);
    Check(env != nullptr, "3: create env with drain_microtasks");
    napi_handle_scope sc = nullptr;
    CheckStatus(napi_open_handle_scope(env, &sc), napi_ok, "3: open scope");

    JsValueRef fn_ok = EvalRaw(
        "(function(){ globalThis.__h1_mc = 0; "
        "Promise.resolve(42).then(function(v){ globalThis.__h1_mc = v; }); "
        "return 7; })");
    Check(fn_ok != JS_INVALID_REFERENCE, "3: eval microtask producer fn");
    napi_value global_val = nullptr;
    CheckStatus(napi_get_global(env, &global_val), napi_ok, "3: get global");
    napi_value cb_res = nullptr;
    CheckStatus(napi_make_callback(env, nullptr, global_val,
                                   reinterpret_cast<napi_value>(fn_ok), 0,
                                   nullptr, &cb_res),
                napi_ok, "3: napi_make_callback ok");
    double mc_val = -1.0;
    Check(GetGlobalDouble("__h1_mc", &mc_val) && mc_val == 42.0,
          "3: microtask drained synchronously inside napi_make_callback");
    Check(host.drain_microtasks_calls.load() == 1,
          "3: services.drain_microtasks invoked once");

    /* Throwing microtask inside drain_microtasks surfaces pending exception */
    JsValueRef fn_throw = EvalRaw(
        "(function(){ Promise.resolve().then(function(){ "
        "throw new Error('mt-boom'); }); })");
    Check(fn_throw != JS_INVALID_REFERENCE, "3: eval throwing microtask fn");
    /* Queue a raw promise continuation task that throws uncaught in JsCallFunction */
    JsValueRef raw_throw = EvalRaw("(function(){ throw new Error('raw-mt-throw'); })");
    Check(raw_throw != JS_INVALID_REFERENCE, "3: eval raw throw task");
    MiniHost::PromiseCont(raw_throw, &host);
    JsValueRef noop_fn = EvalRaw("(function(){ return 1; })");
    napi_value cb_res2 = reinterpret_cast<napi_value>(static_cast<uintptr_t>(0xBEEF));
    CheckStatus(napi_make_callback(env, nullptr, global_val,
                                   reinterpret_cast<napi_value>(noop_fn), 0,
                                   nullptr, &cb_res2),
                napi_pending_exception,
                "3: throwing host microtask => napi_pending_exception");
    bool is_pend = false;
    CheckStatus(napi_is_exception_pending(env, &is_pend), napi_ok,
                "3: query pending");
    Check(is_pend, "3: exception preserved pending");
    napi_value exc = nullptr;
    CheckStatus(napi_get_and_clear_last_exception(env, &exc), napi_ok,
                "3: clear pending exception");
    (void)fn_throw;
    CheckStatus(napi_close_handle_scope(env, sc), napi_ok, "3: close scope");
    chakra_nodeapi_destroy_env(env);
    host.ReleaseMicrotasks();
    (void)JsSetPromiseContinuationCallback(nullptr, nullptr);
  }

  /* ================================================================== */
  /* Phase 4: chakra_nodeapi_drain_finalizers + GC post_task wakeup      */
  /* ================================================================== */
  {
    MiniHost host;
    chakra_nodeapi_host_services svc{};
    svc.struct_size = static_cast<uint32_t>(sizeof(svc));
    svc.abi_version = CHAKRA_NODEAPI_HOST_ABI_VERSION;
    svc.post_task = MiniHost::PostTask;

    napi_env env = chakra_nodeapi_create_env(rt, ctx, "gc_wakeup", &svc, &host);
    Check(env != nullptr, "4: create env with post_task");

    struct WakeupCounters {
      int wrap_fins = 0;
      int ab_fins = 0;
    } wc;

    auto wrap_fin = [](napi_env, void* data, void*) {
      static_cast<WakeupCounters*>(data)->wrap_fins++;
    };
    auto ab_fin = [](napi_env, void* data, void* hint) {
      static_cast<WakeupCounters*>(hint)->ab_fins++;
      delete[] static_cast<char*>(data);
    };

    auto alloc_garbage = [&]() H1_NOINLINE_OPTNONE {
      napi_handle_scope sc = nullptr;
      CheckStatus(napi_open_handle_scope(env, &sc), napi_ok, "4: open scope");
      for (int i = 0; i < 3; ++i) {
        napi_value obj = nullptr;
        CheckStatus(napi_create_object(env, &obj), napi_ok, "4: create obj");
        CheckStatus(napi_wrap(env, obj, &wc, wrap_fin, nullptr, nullptr),
                    napi_ok, "4: wrap obj");
      }
      for (int i = 0; i < 2; ++i) {
        char* buf = new char[16];
        napi_value ab = nullptr;
        CheckStatus(napi_create_external_arraybuffer(env, buf, 16, ab_fin, &wc,
                                                     &ab),
                    napi_ok, "4: create ext ab");
      }
      CheckStatus(napi_close_handle_scope(env, sc), napi_ok, "4: close scope");
    };

    alloc_garbage();
    ForceCollect(rt);
    /* D4: user finalizers must NOT have run inside GC. */
    Check(wc.wrap_fins == 0 && wc.ab_fins == 0,
          "4: finalizers deferred (not run inside GC)");
    int posted = host.post_task_count.load();
    Check(posted >= 1 && posted <= 2,
          "4: GC wakeup posted deduped post_task");
    /* Run the host-posted task -> drains BOTH wrap and external-AB queues! */
    int ran = host.DrainTasks();
    Check(ran >= 1, "4: host drained posted wakeup task");
    Check(wc.wrap_fins == 3, "4: all 3 wrap finalizers drained via wakeup");
    Check(wc.ab_fins == 2,
          "4: both external-AB finalizers drained via wakeup");

    /* Direct chakra_nodeapi_drain_finalizers on env with no post_task */
    napi_env env_direct =
        chakra_nodeapi_create_env(rt, ctx, "direct_drain", nullptr, nullptr);
    Check(env_direct != nullptr, "4: create direct_drain env");
    WakeupCounters wc2{};
    auto alloc_direct = [&]() H1_NOINLINE_OPTNONE {
      napi_handle_scope sc = nullptr;
      CheckStatus(napi_open_handle_scope(env_direct, &sc), napi_ok,
                  "4d: open scope");
      napi_value obj = nullptr;
      CheckStatus(napi_create_object(env_direct, &obj), napi_ok,
                  "4d: create obj");
      CheckStatus(napi_add_finalizer(env_direct, obj, &wc2, wrap_fin, nullptr,
                                     nullptr),
                  napi_ok, "4d: add_finalizer");
      char* buf = new char[16];
      napi_value ab = nullptr;
      CheckStatus(napi_create_external_arraybuffer(env_direct, buf, 16, ab_fin,
                                                   &wc2, &ab),
                  napi_ok, "4d: create ext ab");
      CheckStatus(napi_close_handle_scope(env_direct, sc), napi_ok,
                  "4d: close scope");
    };
    alloc_direct();
    ForceCollect(rt);
    CheckStatus(chakra_nodeapi_drain_finalizers(env_direct), napi_ok,
                "4d: explicit chakra_nodeapi_drain_finalizers ok");
    Check(wc2.wrap_fins == 1 && wc2.ab_fins == 1,
          "4d: explicit drain flushed both wrap and external-AB queues");
    CheckStatus(chakra_nodeapi_drain_finalizers(nullptr), napi_invalid_arg,
                "4d: NULL env => napi_invalid_arg");
    napi_env dead_env = env_direct;
    chakra_nodeapi_destroy_env(env_direct);
    CheckStatus(chakra_nodeapi_drain_finalizers(dead_env), napi_invalid_arg,
                "4d: dead env => napi_invalid_arg");
    chakra_nodeapi_destroy_env(env);
  }

  /* ================================================================== */
  /* Phase 5: services.buffer_ops (prototype + recognizer) & Uint8Array  */
  /* ================================================================== */
  {
    HostBufferState hbs{};
    JsValueRef host_proto = EvalRaw(
        "(function(){ "
        "  const p = Object.create(Uint8Array.prototype); "
        "  p.hostTag = 'H1Buf'; "
        "  p.__isHostBuf = true; "
        "  globalThis.__h1_buf_proto = p; "
        "  return p; "
        "})()");
    Check(host_proto != JS_INVALID_REFERENCE, "5: create host Buffer.prototype");
    Check(JsAddRef(host_proto, nullptr) == JsNoError, "5: root host_proto");
    hbs.proto = host_proto;
    Check(JsCreatePropertyId("__isHostBuf", 11, &hbs.brand_pid) == JsNoError,
          "5: create brand property id");

    chakra_nodeapi_host_services svc{};
    svc.struct_size = static_cast<uint32_t>(sizeof(svc));
    svc.abi_version = CHAKRA_NODEAPI_HOST_ABI_VERSION;
    svc.buffer_ops.get_buffer_prototype = HostBufferState::GetProto;
    svc.buffer_ops.is_buffer = HostBufferState::IsBuf;

    napi_env env = chakra_nodeapi_create_env(rt, ctx, "buf_ops", &svc, &hbs);
    Check(env != nullptr, "5: create env with buffer_ops");
    napi_handle_scope sc = nullptr;
    CheckStatus(napi_open_handle_scope(env, &sc), napi_ok, "5: open scope");

    void* bdata = nullptr;
    napi_value b1 = nullptr;
    CheckStatus(napi_create_buffer(env, 4, &bdata, &b1), napi_ok,
                "5: create_buffer with host proto");
    const uint8_t src[4] = {1, 2, 3, 4};
    napi_value b2 = nullptr;
    CheckStatus(napi_create_buffer_copy(env, 4, src, nullptr, &b2), napi_ok,
                "5: create_buffer_copy with host proto");
    uint8_t ext_mem[4] = {9, 8, 7, 6};
    napi_value b3 = nullptr;
    CheckStatus(napi_create_external_buffer(env, 4, ext_mem, nullptr, nullptr,
                                            &b3),
                napi_ok, "5: create_external_buffer with host proto");
    napi_value ab = nullptr;
    CheckStatus(napi_create_arraybuffer(env, 6, nullptr, &ab), napi_ok,
                "5: create ab");
    napi_value b4 = nullptr;
    CheckStatus(node_api_create_buffer_from_arraybuffer(env, ab, 1, 4, &b4),
                napi_ok, "5: create_buffer_from_arraybuffer with host proto");
    Check(hbs.get_proto_calls == 4,
          "5: get_buffer_prototype called for all 4 buffer creation APIs");

    /* Verify prototype + hostTag property on all 4 buffers */
    napi_value bufs[4] = {b1, b2, b3, b4};
    for (int i = 0; i < 4; ++i) {
      napi_value p = nullptr;
      CheckStatus(napi_get_prototype(env, bufs[i], &p), napi_ok,
                  "5: get_prototype ok");
      Check(reinterpret_cast<JsValueRef>(p) == host_proto,
            "5: created Buffer inherits host Buffer.prototype");
      bool isb = false;
      CheckStatus(napi_is_buffer(env, bufs[i], &isb), napi_ok, "5: is_buffer ok");
      Check(isb, "5: created Buffer recognized as Buffer");
    }

    /* Host-created JS Buffer (no provider Symbol!) recognized via buffer_ops.is_buffer */
    JsValueRef js_host_buf = EvalRaw(
        "(function(){ "
        "  const u = new Uint8Array([41, 42, 43]); "
        "  Object.setPrototypeOf(u, globalThis.__h1_buf_proto); "
        "  return u; "
        "})()");
    Check(js_host_buf != JS_INVALID_REFERENCE, "5: eval js host Buffer");
    bool is_hb = false;
    CheckStatus(napi_is_buffer(env, reinterpret_cast<napi_value>(js_host_buf),
                               &is_hb),
                napi_ok, "5: is_buffer on JS host Buffer ok");
    Check(is_hb, "5: JS host Buffer recognized via buffer_ops.is_buffer");
    void* hb_ptr = nullptr;
    size_t hb_len = 0;
    CheckStatus(napi_get_buffer_info(env,
                                     reinterpret_cast<napi_value>(js_host_buf),
                                     &hb_ptr, &hb_len),
                napi_ok, "5: get_buffer_info on JS host Buffer ok");
    Check(hb_len == 3 && hb_ptr != nullptr &&
              static_cast<uint8_t*>(hb_ptr)[0] == 41 &&
              static_cast<uint8_t*>(hb_ptr)[2] == 43,
          "5: get_buffer_info reads JS host Buffer bytes");
    Check(hbs.is_buf_calls >= 2, "5: buffer_ops.is_buffer invoked");

    /* Plain Uint8Array without host brand is false when custom recognizer rejects it,
     * and true on default env without custom recognizer */
    JsValueRef plain_u8 = EvalRaw("new Uint8Array([55, 66])");
    bool plain_with_custom = true;
    CheckStatus(napi_is_buffer(env, reinterpret_cast<napi_value>(plain_u8),
                               &plain_with_custom),
                napi_ok, "5: is_buffer plain on custom env");
    Check(!plain_with_custom, "5: custom buffer_ops.is_buffer authoritative");

    napi_env env_def =
        chakra_nodeapi_create_env(rt, ctx, "buf_default", nullptr, nullptr);
    bool plain_def = false;
    CheckStatus(napi_is_buffer(env_def, reinterpret_cast<napi_value>(plain_u8),
                               &plain_def),
                napi_ok, "5: is_buffer plain Uint8Array default env");
    Check(plain_def, "5: default env recognizes standard Uint8Array as Buffer");
    void* def_ptr = nullptr;
    size_t def_len = 0;
    CheckStatus(napi_get_buffer_info(env_def,
                                     reinterpret_cast<napi_value>(plain_u8),
                                     &def_ptr, &def_len),
                napi_ok, "5: get_buffer_info plain Uint8Array default env");
    Check(def_len == 2 && static_cast<uint8_t*>(def_ptr)[0] == 55 &&
              static_cast<uint8_t*>(def_ptr)[1] == 66,
          "5: get_buffer_info plain Uint8Array bytes match");

    CheckStatus(napi_close_handle_scope(env, sc), napi_ok, "5: close scope");
    chakra_nodeapi_destroy_env(env_def);
    chakra_nodeapi_destroy_env(env);
    (void)JsRelease(host_proto, nullptr);
  }

  /* ================================================================== */
  /* Phase 6: ALL 3 TSFN P0 fixes + graceful notify_all()                */
  /* ================================================================== */
  {
    MiniHost host;
    chakra_nodeapi_host_services svc{};
    svc.struct_size = static_cast<uint32_t>(sizeof(svc));
    svc.abi_version = CHAKRA_NODEAPI_HOST_ABI_VERSION;
    svc.post_task = MiniHost::PostTask;
    svc.post_work = MiniHost::PostWork;

    napi_env env = chakra_nodeapi_create_env(rt, ctx, "tsfn_p0", &svc, &host);
    Check(env != nullptr, "6: create tsfn env");
    napi_handle_scope sc = nullptr;
    CheckStatus(napi_open_handle_scope(env, &sc), napi_ok, "6: open scope");
    napi_value rname = nullptr;
    CheckStatus(napi_create_string_utf8(env, "tsfn", 4, &rname), napi_ok,
                "6: rname");

    /* 6b + 6a: direct call (call_js_cb == NULL) with non-JS void* data &
     * finalize_hint == context */
    struct DirectCtx {
      int fin_calls = 0;
      void* fin_data = nullptr;
      void* fin_hint = nullptr;
    } dctx;
    int fin_data_marker = 0x55AA;
    auto fin_cb = [](napi_env, void* fdata, void* fhint) {
      auto* c = static_cast<DirectCtx*>(fhint);
      if (c != nullptr) {
        c->fin_calls++;
        c->fin_data = fdata;
        c->fin_hint = fhint;
      }
    };
    JsValueRef js_direct = EvalRaw(
        "(function(){ globalThis.__h1_d_argc = arguments.length; "
        "globalThis.__h1_d_n = (globalThis.__h1_d_n || 0) + 1; })");
    napi_threadsafe_function tsfn_direct = nullptr;
    CheckStatus(napi_create_threadsafe_function(
                    env, reinterpret_cast<napi_value>(js_direct), nullptr,
                    rname, 0, 1, &fin_data_marker, fin_cb, &dctx, nullptr,
                    &tsfn_direct),
                napi_ok, "6b: create direct tsfn");
    void* bogus_non_js_ptr =
        reinterpret_cast<void*>(static_cast<uintptr_t>(0xDEAD1234));
    CheckStatus(napi_call_threadsafe_function(tsfn_direct, bogus_non_js_ptr,
                                              napi_tsfn_nonblocking),
                napi_ok, "6b: call direct tsfn with non-JS pointer");
    host.DrainTasks();
    double d_argc = -1.0, d_n = 0.0;
    Check(GetGlobalDouble("__h1_d_n", &d_n) && d_n == 1.0 &&
              GetGlobalDouble("__h1_d_argc", &d_argc) && d_argc == 0.0,
          "6b: direct tsfn invoked JS with 0 arguments without casting data");
    CheckStatus(napi_release_threadsafe_function(tsfn_direct, napi_tsfn_release),
                napi_ok, "6a: release direct tsfn");
    host.DrainTasks();
    Check(dctx.fin_calls == 1 && dctx.fin_data == &fin_data_marker &&
              dctx.fin_hint == &dctx,
          "6a: async thread_finalize_cb received hint == context");

    /* 6c (abort release): queued items drained via call_js_cb(NULL, NULL, ctx, data)
     * BEFORE thread_finalize_cb(env, data, context) */
    struct AbortCtx {
      int aborted = 0;
      int sum = 0;
      int finalized = 0;
      bool aborted_before_finalize = true;
      void* seen_fin_hint = nullptr;
    } actx;
    auto abort_call_js = [](napi_env e, napi_value js_cb, void* context,
                            void* data) {
      auto* c = static_cast<AbortCtx*>(context);
      int* p = static_cast<int*>(data);
      if (e == nullptr && js_cb == nullptr) {
        if (c->finalized != 0) c->aborted_before_finalize = false;
        c->aborted++;
        c->sum += *p;
      }
      delete p;
    };
    auto abort_fin = [](napi_env, void*, void* hint) {
      auto* c = static_cast<AbortCtx*>(hint);
      if (c != nullptr) {
        c->finalized++;
        c->seen_fin_hint = hint;
      }
    };
    napi_threadsafe_function tsfn_abort = nullptr;
    CheckStatus(napi_create_threadsafe_function(
                    env, nullptr, nullptr, rname, 0, 1, nullptr, abort_fin,
                    &actx, abort_call_js, &tsfn_abort),
                napi_ok, "6c: create abort tsfn");
    for (int i = 1; i <= 4; ++i) {
      CheckStatus(napi_call_threadsafe_function(tsfn_abort, new int(i * 10),
                                                napi_tsfn_nonblocking),
                  napi_ok, "6c: enqueue item");
    }
    /* Abort WITHOUT pumping drain first */
    CheckStatus(napi_release_threadsafe_function(tsfn_abort, napi_tsfn_abort),
                napi_ok, "6c: release with napi_tsfn_abort");
    host.DrainTasks();
    Check(actx.aborted == 4 && actx.sum == 100,
          "6c: napi_tsfn_abort drained all 4 items via call_js_cb(NULL,NULL,ctx,data)");
    Check(actx.finalized == 1 && actx.seen_fin_hint == &actx &&
              actx.aborted_before_finalize,
          "6c: thread_finalize_cb ran after abort drain with hint == context");

    /* P2 graceful thread_count == 0 wakes blocked worker even if post_task fails */
    napi_threadsafe_function tsfn_wake = nullptr;
    AbortCtx wctx{};
    CheckStatus(napi_create_threadsafe_function(
                    env, nullptr, nullptr, rname, 1 /* max_queue_size */, 1,
                    nullptr, abort_fin, &wctx, abort_call_js, &tsfn_wake),
                napi_ok, "6-P2: create max1 tsfn");
    CheckStatus(napi_call_threadsafe_function(tsfn_wake, new int(1),
                                              napi_tsfn_nonblocking),
                napi_ok, "6-P2: fill queue to 1");
    /* Simulate post_task failing during shutdown so ScheduleFinalize fails */
    host.fail_post_task = true;
    std::atomic<bool> worker_entered{false};
    std::atomic<int> worker_status{-1};
    std::thread blocker([&]() {
      worker_entered.store(true, std::memory_order_release);
      int* p = new int(2);
      napi_status s = napi_call_threadsafe_function(tsfn_wake, p,
                                                    napi_tsfn_blocking);
      if (s != napi_ok) delete p;
      worker_status.store(static_cast<int>(s), std::memory_order_release);
    });
    while (!worker_entered.load(std::memory_order_acquire)) {
      std::this_thread::yield();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    /* Graceful release to 0 must wake blocker via cv.notify_all()! */
    CheckStatus(napi_release_threadsafe_function(tsfn_wake, napi_tsfn_release),
                napi_ok, "6-P2: graceful release to 0");
    blocker.join();
    Check(worker_status.load() == static_cast<int>(napi_generic_failure),
          "6-P2: blocked worker woke up on graceful release to 0");
    host.fail_post_task = false;

    /* 6c (env teardown): FinalizeTsfnSync drains queued item + passes context */
    CheckStatus(napi_close_handle_scope(env, sc), napi_ok, "6: close scope");
    chakra_nodeapi_destroy_env(env);
    Check(wctx.aborted == 1 && wctx.sum == 1 && wctx.finalized == 1 &&
              wctx.seen_fin_hint == &wctx && wctx.aborted_before_finalize,
          "6c+6a: env teardown drained queued item via call_js_cb(NULL,NULL) "
          "and passed context to FinalizeTsfnSync");
  }

  /* ================================================================== */
  /* Phase 7: Live external ArrayBuffer finalized once on destroy_env    */
  /*          (with Closing env instance_data accessible) & no double-free */
  /* ================================================================== */
  {
    JsRuntimeHandle rt2 = JS_INVALID_RUNTIME_HANDLE;
    JsContextRef ctx2 = JS_INVALID_REFERENCE;
    Check(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt2) == JsNoError &&
              JsCreateContext(rt2, &ctx2) == JsNoError &&
              JsSetCurrentContext(ctx2) == JsNoError,
          "7: create isolated rt2");

    struct ExtState {
      int fin_calls = 0;
      bool saw_instance_data = false;
      int inst_marker = 0x7777;
    } es;
    auto ext_fin = [](napi_env e, void* data, void* hint) {
      auto* s = static_cast<ExtState*>(hint);
      s->fin_calls++;
      void* got_inst = nullptr;
      if (napi_get_instance_data(e, &got_inst) == napi_ok &&
          got_inst == &s->inst_marker) {
        s->saw_instance_data = true;
      }
      delete[] static_cast<char*>(data);
    };

    size_t live0 = NodeApiBinary_ExternalLiveCount();
    napi_env env2 = chakra_nodeapi_create_env(rt2, ctx2, "ext_live", nullptr, nullptr);
    Check(env2 != nullptr, "7: create env2");
    CheckStatus(napi_set_instance_data(env2, &es.inst_marker, nullptr, nullptr),
                napi_ok, "7: set instance data");
    napi_handle_scope sc2 = nullptr;
    CheckStatus(napi_open_handle_scope(env2, &sc2), napi_ok, "7: open scope");
    char* raw_buf = new char[64];
    std::memset(raw_buf, 0x42, 64);
    napi_value ext_ab = nullptr;
    CheckStatus(napi_create_external_arraybuffer(env2, raw_buf, 64, ext_fin,
                                                 &es, &ext_ab),
                napi_ok, "7: create live external AB");
    /* Root in JS global so it stays alive across destroy_env */
    JsValueRef g2 = JS_INVALID_REFERENCE;
    JsPropertyIdRef pid = JS_INVALID_REFERENCE;
    Check(JsGetGlobalObject(&g2) == JsNoError &&
              JsCreatePropertyId("__live_ab", 9, &pid) == JsNoError &&
              JsSetProperty(g2, pid, reinterpret_cast<JsValueRef>(ext_ab),
                            false) == JsNoError,
          "7: root external AB on global");
    CheckStatus(napi_close_handle_scope(env2, sc2), napi_ok, "7: close scope");
    chakra_nodeapi_destroy_env(env2);
    Check(es.fin_calls == 1, "7: live external AB finalized once on destroy_env");
    Check(es.saw_instance_data,
          "7: external AB finalizer ran while env Closing with instance data");
    Check(NodeApiBinary_ExternalLiveCount() == live0,
          "7: ExternalLiveCount back to baseline");

    /* Now collect AND dispose rt2 -> ExternalArrayBufferTrampoline must NOT double-free */
    JsValueRef undef = JS_INVALID_REFERENCE;
    (void)JsGetUndefinedValue(&undef);
    (void)JsSetProperty(g2, pid, undef, false);
    ForceCollect(rt2);
    (void)JsSetCurrentContext(JS_INVALID_REFERENCE);
    (void)JsDisposeRuntime(rt2);
    Check(es.fin_calls == 1,
          "7: GC + JsDisposeRuntime did NOT double-finalize external AB");
    Check(JsSetCurrentContext(ctx) == JsNoError, "7: restore main ctx");
  }

  /* ================================================================== */
  /* Phase 8: Multi-worker concurrent napi_module_register isolation     */
  /* ================================================================== */
  {
    for (int i = 0; i < 4; ++i) g_worker_reg_hits[i].store(0);
    std::atomic<int> ready{0};
    std::atomic<bool> go{false};
    std::atomic<int> worker_pass{0};

    std::vector<std::thread> workers;
    for (int w = 0; w < 4; ++w) {
      workers.emplace_back([w, &ready, &go, &worker_pass]() {
        JsRuntimeHandle wrt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef wctx = JS_INVALID_REFERENCE;
        if (JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &wrt) != JsNoError ||
            JsCreateContext(wrt, &wctx) != JsNoError ||
            JsSetCurrentContext(wctx) != JsNoError) {
          return;
        }
        ready.fetch_add(1, std::memory_order_acq_rel);
        while (!go.load(std::memory_order_acquire)) {
          std::this_thread::yield();
        }
        bool ok = (chakra_nodeapi_pending_module_count() == 0);
        char name[32];
        std::snprintf(name, sizeof(name), "worker_mod_%d", w);
        napi_module mod{};
        mod.nm_version = 1;
        mod.nm_flags = 0;
        mod.nm_filename = name;
        mod.nm_register_func = kWorkerRegFns[w];
        mod.nm_modname = name;
        napi_module_register(&mod);
        ok = ok && (chakra_nodeapi_pending_module_count() == 1);

        napi_env wenv =
            chakra_nodeapi_create_env(wrt, wctx, name, nullptr, nullptr);
        ok = ok && (wenv != nullptr);
        if (wenv != nullptr) {
          napi_handle_scope sc = nullptr;
          napi_value exp = nullptr, res = nullptr;
          if (napi_open_handle_scope(wenv, &sc) == napi_ok &&
              napi_create_object(wenv, &exp) == napi_ok &&
              chakra_nodeapi_run_pending_registrations(wenv, exp, &res) ==
                  napi_ok) {
            napi_value wid = nullptr;
            int32_t v = -1;
            if (napi_get_named_property(wenv, res, "workerId", &wid) !=
                    napi_ok ||
                napi_get_value_int32(wenv, wid, &v) != napi_ok ||
                v != w + 100) {
              ok = false;
            }
          } else {
            ok = false;
          }
          (void)napi_close_handle_scope(wenv, sc);
          chakra_nodeapi_destroy_env(wenv);
        }
        /* Queue must now be empty so a second fresh env runs 0 stale modules */
        ok = ok && (chakra_nodeapi_pending_module_count() == 0);
        napi_env wenv2 =
            chakra_nodeapi_create_env(wrt, wctx, "second", nullptr, nullptr);
        if (wenv2 != nullptr) {
          napi_handle_scope sc2 = nullptr;
          napi_value exp2 = nullptr, res2 = nullptr;
          if (napi_open_handle_scope(wenv2, &sc2) != napi_ok ||
              napi_create_object(wenv2, &exp2) != napi_ok ||
              chakra_nodeapi_run_pending_registrations(wenv2, exp2, &res2) !=
                  napi_ok ||
              res2 != exp2) {
            ok = false;
          }
          (void)napi_close_handle_scope(wenv2, sc2);
          chakra_nodeapi_destroy_env(wenv2);
        } else {
          ok = false;
        }
        (void)JsSetCurrentContext(JS_INVALID_REFERENCE);
        (void)JsDisposeRuntime(wrt);
        if (ok) worker_pass.fetch_add(1, std::memory_order_relaxed);
      });
    }
    while (ready.load(std::memory_order_acquire) < 4) {
      std::this_thread::yield();
    }
    go.store(true, std::memory_order_release);
    for (auto& t : workers) t.join();

    Check(worker_pass.load() == 4,
          "8: all 4 concurrent workers ran isolated registrations without stale replay");
    for (int w = 0; w < 4; ++w) {
      Check(g_worker_reg_hits[w].load() == 1,
            "8: each worker's register func ran exactly once");
    }
    Check(chakra_nodeapi_pending_module_count() == 0,
          "8: main thread pending count remained 0");
  }

  /* ================================================================== */
  /* Phase 9: Shared-object ObjectBeforeCollectCallback non-clobber      */
  /*          (2 envs + Host callback with NULL state + ref cancel)      */
  /* ================================================================== */
  {
    static int g_null_host_cb_hits = 0;
    g_null_host_cb_hits = 0;
    auto null_state_host_cb = [](JsRef, void* st) {
      if (st == nullptr) g_null_host_cb_hits++;
    };
    struct PairCounts {
      int finA = 0;
      int finB = 0;
    } pc;
    auto finA = [](napi_env, void* d, void*) {
      static_cast<PairCounts*>(d)->finA++;
    };
    auto finB = [](napi_env, void* d, void*) {
      static_cast<PairCounts*>(d)->finB++;
    };

    napi_env envA = chakra_nodeapi_create_env(rt, ctx, "clobberA", nullptr, nullptr);
    napi_env envB = chakra_nodeapi_create_env(rt, ctx, "clobberB", nullptr, nullptr);
    Check(envA != nullptr && envB != nullptr, "9: create envA+envB");

    auto run_ref_cancel_case = [&]() H1_NOINLINE_OPTNONE {
      napi_handle_scope scA = nullptr, scB = nullptr;
      CheckStatus(napi_open_handle_scope(envA, &scA), napi_ok, "9: open scA");
      CheckStatus(napi_open_handle_scope(envB, &scB), napi_ok, "9: open scB");
      napi_value obj = nullptr;
      CheckStatus(napi_create_object(envA, &obj), napi_ok, "9: create obj");
      /* Register host callback with NULL state */
      Check(JsSetObjectBeforeCollectCallback(
                reinterpret_cast<JsRef>(obj), nullptr, null_state_host_cb) ==
                JsNoError,
            "9: register host callback with NULL state");
      napi_ref refA = nullptr;
      CheckStatus(napi_add_finalizer(envA, obj, &pc, finA, nullptr, &refA),
                  napi_ok, "9: add_finalizer envA with ref");
      CheckStatus(napi_add_finalizer(envB, obj, &pc, finB, nullptr, nullptr),
                  napi_ok, "9: add_finalizer envB");
      /* Cancel envA's finalizer via napi_delete_reference(refA) */
      CheckStatus(napi_delete_reference(envA, refA), napi_ok,
                  "9: delete refA cancels envA finalizer");
      CheckStatus(napi_close_handle_scope(envB, scB), napi_ok, "9: close scB");
      CheckStatus(napi_close_handle_scope(envA, scA), napi_ok, "9: close scA");
    };
    run_ref_cancel_case();
    ForceCollect(rt);
    CheckStatus(chakra_nodeapi_drain_finalizers(envB), napi_ok, "9: drain envB");
    Check(pc.finA == 0, "9: cancelled envA finalizer did not fire");
    Check(pc.finB == 1, "9: sibling envB finalizer fired once");
    Check(g_null_host_cb_hits == 1,
          "9: host callback with NULL state survived envA unregister");

    chakra_nodeapi_destroy_env(envA);
    chakra_nodeapi_destroy_env(envB);
  }

  /* ================================================================== */
  /* Phase 10: Wave H1-B3 Node-API direct JsRT BigInt, Freeze/Seal,     */
  /*           and GC-coupled napi_adjust_external_memory               */
  /* ================================================================== */
  {
    JsRuntimeHandle rt10 = JS_INVALID_RUNTIME_HANDLE;
    JsContextRef ctx10 = JS_INVALID_REFERENCE;
    Check(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt10) == JsNoError,
          "10: create isolated runtime");
    Check(JsCreateContext(rt10, &ctx10) == JsNoError, "10: create context");
    Check(JsSetCurrentContext(ctx10) == JsNoError, "10: set context");

    napi_env env10 = chakra_nodeapi_create_env(rt10, ctx10, "h1b-bigint", nullptr, nullptr);
    Check(env10 != nullptr, "10: create env10");

    /* Tamper globalThis.BigInt, Object.prototype.toString, Object.freeze/seal */
    Check(EvalRaw("globalThis.BigInt = undefined; "
                  "Object.prototype.toString = () => { throw new Error('tampered'); }; "
                  "Object.freeze = undefined; Object.seal = undefined; true;") !=
              JS_INVALID_REFERENCE,
          "10: tamper globals");

    napi_handle_scope sc = nullptr;
    CheckStatus(napi_open_handle_scope(env10, &sc), napi_ok, "10: open scope");

    /* Direct C++ JsRT BigInt create/typeof/get immune to global tampering */
    napi_value biI64 = nullptr, biU64 = nullptr, biWords = nullptr;
    CheckStatus(napi_create_bigint_int64(env10, INT64_MIN, &biI64), napi_ok,
                "10: create_bigint_int64 INT64_MIN under tampered BigInt");
    CheckStatus(napi_create_bigint_uint64(env10, UINT64_MAX, &biU64), napi_ok,
                "10: create_bigint_uint64 UINT64_MAX under tampered BigInt");
    const uint64_t wIn[3] = {0xDEADBEEFCAFEBABEull, 0x0123456789ABCDEFull, 7ull};
    CheckStatus(napi_create_bigint_words(env10, 1, 3, wIn, &biWords), napi_ok,
                "10: create_bigint_words 3-word neg under tampered BigInt");

    napi_valuetype vt = napi_undefined;
    CheckStatus(napi_typeof(env10, biI64, &vt), napi_ok, "10: typeof biI64");
    Check(vt == napi_bigint, "10: typeof biI64 == napi_bigint");

    int64_t outI64 = 0;
    bool lossless = false;
    CheckStatus(napi_get_value_bigint_int64(env10, biI64, &outI64, &lossless),
                napi_ok, "10: get int64");
    Check(outI64 == INT64_MIN && lossless, "10: int64 exact INT64_MIN");

    uint64_t outU64 = 0;
    lossless = false;
    CheckStatus(napi_get_value_bigint_uint64(env10, biU64, &outU64, &lossless),
                napi_ok, "10: get uint64");
    Check(outU64 == UINT64_MAX && lossless, "10: uint64 exact UINT64_MAX");

    int sign = 0;
    size_t wCount = 3;
    uint64_t wOut[3] = {0, 0, 0};
    CheckStatus(napi_get_value_bigint_words(env10, biWords, &sign, &wCount, wOut),
                napi_ok, "10: get words");
    Check(sign == 1 && wCount == 3 && wOut[0] == wIn[0] && wOut[1] == wIn[1] &&
              wOut[2] == wIn[2],
          "10: 3-word BigInt round-trip exact");

    /* GAP-REF-BIGINT closed: v8 rejects BigInt reference, v10 accepts it */
    napi_ref biRef = nullptr;
    CheckStatus(napi_create_reference(env10, biI64, 1, &biRef), napi_invalid_arg,
                "10: v8 rejects BigInt reference");
    CheckStatus(chakra_nodeapi_set_module_api_version(env10, 10), napi_ok,
                "10: set api v10");
    CheckStatus(napi_create_reference(env10, biI64, 1, &biRef), napi_ok,
                "10: v10 accepts BigInt reference");
    CheckStatus(napi_delete_reference(env10, biRef), napi_ok, "10: delete biRef");

    /* Direct JsObjectFreeze/JsObjectSeal immune to tampered Object.freeze/seal */
    napi_value fObj = nullptr, sObj = nullptr;
    CheckStatus(napi_create_object(env10, &fObj), napi_ok, "10: create fObj");
    CheckStatus(napi_create_object(env10, &sObj), napi_ok, "10: create sObj");
    CheckStatus(napi_object_freeze(env10, fObj), napi_ok,
                "10: napi_object_freeze under tampered Object.freeze");
    CheckStatus(napi_object_seal(env10, sObj), napi_ok,
                "10: napi_object_seal under tampered Object.seal");

    /* napi_adjust_external_memory triggers Recycler GC + unwinds on env destroy */
    Check(JsCollectGarbage(rt10) == JsNoError, "10: flush prior GC");
    int gcHits = 0;
    Check(JsSetRuntimeBeforeCollectCallback(
              rt10, &gcHits, [](void* st) { (*static_cast<int*>(st))++; }) ==
              JsNoError,
          "10: register beforeCollect");
    int64_t adj = 0;
    const int64_t bigPressure = 200LL * 1024LL * 1024LL;
    CheckStatus(napi_adjust_external_memory(env10, bigPressure, &adj), napi_ok,
                "10: adjust +200MiB");
    Check(adj == bigPressure, "10: adjusted == +200MiB");
    Check(gcHits > 0, "10: +200MiB external memory triggered Recycler GC");
    CheckStatus(napi_adjust_external_memory(env10, INT64_MAX, &adj), napi_ok,
                "10: saturating INT64_MAX");
    Check(adj == INT64_MAX, "10: saturated to INT64_MAX without UB");
    JsSetRuntimeBeforeCollectCallback(rt10, nullptr, nullptr);

    CheckStatus(napi_close_handle_scope(env10, sc), napi_ok, "10: close scope");
    chakra_nodeapi_destroy_env(env10);

    /* Confirm runtime disposes cleanly after env10 unwinds external accounting */
    (void)JsSetCurrentContext(ctx);
    Check(JsDisposeRuntime(rt10) == JsNoError,
          "10: dispose rt10 cleanly after env teardown unwind");
  }

  /* ================================================================== */
  /* Phase 11: Wave H1-B3 Node-API async_context / callback_scope host  */
  /*           hooks + backward-compatible struct_size prefix           */
  /* ================================================================== */
  {
    struct AsyncHookLog {
      std::vector<std::string> events;
      uintptr_t next_async_tok = 100;
      uintptr_t next_scope_tok = 500;
    } log;

    chakra_nodeapi_host_services svc{};
    svc.struct_size = static_cast<uint32_t>(sizeof(svc));
    svc.abi_version = CHAKRA_NODEAPI_HOST_ABI_VERSION;
    svc.async_init = [](void* hctx, napi_env, napi_value res, napi_value name) -> void* {
      auto* l = static_cast<AsyncHookLog*>(hctx);
      std::string nameStr;
      size_t len = 0;
      if (JsCopyString(reinterpret_cast<JsValueRef>(name), nullptr, 0, &len) == JsNoError) {
        nameStr.assign(len, '\0');
        size_t w = 0;
        if (len > 0) {
          (void)JsCopyString(reinterpret_cast<JsValueRef>(name), &nameStr[0], len, &w);
        }
      }
      uintptr_t tok = ++l->next_async_tok;
      l->events.push_back("init:" + nameStr + ":" + std::to_string(tok) +
                          (res != nullptr ? ":res" : ":null"));
      return reinterpret_cast<void*>(tok);
    };
    svc.async_destroy = [](void* hctx, napi_env, void* tok) {
      auto* l = static_cast<AsyncHookLog*>(hctx);
      l->events.push_back("destroy:" + std::to_string(reinterpret_cast<uintptr_t>(tok)));
    };
    svc.open_callback_scope = [](void* hctx, napi_env, napi_value, void* async_tok) -> void* {
      auto* l = static_cast<AsyncHookLog*>(hctx);
      uintptr_t stok = ++l->next_scope_tok;
      l->events.push_back("open:" + std::to_string(reinterpret_cast<uintptr_t>(async_tok)) +
                          ":" + std::to_string(stok));
      return reinterpret_cast<void*>(stok);
    };
    svc.close_callback_scope = [](void* hctx, napi_env, void* scope_tok) {
      auto* l = static_cast<AsyncHookLog*>(hctx);
      l->events.push_back("close:" + std::to_string(reinterpret_cast<uintptr_t>(scope_tok)));
    };

    napi_env env11 = chakra_nodeapi_create_env(rt, ctx, "async-hooks", &svc, &log);
    Check(env11 != nullptr, "11: create env11 with async_context hooks");

    napi_handle_scope sc = nullptr;
    CheckStatus(napi_open_handle_scope(env11, &sc), napi_ok, "11: open handle scope");
    napi_value resObj = nullptr, nameVal = nullptr, fnVal = nullptr, cbRes = nullptr;
    CheckStatus(napi_create_object(env11, &resObj), napi_ok, "11: create resource");
    CheckStatus(napi_create_string_utf8(env11, "MyTimer", NAPI_AUTO_LENGTH, &nameVal),
                napi_ok, "11: create name");

    napi_async_context ac1 = nullptr, acLeaked = nullptr;
    CheckStatus(napi_async_init(env11, resObj, nameVal, &ac1), napi_ok, "11: async_init ac1");

    napi_callback_scope csOuter = nullptr, csInner = nullptr;
    CheckStatus(napi_open_callback_scope(env11, resObj, ac1, &csOuter), napi_ok,
                "11: open csOuter");
    CheckStatus(napi_open_callback_scope(env11, resObj, ac1, &csInner), napi_ok,
                "11: open csInner");
    /* Out-of-order close: still fires close_callback_scope for csOuter + mismatch status */
    CheckStatus(napi_close_callback_scope(env11, csOuter),
                napi_callback_scope_mismatch, "11: out-of-order close csOuter");
    CheckStatus(napi_close_callback_scope(env11, csInner), napi_ok, "11: close csInner");

    /* napi_make_callback wraps JS invocation with open/close_callback_scope */
    JsValueRef jsFn = EvalRaw("(function() { return 42; })");
    Check(jsFn != JS_INVALID_REFERENCE, "11: eval jsFn");
    fnVal = reinterpret_cast<napi_value>(jsFn);
    CheckStatus(napi_make_callback(env11, ac1, resObj, fnVal, 0, nullptr, &cbRes),
                napi_ok, "11: make_callback with ac1");
    CheckStatus(napi_async_destroy(env11, ac1), napi_ok, "11: async_destroy ac1");

    /* Create a leaked context + leaked scope and verify destroy_env cleans up LIFO */
    CheckStatus(napi_async_init(env11, resObj, nameVal, &acLeaked), napi_ok,
                "11: async_init acLeaked");
    napi_callback_scope csLeaked = nullptr;
    CheckStatus(napi_open_callback_scope(env11, resObj, acLeaked, &csLeaked), napi_ok,
                "11: open csLeaked");

    CheckStatus(napi_close_handle_scope(env11, sc), napi_ok, "11: close handle scope");
    chakra_nodeapi_destroy_env(env11);

    const std::vector<std::string> want = {
      "init:MyTimer:101:res",
      "open:101:501",
      "open:101:502",
      "close:501",
      "close:502",
      "open:101:503",
      "close:503",
      "destroy:101",
      "init:MyTimer:102:res",
      "open:102:504",
      "close:504",
      "destroy:102",
    };
    Check(log.events == want, "11: exact async_context/callback_scope lifecycle + teardown order");

    /* Backward-compatibility: smaller struct_size prefix omits the 4 tail hooks */
    AsyncHookLog legacyLog;
    chakra_nodeapi_host_services legacySvc = svc;
    legacySvc.struct_size = static_cast<uint32_t>(
        offsetof(chakra_nodeapi_host_services, async_init));
    napi_env envLegacy =
        chakra_nodeapi_create_env(rt, ctx, "async-legacy", &legacySvc, &legacyLog);
    Check(envLegacy != nullptr, "11: create legacy-sized env");
    napi_handle_scope lsc = nullptr;
    CheckStatus(napi_open_handle_scope(envLegacy, &lsc), napi_ok, "11: legacy scope");
    napi_value lRes = nullptr, lName = nullptr;
    CheckStatus(napi_create_object(envLegacy, &lRes), napi_ok, "11: legacy obj");
    CheckStatus(napi_create_string_utf8(envLegacy, "Old", NAPI_AUTO_LENGTH, &lName),
                napi_ok, "11: legacy name");
    napi_async_context lAc = nullptr;
    CheckStatus(napi_async_init(envLegacy, lRes, lName, &lAc), napi_ok, "11: legacy async_init");
    CheckStatus(napi_async_destroy(envLegacy, lAc), napi_ok, "11: legacy async_destroy");
    CheckStatus(napi_close_handle_scope(envLegacy, lsc), napi_ok, "11: legacy close scope");
    chakra_nodeapi_destroy_env(envLegacy);
    Check(legacyLog.events.empty(),
          "11: smaller struct_size zero-fills tail async_context hooks");
  }

  /* --------------------------------------------------------------------
   * 12. Wave R1: external AB/Buffer detach on env teardown (shared ctx),
   *     instance finalizer external memory accounting (no double-sub),
   *     and RAB OOB / length-tracking DataView info.
   * -------------------------------------------------------------------- */
  {
    /* 12a: External ArrayBuffer & External Buffer survive on shared JsContextRef
     * across destroy_env(envA): must be detached BEFORE finalize_cb frees bytes! */
    struct FreeCounter {
      int ab_freed = 0;
      int buf_freed = 0;
    } fc;
    auto free_ab_cb = [](node_api_basic_env /*env*/, void* data, void* hint) {
      delete[] static_cast<uint8_t*>(data);
      static_cast<FreeCounter*>(hint)->ab_freed++;
    };
    auto free_buf_cb = [](node_api_basic_env /*env*/, void* data, void* hint) {
      delete[] static_cast<uint8_t*>(data);
      static_cast<FreeCounter*>(hint)->buf_freed++;
    };

    napi_env envA = chakra_nodeapi_create_env(rt, ctx, "r1-ext-detach", nullptr, nullptr);
    Check(envA != nullptr, "12a: create envA");
    napi_handle_scope sc = nullptr;
    CheckStatus(napi_open_handle_scope(envA, &sc), napi_ok, "12a: open scope");

    uint8_t* abMem = new uint8_t[32];
    std::memset(abMem, 0xAB, 32);
    napi_value extAb = nullptr;
    CheckStatus(napi_create_external_arraybuffer(envA, abMem, 32, free_ab_cb, &fc, &extAb),
                napi_ok, "12a: create_external_arraybuffer");

    uint8_t* bufMem = new uint8_t[24];
    std::memset(bufMem, 0xCD, 24);
    napi_value extBuf = nullptr;
    CheckStatus(napi_create_external_buffer(envA, 24, bufMem, free_buf_cb, &fc, &extBuf),
                napi_ok, "12a: create_external_buffer");

    napi_value global = nullptr;
    CheckStatus(napi_get_global(envA, &global), napi_ok, "12a: get global");
    CheckStatus(napi_set_named_property(envA, global, "__r1SurvivingExtAb", extAb),
                napi_ok, "12a: publish extAb on shared ctx");
    CheckStatus(napi_set_named_property(envA, global, "__r1SurvivingExtBuf", extBuf),
                napi_ok, "12a: publish extBuf on shared ctx");
    CheckStatus(napi_close_handle_scope(envA, sc), napi_ok, "12a: close scope");

    chakra_nodeapi_destroy_env(envA);
    Check(fc.ab_freed == 1, "12a: external AB finalizer ran once on teardown");
    Check(fc.buf_freed == 1, "12a: external Buffer finalizer ran once on teardown");

    /* Surviving shared JS context MUST see both buffers cleanly detached (byteLength === 0)! */
    (void)EvalRaw(
        "globalThis.__r1AbLen = __r1SurvivingExtAb.byteLength;\n"
        "globalThis.__r1BufLen = __r1SurvivingExtBuf.byteLength;\n"
        "globalThis.__r1BufBackingLen = __r1SurvivingExtBuf.buffer.byteLength;\n");
    double abLen = -1.0, bufLen = -1.0, bufBackingLen = -1.0;
    Check(GetGlobalDouble("__r1AbLen", &abLen) && abLen == 0.0,
          "12a: surviving external AB detached before free (byteLength == 0)");
    Check(GetGlobalDouble("__r1BufLen", &bufLen) && bufLen == 0.0,
          "12a: surviving external Buffer detached before free (byteLength == 0)");
    Check(GetGlobalDouble("__r1BufBackingLen", &bufBackingLen) && bufBackingLen == 0.0,
          "12a: surviving external Buffer backing AB detached (byteLength == 0)");

    napi_env envB = chakra_nodeapi_create_env(rt, ctx, "r1-ext-verify", nullptr, nullptr);
    Check(envB != nullptr, "12a: create envB");
    napi_handle_scope scB = nullptr;
    CheckStatus(napi_open_handle_scope(envB, &scB), napi_ok, "12a: open scB");
    napi_value globalB = nullptr, survivingAb = nullptr;
    CheckStatus(napi_get_global(envB, &globalB), napi_ok, "12a: get globalB");
    CheckStatus(napi_get_named_property(envB, globalB, "__r1SurvivingExtAb", &survivingAb),
                napi_ok, "12a: fetch survivingAb");
    bool isDet = false;
    CheckStatus(napi_is_detached_arraybuffer(envB, survivingAb, &isDet), napi_ok,
                "12a: is_detached_arraybuffer");
    Check(isDet, "12a: surviving external AB reports detached to envB");

    /* 12b: RAB OOB & length-tracking DataView via napi_get_dataview_info */
    (void)EvalRaw(
        "globalThis.__r1Rab = new ArrayBuffer(16, { maxByteLength: 32 });\n"
        "globalThis.__r1FixedDv = new DataView(__r1Rab, 8, 4);\n"
        "globalThis.__r1TrackDv = new DataView(__r1Rab, 4);\n"
        "__r1Rab.resize(24);\n");
    napi_value fixedDvVal = nullptr, trackDvVal = nullptr;
    CheckStatus(napi_get_named_property(envB, globalB, "__r1FixedDv", &fixedDvVal),
                napi_ok, "12b: get __r1FixedDv");
    CheckStatus(napi_get_named_property(envB, globalB, "__r1TrackDv", &trackDvVal),
                napi_ok, "12b: get __r1TrackDv");
    size_t dvLen = 0, dvOff = 999;
    void* dvPtr = nullptr;
    CheckStatus(napi_get_dataview_info(envB, trackDvVal, &dvLen, &dvPtr, nullptr, &dvOff),
                napi_ok, "12b: get_dataview_info grown length-tracking");
    Check(dvLen == 20 && dvPtr != nullptr && dvOff == 4,
          "12b: grown length-tracking DataView reports len=20, off=4");
    (void)EvalRaw("__r1Rab.resize(4);");
    dvLen = 999;
    dvPtr = reinterpret_cast<void*>(0x1);
    dvOff = 999;
    CheckStatus(napi_get_dataview_info(envB, fixedDvVal, &dvLen, &dvPtr, nullptr, &dvOff),
                napi_ok, "12b: get_dataview_info OOB fixed DataView ok (no throw)");
    Check(dvLen == 0 && dvPtr == nullptr && dvOff == 0,
          "12b: OOB fixed DataView reports len=0, data=NULL, off=0");
    bool hasPending = true;
    CheckStatus(napi_is_exception_pending(envB, &hasPending), napi_ok, "12b: check pending");
    Check(!hasPending, "12b: OOB get_dataview_info leaves no pending exception");

    CheckStatus(napi_close_handle_scope(envB, scB), napi_ok, "12a/b: close scB");
    chakra_nodeapi_destroy_env(envB);

    /* 12c: Instance finalizer calling napi_adjust_external_memory(-N) during Closing
     * must NOT be double-subtracted by TeardownPromiseScript! */
    int64_t baseExt = 0;
    Check(JsAdjustExternalMemory(rt, 0, &baseExt) == JsNoError, "12c: read base external memory");

    struct MemInstData {
      int64_t bytes = 4096;
      int finalized = 0;
    } memInst;
    auto mem_inst_fin = [](napi_env env, void* data, void* /*hint*/) {
      auto* mi = static_cast<MemInstData*>(data);
      int64_t adj = 0;
      (void)napi_adjust_external_memory(env, -mi->bytes, &adj);
      mi->finalized++;
    };

    napi_env envMem = chakra_nodeapi_create_env(rt, ctx, "r1-inst-extmem", nullptr, nullptr);
    Check(envMem != nullptr, "12c: create envMem");
    int64_t afterAdd = 0;
    CheckStatus(napi_adjust_external_memory(envMem, memInst.bytes, &afterAdd),
                napi_ok, "12c: adjust +4096");
    Check(afterAdd == baseExt + memInst.bytes, "12c: runtime reflects +4096");
    CheckStatus(napi_set_instance_data(envMem, &memInst, mem_inst_fin, nullptr),
                napi_ok, "12c: set_instance_data");
    chakra_nodeapi_destroy_env(envMem);
    Check(memInst.finalized == 1, "12c: instance finalizer ran once");

    int64_t afterDestroy = 0;
    Check(JsAdjustExternalMemory(rt, 0, &afterDestroy) == JsNoError, "12c: read post-destroy external memory");
    Check(afterDestroy == baseExt,
          "12c: runtime external memory equals baseline (no double-subtraction!)");
  }

  /* ------------------------------------------------------------------ */
  /* 13. H1 P1 hardening (N-P1-2, N-P1-3, N-P1-4)                       */
  /* ------------------------------------------------------------------ */
  {
    /* 13a (N-P1-2): Type tags scoped per JsContextRef (shared across envs on
     * same context, preserved across remove_wrap and destroy_env, isolated
     * from a second JsContextRef). */
    const napi_type_tag kP1Tag1{0x1122334455667788ull, 0x8877665544332211ull};
    const napi_type_tag kP1Tag2{0xAABBCCDDEEFF0011ull, 0x1100FFEEDDCCBBAAull};
    napi_env envA = chakra_nodeapi_create_env(rt, ctx, "p1-tagA", nullptr, nullptr);
    napi_env envB = chakra_nodeapi_create_env(rt, ctx, "p1-tagB", nullptr, nullptr);
    Check(envA != nullptr && envB != nullptr, "13a: create envA+envB");
    napi_handle_scope scA = nullptr, scB = nullptr;
    CheckStatus(napi_open_handle_scope(envA, &scA), napi_ok, "13a: open scA");
    CheckStatus(napi_open_handle_scope(envB, &scB), napi_ok, "13a: open scB");
    napi_value sharedObj = nullptr;
    CheckStatus(napi_create_object(envA, &sharedObj), napi_ok, "13a: create obj");
    CheckStatus(napi_type_tag_object(envA, sharedObj, &kP1Tag1), napi_ok,
                "13a: envA tag obj");
    bool hasTag = false;
    CheckStatus(napi_check_object_type_tag(envB, sharedObj, &kP1Tag1, &hasTag),
                napi_ok, "13a: envB checks tag ok");
    Check(hasTag, "13a: envB observes envA type tag on same JsContextRef");
    CheckStatus(napi_type_tag_object(envB, sharedObj, &kP1Tag2),
                napi_invalid_arg, "13a: envB re-tag rejected");
    int wrapData = 77;
    CheckStatus(napi_wrap(envA, sharedObj, &wrapData, nullptr, nullptr, nullptr),
                napi_ok, "13a: envA wrap");
    void* removed = nullptr;
    CheckStatus(napi_remove_wrap(envA, sharedObj, &removed), napi_ok,
                "13a: envA remove_wrap");
    hasTag = false;
    CheckStatus(napi_check_object_type_tag(envB, sharedObj, &kP1Tag1, &hasTag),
                napi_ok, "13a: check after remove_wrap");
    Check(hasTag, "13a: type tag preserved after remove_wrap");

    /* Keep sharedObj alive across destroy_env(envA) via global property */
    JsValueRef glob = JS_INVALID_REFERENCE;
    JsPropertyIdRef tagPid = JS_INVALID_REFERENCE;
    Check(JsGetGlobalObject(&glob) == JsNoError &&
              JsCreatePropertyId("__p1_shared_tag_obj", 19, &tagPid) == JsNoError &&
              JsSetProperty(glob, tagPid, reinterpret_cast<JsValueRef>(sharedObj),
                            false) == JsNoError,
          "13a: pin sharedObj on global");
    CheckStatus(napi_close_handle_scope(envA, scA), napi_ok, "13a: close scA");
    chakra_nodeapi_destroy_env(envA);

    napi_value pinnedObj = nullptr;
    CheckStatus(napi_get_named_property(envB, reinterpret_cast<napi_value>(glob),
                                        "__p1_shared_tag_obj", &pinnedObj),
                napi_ok, "13a: fetch sharedObj in envB after envA destroy");
    hasTag = false;
    CheckStatus(napi_check_object_type_tag(envB, pinnedObj, &kP1Tag1, &hasTag),
                napi_ok, "13a: envB check after envA destroy");
    Check(hasTag, "13a: type tag survives envA destroy while envB lives");
    CheckStatus(napi_close_handle_scope(envB, scB), napi_ok, "13a: close scB");
    JsValueRef undef = JS_INVALID_REFERENCE;
    (void)JsGetUndefinedValue(&undef);
    (void)JsSetProperty(glob, tagPid, undef, false);
    chakra_nodeapi_destroy_env(envB);

    /* Separate JsContextRef is isolated from ctx's tags */
    JsContextRef ctx2 = JS_INVALID_REFERENCE;
    Check(JsCreateContext(rt, &ctx2) == JsNoError && ctx2 != JS_INVALID_REFERENCE,
          "13a: create ctx2");
    Check(JsSetCurrentContext(ctx2) == JsNoError, "13a: enter ctx2");
    napi_env envC = chakra_nodeapi_create_env(rt, ctx2, "p1-tagC", nullptr, nullptr);
    Check(envC != nullptr, "13a: create envC on ctx2");
    napi_handle_scope scC = nullptr;
    CheckStatus(napi_open_handle_scope(envC, &scC), napi_ok, "13a: open scC");
    napi_value objC = nullptr;
    CheckStatus(napi_create_object(envC, &objC), napi_ok, "13a: create objC");
    CheckStatus(napi_type_tag_object(envC, objC, &kP1Tag1), napi_ok,
                "13a: tag objC on ctx2");
    hasTag = true;
    CheckStatus(napi_check_object_type_tag(envC, objC, &kP1Tag2, &hasTag),
                napi_ok, "13a: check mismatch on ctx2");
    Check(!hasTag, "13a: mismatch false on ctx2");
    CheckStatus(napi_close_handle_scope(envC, scC), napi_ok, "13a: close scC");
    chakra_nodeapi_destroy_env(envC);
    Check(JsSetCurrentContext(ctx) == JsNoError, "13a: restore ctx");

    /* 13b (N-P1-3): napi_get_uv_event_loop succeeds with non-null uv_loop
     * even when post_task == NULL && post_work == NULL. */
    int dummyLoopStorage = 42;
    auto* dummyLoop = reinterpret_cast<struct uv_loop_s*>(&dummyLoopStorage);
    chakra_nodeapi_host_services uvOnlySvc{};
    uvOnlySvc.struct_size = sizeof(uvOnlySvc);
    uvOnlySvc.abi_version = CHAKRA_NODEAPI_HOST_ABI_VERSION;
    uvOnlySvc.uv_loop = dummyLoop;
    uvOnlySvc.post_task = nullptr;
    uvOnlySvc.post_work = nullptr;
    napi_env envUvOnly = chakra_nodeapi_create_env(rt, ctx, "p1-uv-only",
                                                   &uvOnlySvc, nullptr);
    Check(envUvOnly != nullptr, "13b: create envUvOnly");
    struct uv_loop_s* gotLoop = nullptr;
    CheckStatus(napi_get_uv_event_loop(envUvOnly, &gotLoop), napi_ok,
                "13b: napi_get_uv_event_loop without post_task/post_work ok");
    Check(gotLoop == dummyLoop, "13b: returned injected uv_loop");
    chakra_nodeapi_destroy_env(envUvOnly);

    /* 13c (N-P1-4): Implicit handle scope around TsfnFinalizeTramp,
     * Wrap::RunFinalizer, and DrainExternalFinalizers; plus loop_ref_count
     * decremented BEFORE TsfnFinalizeTramp calls finalize_cb. */
    struct P14Host {
      std::deque<std::pair<void (*)(void*), void*>> tasks;
      int ref_calls = 0;
      int unref_calls = 0;
      size_t tsfn_loop_refs_in_fin = 999;
      int tsfn_unref_calls_in_fin = -1;
      size_t tsfn_depth_in_fin = 0;
      size_t wrap_depth_in_fin = 0;
      size_t ext_depth_in_fin = 0;
      int tsfn_fin_calls = 0;
      int wrap_fin_calls = 0;
      int ext_fin_calls = 0;
      bool tsfn_created_val_ok = false;
      bool wrap_created_val_ok = false;
      bool ext_created_val_ok = false;
    } p14;

    chakra_nodeapi_host_services p14Svc{};
    p14Svc.struct_size = sizeof(p14Svc);
    p14Svc.abi_version = CHAKRA_NODEAPI_HOST_ABI_VERSION;
    p14Svc.uv_loop = dummyLoop;
    p14Svc.post_task = [](void* hctx, void (*cb)(void*), void* arg) -> bool {
      static_cast<P14Host*>(hctx)->tasks.emplace_back(cb, arg);
      return true;
    };
    p14Svc.post_work = [](void*, void (*)(void*), void (*)(void*), void*) -> bool {
      return true;
    };
    p14Svc.ref_loop = [](void* hctx) { static_cast<P14Host*>(hctx)->ref_calls++; };
    p14Svc.unref_loop = [](void* hctx) { static_cast<P14Host*>(hctx)->unref_calls++; };

    napi_env envP14 = chakra_nodeapi_create_env(rt, ctx, "p1-4", &p14Svc, &p14);
    Check(envP14 != nullptr, "13c: create envP14");
    size_t baseDepth = chakra_nodeapi_test_scope_depth(envP14);
    size_t baseRoots = chakra_nodeapi_test_root_count(envP14);

    /* TSFN implicit scope + loop_ref_count decremented before finalize_cb */
    auto tsfn_fin = [](napi_env env, void* data, void* /*hint*/) {
      auto* st = static_cast<P14Host*>(data);
      st->tsfn_fin_calls++;
      st->tsfn_loop_refs_in_fin = NodeApiAsync_LoopRefCount(env);
      st->tsfn_unref_calls_in_fin = st->unref_calls;
      st->tsfn_depth_in_fin = chakra_nodeapi_test_scope_depth(env);
      napi_value s = nullptr;
      st->tsfn_created_val_ok =
          (napi_create_string_utf8(env, "tsfn-fin-val", NAPI_AUTO_LENGTH, &s) ==
           napi_ok) &&
          (s != nullptr);
    };
    napi_handle_scope sc14 = nullptr;
    CheckStatus(napi_open_handle_scope(envP14, &sc14), napi_ok, "13c: open sc14");
    napi_value resName = nullptr;
    CheckStatus(napi_create_string_utf8(envP14, "p14-tsfn", NAPI_AUTO_LENGTH, &resName),
                napi_ok, "13c: create tsfn name");
    napi_threadsafe_function tsfn = nullptr;
    CheckStatus(napi_create_threadsafe_function(
                    envP14, nullptr, nullptr, resName, 0, 1, &p14, tsfn_fin,
                    nullptr,
                    [](napi_env, napi_value, void*, void*) {}, &tsfn),
                napi_ok, "13c: create tsfn");
    CheckStatus(napi_close_handle_scope(envP14, sc14), napi_ok, "13c: close sc14");
    Check(NodeApiAsync_LoopRefCount(envP14) == 1 &&
              p14.ref_calls == 1,
          "13c: loop_ref_count == 1 before tsfn release");
    CheckStatus(napi_release_threadsafe_function(tsfn, napi_tsfn_release),
                napi_ok, "13c: release tsfn");
    while (!p14.tasks.empty()) {
      auto t = p14.tasks.front();
      p14.tasks.pop_front();
      t.first(t.second);
    }
    Check(p14.tsfn_fin_calls == 1, "13c: tsfn finalize_cb ran once");
    Check(p14.tsfn_loop_refs_in_fin == 0 && p14.tsfn_unref_calls_in_fin == 1,
          "13c: loop_ref_count decremented and unref_loop called BEFORE finalize_cb");
    Check(p14.tsfn_depth_in_fin == baseDepth + 1 && p14.tsfn_created_val_ok,
          "13c: tsfn finalize_cb ran inside implicit handle scope");
    Check(chakra_nodeapi_test_root_count(envP14) == baseRoots &&
              chakra_nodeapi_test_scope_depth(envP14) == baseDepth,
          "13c: tsfn finalize implicit scope released created roots");

    /* Wrap::RunFinalizer implicit scope */
    auto wrap_fin = [](napi_env env, void* data, void*) {
      auto* st = static_cast<P14Host*>(data);
      st->wrap_fin_calls++;
      st->wrap_depth_in_fin = chakra_nodeapi_test_scope_depth(env);
      napi_value s = nullptr;
      st->wrap_created_val_ok =
          (napi_create_string_utf8(env, "wrap-fin-val", NAPI_AUTO_LENGTH, &s) ==
           napi_ok) &&
          (s != nullptr);
    };
    auto create_wrap_and_drop = [&]() H1_NOINLINE_OPTNONE {
      napi_handle_scope sc = nullptr;
      (void)napi_open_handle_scope(envP14, &sc);
      napi_value o = nullptr;
      (void)napi_create_object(envP14, &o);
      (void)napi_wrap(envP14, o, &p14, wrap_fin, nullptr, nullptr);
      (void)napi_close_handle_scope(envP14, sc);
    };
    create_wrap_and_drop();
    ForceCollect(rt);
    CheckStatus(chakra_nodeapi_drain_finalizers(envP14), napi_ok,
                "13c: drain wrap finalizer");
    Check(p14.wrap_fin_calls == 1 &&
              p14.wrap_depth_in_fin == baseDepth + 1 &&
              p14.wrap_created_val_ok,
          "13c: wrap finalizer ran inside implicit handle scope");
    Check(chakra_nodeapi_test_root_count(envP14) == baseRoots &&
              chakra_nodeapi_test_scope_depth(envP14) == baseDepth,
          "13c: wrap finalizer implicit scope released created roots");

    /* DrainExternalFinalizers implicit scope (triggered by napi_detach_arraybuffer) */
    auto ext_fin = [](napi_env env, void* data, void* hint) {
      auto* st = static_cast<P14Host*>(hint);
      st->ext_fin_calls++;
      st->ext_depth_in_fin = chakra_nodeapi_test_scope_depth(env);
      napi_value s = nullptr;
      st->ext_created_val_ok =
          (napi_create_string_utf8(env, "ext-fin-val", NAPI_AUTO_LENGTH, &s) ==
           napi_ok) &&
          (s != nullptr);
      delete[] static_cast<char*>(data);
    };
    {
      napi_handle_scope sc = nullptr;
      CheckStatus(napi_open_handle_scope(envP14, &sc), napi_ok, "13c: open ext sc");
      char* bytes = new char[16];
      napi_value ab = nullptr;
      CheckStatus(napi_create_external_arraybuffer(envP14, bytes, 16, ext_fin,
                                                   &p14, &ab),
                  napi_ok, "13c: create external AB");
      CheckStatus(napi_detach_arraybuffer(envP14, ab), napi_ok,
                  "13c: detach external AB triggers DrainExternalFinalizers");
      CheckStatus(napi_close_handle_scope(envP14, sc), napi_ok, "13c: close ext sc");
    }
    Check(p14.ext_fin_calls == 1 &&
              p14.ext_depth_in_fin == baseDepth + 2 && /* sc + implicit */
              p14.ext_created_val_ok,
          "13c: external AB finalizer ran inside implicit handle scope");
    Check(chakra_nodeapi_test_root_count(envP14) == baseRoots &&
              chakra_nodeapi_test_scope_depth(envP14) == baseDepth,
          "13c: external AB finalizer implicit scope released created roots");

    chakra_nodeapi_destroy_env(envP14);
  }

  std::fprintf(stdout, "H1_HOST_READINESS_PROBE: %s (%d/%d)\n",
               (g_pass == g_total) ? "PASS" : "FAIL", g_pass, g_total);
  std::fflush(stdout);

  (void)JsSetCurrentContext(JS_INVALID_REFERENCE);
  (void)JsDisposeRuntime(rt);
  return (g_pass == g_total) ? 0 : 1;
}
