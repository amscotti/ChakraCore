//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
//
// Async work + thread-safe functions + uv loop (N4.4). See NodeApiAsync.h
// for the state machines, thread-confinement proof, status discipline,
// and the full memory-management ownership record.

#include "NodeApiAsync.h"

#include "NodeApiEnv.h"
#include "NodeApiHostApi.h"
#include "NodeApiScopes.h"
#include "ChakraCommon.h"
#include "ChakraCore.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <new>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

JsValueRef ToJs(napi_value v) { return reinterpret_cast<JsValueRef>(v); }
napi_value FromJs(JsValueRef v) { return reinterpret_cast<napi_value>(v); }

/* Work lifecycle states (atomic int on the record). */
enum WorkState : int {
  kWorkCreated = 0,
  kWorkQueued = 1,
  kWorkExecuting = 2,
  kWorkCompleted = 3,
  kWorkCancelled = 4,
};

/* One napi_async_work record. The record address IS the handle. Native
 * only: no JsValueRef, no roots. Env is stored as a VALUE (never
 * dereferenced off-thread; the execute tramp copies it into the user
 * call as the opaque callback arg without validating it). */
struct AsyncWork {
  napi_env env = nullptr;
  napi_async_execute_callback execute = nullptr;
  napi_async_complete_callback complete = nullptr;
  void* data = nullptr;
  std::atomic<int> state{kWorkCreated};
  std::atomic<bool> cancel_requested{false};
  std::atomic<bool> complete_delivered{false};
  /* Set by the execute trampoline when user execute throws a C++
   * exception; read by the completion trampoline to deliver
   * napi_generic_failure to complete (instead of napi_ok). Written
   * only on the worker thread before the host posts completion;
   * the post gives the happens-before edge to the completion read.
   * Reset on every queue cycle. */
  std::atomic<bool> execute_failed{false};
  /* Atomic native refs: 1 owner (create..delete/destroy) + 1 worker
   * (queue..complete-drop). Freed when the last ref drops. */
  std::atomic<int> refs{1};
  /* mu serializes the Queued->Executing decision (execute tramp on a
   * worker thread) vs napi_cancel_async_work (env thread): cancel wins
   * only if it takes mu while the record is still Queued; once the
   * execute tramp takes mu and claims Executing with cancel false, a
   * later cancel observes Executing and fails. Without mu the
   * check-then-store in cancel could win execute's CAS yet lose the
   * flag check (cancel ok but execute still ran). Never held across
   * user code (R-ENV-12). */
  std::mutex mu;
};

/* One queued TSFN call. Heap allocation owned by the TSFN queue. `data`
 * is a native pointer (call_js_cb form) or borrowed napi_value bits
 * (direct form); the provider never frees user data and never roots
 * direct-form values off-thread. */
struct TsfnItem {
  void* data = nullptr;
  TsfnItem* next = nullptr;
};

/* Allocation-free intrusive FIFO queue of TsfnItem nodes. Default
 * construction, push, pop, erase, and swap never allocate, so drain,
 * finalize, and release paths cannot throw std::bad_alloc across C API
 * boundaries on either libstdc++ or libc++. */
struct TsfnItemList {
  TsfnItem* head = nullptr;
  TsfnItem* tail = nullptr;
  size_t count = 0;

  bool empty() const noexcept { return head == nullptr; }
  size_t size() const noexcept { return count; }

  void push_back(TsfnItem* item) noexcept {
    item->next = nullptr;
    if (tail != nullptr) {
      tail->next = item;
    } else {
      head = item;
    }
    tail = item;
    count++;
  }

  TsfnItem* front() const noexcept { return head; }

  void pop_front() noexcept {
    if (head == nullptr) return;
    TsfnItem* old = head;
    head = old->next;
    old->next = nullptr;
    if (head == nullptr) tail = nullptr;
    count--;
  }

  bool remove(TsfnItem* target) noexcept {
    TsfnItem* prev = nullptr;
    TsfnItem* cur = head;
    while (cur != nullptr) {
      if (cur == target) {
        if (prev != nullptr) {
          prev->next = cur->next;
        } else {
          head = cur->next;
        }
        if (cur == tail) tail = prev;
        cur->next = nullptr;
        count--;
        return true;
      }
      prev = cur;
      cur = cur->next;
    }
    return false;
  }

  void swap(TsfnItemList& other) noexcept {
    TsfnItem* th = head;
    TsfnItem* tt = tail;
    size_t tc = count;
    head = other.head;
    tail = other.tail;
    count = other.count;
    other.head = th;
    other.tail = tt;
    other.count = tc;
  }

  void clear() noexcept {
    head = nullptr;
    tail = nullptr;
    count = 0;
  }
};

/* One napi_threadsafe_function state. The record address IS the handle.
 * Thread model: call/acquire/release/get_context (cross-thread) touch
 * only the global map + this state's mutex/condvar/atomics; env-thread
 * (create/ref/unref/drain/finalize/teardown) touches the JS func root
 * and per-env loop count. Worker paths never touch the func root (R3). */
struct TsfnState {
  napi_env env = nullptr;
  /* A8-2: per-state generation distinguishing address reuse. Assigned
   * once at create (before map publication; immutable afterwards) from a
   * process-wide monotone counter. Posted host tasks carry the expected
   * value; a stale task for a freed state whose address was reused by a
   * new TSFN fails the generation check and is dropped without touching
   * the new state (pointer comparison alone cannot detect this ABA). */
  uint64_t tsfn_generation = 0;
  std::thread::id owner_thread;
  void* context = nullptr;
  JsValueRef func = JS_INVALID_REFERENCE; /* rooted at create, released at finalize */
  napi_threadsafe_function_call_js call_js_cb = nullptr;
  void* finalize_data = nullptr;
  napi_finalize finalize_cb = nullptr;
  size_t max_queue_size = 0; /* 0 = unlimited */
  std::atomic<int64_t> thread_count{0};
  std::mutex mutex;
  std::condition_variable cv;
  TsfnItemList queue;
  bool closing = false; /* env teardown: new calls fail, queue aborted */
  bool finalizing = false; /* finalize scheduled (exactly-once) */
  bool finalized = false; /* finalize executed (exactly-once) */
  bool finalize_post_failed = false; /* last release returned failure; retry allowed */
  bool drain_finalize_handoff = false; /* last release returned ok via drain_posted */
  bool abort_on_finalize = false; /* abort requested (sticky) or teardown */
  bool is_ref = true; /* starts ref'd; env-thread only */
  bool drain_scheduled = false; /* drain posting or posted (under mutex) */
  bool drain_posted = false; /* drain accepted by post_task (under mutex) */
  uint64_t drain_seq = 0; /* distinguishes post generations (under mutex) */
  std::atomic<int> state_refs{1}; /* native free refs (owner + in-flight ops/items) */
};

/* Per-env state (one per env that uses this card). Lazy-created by
 * EnsureState on the first env-taking async call; erased by the cleanup
 * hook at destroy step 3. loop_ref_count + owned sets are env-thread
 * only (create/ref/unref/teardown all validate the owner thread). */
struct AsyncStateImpl {
  napi_env env = nullptr;
  size_t loop_ref_count = 0;
  std::unordered_set<AsyncWork*> works;
  std::unordered_set<TsfnState*> tsfns;
};

/* Global maps (value-keyed, mutex-protected). Lookups consult the maps
 * by handle VALUE before any dereference (R-ENV-10 pattern for stale
 * handles). The mutex is never held across user/host code (R-ENV-12):
 * callers lookup+increment under the lock, then unlock and work. */
std::mutex g_envs_mutex;
std::unordered_map<napi_env, AsyncStateImpl*> g_envs;

std::mutex g_works_mutex;
std::unordered_map<napi_async_work, AsyncWork*> g_works;

std::mutex g_tsfns_mutex;
std::unordered_map<napi_threadsafe_function, TsfnState*> g_tsfns;

/* A8-2: monotone TSFN generation source. 0 is never issued (0 means
 * "no generation", mirroring the env registry). Wraps after 2^64-1. */
std::atomic<uint64_t> g_tsfn_next_generation{1};

uint64_t NextTsfnGeneration() {
  uint64_t g = g_tsfn_next_generation.fetch_add(1, std::memory_order_relaxed);
  if (g == 0) g = g_tsfn_next_generation.fetch_add(1, std::memory_order_relaxed);
  return g;
}

/* A8-2: posted host-task argument. Carries the TSFN state plus the
 * generation observed at post time, so the trampoline can reject a stale
 * task whose state address was reused by a new TSFN. Heap-allocated at
 * post (nothrow); owned by the posted task and deleted by the trampoline
 * on exactly one path (live or stale -- never dereferencing a stale
 * state). If the host never runs the task, the arg leaks with the task
 * itself (pre-existing host obligation: posted tasks must run). */
struct TsfnTaskArg {
  TsfnState* state = nullptr;
  uint64_t generation = 0;
};

TsfnTaskArg* MakeTsfnTaskArg(TsfnState* st) {
  if (st == nullptr) return nullptr;
  TsfnTaskArg* arg = new (std::nothrow) TsfnTaskArg();
  if (arg == nullptr) return nullptr;
  // Generation is immutable after create-publication, so reading it here
  // (post path, state known live by the caller) is safe.
  arg->state = st;
  arg->generation = st->tsfn_generation;
  return arg;
}

/* Validate a posted task arg under the map mutex and take a native ref.
 * Returns the live state, or nullptr for a stale task (null arg/state,
 * map miss, pointer mismatch, or generation mismatch after address
 * reuse). Always deletes the arg; never dereferences a stale state:
 * it->second is live (it is in the map), so reading its generation on
 * the pointer-match path is safe. A reused address carries a new
 * generation, so the stale task is dropped without touching the new state.
 * On success the caller holds one native ref (must DropTsfnRef). */
TsfnState* ClaimTsfnTaskArg(TsfnTaskArg* arg) {
  if (arg == nullptr) return nullptr;
  TsfnState* st = arg->state;
  uint64_t gen = arg->generation;
  delete arg;
  if (st == nullptr) return nullptr;
  std::lock_guard<std::mutex> lk(g_tsfns_mutex);
  auto it = g_tsfns.find(reinterpret_cast<napi_threadsafe_function>(st));
  if (it == g_tsfns.end() || it->second != st) return nullptr;
  if (it->second->tsfn_generation != gen) return nullptr;
  it->second->state_refs.fetch_add(1, std::memory_order_acq_rel);
  return it->second;
}

bool HasPendingException() {
  bool has = false;
  JsErrorCode e = JsHasException(&has);
  (void)e;
  return (e == JsNoError && has);
}

/* Best-effort mismatch pending (R-CB-6 surfacing for trampolines). */
void SetMismatchPending() {
  if (HasPendingException()) return;
  JsValueRef msg = JS_INVALID_REFERENCE;
  if (JsCreateString("handle scope mismatch", 21, &msg) != JsNoError) return;
  JsValueRef err = JS_INVALID_REFERENCE;
  if (JsCreateError(msg, &err) != JsNoError) return;
  /* Temporary roots held across the set only; released immediately
   * after (the engine holds the pending exception itself). */
  JsAddRef(msg, nullptr);
  JsAddRef(err, nullptr);
  (void)JsSetException(err);
  (void)JsRelease(err, nullptr);
  (void)JsRelease(msg, nullptr);
}

void AsyncCleanupHook(void* arg);

/* Fetch services/host_ctx for a live env on the owner thread (copied under
 * g_registry_mutex inside FetchLiveEnvServices; never dereferences unlocked
 * NodeEnv*). Off-thread callers must use nodeapi::DispatchHostPostTask instead. */
bool FetchServices(napi_env env, chakra_nodeapi_host_services* out_services,
                   void** out_host_ctx) {
  return nodeapi::FetchLiveEnvServices(env, out_services, out_host_ctx);
}

bool HasSchedulingServices(const chakra_nodeapi_host_services& s) {
  return s.post_task != nullptr && s.post_work != nullptr;
}

/* Lookup work by handle VALUE (no dereference of the handle itself).
 * Returns the record or nullptr. The caller must hold the map mutex
 * only for the lookup; record fields are atomics/immutable after
 * publication (env/execute/complete/data set once before map insert). */
AsyncWork* LookupWork(napi_async_work handle) {
  std::lock_guard<std::mutex> lk(g_works_mutex);
  auto it = g_works.find(handle);
  return it == g_works.end() ? nullptr : it->second;
}

/* Cross-thread TSFN lookup with native-ref increment (increment under
 * the map mutex so finalize's erase+owner-drop cannot free under us).
 * On success *needs_drop is true (caller must DropTsfnRef). */
TsfnState* LookupTsfn(napi_threadsafe_function handle, bool* needs_drop) {
  if (needs_drop != nullptr) *needs_drop = false;
  std::lock_guard<std::mutex> lk(g_tsfns_mutex);
  auto it = g_tsfns.find(handle);
  if (it == g_tsfns.end() || it->second == nullptr) return nullptr;
  TsfnState* st = it->second;
  st->state_refs.fetch_add(1, std::memory_order_acq_rel);
  if (needs_drop != nullptr) *needs_drop = true;
  return st;
}

/* Drop a TSFN native ref; free iff last. Map erasure (finalize/teardown)
 * happens before the owner drop, so a zero here means no live map entry
 * references the record and no in-flight op holds it. Native delete
 * only (no JS); safe on any thread. */
void DropTsfnRef(TsfnState* st) {
  if (st == nullptr) return;
  if (st->state_refs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
    delete st;
  }
}

// Ownership record (doc/memory-management.md s3):
// Resource: native ref on heap-allocated TsfnState acquired via LookupTsfn.
// Invariant: ScopedTsfnRef is declared outside st->mutex so C++ reverse-order
// destruction unlocks st->mutex before DropTsfnRef(st) can delete st on the
// 1->0 transition (CX-1).
struct ScopedTsfnRef {
  TsfnState* st;
  explicit ScopedTsfnRef(TsfnState* s) : st(s) {}
  ~ScopedTsfnRef() { DropTsfnRef(st); }
  ScopedTsfnRef(const ScopedTsfnRef&) = delete;
  ScopedTsfnRef& operator=(const ScopedTsfnRef&) = delete;
};

void DropWorkRef(AsyncWork* w) {
  if (w == nullptr) return;
  if (w->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
    delete w;
  }
}

/* Ensure async state for the env (env-thread only; all callers validate
 * the owner thread first). Registers the destroy cleanup hook once.
 * Returns nullptr on OOM (callers map to generic_failure). */
AsyncStateImpl* EnsureState(napi_env env) {
  {
    std::lock_guard<std::mutex> lk(g_envs_mutex);
    auto it = g_envs.find(env);
    if (it != g_envs.end() && it->second != nullptr) return it->second;
  }
  AsyncStateImpl* st = nullptr;
  try {
    st = new AsyncStateImpl();
  } catch (...) {
    return nullptr;
  }
  st->env = env;
  st->loop_ref_count = 0;
  /* Register teardown before publishing so every published state has a
   * hook. Direct vector append via the public entry (basic_env,
   * executes with pending, Alive). If it fails, roll back fully. */
  napi_status hs = napi_add_env_cleanup_hook(
      reinterpret_cast<node_api_basic_env>(env), AsyncCleanupHook, st);
  if (hs != napi_ok) {
    delete st;
    return nullptr;
  }
  {
    std::lock_guard<std::mutex> lk(g_envs_mutex);
    auto it = g_envs.find(env);
    if (it != g_envs.end() && it->second != nullptr) {
      /* Env-thread serialization makes this unreachable; if it ever
       * races, remove the duplicate hook (matching fun+arg) and return
       * the existing state. */
      (void)napi_remove_env_cleanup_hook(
          reinterpret_cast<node_api_basic_env>(env), AsyncCleanupHook, st);
      delete st;
      return it->second;
    }
    try {
      g_envs[env] = st;
    } catch (...) {
      /* Map OOM: unregister the hook and free (nothing published). */
      (void)napi_remove_env_cleanup_hook(
          reinterpret_cast<node_api_basic_env>(env), AsyncCleanupHook, st);
      delete st;
      return nullptr;
    }
    return st;
  }
}

AsyncStateImpl* LookupState(napi_env env) {
  std::lock_guard<std::mutex> lk(g_envs_mutex);
  auto it = g_envs.find(env);
  return it == g_envs.end() ? nullptr : it->second;
}

/* Erase the async-state entry and free the struct (teardown hook done
 * with it). Must be called on the env thread after DestroyForEnv. */
void EraseState(napi_env env, AsyncStateImpl* st) {
  {
    std::lock_guard<std::mutex> lk(g_envs_mutex);
    auto it = g_envs.find(env);
    if (it != g_envs.end() && it->second == st) g_envs.erase(it);
  }
  delete st;
}

/* Load the work state atomically. */
int LoadWorkState(AsyncWork* w) {
  return w->state.load(std::memory_order_acquire);
}

void StoreWorkState(AsyncWork* w, int s) {
  w->state.store(s, std::memory_order_release);
}

/* Release a TSFN JS func root on the env thread (finalize/teardown).
 * Safe to call when func is invalid (no-op). */
void ReleaseFuncRoot(TsfnState* st) {
  if (st == nullptr) return;
  if (st->func != JS_INVALID_REFERENCE) {
    (void)JsRelease(st->func, nullptr);
    st->func = JS_INVALID_REFERENCE;
  }
}

/* Execute trampoline (host worker thread). R3: native-only, never
 * dereferences env, never enters the context. Checks the cancel flag
 * before invoking user execute. C++ exceptions never escape (captured
 * to deliver generic_failure to complete). */
void WorkExecuteTramp(void* arg) {
  auto* w = static_cast<AsyncWork*>(arg);
  if (w == nullptr) return;
  /* Claim Executing under mu. If the record was already claimed
   * (double host execution -- host bug), drop: only the first execute
   * runs user code. mu makes the claim and the cancel-flag check one
   * atomic decision vs napi_cancel_async_work (env thread): cancel
   * wins only if it took mu while Queued; after this claim, cancel
   * observes Executing and fails. Never held across user code. */
  {
    std::lock_guard<std::mutex> lk(w->mu);
    if (w->state.load(std::memory_order_acquire) != kWorkQueued) {
      return;
    }
    w->state.store(kWorkExecuting, std::memory_order_release);
    if (w->cancel_requested.load(std::memory_order_acquire)) {
      /* Cancel won before start (it took mu first, while Queued):
       * skip user execute. The completion trampoline (posted by the
       * host after this returns) delivers napi_cancelled. */
      return;
    }
  }
  napi_async_execute_callback exec = w->execute;
  void* data = w->data;
  napi_env env = w->env; /* VALUE copy only; never dereferenced here. */
  if (exec == nullptr) return;
  try {
    exec(env, data);
  } catch (...) {
    /* User execute threw a C++ exception. Never let it cross the
     * host worker boundary: mark the record so the completion
     * trampoline delivers napi_generic_failure (via SetLastError)
     * instead of napi_ok. State stays Executing; the failure shows
     * up only as the completion status (state still becomes
     * Completed, i.e. deletable, after delivery). */
    w->execute_failed.store(true, std::memory_order_release);
  }
}

/* Completion trampoline (host post_task, env thread). Validates env
 * liveness BY VALUE before dereferencing; drops silently if the env is
 * dead/closing (no-callback-after-destroy). Otherwise enters the
 * context, opens an implicit scope, pushes a callback record, invokes
 * the user complete callback without locks held, then closes/pops/
 * restores. The worker ref is dropped after delivery (exactly-once via
 * complete_delivered). */
void WorkCompleteTramp(void* arg) {
  auto* w = static_cast<AsyncWork*>(arg);
  if (w == nullptr) return;
  /* Exactly-once completion delivery per queue cycle. */
  bool expected_delivered = false;
  if (!w->complete_delivered.compare_exchange_strong(expected_delivered, true)) {
    /* Duplicate host post (host bug: post_work must post exactly one
     * completion). No-op WITHOUT dropping the worker ref: the first
     * completion already dropped it; a second drop would free the
     * record while the owner still references it. */
    return;
  }
  napi_env env = w->env;
  bool cancelled = w->cancel_requested.load(std::memory_order_acquire);
  bool execute_failed = w->execute_failed.load(std::memory_order_acquire);
  /* An execute exception outranks cancel-ok bookkeeping for the
   * status only: the work still becomes Completed (deletable).
   * Cancel only ever wins before user execute runs, so a failed
   * execute here was not cancelled. */
  int state_after = cancelled ? kWorkCancelled : kWorkCompleted;
  /* Env liveness by value (never dereference a dead or off-thread env).
   * Complete delivery requires a live Alive env on the owner thread. */
  nodeapi::NodeEnv* nenv = nullptr;
  bool deliver = false;
  if (nodeapi::LookupLiveEnvForOwner(static_cast<void*>(env), &nenv)) {
    if (nenv->state == nodeapi::EnvState::Alive) {
      deliver = true;
    }
  }
  if (!deliver) {
    /* Dead/closing/wrong-thread: no user JS, no env touch. Transition
     * the record so delete/teardown bookkeeping stays consistent, then
     * drop the worker ref (free iff owner already dropped). */
    StoreWorkState(w, state_after);
    DropWorkRef(w);
    return;
  }
  napi_async_complete_callback complete = w->complete;
  void* data = w->data;
  napi_status status = execute_failed
                           ? napi_generic_failure
                           : (cancelled ? napi_cancelled : napi_ok);
  if (execute_failed) {
    /* Mirror the delivered status in last_error (the file's
     * SetLastError discipline), so complete asking
     * napi_get_last_error sees generic_failure, not stale ok. */
    nodeapi::SetLastError(env, napi_generic_failure,
                          "async work: execute threw");
  }
  StoreWorkState(w, state_after);
  if (complete != nullptr) {
    nodeapi::ContextGuard guard(env);
    size_t entry_depth = NodeApiScopes_Depth(env);
    napi_handle_scope implicit = nullptr;
    napi_status openSt = NodeApiScopes_OpenImplicit(env, &implicit);
    if (openSt == napi_ok && implicit != nullptr) {
      try {
        complete(env, status, data);
      } catch (...) {
        nodeapi::SetLastError(env, napi_generic_failure,
                              "async complete: user callback threw");
      }
      napi_status bal = NodeApiScopes_EnforceImplicitBalance(env, entry_depth);
      if (bal != napi_ok) {
        nodeapi::SetLastError(env, bal, "async complete: balance");
        SetMismatchPending();
      }
      if (NodeApiScopes_IsOpen(env, implicit)) {
        (void)napi_close_handle_scope(env, implicit);
      }
    } else {
      /* OOM opening the implicit scope: skip the user callback (never
       * leak). The worker ref still drops below. */
      nodeapi::SetLastError(env, openSt != napi_ok ? openSt : napi_generic_failure,
                            "async complete: implicit scope");
    }
  }
  DropWorkRef(w);
}

/* Drain aborted/teardown TSFN queue items OUTSIDE st->mutex on the env thread.
 * Invokes call_js_cb(NULL, NULL, context, data) per Node-API TSFN contract so
 * addons can free per-call native payloads (e.g. napi-rs / node-addon-api)
 * before thread_finalize_cb runs and frees context. */
void AbortTsfnItems(TsfnState* st, TsfnItemList& leftover,
                    napi_threadsafe_function_call_js cb, void* context) {
  TsfnItem* item = leftover.head;
  leftover.clear();
  while (item != nullptr) {
    TsfnItem* next = item->next;
    void* data = item->data;
    delete item;
    if (cb != nullptr) {
      try {
        cb(nullptr, nullptr, context, data);
      } catch (...) {
      }
    }
    DropTsfnRef(st);
    item = next;
  }
}

void DeliverTsfnItem(TsfnState* st, napi_env env, TsfnItem* item,
                     napi_threadsafe_function_call_js cb, JsValueRef func,
                     void* context) {
  /* Deliver outside the TSFN mutex (R-ENV-12). */
  void* data = item->data;
  delete item;
  /* The item's state ref drops AFTER delivery (delivery may enqueue
   * more items, which take their own refs). */
  size_t entry_depth = NodeApiScopes_Depth(env);
  napi_handle_scope implicit = nullptr;
  napi_status openSt = NodeApiScopes_OpenImplicit(env, &implicit);
  if (openSt == napi_ok && implicit != nullptr) {
    try {
      if (cb != nullptr) {
        napi_value js_cb = (func == JS_INVALID_REFERENCE) ? nullptr : FromJs(func);
        cb(env, js_cb, context, data);
      } else if (func != JS_INVALID_REFERENCE) {
        /* Direct form (Node-API spec): call_js_cb == NULL invokes the JS
         * function with 0 arguments (this = undefined). Never cast void*
         * data to JsValueRef. */
        JsValueRef undef = JS_INVALID_REFERENCE;
        if (JsGetUndefinedValue(&undef) == JsNoError) {
          JsValueRef args[1] = {undef};
          JsValueRef result = JS_INVALID_REFERENCE;
          (void)JsCallFunction(func, args, 1, &result);
        }
      }
    } catch (...) {
      nodeapi::SetLastError(env, napi_generic_failure,
                            "tsfn drain: user callback threw");
    }
    napi_status bal = NodeApiScopes_EnforceImplicitBalance(env, entry_depth);
    if (bal != napi_ok) {
      nodeapi::SetLastError(env, bal, "tsfn drain: balance");
      SetMismatchPending();
    }
    if (NodeApiScopes_IsOpen(env, implicit)) {
      (void)napi_close_handle_scope(env, implicit);
    }
  } else if (cb != nullptr) {
    /* Cannot open an implicit delivery scope (e.g. handle-scope OOM): use
     * the existing null-env cleanup convention so the addon can release
     * per-call native payloads before finalization runs. */
    try {
      cb(nullptr, nullptr, context, data);
    } catch (...) {
    }
  }
  DropTsfnRef(st); /* item ref */
}

void FinishTsfnFinalize(TsfnState* st, napi_env env,
                        TsfnItemList& leftover,
                        napi_threadsafe_function_call_js call_js_cb,
                        void* context, napi_finalize finalize_cb,
                        void* finalize_data, const char* throw_msg);

/* TSFN drain trampoline (host post_task, env thread). Delivers queued
 * items in FIFO order until empty (including re-entrant enqueues).
 * Aborts (invoking call_js_cb(NULL, NULL, context, data) without JS) if the
 * TSFN is closing/finalized/aborted or the env is not Alive. Each item holds
 * a state ref from enqueue; delivery drops it after invocation. */
void TsfnDrainTramp(void* arg) {
  /* A8-2: generation-checked claim (see ClaimTsfnTaskArg). A stale task
   * whose state was finalized+freed -- including one whose address was
   * reused by a new TSFN -- is dropped without touching any state. */
  TsfnState* st = ClaimTsfnTaskArg(static_cast<TsfnTaskArg*>(arg));
  if (st == nullptr) return;
  napi_env env = st->env;
  nodeapi::NodeEnv* nenv = nullptr;
  bool alive = false;
  bool closing_on_owner = false;
  if (nodeapi::LookupLiveEnvForOwner(static_cast<void*>(env), &nenv)) {
    if (nenv->state == nodeapi::EnvState::Alive) {
      alive = true;
    } else if (nenv->state == nodeapi::EnvState::Closing) {
      closing_on_owner = true;
    }
  }
  if (!alive) {
    if (closing_on_owner) {
      /* Owner thread during env Closing: abort remaining queue without JS,
       * invoking call_js_cb(NULL, NULL, context, data) outside st->mutex
       * (skip if already finalized so context is never touched post-free). */
      TsfnItemList leftover;
      napi_threadsafe_function_call_js cb = nullptr;
      void* context = nullptr;
      bool claim_finalize = false;
      napi_finalize finalize_cb = nullptr;
      void* finalize_data = nullptr;
      {
        std::lock_guard<std::mutex> lk(st->mutex);
        if (!st->finalized) {
          leftover.swap(st->queue);
          cb = st->call_js_cb;
          context = st->context;
          if (st->drain_finalize_handoff && !st->finalizing) {
            st->finalized = true;
            st->finalizing = true;
            st->drain_finalize_handoff = false;
            st->finalize_post_failed = false;
            claim_finalize = true;
            finalize_cb = st->finalize_cb;
            finalize_data = st->finalize_data;
          }
        }
        st->drain_scheduled = false;
        st->drain_posted = false;
        st->cv.notify_all();
      }
      if (claim_finalize) {
        nodeapi::ContextGuard guard(env);
        FinishTsfnFinalize(st, env, leftover, cb, context, finalize_cb,
                           finalize_data,
                           "tsfn drain finalize: user callback threw");
      } else {
        AbortTsfnItems(st, leftover, cb, context);
      }
    } else {
      /* Wrong thread or Dead env: do not invoke user callbacks off-thread
       * or race with env-thread teardown. Drop task ref and let env-thread
       * teardown own cleanup. */
      std::lock_guard<std::mutex> lk(st->mutex);
      if (st->queue.empty()) {
        st->drain_scheduled = false;
        st->drain_posted = false;
      }
      st->cv.notify_all();
    }
    DropTsfnRef(st);
    return;
  }
  nodeapi::ContextGuard guard(env);
  bool claim_finalize = false;
  napi_finalize fin_cb = nullptr;
  void* fin_data = nullptr;
  void* fin_context = nullptr;
  napi_threadsafe_function_call_js fin_call_js = nullptr;
  TsfnItemList fin_leftover;
  for (;;) {
    TsfnItem* item = nullptr;
    napi_threadsafe_function_call_js cb = nullptr;
    JsValueRef func = JS_INVALID_REFERENCE;
    void* context = nullptr;
    TsfnItemList aborted_leftover;
    bool aborted = false;
    {
      std::lock_guard<std::mutex> lk(st->mutex);
      if (st->queue.empty()) {
        st->drain_scheduled = false;
        st->drain_posted = false;
        if (st->drain_finalize_handoff && !st->finalized && !st->finalizing) {
          st->finalized = true;
          st->finalizing = true;
          st->drain_finalize_handoff = false;
          st->finalize_post_failed = false;
          claim_finalize = true;
          fin_cb = st->finalize_cb;
          fin_data = st->finalize_data;
          fin_context = st->context;
          fin_call_js = st->call_js_cb;
          st->cv.notify_all();
        }
        break;
      }
      if (st->closing || st->finalized || st->abort_on_finalize) {
        aborted_leftover.swap(st->queue);
        st->drain_scheduled = false;
        st->drain_posted = false;
        cb = st->call_js_cb;
        context = st->context;
        if (st->drain_finalize_handoff && !st->finalized && !st->finalizing) {
          st->finalized = true;
          st->finalizing = true;
          st->drain_finalize_handoff = false;
          st->finalize_post_failed = false;
          claim_finalize = true;
          fin_cb = st->finalize_cb;
          fin_data = st->finalize_data;
          fin_context = st->context;
          fin_call_js = st->call_js_cb;
        }
        st->cv.notify_all();
        aborted = true;
      } else {
        item = st->queue.front();
        st->queue.pop_front();
        /* Load call data under st->mutex (lock-order proof: this
         * mutex is a leaf; drain releases g_tsfns_mutex before taking
         * it, and cross-thread callers take it only after
         * LookupTsfn's map-mutex increment, never while holding
         * another mutex; it is never held across user/host code
         * (R-ENV-12) -- this is three pointer copies). Func is
         * released only by ReleaseFuncRoot on this same env thread
         * (finalize/teardown, serialized after drain via post_task),
         * so no use-after-release across the unlock either. */
        cb = st->call_js_cb;
        func = st->func;
        context = st->context;
        st->cv.notify_all(); /* space freed for blocking callers */
      }
    }
    if (aborted) {
      AbortTsfnItems(st, aborted_leftover, cb, context);
      break;
    }
    DeliverTsfnItem(st, env, item, cb, func, context);
  }
  if (claim_finalize) {
    FinishTsfnFinalize(st, env, fin_leftover, fin_call_js, fin_context,
                       fin_cb, fin_data,
                       "tsfn finalize: user callback threw");
  }
  DropTsfnRef(st); /* drain-task ref */
}

/* TSFN finalize task (host post_task, env thread). Runs thread_finalize_cb
 * exactly once. Drains/aborts the queue per the release mode first (abort
 * drops; graceful delivers synchronously here as a fallback if a drain
 * task has not yet emptied the queue -- in practice the drain task posted
 * earlier runs first via host FIFO, but finalize must be correct in any
 * task order, so it shares the drain loop's abort/deliver logic by
 * reusing the queue check). Releases the JS func root on the env thread,
 * drops the owner ref, erases the handle map + owned set entry. */
/* Shared TSFN finalization body (env thread, context current): aborts
 * leftover items, releases func root, updates maps and decrements
 * loop_ref_count BEFORE calling finalize_cb (N-P1-4), establishes an
 * implicit napi_handle_scope when Alive (falling back to direct call in
 * Closing so native cleanup always runs), and drops the owner ref. */
void FinishTsfnFinalize(TsfnState* st, napi_env env,
                        TsfnItemList& leftover,
                        napi_threadsafe_function_call_js call_js_cb,
                        void* context, napi_finalize finalize_cb,
                        void* finalize_data, const char* throw_msg) {
  AbortTsfnItems(st, leftover, call_js_cb, context);
  ReleaseFuncRoot(st);
  {
    std::lock_guard<std::mutex> lk(g_tsfns_mutex);
    g_tsfns.erase(reinterpret_cast<napi_threadsafe_function>(st));
  }
  AsyncStateImpl* ast = LookupState(env);
  if (ast != nullptr) {
    ast->tsfns.erase(st);
    if (st->is_ref && ast->loop_ref_count > 0) {
      ast->loop_ref_count--;
      if (ast->loop_ref_count == 0) {
        chakra_nodeapi_host_services svc{};
        void* host_ctx = nullptr;
        if (FetchServices(env, &svc, &host_ctx) && svc.unref_loop != nullptr) {
          svc.unref_loop(host_ctx);
        }
      }
    }
  }
  if (finalize_cb != nullptr) {
    size_t entry_depth = NodeApiScopes_Depth(env);
    napi_handle_scope implicit = nullptr;
    napi_status openSt = NodeApiScopes_OpenImplicit(env, &implicit);
    if (openSt == napi_ok && implicit != nullptr) {
      try {
        finalize_cb(env, finalize_data, context);
      } catch (...) {
        nodeapi::SetLastError(env, napi_generic_failure, throw_msg);
      }
      napi_status bal = NodeApiScopes_EnforceImplicitBalance(env, entry_depth);
      if (bal != napi_ok) {
        nodeapi::SetLastError(env, bal, "tsfn finalize: balance");
        SetMismatchPending();
      }
      if (NodeApiScopes_IsOpen(env, implicit)) {
        (void)napi_close_handle_scope(env, implicit);
      }
    } else {
      try {
        finalize_cb(env, finalize_data, context);
      } catch (...) {
        nodeapi::SetLastError(env, napi_generic_failure, throw_msg);
      }
    }
  }
  DropTsfnRef(st); /* owner ref */
}

bool FinalizeTsfnOnOwnerThread(TsfnState* st, napi_env env) {
  nodeapi::NodeEnv* nenv = nullptr;
  bool allowed = false;
  bool env_alive = false;
  if (nodeapi::LookupLiveEnvForOwner(static_cast<void*>(env), &nenv)) {
    if (nenv->state == nodeapi::EnvState::Alive) {
      allowed = true;
      env_alive = true;
    } else if (nenv->state == nodeapi::EnvState::Closing) {
      allowed = true;
    }
  }
  if (!allowed) {
    return false;
  }
  nodeapi::ContextGuard guard(env);
  /* Graceful release race: TsfnFinalizeTramp can run before an earlier
   * TsfnDrainTramp when post_task races with napi_tsfn_release. Deliver
   * queued items normally while env is Alive and not aborting/closing. */
  if (env_alive) {
    for (;;) {
      TsfnItem* item = nullptr;
      napi_threadsafe_function_call_js cb = nullptr;
      JsValueRef func = JS_INVALID_REFERENCE;
      void* context = nullptr;
      {
        std::lock_guard<std::mutex> lk(st->mutex);
        if (st->finalized || st->closing || st->abort_on_finalize ||
            st->queue.empty()) {
          break;
        }
        item = st->queue.front();
        st->queue.pop_front();
        cb = st->call_js_cb;
        func = st->func;
        context = st->context;
        st->cv.notify_all();
      }
      DeliverTsfnItem(st, env, item, cb, func, context);
    }
  }
  /* Claim exactly-once + capture finalize data & remaining queue items. */
  bool claim = false;
  napi_finalize finalize_cb = nullptr;
  void* finalize_data = nullptr;
  void* context = nullptr;
  napi_threadsafe_function_call_js call_js_cb = nullptr;
  TsfnItemList leftover;
  {
    std::lock_guard<std::mutex> lk(st->mutex);
    if (!st->finalized) {
      st->finalized = true;
      st->finalizing = true;
      st->drain_finalize_handoff = false;
      st->finalize_post_failed = false;
      claim = true;
      finalize_cb = st->finalize_cb;
      finalize_data = st->finalize_data;
      context = st->context;
      call_js_cb = st->call_js_cb;
      leftover.swap(st->queue);
      st->drain_scheduled = false;
      st->drain_posted = false;
      st->cv.notify_all();
    }
  }
  if (claim) {
    FinishTsfnFinalize(st, env, leftover, call_js_cb, context, finalize_cb,
                       finalize_data, "tsfn finalize: user callback threw");
  }
  return true;
}

void TsfnFinalizeTramp(void* arg) {
  /* A8-2: generation-checked claim (see ClaimTsfnTaskArg). A stale task
   * for an already-finalized state -- including address reuse by a new
   * TSFN -- is dropped without touching any state. */
  TsfnState* st = ClaimTsfnTaskArg(static_cast<TsfnTaskArg*>(arg));
  if (st == nullptr) return;
  (void)FinalizeTsfnOnOwnerThread(st, st->env);
  DropTsfnRef(st); /* task ref */
}

/* Schedule a TSFN finalize task exactly once (from release-to-0).
 * Called with NO TSFN mutex held. Returns true iff finalize is owned by
 * a posted finalize task or an in-flight drain task. */
bool ScheduleFinalize(TsfnState* st) {
  {
    std::lock_guard<std::mutex> lk(st->mutex);
    if (st->finalizing || st->finalized) return true;
    st->finalizing = true;
  }
  // A8-2: the finalize task carries (state, generation); the tramp owns
  // the arg on post success and deletes it inline otherwise.
  // DispatchHostPostTask reads services/host_ctx under g_registry_mutex
  // and holds an active_host_dispatches lease across post_task so
  // concurrent destroy_env cannot free NodeEnv or host_ctx mid-call.
  TsfnTaskArg* task_arg = MakeTsfnTaskArg(st);
  bool ok = false;
  if (task_arg != nullptr) {
    ok = nodeapi::DispatchHostPostTask(st->env, TsfnFinalizeTramp, task_arg);
    if (ok) task_arg = nullptr;
    delete task_arg;
  }
  if (!ok) {
    std::lock_guard<std::mutex> lk(st->mutex);
    if (st->finalized) return true;
    st->finalizing = false;
    /* Only hand off finalization to a drain that post_task has already
     * accepted (drain_posted). If no drain is accepted, return false so
     * napi_release_threadsafe_function returns napi_generic_failure and
     * a mid-post drain that later runs will NOT steal finalization. */
    if (st->drain_posted) {
      st->drain_finalize_handoff = true;
      st->finalize_post_failed = false;
      return true;
    }
    st->drain_finalize_handoff = false;
    st->finalize_post_failed = true;
    return false;
  }
  {
    std::lock_guard<std::mutex> lk(st->mutex);
    st->drain_finalize_handoff = false;
    st->finalize_post_failed = false;
  }
  return true;
}

/* Run TSFN finalize synchronously on the env thread (teardown path:
 * already on the env thread, no post_task needed). Exactly-once via
 * finalized. Erases handles, releases the func root, runs
 * thread_finalize_cb, drops the owner ref. */
void FinalizeTsfnSync(TsfnState* st, napi_env env, bool abort_queue) {
  bool claim = false;
  napi_finalize finalize_cb = nullptr;
  void* finalize_data = nullptr;
  void* context = nullptr;
  napi_threadsafe_function_call_js call_js_cb = nullptr;
  TsfnItemList leftover;
  {
    std::lock_guard<std::mutex> lk(st->mutex);
    if (st->finalized) return;
    st->finalized = true;
    st->finalizing = true;
    st->drain_finalize_handoff = false;
    st->finalize_post_failed = false;
    claim = true;
    finalize_cb = st->finalize_cb;
    finalize_data = st->finalize_data;
    context = st->context;
    call_js_cb = st->call_js_cb;
    (void)abort_queue; /* teardown always aborts (no JS delivery) */
    leftover.swap(st->queue);
    st->drain_scheduled = false;
    st->drain_posted = false;
    st->cv.notify_all();
  }
  if (!claim) return;
  FinishTsfnFinalize(st, env, leftover, call_js_cb, context, finalize_cb,
                     finalize_data,
                     "tsfn teardown finalize: user callback threw");
}

/* Env cleanup hook (destroy step 3, Closing). Runs on the env thread
 * with the env context current (destroy's guard). Aborts/finalizes all
 * owned TSFNs synchronously (finalize_cb runs on the env thread exactly
 * once), cancels all owned in-flight works (drops owner refs; worker
 * completions after destroy drop without JS), releases idle work
 * records, balances loop refs, erases the env map entry + frees the
 * state. `arg` is the AsyncStateImpl* created by EnsureState. */
void AsyncCleanupHook(void* arg) {
  auto* ast = static_cast<AsyncStateImpl*>(arg);
  if (ast == nullptr) return;
  napi_env env = ast->env;
  try {
  /* Drain owned sets directly without allocating a snapshot so teardown
   * still closes, wakes, unrefs, and finalizes remaining TSFNs/works under
   * OOM. Env is already Closing, so no new entries can be inserted. */
  for (TsfnState* st : ast->tsfns) {
    std::lock_guard<std::mutex> lk(st->mutex);
    st->closing = true;
    st->abort_on_finalize = true;
    st->cv.notify_all(); /* wake blocking callers (they fail) */
  }
  while (!ast->tsfns.empty()) {
    TsfnState* st = *ast->tsfns.begin();
    FinalizeTsfnSync(st, env, /*abort_queue=*/true);
    auto it = ast->tsfns.find(st);
    if (it != ast->tsfns.end()) {
      ast->tsfns.erase(it);
    }
  }
  /* Works: cancel in-flight (flag + best-effort host cancel), drop
   * owner refs for all owned records. Idle records free now; in-flight
   * records free when the worker completion drops its ref (post-destroy
   * CompleteTramp falls into the dead-env drop path and frees). */
  chakra_nodeapi_host_services svc{};
  void* host_ctx = nullptr;
  FetchServices(env, &svc, &host_ctx);
  while (!ast->works.empty()) {
    auto wit = ast->works.begin();
    AsyncWork* w = *wit;
    ast->works.erase(wit);
    int s = LoadWorkState(w);
    if (s == kWorkQueued || s == kWorkExecuting) {
      w->cancel_requested.store(true, std::memory_order_release);
      if (svc.cancel_work != nullptr) {
        /* Best effort; the flag is authoritative (host may also drop
         * the work -- CompleteTramp still frees via worker ref if the
         * host posts it; if the host never posts, the record leaks
         * until process exit -- documented host obligation). */
        try {
          svc.cancel_work(host_ctx, w);
        } catch (...) {
        }
      }
    }
    /* Erase the map entry (by value) so post-destroy handle lookups
     * miss cleanly. In-flight entries are erased here too: the later
     * CompleteTramp validates by value against the map BEFORE checking
     * env liveness? No -- CompleteTramp does NOT consult the map (it
     * holds the raw pointer via worker ref). Erasing here is safe:
     * CompleteTramp's only map interaction would be none; it validates
     * env liveness by value via the env registry. Work handle lookups
     * after destroy miss (dead env => invalid_arg; live-env cross-use
     * after this env's teardown is impossible -- env is Closing). */
    {
      std::lock_guard<std::mutex> lk(g_works_mutex);
      g_works.erase(reinterpret_cast<napi_async_work>(w));
    }
    DropWorkRef(w); /* owner ref */
  }
  /* Loop balance: any remaining loop refs came from TSFNs finalized
   * above (each reset to 0 and unref'd). Assert 0; if non-zero (a TSFN
   * was finalized earlier via the async path and already unref'd, the
   * count is already 0). No extra unref here. */
  /* Erase + free the state struct itself (provider-global map owns it). */
  EraseState(env, ast);
  } catch (...) {
    /* Teardown must never throw across the C ABI (destroy is void).
     * Best effort: ensure the struct is freed (map erase may have
     * thrown OOM; if so, leak by exhaustion rather than terminate). */
    try {
      EraseState(env, ast);
    } catch (...) {
    }
  }
}

/* Async-resource coercion (create functions). Returns napi_ok when the
 * resource converts (or is C-NULL / already an object/function), else
 * the specific status. Discards the converted temporary (validation
 * only; JsConvertValueToObject/String return unpinned JsValueRefs so no
 * JsRelease is called). Null/undefined resource => napi_object_expected
 * (with engine TypeError left pending, cf. coerce_to_object). User
 * valueOf/toString throws => napi_pending_exception. Symbol resource
 * name => napi_string_expected (ToString throws TypeError; Node's
 * CHECK_TO_STRING maps it to string_expected, not pending). */
napi_status CheckResourceObject(napi_env env, napi_value resource,
                                const char* what) {
  if (resource == nullptr) return napi_ok;
  JsValueType t = JsObject;
  if (JsGetValueType(ToJs(resource), &t) != JsNoError) {
    nodeapi::SetLastError(env, napi_generic_failure, what);
    return napi_generic_failure;
  }
  if (t == JsUndefined || t == JsNull) {
    /* Produce the engine TypeError (pending) like coerce_to_object,
     * then return the specific code. */
    JsValueRef tmp = JS_INVALID_REFERENCE;
    (void)JsConvertValueToObject(ToJs(resource), &tmp);
    nodeapi::SetLastError(env, napi_object_expected, what);
    return napi_object_expected;
  }
  JsValueRef tmp = JS_INVALID_REFERENCE;
  JsErrorCode ec = JsConvertValueToObject(ToJs(resource), &tmp);
  if (ec != JsNoError) {
    if (ec == JsErrorInExceptionState || ec == JsErrorScriptException) {
      nodeapi::SetLastError(env, napi_pending_exception, what);
      return napi_pending_exception;
    }
    nodeapi::SetLastError(env, napi_object_expected, what);
    return napi_object_expected;
  }
  (void)tmp;
  return napi_ok;
}

napi_status CheckResourceString(napi_env env, napi_value name,
                                const char* what) {
  if (name == nullptr) return napi_ok;
  JsValueType t = JsObject;
  if (JsGetValueType(ToJs(name), &t) != JsNoError) {
    nodeapi::SetLastError(env, napi_generic_failure, what);
    return napi_generic_failure;
  }
  JsValueRef tmp = JS_INVALID_REFERENCE;
  JsErrorCode ec = JsConvertValueToString(ToJs(name), &tmp);
  if (ec != JsNoError) {
    if (t == JsSymbol) {
      nodeapi::SetLastError(env, napi_string_expected, what);
      return napi_string_expected;
    }
    if (ec == JsErrorInExceptionState || ec == JsErrorScriptException) {
      nodeapi::SetLastError(env, napi_pending_exception, what);
      return napi_pending_exception;
    }
    nodeapi::SetLastError(env, napi_string_expected, what);
    return napi_string_expected;
  }
  (void)tmp;
  return napi_ok;
}

} /* namespace */

extern "C" {

NodeApiAsyncState* NodeApiAsync_CreateState(napi_env env) {
  /* CreateState via EnsureState (hook registration inside). The header
   * signature returns the opaque state; the impl owns AsyncStateImpl. */
  AsyncStateImpl* st = EnsureState(env);
  return reinterpret_cast<NodeApiAsyncState*>(st);
}

void NodeApiAsync_DestroyForEnv(napi_env env) {
  /* Probe-only symmetry entry (the provider's authoritative teardown is
   * the cleanup hook registered by EnsureState, which NodeApiEnv destroy
   * runs at step 3). Calling this BEFORE chakra_nodeapi_destroy_env
   * performs the same synchronous teardown immediately: it unregisters
   * the hook first (so destroy does not run it twice), then runs the
   * hook body (abort/finalize/cancel/erase+free). Idempotent: second
   * call finds no state. Direct calls must run on the env thread with
   * the env context current (like refs teardown). */
  if (env == nullptr) return;
  AsyncStateImpl* ast = LookupState(env);
  if (ast == nullptr) return;
  (void)napi_remove_env_cleanup_hook(
      reinterpret_cast<node_api_basic_env>(env), AsyncCleanupHook, ast);
  AsyncCleanupHook(ast);
}

void NodeApiAsync_FreeState(NodeApiAsyncState* state) {
  /* Provider teardown frees the struct inside the hook (EraseState);
   * this entry is probe symmetry for the Promise/Script
   * Destroy+Free pair and must NOT be called after DestroyForEnv/the
   * hook (the struct is already freed). It only handles the
   * never-published rollback case (CreateState that never inserted --
   * EnsureState rolls back internally, so the provider never reaches
   * here with a live struct). No-op for provider flow; deletes only a
   * non-null state that was never hooked (no map entry). */
  if (state == nullptr) return;
  AsyncStateImpl* st = reinterpret_cast<AsyncStateImpl*>(state);
  /* If the state is still the map entry, freeing here would leave
   * dangling map/hook references. The provider never calls this on a
   * live entry (hook owns free). For probe safety, only free when the
   * map does not reference it. */
  {
    std::lock_guard<std::mutex> lk(g_envs_mutex);
    auto it = g_envs.find(st->env);
    if (it != g_envs.end() && it->second == st) return;
  }
  delete st;
}

size_t NodeApiAsync_WorkCount(napi_env env) {
  if (env == nullptr) return 0;
  AsyncStateImpl* ast = LookupState(env);
  if (ast == nullptr) return 0;
  return ast->works.size();
}

size_t NodeApiAsync_TsfnCount(napi_env env) {
  if (env == nullptr) return 0;
  AsyncStateImpl* ast = LookupState(env);
  if (ast == nullptr) return 0;
  return ast->tsfns.size();
}

int NodeApiAsync_WorkState(napi_env env, napi_async_work work) {
  if (env == nullptr || work == nullptr) return -1;
  AsyncWork* w = LookupWork(work);
  if (w == nullptr) return -1;
  if (w->env != env) return -1;
  return LoadWorkState(w);
}

size_t NodeApiAsync_TsfnQueueDepth(napi_threadsafe_function func) {
  if (func == nullptr) return 0;
  bool needs_drop = false;
  TsfnState* st = LookupTsfn(func, &needs_drop);
  if (st == nullptr) return 0;
  size_t depth = 0;
  {
    std::lock_guard<std::mutex> lk(st->mutex);
    depth = st->queue.size();
  }
  DropTsfnRef(st);
  return depth;
}

int64_t NodeApiAsync_TsfnThreadCount(napi_threadsafe_function func) {
  if (func == nullptr) return -1;
  bool needs_drop = false;
  TsfnState* st = LookupTsfn(func, &needs_drop);
  if (st == nullptr) return -1;
  int64_t n = st->thread_count.load(std::memory_order_acquire);
  DropTsfnRef(st);
  return n;
}

size_t NodeApiAsync_LoopRefCount(napi_env env) {
  if (env == nullptr) return 0;
  AsyncStateImpl* ast = LookupState(env);
  if (ast == nullptr) return 0;
  return ast->loop_ref_count;
}

/* --- napi_async_work (B4) --- */

napi_status NAPI_CDECL napi_create_async_work(
    napi_env env, napi_value async_resource, napi_value async_resource_name,
    napi_async_execute_callback execute, napi_async_complete_callback complete,
    void* data, napi_async_work* result) {
  if (execute == nullptr) {
    if (env != nullptr) nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_create_async_work: execute is NULL");
    return napi_invalid_arg;
  }
  if (result == nullptr) {
    if (env != nullptr) nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_create_async_work: result is NULL");
    return napi_invalid_arg;
  }
  nodeapi::EntryGuard guard(env, /*allowClosing=*/false,
                            /*allowPending=*/true, /*needContext=*/true);
  if (!guard.ok()) return guard.status();
  chakra_nodeapi_host_services svc{};
  void* host_ctx = nullptr;
  if (!FetchServices(env, &svc, &host_ctx) || !HasSchedulingServices(svc)) {
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_create_async_work: no host scheduling services");
    return napi_generic_failure;
  }
  napi_status cs = CheckResourceObject(env, async_resource,
      "napi_create_async_work: async_resource");
  if (cs != napi_ok) return cs;
  cs = CheckResourceString(env, async_resource_name,
      "napi_create_async_work: async_resource_name");
  if (cs != napi_ok) return cs;
  AsyncStateImpl* ast = EnsureState(env);
  if (ast == nullptr) {
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_create_async_work: state OOM");
    return napi_generic_failure;
  }
  AsyncWork* w = nullptr;
  try {
    w = new AsyncWork();
  } catch (...) {
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_create_async_work: record OOM");
    return napi_generic_failure;
  }
  w->env = env;
  w->execute = execute;
  w->complete = complete;
  w->data = data;
  w->state.store(kWorkCreated, std::memory_order_release);
  w->cancel_requested.store(false, std::memory_order_release);
  w->complete_delivered.store(false, std::memory_order_release);
  w->execute_failed.store(false, std::memory_order_release);
  w->refs.store(1, std::memory_order_release);
  napi_async_work handle = reinterpret_cast<napi_async_work>(w);
  try {
    std::lock_guard<std::mutex> lk(g_works_mutex);
    g_works[handle] = w;
  } catch (...) {
    delete w;
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_create_async_work: map OOM");
    return napi_generic_failure;
  }
  try {
    ast->works.insert(w);
  } catch (...) {
    std::lock_guard<std::mutex> lk(g_works_mutex);
    g_works.erase(handle);
    delete w;
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_create_async_work: set OOM");
    return napi_generic_failure;
  }
  *result = handle;
  nodeapi::ClearLastError(env);
  return napi_ok;
}

napi_status NAPI_CDECL napi_queue_async_work(node_api_basic_env env_raw,
                                             napi_async_work work) {
  napi_env env = reinterpret_cast<napi_env>(env_raw);
  if (work == nullptr) {
    if (env != nullptr) nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_queue_async_work: work is NULL");
    return napi_invalid_arg;
  }
  nodeapi::EntryGuard guard(env, /*allowClosing=*/false,
                            /*allowPending=*/true, /*needContext=*/false);
  if (!guard.ok()) return guard.status();
  chakra_nodeapi_host_services svc{};
  void* host_ctx = nullptr;
  if (!FetchServices(env, &svc, &host_ctx) || !HasSchedulingServices(svc)) {
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_queue_async_work: no host scheduling services");
    return napi_generic_failure;
  }
  AsyncWork* w = LookupWork(work);
  if (w == nullptr || w->env != env) {
    nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_queue_async_work: unknown or cross-env work");
    return napi_invalid_arg;
  }
  /* Claim Queued from an idle state (re-queue from Completed/Cancelled
   * restarts the cycle). In-flight (Queued/Executing) => generic_failure. */
  int current = LoadWorkState(w);
  if (!(current == kWorkCreated || current == kWorkCompleted ||
        current == kWorkCancelled)) {
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_queue_async_work: work already queued or executing");
    return napi_generic_failure;
  }
  /* Take the worker ref BEFORE posting (worker holds until CompleteTramp
   * drops it). CAS after increment with rollback on CAS failure. */
  w->refs.fetch_add(1, std::memory_order_acq_rel);
  int expected = current;
  if (!w->state.compare_exchange_strong(expected, kWorkQueued)) {
    w->refs.fetch_sub(1, std::memory_order_acq_rel);
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_queue_async_work: work state changed concurrently");
    return napi_generic_failure;
  }
  w->cancel_requested.store(false, std::memory_order_release);
  w->complete_delivered.store(false, std::memory_order_release);
  w->execute_failed.store(false, std::memory_order_release);
  bool posted = false;
  try {
    posted = svc.post_work(host_ctx, WorkExecuteTramp, WorkCompleteTramp, w);
  } catch (...) {
    posted = false;
  }
  if (!posted) {
    /* Roll back to the pre-queue idle state (re-queuable). */
    StoreWorkState(w, current);
    DropWorkRef(w);
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_queue_async_work: host post_work failed");
    return napi_generic_failure;
  }
  nodeapi::ClearLastError(env);
  return napi_ok;
}

napi_status NAPI_CDECL napi_cancel_async_work(node_api_basic_env env_raw,
                                              napi_async_work work) {
  napi_env env = reinterpret_cast<napi_env>(env_raw);
  if (work == nullptr) {
    if (env != nullptr) nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_cancel_async_work: work is NULL");
    return napi_invalid_arg;
  }
  nodeapi::EntryGuard guard(env, /*allowClosing=*/true,
                            /*allowPending=*/true, /*needContext=*/false);
  if (!guard.ok()) return guard.status();
  chakra_nodeapi_host_services svc{};
  void* host_ctx = nullptr;
  if (!FetchServices(env, &svc, &host_ctx) || !HasSchedulingServices(svc)) {
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_cancel_async_work: no host scheduling services");
    return napi_generic_failure;
  }
  AsyncWork* w = LookupWork(work);
  if (w == nullptr || w->env != env) {
    nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_cancel_async_work: unknown or cross-env work");
    return napi_invalid_arg;
  }
  /* Atomic decision vs the execute tramp (worker thread): mu is taken
   * while still Queued => cancel wins (execute will skip, completion
   * gets napi_cancelled). Executing/Completed/Cancelled/Created =>
   * already started or nothing to cancel. */
  {
    std::lock_guard<std::mutex> lk(w->mu);
    if (w->state.load(std::memory_order_acquire) != kWorkQueued) {
      nodeapi::SetLastError(env, napi_generic_failure,
          "napi_cancel_async_work: work already started or finished");
      return napi_generic_failure;
    }
    w->cancel_requested.store(true, std::memory_order_release);
  }
  if (svc.cancel_work != nullptr) {
    try {
      svc.cancel_work(host_ctx, w);
    } catch (...) {
    }
  }
  nodeapi::ClearLastError(env);
  return napi_ok;
}

napi_status NAPI_CDECL napi_delete_async_work(napi_env env,
                                              napi_async_work work) {
  if (work == nullptr) {
    if (env != nullptr) nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_delete_async_work: work is NULL");
    return napi_invalid_arg;
  }
  nodeapi::EntryGuard guard(env, /*allowClosing=*/true,
                            /*allowPending=*/true, /*needContext=*/false);
  if (!guard.ok()) return guard.status();
  chakra_nodeapi_host_services svc{};
  void* host_ctx = nullptr;
  if (!FetchServices(env, &svc, &host_ctx) || !HasSchedulingServices(svc)) {
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_delete_async_work: no host scheduling services");
    return napi_generic_failure;
  }
  AsyncWork* w = LookupWork(work);
  if (w == nullptr || w->env != env) {
    nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_delete_async_work: unknown or cross-env work");
    return napi_invalid_arg;
  }
  int s = LoadWorkState(w);
  if (s == kWorkQueued || s == kWorkExecuting) {
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_delete_async_work: work is queued or executing");
    return napi_generic_failure;
  }
  /* Idle: erase first so stale lookups miss, then drop the owner ref
   * (free iff no worker outstanding, which holds by state). */
  {
    std::lock_guard<std::mutex> lk(g_works_mutex);
    g_works.erase(work);
  }
  AsyncStateImpl* ast = LookupState(env);
  if (ast != nullptr) ast->works.erase(w);
  DropWorkRef(w);
  nodeapi::ClearLastError(env);
  return napi_ok;
}

napi_status NAPI_CDECL napi_get_uv_event_loop(node_api_basic_env env_raw,
                                              struct uv_loop_s** loop) {
  napi_env env = reinterpret_cast<napi_env>(env_raw);
  if (loop == nullptr) {
    if (env != nullptr) nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_get_uv_event_loop: loop is NULL");
    return napi_invalid_arg;
  }
  nodeapi::EntryGuard guard(env, /*allowClosing=*/true,
                            /*allowPending=*/true, /*needContext=*/false);
  if (!guard.ok()) return guard.status();
  chakra_nodeapi_host_services svc{};
  void* host_ctx = nullptr;
  if (!FetchServices(env, &svc, &host_ctx) || svc.uv_loop == nullptr) {
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_get_uv_event_loop: no uv loop injected");
    return napi_generic_failure;
  }
  *loop = svc.uv_loop;
  nodeapi::ClearLastError(env);
  return napi_ok;
}

/* --- TSFN (B5) --- */

napi_status NAPI_CDECL napi_create_threadsafe_function(
    napi_env env, napi_value func, napi_value async_resource,
    napi_value async_resource_name, size_t max_queue_size,
    size_t initial_thread_count, void* thread_finalize_data,
    napi_finalize thread_finalize_cb, void* context,
    napi_threadsafe_function_call_js call_js_cb,
    napi_threadsafe_function* result) {
  if (result == nullptr) {
    if (env != nullptr) nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_create_threadsafe_function: result is NULL");
    return napi_invalid_arg;
  }
  if (call_js_cb == nullptr && func == nullptr) {
    if (env != nullptr) nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_create_threadsafe_function: func and call_js_cb are NULL");
    return napi_invalid_arg;
  }
  if (initial_thread_count == 0) {
    if (env != nullptr) nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_create_threadsafe_function: initial_thread_count is 0");
    return napi_invalid_arg;
  }
  nodeapi::EntryGuard guard(env, /*allowClosing=*/false,
                            /*allowPending=*/true, /*needContext=*/true);
  if (!guard.ok()) return guard.status();
  chakra_nodeapi_host_services svc{};
  void* host_ctx = nullptr;
  if (!FetchServices(env, &svc, &host_ctx) || !HasSchedulingServices(svc)) {
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_create_threadsafe_function: no host scheduling services");
    return napi_generic_failure;
  }
  napi_status cs = CheckResourceObject(env, async_resource,
      "napi_create_threadsafe_function: async_resource");
  if (cs != napi_ok) return cs;
  cs = CheckResourceString(env, async_resource_name,
      "napi_create_threadsafe_function: async_resource_name");
  if (cs != napi_ok) return cs;
  /* func shape (CHECK_TO_FUNCTION: strict IsFunction, no coercion). */
  if (func != nullptr) {
    JsValueType t = JsObject;
    if (JsGetValueType(ToJs(func), &t) != JsNoError || t != JsFunction) {
      nodeapi::SetLastError(env, napi_invalid_arg,
          "napi_create_threadsafe_function: func is not a function");
      return napi_invalid_arg;
    }
  }
  AsyncStateImpl* ast = EnsureState(env);
  if (ast == nullptr) {
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_create_threadsafe_function: state OOM");
    return napi_generic_failure;
  }
  TsfnState* st = nullptr;
  try {
    st = new TsfnState();
  } catch (...) {
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_create_threadsafe_function: record OOM");
    return napi_generic_failure;
  }
  /* Root the JS func (JS-side holder, R1). On failure roll back fully
   * (loop ref not yet taken, maps not yet filled). */
  if (func != nullptr) {
    if (JsAddRef(ToJs(func), nullptr) != JsNoError) {
      delete st;
      nodeapi::SetLastError(env, napi_generic_failure,
          "napi_create_threadsafe_function: func root failed");
      return napi_generic_failure;
    }
  }
  st->env = env;
  // A8-2: issue the ABA generation BEFORE map publication (immutable after).
  st->tsfn_generation = NextTsfnGeneration();
  st->owner_thread = std::this_thread::get_id();
  st->context = context;
  st->func = (func != nullptr) ? ToJs(func) : JS_INVALID_REFERENCE;
  st->call_js_cb = call_js_cb;
  st->finalize_data = thread_finalize_data;
  st->finalize_cb = thread_finalize_cb;
  st->max_queue_size = max_queue_size;
  st->thread_count.store(static_cast<int64_t>(initial_thread_count),
                         std::memory_order_release);
  st->state_refs.store(1, std::memory_order_release);
  st->is_ref = true;
  napi_threadsafe_function handle =
      reinterpret_cast<napi_threadsafe_function>(st);
  /* Loop keep-alive (coalesced per env; starts ref'd). */
  if (ast->loop_ref_count == 0) {
    if (svc.ref_loop != nullptr) {
      bool ref_ok = false;
      try {
        svc.ref_loop(host_ctx);
        ref_ok = true;
      } catch (...) {
        ref_ok = false;
      }
      (void)ref_ok; /* best effort: keep-alive failure never fails create */
    }
  }
  ast->loop_ref_count++;
  try {
    std::lock_guard<std::mutex> lk(g_tsfns_mutex);
    g_tsfns[handle] = st;
  } catch (...) {
    /* Roll back: unref, release root, free, nothing published. */
    ast->loop_ref_count--;
    if (ast->loop_ref_count == 0 && svc.unref_loop != nullptr) {
      try {
        svc.unref_loop(host_ctx);
      } catch (...) {
      }
    }
    ReleaseFuncRoot(st);
    delete st;
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_create_threadsafe_function: map OOM");
    return napi_generic_failure;
  }
  try {
    ast->tsfns.insert(st);
  } catch (...) {
    std::lock_guard<std::mutex> lk(g_tsfns_mutex);
    g_tsfns.erase(handle);
    ast->loop_ref_count--;
    if (ast->loop_ref_count == 0 && svc.unref_loop != nullptr) {
      try {
        svc.unref_loop(host_ctx);
      } catch (...) {
      }
    }
    ReleaseFuncRoot(st);
    delete st;
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_create_threadsafe_function: set OOM");
    return napi_generic_failure;
  }
  *result = handle;
  nodeapi::ClearLastError(env);
  return napi_ok;
}

napi_status NAPI_CDECL napi_get_threadsafe_function_context(
    napi_threadsafe_function func, void** result) {
  if (result == nullptr) return napi_invalid_arg;
  if (func == nullptr) return napi_invalid_arg;
  bool needs_drop = false;
  TsfnState* st = LookupTsfn(func, &needs_drop);
  if (st == nullptr) return napi_generic_failure; /* stale (G3) */
  *result = st->context;
  DropTsfnRef(st);
  return napi_ok;
}

napi_status NAPI_CDECL napi_call_threadsafe_function(
    napi_threadsafe_function func, void* data,
    napi_threadsafe_function_call_mode is_blocking) {
  if (func == nullptr) return napi_invalid_arg;
  std::underlying_type_t<napi_threadsafe_function_call_mode> raw_blocking = 0;
  std::memcpy(&raw_blocking, &is_blocking, sizeof(raw_blocking));
  bool needs_drop = false;
  TsfnState* st = LookupTsfn(func, &needs_drop);
  if (st == nullptr) return napi_generic_failure; /* stale (G3) */
  ScopedTsfnRef op_ref(st);
  /* Fast fail on finalized/thread death before locking (serialized
   * re-check under the mutex below). */
  /* Enqueue with queue-full / blocking discipline. */
  TsfnItem* item = nullptr;
  bool need_drain = false;
  uint64_t drain_seq = 0;
  napi_status wait_result = napi_ok;
  {
    std::unique_lock<std::mutex> lk(st->mutex);
    while (true) {
      if (st->closing || st->finalized || st->abort_on_finalize ||
          st->thread_count.load(std::memory_order_acquire) <= 0) {
        wait_result = napi_generic_failure;
        break;
      }
      bool full = (st->max_queue_size != 0 &&
                   st->queue.size() >= st->max_queue_size);
      if (!full) break;
      /* If a prior drain post failed and left the queue full with no drain
       * scheduled, post a replacement drain before returning queue_full or
       * sleeping for space (covers nonblocking, owner-thread, and blocking
       * callers uniformly). */
      if (!st->drain_scheduled && !st->queue.empty()) {
        st->drain_scheduled = true;
        st->drain_posted = false;
        uint64_t my_seq = ++st->drain_seq;
        lk.unlock();
        bool posted = false;
        TsfnTaskArg* task_arg = MakeTsfnTaskArg(st);
        if (task_arg != nullptr) {
          posted = nodeapi::DispatchHostPostTask(st->env, TsfnDrainTramp,
                                                 task_arg);
          if (posted) task_arg = nullptr;
        }
        delete task_arg;
        lk.lock();
        if (!posted) {
          if (st->drain_seq == my_seq) {
            st->drain_scheduled = false;
            st->drain_posted = false;
          }
          st->cv.notify_all();
          wait_result = napi_generic_failure;
          break;
        }
        if (st->drain_scheduled && st->drain_seq == my_seq) {
          st->drain_posted = true;
        }
        if (raw_blocking != static_cast<decltype(raw_blocking)>(napi_tsfn_blocking) ||
            std::this_thread::get_id() == st->owner_thread) {
          wait_result = napi_queue_full;
          break;
        }
        continue;
      }
      if (raw_blocking != static_cast<decltype(raw_blocking)>(napi_tsfn_blocking)) {
        wait_result = napi_queue_full;
        break;
      }
      /* Blocking: never deadlock the env thread (only drainer). */
      if (std::this_thread::get_id() == st->owner_thread) {
        wait_result = napi_queue_full;
        break;
      }
      /* Wait for space/abort/unscheduled drain (releases the TSFN mutex). */
      st->cv.wait(lk, [&st]() {
        return st->closing || st->finalized || st->abort_on_finalize ||
               st->thread_count.load(std::memory_order_acquire) <= 0 ||
               (st->max_queue_size == 0 ||
                st->queue.size() < st->max_queue_size) ||
               (!st->drain_scheduled && !st->queue.empty());
      });
    }
    if (wait_result != napi_ok) {
      return wait_result;
    }
    /* Allocate the item. OOM => generic_failure (NOT queue_full). */
    item = new (std::nothrow) TsfnItem();
    if (item == nullptr) {
      return napi_generic_failure;
    }
    item->data = data;
    st->queue.push_back(item);
    st->state_refs.fetch_add(1, std::memory_order_acq_rel); /* item ref */
    if (!st->drain_scheduled) {
      st->drain_scheduled = true;
      st->drain_posted = false;
      drain_seq = ++st->drain_seq;
      need_drain = true;
    }
  }
  if (need_drain) {
    bool posted = false;
    // A8-2: the posted task carries (state, generation); arg OOM behaves
    // like a post failure (existing rollback below). The tramp owns the
    // arg on post success. DispatchHostPostTask reads services/host_ctx
    // under g_registry_mutex and holds a dispatch lease across post_task.
    TsfnTaskArg* task_arg = MakeTsfnTaskArg(st);
    if (task_arg != nullptr) {
      posted = nodeapi::DispatchHostPostTask(st->env, TsfnDrainTramp, task_arg);
      if (posted) task_arg = nullptr;
    }
    delete task_arg;
    if (posted) {
      std::lock_guard<std::mutex> lk(st->mutex);
      if (st->drain_scheduled && st->drain_seq == drain_seq) {
        st->drain_posted = true;
      }
    } else {
      /* Roll back this enqueue (item + flag). No external call runs
       * under the TSFN mutex (R-ENV-12): remove under the lock, then
       * retry the drain post for any concurrent items outside it. */
      bool keep_flag = false;
      bool removed = false;
      uint64_t retry_seq = 0;
      {
        std::lock_guard<std::mutex> lk(st->mutex);
        removed = st->queue.remove(item);
        keep_flag = !st->queue.empty();
        if (!keep_flag) {
          if (st->drain_seq == drain_seq) {
            st->drain_scheduled = false;
            st->drain_posted = false;
          }
        } else {
          retry_seq = ++st->drain_seq;
          st->drain_posted = false;
        }
        st->cv.notify_all();
      }
      if (removed) {
        delete item;
        DropTsfnRef(st); /* item ref */
      }
      if (keep_flag) {
        bool retried = false;
        // A8-2: retry carries a fresh (state, generation) arg; owned by
        // the task on success, deleted inline otherwise.
        TsfnTaskArg* retry_arg = MakeTsfnTaskArg(st);
        if (retry_arg != nullptr) {
          retried = nodeapi::DispatchHostPostTask(st->env, TsfnDrainTramp,
                                                  retry_arg);
          if (retried) retry_arg = nullptr;
        }
        delete retry_arg;
        std::lock_guard<std::mutex> lk(st->mutex);
        if (retried) {
          if (st->drain_scheduled && st->drain_seq == retry_seq) {
            st->drain_posted = true;
          }
        } else if (st->drain_seq == retry_seq) {
          st->drain_scheduled = false;
          st->drain_posted = false;
        }
        st->cv.notify_all();
      }
      /* Only a successful rollback (removed == true) returns payload
       * ownership to the caller. If drain, finalize, or teardown already
       * claimed the item, that path owns cleanup (including calling
       * call_js_cb(NULL, NULL, context, data)), so return napi_ok. */
      return removed ? napi_generic_failure : napi_ok;
    }
  }
  return napi_ok;
}

napi_status NAPI_CDECL napi_acquire_threadsafe_function(
    napi_threadsafe_function func) {
  if (func == nullptr) return napi_invalid_arg;
  bool needs_drop = false;
  TsfnState* st = LookupTsfn(func, &needs_drop);
  if (st == nullptr) return napi_generic_failure; /* stale (G3) */
  ScopedTsfnRef op_ref(st);
  {
    std::lock_guard<std::mutex> lk(st->mutex);
    if (st->closing || st->finalized || st->abort_on_finalize ||
        st->thread_count.load(std::memory_order_acquire) <= 0) {
      return napi_generic_failure;
    }
    st->thread_count.fetch_add(1, std::memory_order_acq_rel);
  }
  return napi_ok;
}

napi_status NAPI_CDECL napi_release_threadsafe_function(
    napi_threadsafe_function func, napi_threadsafe_function_release_mode mode) {
  if (func == nullptr) return napi_invalid_arg;
  std::underlying_type_t<napi_threadsafe_function_release_mode> raw_mode = 0;
  std::memcpy(&raw_mode, &mode, sizeof(raw_mode));
  bool needs_drop = false;
  TsfnState* st = LookupTsfn(func, &needs_drop);
  if (st == nullptr) return napi_generic_failure; /* stale (G3) */
  ScopedTsfnRef op_ref(st);
  bool need_finalize = false;
  const bool is_abort =
      (raw_mode == static_cast<decltype(raw_mode)>(napi_tsfn_abort));
  {
    std::lock_guard<std::mutex> lk(st->mutex);
    if (st->finalized) {
      return napi_generic_failure;
    }
    int64_t before = st->thread_count.load(std::memory_order_acquire);
    if (before <= 0) {
      /* Allow retrying finalization after a prior last release failed to
       * post its finalize task with no drain in flight. All other
       * releases at count 0 remain underflow errors. */
      if (st->finalize_post_failed && !st->finalizing) {
        if (is_abort) {
          st->abort_on_finalize = true;
          st->cv.notify_all();
        }
        need_finalize = true;
      } else {
        return napi_generic_failure; /* underflow (double release) */
      }
    } else {
      if (is_abort) {
        st->abort_on_finalize = true;
        st->cv.notify_all();
      }
      st->thread_count.store(before - 1, std::memory_order_release);
      if (before - 1 == 0) {
        need_finalize = true;
        /* Always wake any blocked callers on thread_count == 0 (both graceful
         * and abort release modes) so callers cannot hang if ScheduleFinalize
         * fails during shutdown. On abort mode, leave queued items for the env
         * thread (TsfnDrainTramp / TsfnFinalizeTramp / FinalizeTsfnSync) to
         * drain via call_js_cb(NULL, NULL, context, data) without racing on
         * context or calling user callbacks from a worker thread. */
        st->cv.notify_all();
      }
    }
  }
  if (need_finalize) {
    /* Do not run queued JS or thread_finalize_cb synchronously inside
     * napi_release_threadsafe_function (even on the owner thread): return
     * napi_generic_failure so the caller can retry once post_task recovers
     * (or let destroy_env finalize on teardown). */
    if (!ScheduleFinalize(st)) {
      return napi_generic_failure;
    }
  }
  return napi_ok;
}

napi_status NAPI_CDECL napi_ref_threadsafe_function(
    node_api_basic_env env_raw, napi_threadsafe_function func) {
  napi_env env = reinterpret_cast<napi_env>(env_raw);
  if (func == nullptr) {
    if (env != nullptr) nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_ref_threadsafe_function: func is NULL");
    return napi_invalid_arg;
  }
  nodeapi::EntryGuard guard(env, /*allowClosing=*/true,
                            /*allowPending=*/true, /*needContext=*/false);
  if (!guard.ok()) return guard.status();
  chakra_nodeapi_host_services svc{};
  void* host_ctx = nullptr;
  if (!FetchServices(env, &svc, &host_ctx) || !HasSchedulingServices(svc)) {
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_ref_threadsafe_function: no host scheduling services");
    return napi_generic_failure;
  }
  bool needs_drop = false;
  TsfnState* st = LookupTsfn(func, &needs_drop);
  if (st == nullptr) {
    nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_ref_threadsafe_function: unknown TSFN");
    return napi_invalid_arg;
  }
  ScopedTsfnRef op_ref(st);
  if (st->env != env) {
    nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_ref_threadsafe_function: cross-env TSFN");
    return napi_invalid_arg;
  }
  AsyncStateImpl* ast = LookupState(env);
  if (ast == nullptr) {
    nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_ref_threadsafe_function: no async state");
    return napi_invalid_arg;
  }
  bool call_ref_loop = false;
  {
    std::lock_guard<std::mutex> lk(st->mutex);
    if (st->closing || st->finalized) {
      nodeapi::SetLastError(env, napi_generic_failure,
          "napi_ref_threadsafe_function: TSFN finalized");
      return napi_generic_failure;
    }
    if (!st->is_ref) {
      st->is_ref = true;
      if (ast->loop_ref_count == 0) {
        call_ref_loop = (svc.ref_loop != nullptr);
      }
      ast->loop_ref_count++;
    }
  }
  if (call_ref_loop) {
    try {
      svc.ref_loop(host_ctx);
    } catch (...) {
    }
  }
  nodeapi::ClearLastError(env);
  return napi_ok;
}

napi_status NAPI_CDECL napi_unref_threadsafe_function(
    node_api_basic_env env_raw, napi_threadsafe_function func) {
  napi_env env = reinterpret_cast<napi_env>(env_raw);
  if (func == nullptr) {
    if (env != nullptr) nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_unref_threadsafe_function: func is NULL");
    return napi_invalid_arg;
  }
  nodeapi::EntryGuard guard(env, /*allowClosing=*/true,
                            /*allowPending=*/true, /*needContext=*/false);
  if (!guard.ok()) return guard.status();
  chakra_nodeapi_host_services svc{};
  void* host_ctx = nullptr;
  if (!FetchServices(env, &svc, &host_ctx) || !HasSchedulingServices(svc)) {
    nodeapi::SetLastError(env, napi_generic_failure,
        "napi_unref_threadsafe_function: no host scheduling services");
    return napi_generic_failure;
  }
  bool needs_drop = false;
  TsfnState* st = LookupTsfn(func, &needs_drop);
  if (st == nullptr) {
    nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_unref_threadsafe_function: unknown TSFN");
    return napi_invalid_arg;
  }
  ScopedTsfnRef op_ref(st);
  if (st->env != env) {
    nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_unref_threadsafe_function: cross-env TSFN");
    return napi_invalid_arg;
  }
  AsyncStateImpl* ast = LookupState(env);
  if (ast == nullptr) {
    nodeapi::SetLastError(env, napi_invalid_arg,
        "napi_unref_threadsafe_function: no async state");
    return napi_invalid_arg;
  }
  bool call_unref_loop = false;
  {
    std::lock_guard<std::mutex> lk(st->mutex);
    if (st->closing || st->finalized) {
      nodeapi::SetLastError(env, napi_generic_failure,
          "napi_unref_threadsafe_function: TSFN finalized");
      return napi_generic_failure;
    }
    if (st->is_ref) {
      st->is_ref = false;
      if (ast->loop_ref_count > 0) ast->loop_ref_count--;
      if (ast->loop_ref_count == 0 && svc.unref_loop != nullptr) {
        call_unref_loop = true;
      }
    }
  }
  if (call_unref_loop) {
    try {
      svc.unref_loop(host_ctx);
    } catch (...) {
    }
  }
  nodeapi::ClearLastError(env);
  return napi_ok;
}

} /* extern "C" */
