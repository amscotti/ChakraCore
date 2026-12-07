//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
//
// Public C11 host-embedder API for libChakraNodeApi.
//
// This header exposes the embedder-facing environment factory, host service
// vtable, pending-module registration helpers, and finalizer drain entry point
// needed by standalone runtimes embedding ChakraCore + libChakraNodeApi.
//
// Compile with:
//   -DNAPI_VERSION=10 -I<include>/nodeapi -I<include>
//
// Compatible with strict C11 (-Wall -Wextra -Wstrict-prototypes), C++17, and
// `zig translate-c`. <uv.h> is never included; struct uv_loop_s is opaque.

#ifndef CHAKRA_NODEAPI_HOST_H_
#define CHAKRA_NODEAPI_HOST_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "js_native_api.h"
#include "node_api_types.h"
#include "ChakraCommon.h"

/* Opaque libuv loop forward declaration (host-injected, <uv.h> not included). */
struct uv_loop_s;

#define CHAKRA_NODEAPI_HOST_ABI_VERSION 1u

#ifndef CHAKRA_NODEAPI_HOST_EXPORT
#if defined(_WIN32) && defined(CHAKRA_NODEAPI_BUILDING_PROVIDER)
#define CHAKRA_NODEAPI_HOST_EXPORT __declspec(dllexport)
#else
#define CHAKRA_NODEAPI_HOST_EXPORT
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Optional host Buffer interoperability hooks.
 * Passed by value inside chakra_nodeapi_host_services (copied at env create). */
typedef struct chakra_nodeapi_buffer_ops {
  /* Return the host's Buffer.prototype JsValueRef to install on buffers created
   * by napi_create_buffer*, or JS_INVALID_REFERENCE / NULL to keep the default
   * Uint8Array.prototype. Called on the env thread with env->context current. */
  JsValueRef (*get_buffer_prototype)(void* host_ctx, JsContextRef context);

  /* Optional recognizer for host-created Buffer objects (e.g. Buffer.from()).
   * Called on the env thread with env->context current. When NULL, standard
   * Node.js Buffer::HasInstance / napi_is_buffer interop applies (any
   * Uint8Array and any provider-marked Buffer returns true). */
  bool (*is_buffer)(void* host_ctx, JsContextRef context, JsValueRef value);
} chakra_nodeapi_buffer_ops;

/* Optional host service table supplied to chakra_nodeapi_create_env.
 * Every callback/pointer field is optional (NULL/false = service absent).
 *
 * Versioning & compatibility:
 *   Callers SHOULD zero-initialize this struct and set:
 *     services.struct_size = (uint32_t)sizeof(chakra_nodeapi_host_services);
 *     services.abi_version = CHAKRA_NODEAPI_HOST_ABI_VERSION;
 *   Backwards-compatible copy rules in chakra_nodeapi_create_env:
 *     - struct_size == 0: copies the full current struct (supports callers
 *       that zero-initialized the current struct without setting struct_size).
 *     - 0 < struct_size < sizeof(chakra_nodeapi_host_services): copies
 *       struct_size bytes and zero-initializes the remaining tail fields.
 *     - struct_size > sizeof(chakra_nodeapi_host_services): copies
 *       sizeof(chakra_nodeapi_host_services) bytes.
 *     - abi_version > CHAKRA_NODEAPI_HOST_ABI_VERSION: rejected (returns NULL). */
typedef struct chakra_nodeapi_host_services {
  uint32_t struct_size;
  uint32_t abi_version;

  /* Async work / TSFN / GC-finalizer scheduling.
   * post_task queues fn(arg) on the env thread in FIFO posting order. May be
   * called from worker threads or GC finalizer trampolines (lease-synchronized
   * against chakra_nodeapi_destroy_env via active_host_dispatches).
   * post_work runs execute(arg) off-thread and then posts complete(arg) on the
   * env thread. Return false if the host cannot accept the task/work. */
  bool (*post_task)(void* host_ctx, void (*fn)(void*), void* arg);
  bool (*post_work)(void* host_ctx, void (*execute)(void*),
                    void (*complete)(void*), void* arg);
  void (*cancel_work)(void* host_ctx, void* arg); /* best effort */
  void (*ref_loop)(void* host_ctx);               /* TSFN keep-alive */
  void (*unref_loop)(void* host_ctx);

  /* Uncaught / napi_fatal_exception hook. NULL = abort policy. */
  void (*fatal_exception)(void* host_ctx, napi_value exc);

  /* Optional injected libuv loop returned by napi_get_uv_event_loop. */
  struct uv_loop_s* uv_loop;

  /* When true, the host owns JsSetPromiseContinuationCallback on the context
   * and the provider will not overwrite or clear it. */
  bool host_manages_promise_queue;

  /* Optional event-loop turn pump invoked during chakra_nodeapi_destroy_env
   * step 4 until every registered async cleanup hook self-removes via
   * napi_remove_async_cleanup_hook (bounded by an iteration cap). Called on
   * the env thread with env->context current. */
  void (*pump_async_cleanup)(void* host_ctx);

  /* Optional microtask checkpoint callback invoked by napi_make_callback when
   * host_manages_promise_queue is true. Must drain pending microtasks on the
   * env thread with env->context current. */
  void (*drain_microtasks)(void* host_ctx);

  /* Optional host Buffer prototype + recognizer hooks (copied by value). */
  chakra_nodeapi_buffer_ops buffer_ops;

  /* Optional host version struct returned by napi_get_node_version. Copied
   * (including its release string) into env-owned storage at create time so
   * stack-allocated caller structs are safe. NULL = provider default. */
  const napi_node_version* node_version;

  /* Optional async_context / callback_scope host hooks (backward-compatible
   * tail extension gated by struct_size). Enables hosts to connect
   * napi_async_init / napi_async_destroy / napi_open_callback_scope /
   * napi_close_callback_scope / napi_make_callback into async_hooks and
   * AsyncLocalStorage. All callbacks run on the env thread with env->context
   * current and no provider mutex held. Opaque tokens returned by async_init
   * and open_callback_scope are passed back to async_destroy and
   * close_callback_scope (including teardown cleanup of any remaining live
   * scopes/contexts during chakra_nodeapi_destroy_env). */
  void* (*async_init)(void* host_ctx, napi_env env,
                      napi_value async_resource,
                      napi_value async_resource_name);
  void (*async_destroy)(void* host_ctx, napi_env env, void* async_token);
  void* (*open_callback_scope)(void* host_ctx, napi_env env,
                               napi_value resource_object,
                               void* async_token);
  void (*close_callback_scope)(void* host_ctx, napi_env env,
                               void* scope_token);
} chakra_nodeapi_host_services;

/* Snapshot of one thread-local pending-module record captured from
 * napi_module_register(). nm_filename and nm_modname borrow provider-owned
 * copies valid until the calling thread consumes pending registrations via
 * chakra_nodeapi_run_pending_registrations() or exits. Host must NOT free. */
typedef struct chakra_nodeapi_pending_module_info {
  int nm_version;
  unsigned int nm_flags;
  const char* nm_filename;
  napi_addon_register_func nm_register_func;
  const char* nm_modname;
  void* nm_priv;
} chakra_nodeapi_pending_module_info;

/* Create an env for (runtime, context) owned by the calling thread.
 * `module_filename` may be NULL (copied by the provider).
 * `services` may be NULL (equivalent to all-zero fields).
 * Default `module_api_version` is 8; call chakra_nodeapi_set_module_api_version
 * after creation when the addon exports node_api_module_get_api_version_v1.
 * Returns NULL on failure. The runtime/context must outlive the env. */
CHAKRA_NODEAPI_HOST_EXPORT
napi_env chakra_nodeapi_create_env(JsRuntimeHandle runtime,
                                   JsContextRef context,
                                   const char* module_filename,
                                   const chakra_nodeapi_host_services* services,
                                   void* host_ctx);

/* Record the negotiated Node-API module API version (1 <= version <= 10) on a
 * live Alive env on the owner thread. */
CHAKRA_NODEAPI_HOST_EXPORT
napi_status chakra_nodeapi_set_module_api_version(napi_env env,
                                                   int32_t version);

/* Destroy an env on its owner thread before JsDisposeRuntime, running finalizer
 * drains, sync/async cleanup hooks, live wrap/external-ArrayBuffer backstops,
 * ref/scope/promise/script teardown, instance-data finalizer, and waiting for
 * any in-flight host post_task dispatches before freeing the env. */
CHAKRA_NODEAPI_HOST_EXPORT
void chakra_nodeapi_destroy_env(napi_env env);

/* Drain all GC-enqueued wrap/external/Buffer AND external-ArrayBuffer
 * finalizers for `env` on the owner thread (entering env->context as needed).
 * Safe in Alive or Closing state; loops until both queues are empty. */
CHAKRA_NODEAPI_HOST_EXPORT
napi_status chakra_nodeapi_drain_finalizers(napi_env env);

/* Count of unconsumed deprecated napi_module_register() records captured on
 * the calling thread. */
CHAKRA_NODEAPI_HOST_EXPORT
size_t chakra_nodeapi_pending_module_count(void);

/* Inspect thread-local pending record `index` (0-based, registration order on
 * the calling thread). Pure read; does not consume registrations. */
CHAKRA_NODEAPI_HOST_EXPORT
napi_status chakra_nodeapi_get_pending_module(
    size_t index, chakra_nodeapi_pending_module_info* out);

/* Consume and invoke all pending deprecated napi_module_register() records
 * captured on the calling thread for `env`, chaining non-NULL replacement
 * return values onto *result. Each env may call this at most once. */
CHAKRA_NODEAPI_HOST_EXPORT
napi_status chakra_nodeapi_run_pending_registrations(napi_env env,
                                                     napi_value exports,
                                                     napi_value* result);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* CHAKRA_NODEAPI_HOST_H_ */
