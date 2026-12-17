//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
//
// NodeEnv core: private create/destroy + full section 3.6 destroy sequence with
// steps 3-5 delegated to NodeApiLifetime (N1.4). N1.1 additions:
// context guard, version/last-error entries, scope-state lifecycle,
// allocator accounting (see NodeApiEnv.h). See NodeApiEnv.h for the
// layout, assumptions A1-A5, and the ownership record.
//
// Destroy order implemented (plan section 3.6 / semantics R-ENV-5/R-ENV-7):
//   1. state -> Closing (+ log "closing"). New public calls return
//      napi_generic_failure (lifetime gates in NodeApiLifetime.cpp).
//   2. Drain the finalizer queue (N3.2, real: nodeapi_wrap_drain,
//      drain until empty, R-WRAP-8), after the "wrap_drain" marker so
//      the P1-1 verbatim ordering probe still compares; then the
//      external-ArrayBuffer drain (A8-1, invoke queued-while-Alive
//      records, no marker emitted).
//   3. Sync cleanup hooks, LIFO (NodeApiLifetime).
//   4. Async cleanup hooks (NodeApiLifetime; completion pump = N4.3).
//   5. Instance-data finalizer (NodeApiLifetime).
//   6. (a) Run remaining wrap finalizers exactly once + free wrap records
//      (N3.3, real: nodeapi_wrap_teardown) while refs_state and
//      scope_state are still live so finalizer callbacks can call
//      napi_delete_reference and singleton getters during shutdown.
//      (b) Delete refs (N1.3, real: nodeapi_refs_teardown_all +
//      NodeApiRefs_FreeState); emits "refs_scopes_release" via
//      TeardownRefs so the P1-1 ordering probe compares verbatim.
//      (c) Close scopes (N1.2, real: NodeApiScopes_DestroyForEnv +
//      FreeState), (d) promise/script (N3.4/N3.5) + async-context/
//      scope bookkeeping (N4.3, NodeApiAsyncContext_DestroyForEnv),
//      then instance-data finalizer (NodeApiLifetime).
//   7. state -> Dead (+ log "dead"), free hook state, unregister,
//      delete NodeEnv. Only now may the host dispose runtime/context.
//
// Lock discipline (semantics R-ENV-12 / mem section 7): the provider-global
// registry mutex is held ONLY to consult/update the global maps -- never
// across user code (hook/finalizer invocation) and never while emitting
// log markers. Env-owned vectors are touched only on the owner thread.

#ifndef CHAKRA_NODEAPI_BUILDING_PROVIDER
#define CHAKRA_NODEAPI_BUILDING_PROVIDER 1
#endif

#include "NodeApiEnv.h"
#include "NodeApiAsyncContext.h"
#include "NodeApiBinary.h"
#include "NodeApiLifetime.h"
#include "NodeApiPromise.h"
#include "NodeApiRefs.h"
#include "NodeApiScopes.h"
#include "NodeApiScript.h"
#include "NodeApiWrap.h"
#include "NodeApiHostApi.h"
#include "node_api.h"
#include "ChakraCommon.h"
#include "ChakraCore.h"

#include <atomic>
#include <cassert>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <new>
#include <thread>
#include <unordered_map>
#include <unordered_set>

// Provider-global env registry (file-static; visible to both
// nodeapi::LookupLiveEnv and the extern "C" entry points below).
// Consulted BY VALUE before any dereference (R-ENV-10). See header
// assumption A5 for the {pointer, generation} design, the bound,
// and the irreducible-ABA limit.
//
// Live map value carries the generation issued at create (the
// registry's copy). The NodeEnv also carries a mirror in
// NodeEnv::generation; lookups verify the mirror agrees. The dead
// map (tombstones) maps a destroyed pointer value to its last live
// generation and is capped at nodeapi::kDeadEnvCap entries with
// FIFO eviction (g_dead_order). All three are protected by
// g_registry_mutex; the mutex is never held across user code.
struct LiveEntry {
  nodeapi::NodeEnv* env;
  std::uint64_t generation;
};
static std::mutex g_registry_mutex;
static std::condition_variable g_registry_cv;
static std::unordered_map<void*, LiveEntry> g_live_envs;
static std::unordered_map<void*, std::uint64_t> g_dead_envs;
static std::deque<void*> g_dead_order;
static std::uint64_t g_next_generation = 1;

// Issue the next generation (caller holds g_registry_mutex). Skips
// 0 (0 means "no generation" for lookups). Wraps after 2^64-1.
static std::uint64_t NextGenerationLocked() {
  std::uint64_t g = g_next_generation++;
  if (g == 0) g = g_next_generation++; // wrapped: skip 0
  return g;
}

// Remove key from the FIFO order queue (caller holds the mutex).
static void DeadOrderRemoveLocked(void* key) {
  for (auto it = g_dead_order.begin(); it != g_dead_order.end(); ++it) {
    if (*it == key) {
      g_dead_order.erase(it);
      return;
    }
  }
}

// Insert a tombstone (caller holds the mutex) with FIFO eviction
// at kDeadEnvCap. Re-insert of an already-present key refreshes
// its order slot (moves to back as newest) with the new value.
static void DeadInsertLocked(void* key, std::uint64_t generation) noexcept {
  try {
    if (g_dead_envs.find(key) != g_dead_envs.end()) {
      DeadOrderRemoveLocked(key);
    }
    g_dead_envs[key] = generation;
    try {
      g_dead_order.push_back(key);
    } catch (...) {
      g_dead_envs.erase(key);
      return;
    }
    while (g_dead_envs.size() > nodeapi::kDeadEnvCap &&
           !g_dead_order.empty()) {
      void* old = g_dead_order.front();
      g_dead_order.pop_front();
      g_dead_envs.erase(old);
    }
  } catch (...) {
  }
}

// N1.1 allocator accounting (P1-6): live == created and not yet
// destroyed; total == successful creates since process start.
static std::atomic<size_t> g_live_count{0};
static std::atomic<size_t> g_total_created{0};

// Provider version struct (plan section 4 B7): provider truth, not a Node
// runtime claim. Fields: major=1, minor=0, patch=0; release
// identifies the Chakra provider. See the N1.1 report.
static const napi_node_version g_provider_version = {
    1, 0, 0, "libChakraNodeApi/1.0.0"};

namespace nodeapi {

namespace {
size_t TidHash(std::thread::id id) {
  return std::hash<std::thread::id>{}(id);
}

// Convert a module_filename string into a Node file:// URL once at env
// creation. Empty -> ""; already "file://" -> verbatim; otherwise
// normalize '\' to '/', prepend "file://" (plus '/' when path does not
// start with '/' or '\'), and percent-encode %, space, #, ?, \r, \n, \t.
std::string FormatModuleFileUrl(const std::string& filename) {
  if (filename.empty()) return "";
  if (filename.compare(0, 7, "file://") == 0) return filename;
  std::string out;
  out.reserve(filename.size() + 16);
  out.append("file://");
  if (filename[0] != '/' && filename[0] != '\\') {
    out.push_back('/');
  }
  for (unsigned char c : filename) {
    switch (c) {
      case '\\': out.push_back('/'); break;
      case '%':  out.append("%25"); break;
      case ' ':  out.append("%20"); break;
      case '#':  out.append("%23"); break;
      case '?':  out.append("%3F"); break;
      case '\r': out.append("%0D"); break;
      case '\n': out.append("%0A"); break;
      case '\t': out.append("%09"); break;
      default:   out.push_back(static_cast<char>(c)); break;
    }
  }
  return out;
}
} /* namespace */

bool LookupLiveEnv(void* env_value, NodeEnv** out) {
  return LookupLiveEnvForOwner(env_value, out, nullptr);
}

bool LookupLiveEnvForOwner(void* env_value, NodeEnv** out,
                           std::thread::id* out_owner) {
  if (out != nullptr) *out = nullptr;
  if (out_owner != nullptr) *out_owner = std::thread::id{};
  if (env_value == nullptr) return false;
  std::lock_guard<std::mutex> lk(g_registry_mutex);
  auto it = g_live_envs.find(env_value);
  if (it == g_live_envs.end()) return false;
  // Generation mirror check + owner-thread validation all happen under
  // g_registry_mutex so an unlocked NodeEnv* is never exposed off-thread
  // where chakra_nodeapi_destroy_env could concurrently delete it.
  NodeEnv* env = it->second.env;
  if (env == nullptr || env->generation != it->second.generation) {
    return false;
  }
  if (env->owner_thread != std::this_thread::get_id()) {
    if (out_owner != nullptr) *out_owner = env->owner_thread;
    return false;
  }
  if (out != nullptr) *out = env;
  return true;
}

bool LookupLiveEnvGeneration(void* env_value, std::uint64_t* out_generation) {
  if (out_generation != nullptr) *out_generation = 0;
  if (env_value == nullptr) return false;
  std::lock_guard<std::mutex> lk(g_registry_mutex);
  auto it = g_live_envs.find(env_value);
  if (it == g_live_envs.end()) return false;
  NodeEnv* env = it->second.env;
  if (env == nullptr || env->generation != it->second.generation) {
    return false;
  }
  if (out_generation != nullptr) *out_generation = it->second.generation;
  return true;
}

bool FetchLiveEnvServices(napi_env env_value,
                          chakra_nodeapi_host_services* out_services,
                          void** out_host_ctx) {
  if (env_value == nullptr) return false;
  std::lock_guard<std::mutex> lk(g_registry_mutex);
  auto it = g_live_envs.find(static_cast<void*>(env_value));
  if (it == g_live_envs.end()) return false;
  NodeEnv* env = it->second.env;
  if (env == nullptr || env->generation != it->second.generation) return false;
  if (env->owner_thread != std::this_thread::get_id()) return false;
  if (env->state == EnvState::Dead) return false;
  if (out_services != nullptr) *out_services = env->services;
  if (out_host_ctx != nullptr) *out_host_ctx = env->host_ctx;
  return true;
}

bool DispatchHostPostTask(napi_env env_value, void (*fn)(void*), void* arg) {
  if (env_value == nullptr || fn == nullptr) return false;
  bool (*post_task)(void*, void (*)(void*), void*) = nullptr;
  void* host_ctx = nullptr;
  NodeEnv* env = nullptr;
  {
    std::lock_guard<std::mutex> lk(g_registry_mutex);
    auto it = g_live_envs.find(static_cast<void*>(env_value));
    if (it == g_live_envs.end()) return false;
    env = it->second.env;
    if (env == nullptr || env->generation != it->second.generation) return false;
    if (env->state == EnvState::Dead) return false;
    post_task = env->services.post_task;
    host_ctx = env->host_ctx;
    if (post_task == nullptr) return false;
    env->active_host_dispatches++;
  }
  bool ok = false;
  try {
    ok = post_task(host_ctx, fn, arg);
  } catch (...) {
    ok = false;
  }
  {
    std::lock_guard<std::mutex> lk(g_registry_mutex);
    if (env->active_host_dispatches > 0) {
      env->active_host_dispatches--;
    }
    if (env->active_host_dispatches == 0) {
      g_registry_cv.notify_all();
    }
  }
  return ok;
}

namespace {

struct FinalizerWakeupArg {
  napi_env env = nullptr;
  std::uint64_t generation = 0;
};

// Host-task trampoline posted by NotifyFinalizerEnqueued. Always frees arg;
// validates live env + exact generation + owner thread before touching NodeEnv.
// Clears finalizer_drain_scheduled BEFORE draining so a new GC during drain
// cannot lose its wakeup.
void FinalizerDrainTaskTramp(void* raw_arg) {
  auto* arg = static_cast<FinalizerWakeupArg*>(raw_arg);
  if (arg == nullptr) return;
  napi_env env_value = arg->env;
  std::uint64_t gen = arg->generation;
  delete arg;
  if (env_value == nullptr || gen == 0) return;
  bool should_drain = false;
  {
    std::lock_guard<std::mutex> lk(g_registry_mutex);
    auto it = g_live_envs.find(static_cast<void*>(env_value));
    if (it != g_live_envs.end() && it->second.generation == gen) {
      NodeEnv* env = it->second.env;
      if (env != nullptr && env->generation == gen &&
          env->owner_thread == std::this_thread::get_id() &&
          env->state != EnvState::Dead) {
        env->finalizer_drain_scheduled.store(false, std::memory_order_release);
        should_drain = true;
      }
    }
  }
  if (should_drain) {
    (void)chakra_nodeapi_drain_finalizers(env_value);
  }
}

} /* namespace */

void NotifyFinalizerEnqueued(napi_env env_value, std::uint64_t generation) {
  if (env_value == nullptr || generation == 0) return;
  bool (*post_task)(void*, void (*)(void*), void*) = nullptr;
  void* host_ctx = nullptr;
  NodeEnv* env = nullptr;
  FinalizerWakeupArg* arg = nullptr;
  {
    std::lock_guard<std::mutex> lk(g_registry_mutex);
    auto it = g_live_envs.find(static_cast<void*>(env_value));
    if (it == g_live_envs.end() || it->second.generation != generation) {
      return;
    }
    env = it->second.env;
    if (env == nullptr || env->generation != generation) return;
    if (env->state != EnvState::Alive) return;
    if (env->services.post_task == nullptr) return;
    bool expected = false;
    if (!env->finalizer_drain_scheduled.compare_exchange_strong(
            expected, true, std::memory_order_acq_rel,
            std::memory_order_relaxed)) {
      return;
    }
    arg = new (std::nothrow) FinalizerWakeupArg{env_value, generation};
    if (arg == nullptr) {
      env->finalizer_drain_scheduled.store(false, std::memory_order_release);
      return;
    }
    post_task = env->services.post_task;
    host_ctx = env->host_ctx;
    env->active_host_dispatches++;
  }
  bool ok = false;
  try {
    ok = post_task(host_ctx, FinalizerDrainTaskTramp, arg);
  } catch (...) {
    ok = false;
  }
  if (!ok) {
    delete arg;
  }
  {
    std::lock_guard<std::mutex> lk(g_registry_mutex);
    if (!ok) {
      env->finalizer_drain_scheduled.store(false, std::memory_order_release);
    }
    if (env->active_host_dispatches > 0) {
      env->active_host_dispatches--;
    }
    if (env->active_host_dispatches == 0) {
      g_registry_cv.notify_all();
    }
  }
}

bool LookupLiveEnvWithGeneration(void* env_value,
                                 std::uint64_t expected_generation,
                                 NodeEnv** out) {
  if (out != nullptr) *out = nullptr;
  if (env_value == nullptr) return false;
  std::lock_guard<std::mutex> lk(g_registry_mutex);
  auto it = g_live_envs.find(env_value);
  if (it == g_live_envs.end()) return false;
  // Decide from the registry record alone: on mismatch fail
  // WITHOUT dereferencing the (possibly new) env.
  if (it->second.generation != expected_generation) return false;
  NodeEnv* env = it->second.env;
  if (env == nullptr || env->generation != expected_generation) {
    return false;
  }
  // Never expose an unlocked NodeEnv* to a non-owner thread.
  if (out != nullptr && env->owner_thread == std::this_thread::get_id()) {
    *out = env;
  }
  return true;
}

void EmitTeardownEvent(NodeEnv* env, const char* event) {
  if (env == nullptr || event == nullptr) return;
  if (env->teardown_sink != nullptr) {
    env->teardown_sink(env->teardown_ctx, event);
  }
}

ContextGuard::ContextGuard(napi_env env_value) noexcept {
  Enter(env_value);
}

void ContextGuard::Enter(napi_env env_value) noexcept {
  if (entered_ || !env_value) return;
  NodeEnv* env = nullptr;
  if (!LookupLiveEnvForOwner(static_cast<void*>(env_value), &env)) return;
  if (!env->runtime || !env->context) return;
  JsContextRef cur = JS_INVALID_REFERENCE;
  if (JsGetCurrentContext(&cur) != JsNoError) return;
  prev_ = cur;
  if (env->context != prev_) {
    if (JsSetCurrentContext(env->context) == JsNoError) entered_ = true;
  }
}

ContextGuard::~ContextGuard() noexcept {
  if (entered_) {
    JsSetCurrentContext(prev_);
  }
}

napi_status CheckAlive(napi_env env_value) {
  if (!env_value) return napi_invalid_arg;
  NodeEnv* env = nullptr;
  std::thread::id owner_tid{};
  if (!LookupLiveEnvForOwner(static_cast<void*>(env_value), &env, &owner_tid)) {
    if (owner_tid != std::thread::id{}) {
      // Wrong thread (semantics R-ENV-11): debug assert with
      // env pointer + threads in the diagnostic, release
      // napi_invalid_arg WITHOUT entering the wrong context and
      // WITHOUT touching NodeEnv after unlock.
#if !defined(NDEBUG)
      std::fprintf(stderr,
                   "nodeapi: wrong-thread call env=%p owner=%zu current=%zu\n",
                   static_cast<void*>(env_value), TidHash(owner_tid),
                   TidHash(std::this_thread::get_id()));
      assert(false);
#endif
    }
    return napi_invalid_arg;
  }
  if (env->state != EnvState::Alive) {
    // Closing or the Dead-before-free window (semantics
    // R-ENV-4). Record and fail cleanly.
    SetLastError(env_value, napi_generic_failure,
                 "generic failure: env is closing or dead");
    return napi_generic_failure;
  }
  return napi_ok;
}

napi_status CheckAliveAllowClosing(napi_env env_value) {
  // Teardown-compatible variant: only Dead-before-free fails.
  // Closing is permitted for getters/removers that finalizers
  // and destroy steps 2-6 need (lifetime get/remove, ref
  // delete/get, exception queries). See header for parity.
  if (!env_value) return napi_invalid_arg;
  NodeEnv* env = nullptr;
  std::thread::id owner_tid{};
  if (!LookupLiveEnvForOwner(static_cast<void*>(env_value), &env, &owner_tid)) {
    if (owner_tid != std::thread::id{}) {
#if !defined(NDEBUG)
      std::fprintf(stderr,
                   "nodeapi: wrong-thread call (allow-closing) env=%p "
                   "owner=%zu current=%zu\n",
                   static_cast<void*>(env_value), TidHash(owner_tid),
                   TidHash(std::this_thread::get_id()));
      assert(false);
#endif
    }
    return napi_invalid_arg;
  }
  if (env->state == EnvState::Dead) {
    SetLastError(env_value, napi_generic_failure,
                 "generic failure: env is dead");
    return napi_generic_failure;
  }
  return napi_ok;
}

void SetLastError(napi_env env_value, napi_status status,
                  const char* message) {
  if (!env_value) return;
  // Normalize argument-validation messages to the Node (V8) spellings
  // the vendored js-native-api drivers assert on (PR-12: statuses are
  // conformance; the text below matches Node so those drivers pass
  // without changing any status). Call sites that already pass a
  // Node-literal message (containing "was expected") keep it verbatim.
  // (napi_string_expected call sites for property keys intentionally
  // pass "A string or symbol was expected" and survive this map.)
  const char* stored = message;
  if (!message || message[0] == '\0') {
    stored = "";
  } else if (std::strstr(message, "was expected") != nullptr) {
    stored = message;
  } else if (status == napi_invalid_arg) {
    stored = "Invalid argument";
  } else if (status == napi_boolean_expected) {
    stored = "A boolean was expected";
  } else if (status == napi_number_expected) {
    stored = "A number was expected";
  } else if (status == napi_string_expected) {
    stored = "A string was expected";
  } else if (status == napi_object_expected) {
    stored = "An object was expected";
  } else if (status == napi_array_expected) {
    stored = "An array was expected";
  } else if (status == napi_function_expected) {
    stored = "A function was expected";
  } else if (status == napi_bigint_expected) {
    stored = "A bigint was expected";
  } else if (status == napi_date_expected) {
    stored = "A date was expected";
  } else if (status == napi_arraybuffer_expected) {
    stored = "An arraybuffer was expected";
  }
  if (!stored) stored = "";
  // Acquire g_registry_mutex, validate live env + generation + owner_thread
  // under lock, and mutate last_error under lock so off-thread null-arg
  // callers cannot touch NodeEnv or race chakra_nodeapi_destroy_env.
  std::lock_guard<std::mutex> lk(g_registry_mutex);
  auto it = g_live_envs.find(static_cast<void*>(env_value));
  if (it == g_live_envs.end()) return;
  NodeEnv* env = it->second.env;
  if (env == nullptr || env->generation != it->second.generation) return;
  if (env->owner_thread != std::this_thread::get_id()) return;
  env->last_error.status = status;
  const size_t max_copy = sizeof(env->last_error.message) - 1;
  size_t msg_len = std::strlen(stored);
  if (msg_len > max_copy) msg_len = max_copy;
  if (msg_len > 0) {
    std::memcpy(env->last_error.message, stored, msg_len);
  }
  env->last_error.message[msg_len] = '\0';
  env->last_error.info.error_message = env->last_error.message;
  env->last_error.info.engine_reserved = nullptr;
  env->last_error.info.engine_error_code = 0;
  env->last_error.info.error_code = status;
}

void ClearLastError(napi_env env_value) {
  // AMB-STATUS-1 decided rule: success clears. This is the sole
  // write of napi_ok into last_error (other than create).
  // No-op for NULL/dead/wrong-thread (same locked checks as SetLastError).
  if (!env_value) return;
  std::lock_guard<std::mutex> lk(g_registry_mutex);
  auto it = g_live_envs.find(static_cast<void*>(env_value));
  if (it == g_live_envs.end()) return;
  NodeEnv* env = it->second.env;
  if (env == nullptr || env->generation != it->second.generation) return;
  if (env->owner_thread != std::this_thread::get_id()) return;
  // Closing still allows clearing (teardown-compatible getters
  // that succeed in Closing clear as well); Dead-before-free is
  // still live until step 7, so clearing is safe there too.
  env->last_error.status = napi_ok;
  // Lifetime fix (vendored common-inl.h add_last_status): it copies
  // error_message (a pointer into this buffer) then calls further
  // napi entries (is_exception_pending etc., which clear on success)
  // BEFORE consuming the pointer. Mutating the buffer here would
  // wipe the still-held pointer to "". Node's literals survive
  // clearing because they are static; we emulate that by leaving
  // the buffer untouched and repointing info to NULL (Node's
  // after-success spelling; add_last_status maps NULL -> "napi_ok").
  // Previously handed-out pointers stay valid across clears (until
  // the next Set overwrites the buffer, which is exactly the spec's
  // "valid until next API call" window).
  env->last_error.info.error_message = nullptr;
  env->last_error.info.engine_reserved = nullptr;
  env->last_error.info.engine_error_code = 0;
  env->last_error.info.error_code = napi_ok;
}

EntryGuard::EntryGuard(napi_env env_value, bool allowClosing,
                       bool allowPending, bool needContext)
    : env_(env_value), allowClosing_(allowClosing),
      allowPending_(allowPending) {
  if (!env_value) {
    status_ = napi_invalid_arg;
    return;
  }
  NodeEnv* env = nullptr;
  std::thread::id owner_tid{};
  if (!LookupLiveEnvForOwner(static_cast<void*>(env_value), &env, &owner_tid)) {
    if (owner_tid != std::thread::id{}) {
#if !defined(NDEBUG)
      std::fprintf(stderr,
                   "nodeapi: wrong-thread entry-guard env=%p owner=%zu "
                   "current=%zu\n",
                   static_cast<void*>(env_value), TidHash(owner_tid),
                   TidHash(std::this_thread::get_id()));
      assert(false);
#endif
    }
    status_ = napi_invalid_arg;
    return;
  }
  if (!allowClosing && env->state != EnvState::Alive) {
    if (env->state == EnvState::Closing && !allowPending && needContext &&
        env->module_api_version >= 9) {
      if (env->module_api_version >= 10) {
        SetLastError(env_value, napi_cannot_run_js, "Cannot run JS");
        status_ = napi_cannot_run_js;
        return;
      }
      SetLastError(env_value, napi_pending_exception, "Cannot run JS");
      status_ = napi_pending_exception;
      return;
    }
    SetLastError(env_value, napi_generic_failure,
                 "generic failure: env is closing or dead");
    status_ = napi_generic_failure;
    return;
  }
  if (allowClosing && env->state == EnvState::Dead) {
    SetLastError(env_value, napi_generic_failure,
                 "generic failure: env is dead");
    status_ = napi_generic_failure;
    return;
  }
  if (needContext) {
    guard_.Enter(env_value);
    // JsHasException requires an active script context; if the
    // guard did not enter (no runtime/context or already current),
    // the pending check below will surface JsErrorNoCurrentContext.
    // Plan 3.7 drain point: on entry to any JS-calling public API
    // (cheap-empty check inside), so GC-enqueued finalizers run
    // promptly without waiting for a Buffer entry or destroy.
    // Reentrancy-safe: DrainState pops one record before running
    // its finalizer, so a finalizer's own napi entry sees an
    // (empty or chained) queue, not the record being run.
    ::nodeapi_wrap_drain(env_value);
  }
  if (!allowPending) {
    // Need the env context current for JsHasException (plan section 3.2).
    // When needContext false but !allowPending, we must enter
    // the context just for the check; preserve the guard for the
    // caller's window so the checked context stays current.
    if (!needContext) {
      guard_.Enter(env_value);
    }
    bool has = false;
    JsErrorCode ec = JsHasException(&has);
    if (ec == JsErrorNoCurrentContext || ec == JsErrorInDisabledState ||
        ec == JsErrorHeapEnumInProgress ||
        ec == JsErrorInObjectBeforeCollectCallback ||
        ec == JsErrorInThreadServiceCallback) {
      // No active script context to query: treat as no pending
      // (do not fabricate) and do not gate; the subsequent work
      // will surface its own JsRT error. This keeps native-only
      // allowPending==false callers from failing spuriously when
      // invoked outside a script context (e.g. in a hook).
      // We do not record last_error here; the gate is only for a
      // real pending exception.
    } else if (ec == JsNoError && has) {
      SetLastError(env_value, napi_pending_exception,
                   "pending exception (entry gate)");
      status_ = napi_pending_exception;
      // Keep guard_ alive so the caller can still unwind; the
      // caller must not proceed with work when !ok().
      return;
    } else if (ec != JsNoError) {
      // Other JsHasException failure (should not happen with a
      // valid context): gate conservatively as pending only when
      // we know there is an exception; otherwise do not block.
    }
  }
}

EntryGuard::~EntryGuard() = default;

void TeardownScopes(NodeEnv* env) {
  // Step 6b (N1.2, real): close every scope incl. the default
  // scope, releasing all roots (JsRelease). Must run with the
  // env context current (destroy enters ContextGuard).
  if (!env) return;
  NodeApiScopes_DestroyForEnv(reinterpret_cast<napi_env>(env));
  NodeApiScopes_FreeState(env->scope_state);
  env->scope_state = nullptr;
}

void TeardownRefs(NodeEnv* env) {
  // Step 6a (N1.3, real): delete all references -- strong roots
  // released, weak handles (+ R6 roots) released (R-REF-8, R6).
  // nodeapi_refs_teardown_all is the destroy-step-6 entry point the
  // task brief wires here; it releases every root and frees every
  // record inside the refs state. The state struct itself is freed
  // immediately after (mirrors TeardownScopes' DestroyForEnv +
  // FreeState pair). The "refs_scopes_release" marker is emitted
  // here so the P1-1 ordering probe still compares verbatim
  // (R-ENV-7 sub-order a-d: refs before scopes).
  if (env != nullptr) {
    NodeApiRefsState* st = env->refs_state;
    nodeapi_refs_teardown_all(reinterpret_cast<napi_env>(env));
    NodeApiRefs_FreeState(st);
    env->refs_state = nullptr;
  }
  EmitTeardownEvent(env, "refs_scopes_release");
}

namespace {

class ScopedIntrinsicRoot {
 public:
  explicit ScopedIntrinsicRoot(JsValueRef v) : v_(v) {
    if (v_ != JS_INVALID_REFERENCE && JsAddRef(v_, nullptr) == JsNoError) {
      owned_ = true;
    }
  }
  ~ScopedIntrinsicRoot() {
    if (owned_) {
      (void)JsRelease(v_, nullptr);
    }
  }
  ScopedIntrinsicRoot(const ScopedIntrinsicRoot&) = delete;
  ScopedIntrinsicRoot& operator=(const ScopedIntrinsicRoot&) = delete;

 private:
  JsValueRef v_ = JS_INVALID_REFERENCE;
  bool owned_ = false;
};

void ClearAnyCaptureException() {
  bool has = false;
  if (JsHasException(&has) == JsNoError && has) {
    JsValueRef ignored = JS_INVALID_REFERENCE;
    (void)JsGetAndClearException(&ignored);
  }
}

void ReleaseIntrinsicSlot(JsValueRef* slot) {
  if (*slot != JS_INVALID_REFERENCE) {
    (void)JsRelease(*slot, nullptr);
    *slot = JS_INVALID_REFERENCE;
  }
}

void CaptureGlobalValue(JsValueRef global, const char* prop_name,
                        JsValueType expected_type, JsValueRef* out_slot) {
  JsPropertyIdRef pid = JS_INVALID_REFERENCE;
  if (JsCreatePropertyId(prop_name, std::strlen(prop_name), &pid) != JsNoError) {
    ClearAnyCaptureException();
    return;
  }
  JsValueRef val = JS_INVALID_REFERENCE;
  if (JsGetProperty(global, pid, &val) != JsNoError) {
    ClearAnyCaptureException();
    return;
  }
  JsValueType vt = JsUndefined;
  if (JsGetValueType(val, &vt) == JsNoError && vt == expected_type &&
      JsAddRef(val, nullptr) == JsNoError) {
    *out_slot = val;
  }
  ClearAnyCaptureException();
}

void CaptureGlobalMethod(JsValueRef global, const char* ctor_name,
                         const char* method_name, JsValueRef* out_slot) {
  JsPropertyIdRef pid_ctor = JS_INVALID_REFERENCE;
  if (JsCreatePropertyId(ctor_name, std::strlen(ctor_name), &pid_ctor) != JsNoError) {
    ClearAnyCaptureException();
    return;
  }
  JsValueRef ctor = JS_INVALID_REFERENCE;
  if (JsGetProperty(global, pid_ctor, &ctor) != JsNoError) {
    ClearAnyCaptureException();
    return;
  }
  ScopedIntrinsicRoot ctor_root(ctor);
  JsValueType ct = JsUndefined;
  if (JsGetValueType(ctor, &ct) != JsNoError ||
      (ct != JsObject && ct != JsFunction)) {
    ClearAnyCaptureException();
    return;
  }
  CaptureGlobalValue(ctor, method_name, JsFunction, out_slot);
}

void CaptureProtoMethod(JsValueRef global, const char* ctor_name,
                        const char* method_name, JsValueRef* out_slot) {
  JsPropertyIdRef pid_ctor = JS_INVALID_REFERENCE;
  if (JsCreatePropertyId(ctor_name, std::strlen(ctor_name), &pid_ctor) != JsNoError) {
    ClearAnyCaptureException();
    return;
  }
  JsValueRef ctor = JS_INVALID_REFERENCE;
  if (JsGetProperty(global, pid_ctor, &ctor) != JsNoError) {
    ClearAnyCaptureException();
    return;
  }
  ScopedIntrinsicRoot ctor_root(ctor);
  JsValueType ct = JsUndefined;
  if (JsGetValueType(ctor, &ct) != JsNoError ||
      (ct != JsObject && ct != JsFunction)) {
    ClearAnyCaptureException();
    return;
  }
  JsPropertyIdRef pid_proto = JS_INVALID_REFERENCE;
  if (JsCreatePropertyId("prototype", 9, &pid_proto) != JsNoError) {
    ClearAnyCaptureException();
    return;
  }
  JsValueRef proto = JS_INVALID_REFERENCE;
  if (JsGetProperty(ctor, pid_proto, &proto) != JsNoError) {
    ClearAnyCaptureException();
    return;
  }
  ScopedIntrinsicRoot proto_root(proto);
  JsValueType pt = JsUndefined;
  if (JsGetValueType(proto, &pt) != JsNoError || pt != JsObject) {
    ClearAnyCaptureException();
    return;
  }
  CaptureGlobalValue(proto, method_name, JsFunction, out_slot);
}

void CaptureGlobalSymbol(JsValueRef global, const char* prop_name,
                         JsValueRef* out_slot) {
  JsPropertyIdRef pid_sym = JS_INVALID_REFERENCE;
  if (JsCreatePropertyId("Symbol", 6, &pid_sym) != JsNoError) {
    ClearAnyCaptureException();
    return;
  }
  JsValueRef sym_ctor = JS_INVALID_REFERENCE;
  if (JsGetProperty(global, pid_sym, &sym_ctor) != JsNoError) {
    ClearAnyCaptureException();
    return;
  }
  ScopedIntrinsicRoot sym_root(sym_ctor);
  JsValueType st = JsUndefined;
  if (JsGetValueType(sym_ctor, &st) != JsNoError ||
      (st != JsObject && st != JsFunction)) {
    ClearAnyCaptureException();
    return;
  }
  CaptureGlobalValue(sym_ctor, prop_name, JsSymbol, out_slot);
}

void CaptureProtoGetter(JsValueRef global, const char* ctor_name,
                        const char* prop_name, JsValueRef* out_slot) {
  JsPropertyIdRef pid_ctor = JS_INVALID_REFERENCE;
  if (JsCreatePropertyId(ctor_name, std::strlen(ctor_name), &pid_ctor) != JsNoError) {
    ClearAnyCaptureException();
    return;
  }
  JsValueRef ctor = JS_INVALID_REFERENCE;
  if (JsGetProperty(global, pid_ctor, &ctor) != JsNoError) {
    ClearAnyCaptureException();
    return;
  }
  ScopedIntrinsicRoot ctor_root(ctor);
  JsValueType ct = JsUndefined;
  if (JsGetValueType(ctor, &ct) != JsNoError ||
      (ct != JsObject && ct != JsFunction)) {
    ClearAnyCaptureException();
    return;
  }
  JsPropertyIdRef pid_proto = JS_INVALID_REFERENCE;
  if (JsCreatePropertyId("prototype", 9, &pid_proto) != JsNoError) {
    ClearAnyCaptureException();
    return;
  }
  JsValueRef proto = JS_INVALID_REFERENCE;
  if (JsGetProperty(ctor, pid_proto, &proto) != JsNoError) {
    ClearAnyCaptureException();
    return;
  }
  ScopedIntrinsicRoot proto_root(proto);
  JsValueType pt = JsUndefined;
  if (JsGetValueType(proto, &pt) != JsNoError || pt != JsObject) {
    ClearAnyCaptureException();
    return;
  }
  JsValueRef key_str = JS_INVALID_REFERENCE;
  if (JsCreateString(prop_name, std::strlen(prop_name), &key_str) != JsNoError) {
    ClearAnyCaptureException();
    return;
  }
  ScopedIntrinsicRoot key_root(key_str);
  JsValueRef desc = JS_INVALID_REFERENCE;
  if (JsObjectGetOwnPropertyDescriptor(proto, key_str, &desc) != JsNoError) {
    ClearAnyCaptureException();
    return;
  }
  ScopedIntrinsicRoot desc_root(desc);
  JsValueType dt = JsUndefined;
  if (JsGetValueType(desc, &dt) != JsNoError || dt != JsObject) {
    ClearAnyCaptureException();
    return;
  }
  JsPropertyIdRef pid_get = JS_INVALID_REFERENCE;
  if (JsCreatePropertyId("get", 3, &pid_get) != JsNoError) {
    ClearAnyCaptureException();
    return;
  }
  JsValueRef getter = JS_INVALID_REFERENCE;
  if (JsGetProperty(desc, pid_get, &getter) != JsNoError) {
    ClearAnyCaptureException();
    return;
  }
  JsValueType gt = JsUndefined;
  if (JsGetValueType(getter, &gt) == JsNoError && gt == JsFunction &&
      JsAddRef(getter, nullptr) == JsNoError) {
    *out_slot = getter;
  }
  ClearAnyCaptureException();
}

void CaptureIntrinsics(NodeEnv* env) {
  if (env == nullptr) return;
  ContextGuard guard(reinterpret_cast<napi_env>(env));
  bool has_exc = false;
  if (JsHasException(&has_exc) == JsNoError && has_exc) {
    return;
  }
  JsValueRef global = JS_INVALID_REFERENCE;
  if (JsGetGlobalObject(&global) != JsNoError || global == JS_INVALID_REFERENCE) {
    ClearAnyCaptureException();
    return;
  }
  ScopedIntrinsicRoot global_root(global);
  CaptureGlobalMethod(global, "Object", "freeze",
                      &env->cached_intrinsics.object_freeze);
  CaptureGlobalMethod(global, "Object", "seal",
                      &env->cached_intrinsics.object_seal);
  CaptureProtoGetter(global, "ArrayBuffer", "detached",
                     &env->cached_intrinsics.arraybuffer_detached_getter);
  CaptureProtoGetter(global, "DataView", "buffer",
                     &env->cached_intrinsics.dataview_buffer_getter);
  CaptureProtoGetter(global, "DataView", "byteOffset",
                     &env->cached_intrinsics.dataview_byte_offset_getter);
  CaptureGlobalValue(global, "WeakMap", JsFunction,
                     &env->cached_intrinsics.weakmap_ctor);
  CaptureProtoMethod(global, "WeakMap", "get",
                     &env->cached_intrinsics.weakmap_get);
  CaptureProtoMethod(global, "WeakMap", "set",
                     &env->cached_intrinsics.weakmap_set);
  CaptureGlobalValue(global, "WeakSet", JsFunction,
                     &env->cached_intrinsics.weakset_ctor);
  CaptureProtoMethod(global, "WeakSet", "add",
                     &env->cached_intrinsics.weakset_add);
  CaptureProtoMethod(global, "WeakSet", "has",
                     &env->cached_intrinsics.weakset_has);
  CaptureGlobalSymbol(global, "toPrimitive",
                      &env->cached_intrinsics.symbol_to_primitive);
  CaptureGlobalMethod(global, "Reflect", "deleteProperty",
                      &env->cached_intrinsics.reflect_delete_property);
  CaptureGlobalValue(global, "SharedArrayBuffer", JsFunction,
                     &env->cached_intrinsics.sharedarraybuffer_ctor);
}

void ReleaseCachedIntrinsics(NodeEnv* env) {
  if (env == nullptr) return;
  ReleaseIntrinsicSlot(&env->cached_intrinsics.object_freeze);
  ReleaseIntrinsicSlot(&env->cached_intrinsics.object_seal);
  ReleaseIntrinsicSlot(&env->cached_intrinsics.arraybuffer_detached_getter);
  ReleaseIntrinsicSlot(&env->cached_intrinsics.dataview_buffer_getter);
  ReleaseIntrinsicSlot(&env->cached_intrinsics.dataview_byte_offset_getter);
  ReleaseIntrinsicSlot(&env->cached_intrinsics.weakmap_ctor);
  ReleaseIntrinsicSlot(&env->cached_intrinsics.weakmap_get);
  ReleaseIntrinsicSlot(&env->cached_intrinsics.weakmap_set);
  ReleaseIntrinsicSlot(&env->cached_intrinsics.weakset_ctor);
  ReleaseIntrinsicSlot(&env->cached_intrinsics.weakset_add);
  ReleaseIntrinsicSlot(&env->cached_intrinsics.weakset_has);
  ReleaseIntrinsicSlot(&env->cached_intrinsics.class_brand_map);
  ReleaseIntrinsicSlot(&env->cached_intrinsics.symbol_to_primitive);
  ReleaseIntrinsicSlot(&env->cached_intrinsics.reflect_delete_property);
  ReleaseIntrinsicSlot(&env->cached_intrinsics.sharedarraybuffer_ctor);
}

} /* namespace */

void TeardownPromiseScript(NodeEnv* env) {
  // Step 6 (N3.4/N3.5, real): deferred roots + queued tasks released
  // (NodeApiPromise_DestroyForEnv) and script state freed. Runs with
  // the env context current (destroy's guard). Promise teardown must
  // run BEFORE promise values are released by scope teardown? No:
  // deferred roots are independent of scope roots (two fns vs the
  // promise object), so order vs scopes is not load-bearing; this
  // teardown runs after refs/scopes (the destroy call site orders
  // refs -> scopes -> promise/script -> wraps) while the context is
  // still current, satisfying R5 (all roots released before
  // JsDisposeRuntime).
  // N4.3: async-context + callback-scope bookkeeping (native-only,
  // no JS roots) is freed here as well (DestroyForEnv, lazy global
  // state in NodeApiAsyncContext.cpp; NodeEnv layout untouched).
  // Order vs promise/script is not load-bearing (no shared JS roots).
  if (env == nullptr) return;
  napi_env ev = reinterpret_cast<napi_env>(env);
  ReleaseCachedIntrinsics(env);
  if (env->promise_state != nullptr) {
    NodeApiPromise_DestroyForEnv(ev);
    NodeApiPromise_FreeState(env->promise_state);
    env->promise_state = nullptr;
  }
  if (env->script_state != nullptr) {
    NodeApiScript_DestroyForEnv(ev);
    NodeApiScript_FreeState(env->script_state);
    env->script_state = nullptr;
  }
  NodeApiAsyncContext_DestroyForEnv(ev);
}

void TeardownWraps(NodeEnv* env) {
  // Step 6 wrap backstop (N3.2/N3.3, real): drain any already-enqueued
  // finalizers, run every remaining live wrap/external finalizer
  // exactly once, then free the wrap state (nodeapi_wrap_teardown in
  // NodeApiWrap.cpp). Runs before refs/scopes teardown so wrap/finalizer
  // callbacks can delete references and call singleton getters while the
  // context is current. State lookup is by env pointer value (lazy state
  // in the Wrap TU); a null env is a no-op.
  if (env == nullptr) return;
  ::nodeapi_wrap_teardown(reinterpret_cast<napi_env>(env));
}

size_t DebugLiveEnvCount() noexcept {
  return g_live_count.load(std::memory_order_relaxed);
}

size_t DebugTotalEnvCount() noexcept {
  return g_total_created.load(std::memory_order_relaxed);
}

size_t DebugDeadEnvCount() noexcept {
  std::lock_guard<std::mutex> lk(g_registry_mutex);
  return g_dead_envs.size();
}

std::uint32_t GetModuleApiVersion(napi_env env_value) {
  NodeEnv* env = nullptr;
  if (!LookupLiveEnvForOwner(static_cast<void*>(env_value), &env) || !env) {
    return 8;
  }
  return env->module_api_version;
}

JsValueRef GetCachedObjectFreeze(napi_env env_value) {
  NodeEnv* env = nullptr;
  if (!LookupLiveEnvForOwner(static_cast<void*>(env_value), &env) || !env) {
    return JS_INVALID_REFERENCE;
  }
  return env->cached_intrinsics.object_freeze;
}

JsValueRef GetCachedObjectSeal(napi_env env_value) {
  NodeEnv* env = nullptr;
  if (!LookupLiveEnvForOwner(static_cast<void*>(env_value), &env) || !env) {
    return JS_INVALID_REFERENCE;
  }
  return env->cached_intrinsics.object_seal;
}

JsValueRef GetCachedArrayBufferDetachedGetter(napi_env env_value) {
  NodeEnv* env = nullptr;
  if (!LookupLiveEnvForOwner(static_cast<void*>(env_value), &env) || !env) {
    return JS_INVALID_REFERENCE;
  }
  return env->cached_intrinsics.arraybuffer_detached_getter;
}

JsValueRef GetCachedDataViewBufferGetter(napi_env env_value) {
  NodeEnv* env = nullptr;
  if (!LookupLiveEnvForOwner(static_cast<void*>(env_value), &env) || !env) {
    return JS_INVALID_REFERENCE;
  }
  return env->cached_intrinsics.dataview_buffer_getter;
}

JsValueRef GetCachedDataViewByteOffsetGetter(napi_env env_value) {
  NodeEnv* env = nullptr;
  if (!LookupLiveEnvForOwner(static_cast<void*>(env_value), &env) || !env) {
    return JS_INVALID_REFERENCE;
  }
  return env->cached_intrinsics.dataview_byte_offset_getter;
}

bool GetClassBrandIntrinsics(napi_env env_value, bool create_map,
                             ClassBrandIntrinsics* out) {
  if (out == nullptr) return false;
  NodeEnv* env = nullptr;
  if (!LookupLiveEnvForOwner(static_cast<void*>(env_value), &env) || !env) {
    return false;
  }
  const auto& ci = env->cached_intrinsics;
  if (ci.weakmap_ctor == JS_INVALID_REFERENCE ||
      ci.weakmap_get == JS_INVALID_REFERENCE ||
      ci.weakmap_set == JS_INVALID_REFERENCE ||
      ci.weakset_ctor == JS_INVALID_REFERENCE ||
      ci.weakset_add == JS_INVALID_REFERENCE ||
      ci.weakset_has == JS_INVALID_REFERENCE) {
    return false;
  }
  if (env->cached_intrinsics.class_brand_map == JS_INVALID_REFERENCE) {
    if (!create_map) return false;
    JsValueRef ctor_args[1] = {ci.weakmap_ctor};
    JsValueRef wm = JS_INVALID_REFERENCE;
    if (JsConstructObject(ci.weakmap_ctor, ctor_args, 1, &wm) != JsNoError ||
        wm == JS_INVALID_REFERENCE) {
      return false;
    }
    if (JsAddRef(wm, nullptr) != JsNoError) {
      return false;
    }
    env->cached_intrinsics.class_brand_map = wm;
  }
  out->brand_map = env->cached_intrinsics.class_brand_map;
  out->wm_get = ci.weakmap_get;
  out->wm_set = ci.weakmap_set;
  out->ws_ctor = ci.weakset_ctor;
  out->ws_add = ci.weakset_add;
  out->ws_has = ci.weakset_has;
  return true;
}

JsValueRef GetCachedSymbolToPrimitive(napi_env env_value) {
  NodeEnv* env = nullptr;
  if (!LookupLiveEnvForOwner(static_cast<void*>(env_value), &env) || !env) {
    return JS_INVALID_REFERENCE;
  }
  return env->cached_intrinsics.symbol_to_primitive;
}

JsValueRef GetCachedReflectDeleteProperty(napi_env env_value) {
  NodeEnv* env = nullptr;
  if (!LookupLiveEnvForOwner(static_cast<void*>(env_value), &env) || !env) {
    return JS_INVALID_REFERENCE;
  }
  return env->cached_intrinsics.reflect_delete_property;
}

JsValueRef GetCachedSharedArrayBufferCtor(napi_env env_value) {
  NodeEnv* env = nullptr;
  if (!LookupLiveEnvForOwner(static_cast<void*>(env_value), &env) || !env) {
    return JS_INVALID_REFERENCE;
  }
  return env->cached_intrinsics.sharedarraybuffer_ctor;
}

namespace {

struct PostedFinalizerTaskArg {
  napi_env env = nullptr;
  std::uint64_t generation = 0;
};

void InvokePostedFinalizerWithScope(napi_env env, napi_finalize cb,
                                    void* data, void* hint) {
  if (cb == nullptr) return;
  size_t entry_depth = NodeApiScopes_Depth(env);
  napi_handle_scope implicit = nullptr;
  napi_status openSt = NodeApiScopes_OpenImplicit(env, &implicit);
  if (openSt == napi_ok && implicit != nullptr) {
    try {
      cb(env, data, hint);
    } catch (...) {
      SetLastError(env, napi_generic_failure,
                   "posted finalizer: user callback threw");
    }
    napi_status bal = NodeApiScopes_EnforceImplicitBalance(env, entry_depth);
    if (bal != napi_ok) {
      SetLastError(env, bal, "posted finalizer: balance");
    }
    if (NodeApiScopes_IsOpen(env, implicit)) {
      (void)napi_close_handle_scope(env, implicit);
    }
  } else {
    try {
      cb(env, data, hint);
    } catch (...) {
    }
  }
}

bool HasPostedFinalizers(napi_env env_value) {
  NodeEnv* env = nullptr;
  if (!LookupLiveEnvForOwner(static_cast<void*>(env_value), &env) ||
      env == nullptr || env->state == EnvState::Dead) {
    return false;
  }
  return !env->posted_finalizers.empty();
}

void DrainPostedFinalizersOneBatch(napi_env env_value) {
  if (!env_value) return;
  NodeEnv* env = nullptr;
  if (!LookupLiveEnvForOwner(static_cast<void*>(env_value), &env) ||
      env == nullptr || env->state == EnvState::Dead) {
    return;
  }
  env->posted_finalizer_scheduled = false;
  if (env->posted_finalizers.empty()) return;
  std::deque<NodeEnv::PostedFinalizer> batch =
      std::move(env->posted_finalizers);
  env->posted_finalizers.clear();
  ContextGuard guard(env_value);
  (void)guard.entered();
  JsContextRef active_ctx = JS_INVALID_REFERENCE;
  if (JsGetCurrentContext(&active_ctx) != JsNoError ||
      active_ctx != env->context) {
    SetLastError(env_value, napi_generic_failure,
                 "posted finalizer: failed to enter context");
    return;
  }
  for (const auto& item : batch) {
    InvokePostedFinalizerWithScope(env_value, item.cb, item.data, item.hint);
  }
}

void DrainPostedFinalizersUntilEmpty(napi_env env_value) {
  if (!env_value) return;
  static constexpr int kMaxTeardownDrainPasses = 64;
  for (int pass = 0; pass < kMaxTeardownDrainPasses; ++pass) {
    NodeEnv* env = nullptr;
    if (!LookupLiveEnvForOwner(static_cast<void*>(env_value), &env) ||
        env == nullptr || env->state == EnvState::Dead) {
      return;
    }
    if (env->posted_finalizers.empty()) {
      env->posted_finalizer_scheduled = false;
      return;
    }
    DrainPostedFinalizersOneBatch(env_value);
  }
  NodeEnv* env = nullptr;
  if (LookupLiveEnvForOwner(static_cast<void*>(env_value), &env) &&
      env != nullptr && env->state != EnvState::Dead &&
      !env->posted_finalizers.empty()) {
    env->posted_finalizers.clear();
    env->posted_finalizer_scheduled = false;
    SetLastError(env_value, napi_generic_failure,
                 "posted finalizer: teardown drain exceeded pass bound");
  }
}

void PostedFinalizerTaskTramp(void* raw_arg) {
  auto* arg = static_cast<PostedFinalizerTaskArg*>(raw_arg);
  if (arg == nullptr) return;
  napi_env env_value = arg->env;
  std::uint64_t gen = arg->generation;
  delete arg;
  if (env_value == nullptr || gen == 0) return;
  NodeEnv* env = nullptr;
  if (!LookupLiveEnvWithGeneration(static_cast<void*>(env_value), gen, &env) ||
      env == nullptr) {
    return;
  }
  if (env->state != EnvState::Alive) {
    return;
  }
  DrainPostedFinalizersOneBatch(env_value);
}

void SchedulePostedFinalizerDrain(napi_env env_value, std::uint64_t generation) {
  if (env_value == nullptr || generation == 0) return;
  auto* arg = new (std::nothrow) PostedFinalizerTaskArg{env_value, generation};
  if (arg == nullptr) return;
  if (!DispatchHostPostTask(env_value, PostedFinalizerTaskTramp, arg)) {
    delete arg;
    NodeEnv* env = nullptr;
    if (LookupLiveEnvForOwner(static_cast<void*>(env_value), &env) &&
        env != nullptr) {
      env->posted_finalizer_scheduled = false;
    }
  }
}

} /* namespace */

} /* namespace nodeapi */

extern "C" {

// --- Private host API (section 3.2) ---
// The provider compiles with -fvisibility=hidden (HIGH-5); the 145
// napi_* entries stay exported via NAPI_EXTERN's default visibility
// on their vendored declarations, while these two host entries need
// an explicit default on the definition because NodeApiHostApi.h
// carries no visibility macro.
CHAKRA_NODEAPI_EXPORT
napi_env chakra_nodeapi_create_env(
    JsRuntimeHandle runtime, JsContextRef context,
    const char* module_filename,
    const chakra_nodeapi_host_services* services, void* host_ctx) {
  if (runtime == nullptr || context == nullptr) return nullptr;

  nodeapi::NodeEnv* env = new (std::nothrow) nodeapi::NodeEnv();
  if (env == nullptr) return nullptr;
  env->runtime = runtime;
  env->context = context;
  env->owner_thread = std::this_thread::get_id();
  env->state = nodeapi::EnvState::Alive;
  env->module_api_version = 8;
  // Owned last-error buffer: point info at it now so the record
  // is well-formed before the first failure.
  env->last_error.info.error_message = env->last_error.message;
  env->last_error.info.engine_reserved = nullptr;
  env->last_error.info.engine_error_code = 0;
  env->last_error.info.error_code = napi_ok;
  try {
    if (module_filename != nullptr) {
      env->module_filename = module_filename;
    }
    env->module_file_url = nodeapi::FormatModuleFileUrl(env->module_filename);
    if (services != nullptr) {
      std::uint32_t raw_size = 0;
      std::memcpy(&raw_size, &services->struct_size, sizeof(raw_size));
      if (raw_size != 0 && raw_size < sizeof(std::uint32_t)) {
        delete env;
        return nullptr;
      }
      const size_t full_size = sizeof(chakra_nodeapi_host_services);
      const size_t copy_len =
          (raw_size == 0 || static_cast<size_t>(raw_size) > full_size)
              ? full_size
              : static_cast<size_t>(raw_size);
      chakra_nodeapi_host_services copied{};
      std::memcpy(&copied, services, copy_len);
      if (copied.abi_version > CHAKRA_NODEAPI_HOST_ABI_VERSION) {
        delete env;
        return nullptr;
      }
      env->services = copied;
      if (copied.node_version != nullptr) {
        env->custom_node_version.major = copied.node_version->major;
        env->custom_node_version.minor = copied.node_version->minor;
        env->custom_node_version.patch = copied.node_version->patch;
        env->custom_node_version_release =
            (copied.node_version->release != nullptr)
                ? copied.node_version->release
                : "";
        env->custom_node_version.release =
            env->custom_node_version_release.c_str();
        env->has_custom_node_version = true;
        env->services.node_version = &env->custom_node_version;
      }
    } else {
      env->services = chakra_nodeapi_host_services{};
    }
    env->host_ctx = host_ctx;
    // Scope state (N1.2): default scope pushed (R-SC-7). Created
    // here so every live env has a scope stack; destroyed at
    // destroy step 6 (TeardownScopes). No JS calls needed.
    env->scope_state = NodeApiScopes_CreateState();
    env->refs_state = NodeApiRefs_CreateState();
    env->promise_state = NodeApiPromise_CreateState();
    env->script_state = NodeApiScript_CreateState();
    if (!env->scope_state || !env->refs_state ||
        !env->promise_state || !env->script_state) {
      throw std::bad_alloc();
    }

    std::lock_guard<std::mutex> lk(g_registry_mutex);
    // Issue a fresh generation and displace any tombstone at this
    // address (R-ENV-9, A5): the new live generation supersedes the
    // old dead one. The old generation remains observable only via
    // a generation-aware lookup with the remembered value (which
    // then fails); pointer-only callers now alias the new env by
    // construction (irreducible without host-passed generations).
    void* key = static_cast<void*>(env);
    env->generation = NextGenerationLocked();
    auto [it, inserted] = g_live_envs.emplace(key, LiveEntry{env, env->generation});
    if (!inserted) {
      it->second = LiveEntry{env, env->generation};
    }
    if (g_dead_envs.find(key) != g_dead_envs.end()) {
      g_dead_envs.erase(key);
      DeadOrderRemoveLocked(key);
    }
  } catch (...) {
    // OOM rollback: publish nothing (memory-management.md section 5).
    if (env->script_state != nullptr) {
      NodeApiScript_FreeState(env->script_state);
      env->script_state = nullptr;
    }
    if (env->promise_state != nullptr) {
      NodeApiPromise_FreeState(env->promise_state);
      env->promise_state = nullptr;
    }
    if (env->refs_state != nullptr) {
      NodeApiRefs_FreeState(env->refs_state);
      env->refs_state = nullptr;
    }
    if (env->scope_state != nullptr) {
      NodeApiScopes_FreeState(env->scope_state);
      env->scope_state = nullptr;
    }
    delete env;
    return nullptr;
  }
  g_live_count.fetch_add(1, std::memory_order_relaxed);
  g_total_created.fetch_add(1, std::memory_order_relaxed);
  napi_env published = reinterpret_cast<napi_env>(env);
  /* N3.4/PR-8: install the provider continuation trampoline for this
   * context iff host_manages_promise_queue is false and the provider has
   * not already installed a shared queue for that context. Best-effort:
   * never fails the create. */
  NodeApiPromise_EnsureContinuationInstalled(published);
  nodeapi::CaptureIntrinsics(env);
  return published;
}

CHAKRA_NODEAPI_EXPORT
napi_status chakra_nodeapi_set_module_api_version(napi_env env_value,
                                                   int32_t version) {
  if (!env_value) return napi_invalid_arg;
  nodeapi::NodeEnv* env = nullptr;
  std::thread::id owner_tid{};
  if (!nodeapi::LookupLiveEnvForOwner(static_cast<void*>(env_value), &env,
                                      &owner_tid)) {
    if (owner_tid != std::thread::id{}) {
#if !defined(NDEBUG)
      std::fprintf(stderr,
                   "nodeapi: wrong-thread set_module_api_version env=%p\n",
                   static_cast<void*>(env_value));
      assert(false);
#endif
    }
    return napi_invalid_arg;
  }
  if (env->state != nodeapi::EnvState::Alive || version < 1 || version > 10) {
    if (env->state == nodeapi::EnvState::Alive ||
        env->state == nodeapi::EnvState::Closing) {
      nodeapi::SetLastError(
          env_value, napi_invalid_arg,
          "chakra_nodeapi_set_module_api_version: invalid state or version");
    }
    return napi_invalid_arg;
  }
  env->module_api_version = static_cast<std::uint32_t>(version);
  nodeapi::ClearLastError(env_value);
  return napi_ok;
}

CHAKRA_NODEAPI_EXPORT
void chakra_nodeapi_destroy_env(napi_env env_value) {
  if (env_value == nullptr) {
    assert(false && "chakra_nodeapi_destroy_env(null)");
    std::fprintf(stderr, "chakra_nodeapi_destroy_env(null): ignored\n");
    return;
  }
  void* key = static_cast<void*>(env_value);

  // R-ENV-9/10 firewall: consult the registry by VALUE before any
  // dereference. A dead/fabricated/post-free value returns here
  // without touching freed memory (debug assert + release no-op).
  nodeapi::NodeEnv* env = nullptr;
  std::uint64_t live_generation = 0;
  bool wrong_thread = false;
  nodeapi::EnvState cur_state = nodeapi::EnvState::Alive;
  {
    std::lock_guard<std::mutex> lk(g_registry_mutex);
    auto it = g_live_envs.find(key);
    if (it == g_live_envs.end()) {
      assert(false && "chakra_nodeapi_destroy_env on dead/unknown env (double destroy)");
      std::fprintf(stderr,
                   "chakra_nodeapi_destroy_env: unknown or already-destroyed "
                   "env %p: ignored (no partial teardown)\n",
                   key);
      return;
    }
    // Mirror check before dereferencing beyond this point: a live
    // entry whose memory no longer matches its registry generation
    // is not a valid env (corruption) -- treat as dead/unknown.
    if (it->second.env == nullptr ||
        it->second.env->generation != it->second.generation) {
      assert(false && "chakra_nodeapi_destroy_env on corrupt live entry");
      return;
    }
    env = it->second.env;
    live_generation = it->second.generation;
    wrong_thread = (env->owner_thread != std::this_thread::get_id());
    cur_state = env->state;
    if (!wrong_thread && cur_state == nodeapi::EnvState::Alive) {
      // Step 1: Closing (published under g_registry_mutex).
      env->state = nodeapi::EnvState::Closing;
    }
  }
  if (wrong_thread) {
    assert(false && "chakra_nodeapi_destroy_env from wrong thread (R-ENV-6)");
    std::fprintf(stderr,
                 "chakra_nodeapi_destroy_env: wrong thread for env %p: "
                 "ignored (no partial teardown)\n",
                 key);
    return;
  }
  if (cur_state != nodeapi::EnvState::Alive) {
    // Reentrant destroy from a hook/finalizer during Closing.
    assert(false && "chakra_nodeapi_destroy_env reentrant during Closing");
    std::fprintf(stderr,
                 "chakra_nodeapi_destroy_env: env %p already %s: ignored\n",
                 key, nodeapi::DescribeState(cur_state));
    return;
  }

  // Step 1: emit Closing marker outside g_registry_mutex.
  nodeapi::EmitTeardownEvent(env, "closing");

  // Steps 2-6 run with the env's context current (plan section 3.2).
  // Lifetime entries are native-only (no JS calls) so the guard
  // is a no-op for them, but scopes teardown (step 6b) releases
  // roots via JsRelease and requires the env context.
  {
    nodeapi::ContextGuard guard(env_value);

    // Step 2 (N3.2, real): drain the finalizer queue until empty
    // (R-WRAP-8). The "wrap_drain" marker is emitted first so the P1-1
    // verbatim ordering probe still compares the whole sequence;
    // the drain itself runs wrap finalizers with a live (Closing) env,
    // without holding the queue lock across user finalizers. Stragglers
    // enqueued during teardown are discarded without invocation at
    // step 7 (NodeApiBinary_DestroyForEnv, after the live entry is
    // erased), and post-destroy collects never queue (enqueue-time
    // generation check).
    nodeapi::EmitTeardownEvent(env, "wrap_drain");
    ::nodeapi_wrap_drain(env_value);
    // A8-1: invoke external-ArrayBuffer finalizer records queued while
    // Alive (Closing env, context entered -- same posture as wrap
    // finalizers above). Records enqueued later during teardown are
    // discarded without invocation at step 7.
    DrainExternalFinalizers(env_value);
    nodeapi::DrainPostedFinalizersUntilEmpty(env_value);

    // Step 3-5 (N1.4). NOTE (N5.1 vendored-oracle amendment):
    // the instance finalizer historically ran here (plan 3.6 step 5),
    // BEFORE step 6 wraps. Vendored 6_object_wrap proves that wrong:
    // wrap backstop finalizers call napi_get_instance_data and
    // dereference it during destroy; freeing at step 5 leaves NULL
    // and crashes (SIGSEGV at destroy). Node keeps instance data
    // alive across wrap finalizers. Instance therefore runs AFTER
    // wraps backstop (step 6d), still before Dead (step 7). Refs/
    // scopes/promise are already gone by then; instance finalizers
    // that need JS are already invalid in Closing per plan, so this
    // ordering is Closing-safe. The P1-1 verbatim probe encodes the
    // old order and needs a follow-up amendment.
    nodeapi::Lifetime_RunSyncCleanupHooks(env);
    nodeapi::Lifetime_RunAsyncCleanupHooks(env);

    // Step 6: wraps backstop + live external-ArrayBuffer backstop run BEFORE
    // refs/scopes teardown so finalizer callbacks can call napi_delete_reference
    // and napi_get_instance_data while Closing with context entered;
    // TeardownRefs + TeardownScopes release any remaining refs/roots and emit
    // "refs_scopes_release" verbatim.
    nodeapi::TeardownWraps(env);
    NodeApiBinary_TeardownForEnv(env_value, live_generation);
    nodeapi::DrainPostedFinalizersUntilEmpty(env_value);
    nodeapi::TeardownRefs(env);
    nodeapi::TeardownScopes(env);
    nodeapi::Lifetime_RunInstanceFinalizer(env);
    nodeapi::DrainPostedFinalizersUntilEmpty(env_value);
    nodeapi::TeardownPromiseScript(env);
  }

  // Step 7: Dead + free.
  {
    std::lock_guard<std::mutex> lk(g_registry_mutex);
    env->state = nodeapi::EnvState::Dead;
  }
  nodeapi::EmitTeardownEvent(env, "dead");

  nodeapi::Lifetime_DiscardEnvState(env);
  {
    std::unique_lock<std::mutex> lk(g_registry_mutex);
    g_live_envs.erase(key);
    DeadInsertLocked(key, live_generation);
    while (env->active_host_dispatches > 0) {
      g_registry_cv.wait(lk);
    }
  }
  // A8-1: discard stragglers queued for this (now dead) generation without
  // invocation. Runs AFTER the live entry is erased, so no new record for
  // this generation can be enqueued afterwards (the enqueue-time
  // generation check fails). Pure native; no context needed.
  NodeApiBinary_DestroyForEnv(env_value, live_generation);
  g_live_count.fetch_sub(1, std::memory_order_relaxed);
  delete env;
}

CHAKRA_NODEAPI_EXPORT
napi_status chakra_nodeapi_drain_finalizers(napi_env env_value) {
  if (env_value == nullptr) return napi_invalid_arg;
  napi_status v = nodeapi::CheckAliveAllowClosing(env_value);
  if (v != napi_ok) return v;
  nodeapi::ContextGuard guard(env_value);
  (void)guard.entered();
  // Drain both wrap/Buffer and external-ArrayBuffer finalizer queues until
  // both are empty (a wrap finalizer may trigger GC that enqueues an external
  // ArrayBuffer finalizer, or vice versa).
  for (;;) {
    bool did_work = false;
    if (::nodeapi_wrap_has_queued(env_value)) {
      ::nodeapi_wrap_drain(env_value);
      did_work = true;
    }
    if (NodeApiBinary_HasQueuedForEnv(env_value)) {
      DrainExternalFinalizers(env_value);
      did_work = true;
    }
    if (nodeapi::HasPostedFinalizers(env_value)) {
      nodeapi::DrainPostedFinalizersOneBatch(env_value);
      did_work = true;
    }
    if (!did_work) break;
  }
  nodeapi::ClearLastError(env_value);
  return napi_ok;
}

// --- Debug/test-only introspection ---

void chakra_nodeapi_test_set_teardown_log(
    napi_env env_value, void (*sink)(void* ctx, const char* event),
    void* ctx) {
  std::lock_guard<std::mutex> lk(g_registry_mutex);
  auto it = g_live_envs.find(static_cast<void*>(env_value));
  if (it == g_live_envs.end()) return;
  nodeapi::NodeEnv* env = it->second.env;
  if (env == nullptr || env->generation != it->second.generation) return;
  if (env->owner_thread != std::this_thread::get_id()) return;
  env->teardown_sink = sink;
  env->teardown_ctx = ctx;
}

bool chakra_nodeapi_test_is_live(napi_env env_value) {
  std::uint64_t gen = 0;
  return nodeapi::LookupLiveEnvGeneration(static_cast<void*>(env_value), &gen);
}

const char* chakra_nodeapi_test_state_name(napi_env env_value) {
  if (env_value == nullptr) return "dead";
  nodeapi::EnvState st = nodeapi::EnvState::Dead;
  {
    std::lock_guard<std::mutex> lk(g_registry_mutex);
    auto it = g_live_envs.find(static_cast<void*>(env_value));
    if (it == g_live_envs.end()) return "dead";
    nodeapi::NodeEnv* env = it->second.env;
    if (env == nullptr || env->generation != it->second.generation) {
      return "dead";
    }
    st = env->state;
  }
  switch (st) {
  case nodeapi::EnvState::Alive: return "alive";
  case nodeapi::EnvState::Closing: return "closing";
  case nodeapi::EnvState::Dead: return "dead-before-free";
  }
  return "unknown";
}

std::uint64_t chakra_nodeapi_test_env_generation(napi_env env_value) {
  std::uint64_t gen = 0;
  if (!nodeapi::LookupLiveEnvGeneration(static_cast<void*>(env_value), &gen)) {
    return 0;
  }
  return gen;
}

size_t chakra_nodeapi_test_dead_count(void) {
  return nodeapi::DebugDeadEnvCount();
}

std::uint64_t chakra_nodeapi_test_dead_generation(napi_env env_value) {
  if (env_value == nullptr) return 0;
  std::lock_guard<std::mutex> lk(g_registry_mutex);
  auto it = g_dead_envs.find(static_cast<void*>(env_value));
  if (it == g_dead_envs.end()) return 0;
  return it->second;
}

// --- N1.2 scope-state accessors (assumed interface from
// NodeApiScopes.h; defined here, inside extern "C" to match the
// declaration). Both consult the live registry by VALUE first so
// dead/fabricated values never crash (R-ENV-10). ---

NodeApiScopeState* NodeApiEnv_ScopeState(napi_env env_value) {
  nodeapi::NodeEnv* env = nullptr;
  if (!nodeapi::LookupLiveEnvForOwner(static_cast<void*>(env_value), &env)) {
    return nullptr;
  }
  return env->scope_state;
}

NodeApiRefsState* NodeApiEnv_RefsState(napi_env env_value) {
  nodeapi::NodeEnv* env = nullptr;
  if (!nodeapi::LookupLiveEnvForOwner(static_cast<void*>(env_value), &env)) {
    return nullptr;
  }
  return env->refs_state;
}

NodeApiPromiseState* NodeApiEnv_PromiseState(napi_env env_value) {
  nodeapi::NodeEnv* env = nullptr;
  if (!nodeapi::LookupLiveEnvForOwner(static_cast<void*>(env_value), &env)) {
    return nullptr;
  }
  return env->promise_state;
}

NodeApiScriptState* NodeApiEnv_ScriptState(napi_env env_value) {
  nodeapi::NodeEnv* env = nullptr;
  if (!nodeapi::LookupLiveEnvForOwner(static_cast<void*>(env_value), &env)) {
    return nullptr;
  }
  return env->script_state;
}

int /*bool*/ NodeApiEnv_IsAlive(napi_env env_value) {
  if (env_value == nullptr) return 0;
  std::lock_guard<std::mutex> lk(g_registry_mutex);
  auto it = g_live_envs.find(static_cast<void*>(env_value));
  if (it == g_live_envs.end()) return 0;
  nodeapi::NodeEnv* env = it->second.env;
  if (env == nullptr || env->generation != it->second.generation) return 0;
  return env->state == nodeapi::EnvState::Alive ? 1 : 0;
}

// --- N1.1 napi_* subset (everything else is N1.5/N2-N4) ---
// basic_env entries that touch only native memory: they validate
// (null -> thread -> state) but do NOT enter the Chakra context
// (no Js* calls). Validate-first (section 3.10): a NULL output pointer
// is napi_invalid_arg even if the env is Closing.

napi_status NAPI_CDECL napi_get_version(node_api_basic_env env_raw,
                                        uint32_t* result) {
  // node_api_basic_env and napi_env are the same pointer type.
  napi_env env = reinterpret_cast<napi_env>(env_raw);
  if (!result) {
    if (env) {
      nodeapi::SetLastError(env, napi_invalid_arg,
                            "napi_get_version: result is NULL");
    }
    return napi_invalid_arg;
  }
  napi_status v = nodeapi::CheckAlive(env);
  if (v != napi_ok) return v;
  *result = 10;
  nodeapi::ClearLastError(env);
  return napi_ok;
}

napi_status NAPI_CDECL napi_get_node_version(
    node_api_basic_env env_raw, const napi_node_version** version) {
  napi_env env = reinterpret_cast<napi_env>(env_raw);
  if (!version) {
    if (env) {
      nodeapi::SetLastError(env, napi_invalid_arg,
                            "napi_get_node_version: version is NULL");
    }
    return napi_invalid_arg;
  }
  napi_status v = nodeapi::CheckAlive(env);
  if (v != napi_ok) return v;
  nodeapi::NodeEnv* te = nullptr;
  if (!nodeapi::LookupLiveEnvForOwner(static_cast<void*>(env), &te) ||
      te == nullptr) {
    return napi_invalid_arg;
  }
  *version =
      te->has_custom_node_version ? &te->custom_node_version : &g_provider_version;
  nodeapi::ClearLastError(env);
  return napi_ok;
}

NAPI_EXTERN napi_status NAPI_CDECL node_api_post_finalizer(
    node_api_basic_env env_raw, napi_finalize finalize_cb,
    void* finalize_data, void* finalize_hint) {
  napi_env env = const_cast<napi_env>(env_raw);
  if (env == nullptr) return napi_invalid_arg;
  if (finalize_cb == nullptr) {
    nodeapi::SetLastError(env, napi_invalid_arg,
                          "node_api_post_finalizer: finalize_cb is NULL");
    return napi_invalid_arg;
  }
  napi_status v = nodeapi::CheckAliveAllowClosing(env);
  if (v != napi_ok) return v;
  nodeapi::NodeEnv* nenv = nullptr;
  if (!nodeapi::LookupLiveEnvForOwner(static_cast<void*>(env), &nenv) ||
      nenv == nullptr) {
    return napi_invalid_arg;
  }
  bool should_schedule = false;
  std::uint64_t gen = nenv->generation;
  try {
    nenv->posted_finalizers.push_back(
        nodeapi::NodeEnv::PostedFinalizer{finalize_cb, finalize_data,
                                          finalize_hint});
  } catch (...) {
    nodeapi::SetLastError(env, napi_generic_failure,
                          "node_api_post_finalizer: OOM");
    return napi_generic_failure;
  }
  if (nenv->state == nodeapi::EnvState::Alive &&
      nenv->services.post_task != nullptr &&
      !nenv->posted_finalizer_scheduled) {
    nenv->posted_finalizer_scheduled = true;
    should_schedule = true;
  }
  if (should_schedule) {
    nodeapi::SchedulePostedFinalizerDrain(env, gen);
  }
  nodeapi::ClearLastError(env);
  return napi_ok;
}

NAPI_EXTERN napi_status NAPI_CDECL node_api_get_module_file_name(
    node_api_basic_env env_raw, const char** result) {
  napi_env env = const_cast<napi_env>(env_raw);
  if (result == nullptr) {
    if (env) {
      nodeapi::SetLastError(env, napi_invalid_arg,
                            "node_api_get_module_file_name: result is NULL");
    }
    return napi_invalid_arg;
  }
  napi_status v = nodeapi::CheckAliveAllowClosing(env);
  if (v != napi_ok) return v;
  nodeapi::NodeEnv* te = nullptr;
  if (!nodeapi::LookupLiveEnvForOwner(static_cast<void*>(env), &te) ||
      te == nullptr) {
    return napi_invalid_arg;
  }
  *result = te->module_file_url.c_str();
  nodeapi::ClearLastError(env);
  return napi_ok;
}

napi_status NAPI_CDECL napi_get_last_error_info(
    node_api_basic_env env_raw,
    const napi_extended_error_info** result) {
  napi_env env = reinterpret_cast<napi_env>(env_raw);
  if (!result) return napi_invalid_arg;
  // Teardown-compatible: finalizers running during Closing legitimately
  // call get_last_error_info (vendored common-inl.h error path inside
  // NODE_API_CALL_RETURN_VOID in a wrap finalizer). Use
  // CheckAliveAllowClosing so Closing does not overwrite last_error with
  // napi_generic_failure before returning &te->last_error.info.
  napi_status vs = nodeapi::CheckAliveAllowClosing(env);
  if (vs != napi_ok) return vs;
  nodeapi::NodeEnv* te = nullptr;
  if (!nodeapi::LookupLiveEnvForOwner(static_cast<void*>(env), &te) || !te) {
    return napi_invalid_arg;
  }
  // Reading last_error does NOT clear it (AMB-STATUS-1 exception).
  // The returned info stays valid until the next API call; the
  // next successful call (any other entry) clears it. This matches
  // vendored test_general.c (failure -> read -> error_code==status)
  // and Node's C implementation (get_last_error_info does not
  // call napi_clear_last_error itself).
  *result = &te->last_error.info;
  // Do NOT ClearLastError here.
  return napi_ok;
}

// --- Missing symbols (N1.5 plumbing, task brief): exception queries ---
// Status mapping (C column): both are "Yes" (execute with pending),
// allowClosing=true (teardown-compatible getters: they need no JS
// beyond JsHasException and must be callable from finalizers/hooks
// during Closing). Last-error: success clears (AMB-STATUS-1).

napi_status NAPI_CDECL napi_is_exception_pending(napi_env env,
                                                 bool* result) {
  if (result == nullptr) {
    if (env) nodeapi::SetLastError(env, napi_invalid_arg,
                                     "napi_is_exception_pending: result is NULL");
    return napi_invalid_arg;
  }
  nodeapi::EntryGuard guard(env, /*allowClosing=*/true,
                            /*allowPending=*/true, /*needContext=*/true);
  if (!guard.ok()) return guard.status();
  bool has = false;
  JsErrorCode ec = JsHasException(&has);
  if (ec != JsNoError) {
    // Best-effort mapping per section 3.10: disabled / no-context do not
    // indicate a pending JS exception the caller can handle; report
    // generic_failure without fabricating a pending state.
    if (ec == JsErrorNoCurrentContext ||
        ec == JsErrorInDisabledState) {
      nodeapi::SetLastError(env, napi_generic_failure,
                            "napi_is_exception_pending: no current context");
      return napi_generic_failure;
    }
    if (ec == JsErrorInExceptionState || ec == JsErrorScriptException) {
      // HasException itself does not throw; this arm is defensive.
      nodeapi::SetLastError(env, napi_pending_exception,
                            "napi_is_exception_pending: pending");
      return napi_pending_exception;
    }
    nodeapi::SetLastError(env, napi_generic_failure,
                          "napi_is_exception_pending: JsHasException failed");
    return napi_generic_failure;
  }
  *result = has;
  nodeapi::ClearLastError(env);
  return napi_ok;
}

napi_status NAPI_CDECL napi_get_and_clear_last_exception(
    napi_env env, napi_value* result) {
  if (result == nullptr) {
    if (env) nodeapi::SetLastError(env, napi_invalid_arg,
                                     "napi_get_and_clear_last_exception: result is NULL");
    return napi_invalid_arg;
  }
  nodeapi::EntryGuard guard(env, /*allowClosing=*/true,
                            /*allowPending=*/true, /*needContext=*/true);
  if (!guard.ok()) return guard.status();
  // Fast path: no pending -> ok + NULL (C: null result when no
  // pending, not error; doc/node-api-status-mapping.md table).
  bool has = false;
  JsErrorCode hq = JsHasException(&has);
  if (hq == JsNoError && !has) {
    *result = nullptr;
    nodeapi::ClearLastError(env);
    return napi_ok;
  }
  JsValueRef ex = nullptr;
  JsErrorCode ec = JsGetAndClearException(&ex);
  if (ec == JsNoError) {
    // JsGetAndClearException returns the thrown object without
    // rooting (plain JsValueRef). R1 requires every returned
    // napi_value be rooted into the innermost scope before the
    // next scope close / GC. Root it now (no intervening JS).
    // RootIntoInnermost does JsAddRef; on failure it returns
    // generic_failure and we surface it without publishing the
    // unrooted value.
    napi_value v = reinterpret_cast<napi_value>(ex);
    napi_status rs = NodeApiScopes_RootIntoInnermost(env, v);
    if (rs != napi_ok) {
      // Rooting failed (OOM / no scope state): do not publish the
      // unrooted exception; the exception is already cleared, so
      // the caller sees absence. Record and fail.
      nodeapi::SetLastError(env, napi_generic_failure,
                            "napi_get_and_clear_last_exception: root failed");
      return napi_generic_failure;
    }
    *result = v;
    nodeapi::ClearLastError(env);
    return napi_ok;
  }
  if (ec == JsErrorInvalidArgument) {
    // No pending exception (lost the race, or HasException and
    // GetAndClear disagree because the exception was cleared
    // between the two calls): treat as ok + null, not error.
    *result = nullptr;
    nodeapi::ClearLastError(env);
    return napi_ok;
  }
  if (ec == JsErrorNoCurrentContext || ec == JsErrorInDisabledState) {
    nodeapi::SetLastError(env, napi_generic_failure,
                          "napi_get_and_clear_last_exception: no current context");
    return napi_generic_failure;
  }
  if (ec == JsErrorInExceptionState || ec == JsErrorScriptException) {
    nodeapi::SetLastError(env, napi_pending_exception,
                          "napi_get_and_clear_last_exception: pending");
    return napi_pending_exception;
  }
  nodeapi::SetLastError(env, napi_generic_failure,
                        "napi_get_and_clear_last_exception: JsGetAndClearException failed");
  return napi_generic_failure;
}

} /* extern "C" */

#if defined(__linux__) && defined(__ELF__) && defined(__PIC__) && !defined(__PIE__)
// Zig 0.17 `zig c++ -shared` links Linux ELF shared libraries without
// crtbeginS.o, so glibc dlclose() unmaps the DSO without invoking
// __cxa_finalize(&__dso_handle) and leaves static C++ destructors registered
// in __cxa_atexit pointing into unmapped text (SIGSEGV in __run_exit_handlers
// at process exit). Flush this DSO's __cxa_atexit entries on unload; glibc's
// __cxa_finalize is idempotent when crtbeginS.o is also present (e.g. clang++
// sanitizer builds).
extern "C" {
extern void* __dso_handle __attribute__((__visibility__("hidden")));
void __cxa_finalize(void*) __attribute__((__weak__));
}
__attribute__((destructor)) static void nodeapi_dso_cxa_finalize() {
  if (__cxa_finalize) {
    __cxa_finalize(&__dso_handle);
  }
}
#endif
