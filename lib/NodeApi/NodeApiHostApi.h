//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
//
// Private Node-API host API (plan doc/node-api-plan.md section 3.2, PR-3/PR-5/PR-8).
//
// This header is PRIVATE: it is the embedder-facing factory for libChakraNodeApi
// (Node-API has no public napi_create_env, plan section 1.3). It is NOT part of the
// public Node-API surface, must NOT be installed with the public JsRT headers
// (lib/Jsrt/Chakra*.h), and must NOT collide with napi_*/node_api_* symbols.
// It is compiled by the host and the provider with:
//
//   -I include/nodeapi -I lib/Jsrt -I lib/NodeApi -DNAPI_VERSION=10
//
// and is required to compile standalone against the vendored Node-API headers
// (include/nodeapi/, Node 22.22.3, PR-2) and the JsRT headers
// (lib/Jsrt/ChakraCommon.h / ChakraCore.h). <uv.h> is never included: the
// libuv loop is an opaque forward-declared pointer, injected by the host.
//
// Ownership / lifetime record (memory-management.md section 3):
//
//   Resource / creation call: napi_env from chakra_nodeapi_create_env.
//   Domain and allocator: provider-owned NodeEnv in provider native memory
//     (never Recycler memory; plan section 3.3). Freed only by
//     chakra_nodeapi_destroy_env on the env thread (plan section 3.6 step 7).
//   Owner; transfer/publication point: provider owns the env; the host owns
//     the JsRuntimeHandle + JsContextRef and hands them to the provider at
//     creation. The provider never takes ownership of runtime/context.
//   Borrow invalidation: env is valid Alive -> Closing -> Dead (plan section 3.6).
//     After destroy the pointer is dead (host use-after-free; no provider
//     validation through the freed pointer, semantics R-ENV-10). All JsValueRef
//     roots held by the env are released before JsDisposeRuntime (R5).
//   Thread/context allowed: create, destroy, and every napi_* entry run on
//     the env (= host) thread with that thread's context set (plan section 3.2).
//     No napi_env / napi_value / napi_ref use from worker threads (R3).
//   Release on success / failure / shutdown: destroy_env is the sole release
//     authority; it runs the section 3.6 sequence (finalizer drain -> sync cleanup
//     hooks LIFO -> async hooks + host pump -> wrap backstop -> refs / scopes ->
//     promise/script -> instance finalizer -> free NodeEnv) before the host may
//     dispose the Chakra context/runtime. Double destroy is a host error (assert
//     in debug, no-op in release; the void signature cannot return a status).
//   Tests: N1.1 (1000x create/destroy, wrong-thread / Closing / Dead probes
//     P1-* in doc/node-api-semantics.md section 1.5); host loader proof in N0.3.
//   Remaining uncertainty: exact section 3.6 step order is checked against vendored
//     test_finalizer / test_cleanup_hook / test_async_cleanup_hook (N1.4).
//
// Promise-pump contract (PR-8, normative):
//
//   - Public JsRT (`ChakraCommon.h`) has no `JsGetPromiseContinuationCallback`,
//     so the provider cannot probe whether a host callback was already
//     installed on a context. Instead, the ownership handshake works in one
//     of three explicit ways:
//       1) Host sets `services.host_manages_promise_queue = true` before
//          `chakra_nodeapi_create_env` (host installed or will install its own
//          callback; provider leaves `JsSetPromiseContinuationCallback`
//          untouched and never clobbers the host callback).
//       2) Host installs its callback *after* `chakra_nodeapi_create_env` returns
//          (overwriting the provider trampoline for that context before running
//          JS).
//       3) Host leaves `host_manages_promise_queue == false` and installs no
//          callback, using the provider's per-context `PromiseQueue` (installed
//          at most once per active context without clobbering sibling envs on
//          the same context, and reclaimed when the last env for that context
//          is destroyed after clearing `JsSetPromiseContinuationCallback`).
//     The provider NEVER spins its own pump loop and NEVER blocks waiting for
//     jobs.
//   - The HOST owns pumping: after running a script (JsRun) and during env
//     teardown (plan section 3.6 step 4, async cleanup hooks), the host must drain
//     queued continuations until quiet (e.g. call queued tasks via
//     JsCallFunction and/or JsIdle until no new tasks arrive). The test host
//     (tools/nodeapi/ch-nodeapi) pumps explicitly with a bounded iteration
//     count; a hang is reported as a host test failure, never a provider
//     deadlock. Embedders must do the same: provider promise/continuation
//     progress stops unless the host pumps. This holds independently of any
//     JsIdle use: JsIdle (idle processing) is a GC/memory-cleanup pump the
//     host may also call; the continuation queue is the PR-8 pump.
//
// Host services (PR-7): every field of chakra_nodeapi_host_services is
// optional (NULL/false = service absent). Absence must surface as
// napi_generic_failure from dependent Table B functions (D7), never fake
// success. napi_get_uv_event_loop returns the injected loop or
// napi_generic_failure. post_task/post_work route async work / TSFN
// scheduling through the host event loop; the provider keeps no internal
// thread pool in v1.

// Public C11 host API definitions live in include/nodeapi/chakra_nodeapi_host.h.
// This compatibility wrapper delegates directly to it so internal provider TUs,
// ch-nodeapi, and probes continue to compile seamlessly.

#ifndef CHAKRA_NODEAPI_HOST_API_H_
#define CHAKRA_NODEAPI_HOST_API_H_

#include "chakra_nodeapi_host.h"

#endif /* CHAKRA_NODEAPI_HOST_API_H_ */
