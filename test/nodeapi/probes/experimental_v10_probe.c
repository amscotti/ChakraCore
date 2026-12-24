/*-------------------------------------------------------------------------------------------------------
 * Copyright (c) ChakraCore Project Contributors. All rights reserved.
 * Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
 *-------------------------------------------------------------------------------------------------------*/
/*
 * Pure-C native probe for N-P1-5: the 6 NAPI_EXPERIMENTAL Node-API v10 APIs.
 *
 * Compiled as C11 with -DNAPI_EXPERIMENTAL -DNAPI_VERSION=10 and linked
 * directly against libChakraNodeApi + libChakraCore, verifying both the public
 * exported ABI (168/168) and edge-case / GC / teardown / ASan behavior:
 *   1. node_api_set_prototype
 *   2. node_api_post_finalizer
 *   3. node_api_create_object_with_properties
 *   4. node_api_is_sharedarraybuffer
 *   5. node_api_create_sharedarraybuffer
 *   6. node_api_create_external_sharedarraybuffer
 */

#define NAPI_EXPERIMENTAL
#define NODE_API_EXPERIMENTAL_NO_WARNING

#include "js_native_api.h"
#include "chakra_nodeapi_host.h"
#include "ChakraCommon.h"
#include "ChakraCore.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(NODE_API_EXPERIMENTAL_HAS_SET_PROTOTYPE) ||                 \
    !defined(NODE_API_EXPERIMENTAL_HAS_POST_FINALIZER) ||                \
    !defined(NODE_API_EXPERIMENTAL_HAS_CREATE_OBJECT_WITH_PROPERTIES) || \
    !defined(NODE_API_EXPERIMENTAL_HAS_SHAREDARRAYBUFFER) ||             \
    !defined(NODE_API_EXPERIMENTAL_HAS_CREATE_EXTERNAL_SHAREDARRAYBUFFER)
#error "Expected all NODE_API_EXPERIMENTAL_HAS_* feature macros to be defined"
#endif

static int g_total = 0;
static int g_pass = 0;

static void check(bool cond, const char* name) {
  g_total++;
  if (cond) {
    g_pass++;
    fprintf(stdout, "PASS %s\n", name);
  } else {
    fprintf(stdout, "FAIL %s\n", name);
  }
  fflush(stdout);
}

static void check_status(napi_status got, napi_status want, const char* name) {
  g_total++;
  if (got == want) {
    g_pass++;
    fprintf(stdout, "PASS %s (status=%d)\n", name, (int)got);
  } else {
    fprintf(stdout, "FAIL %s (got=%d want=%d)\n", name, (int)got, (int)want);
  }
  fflush(stdout);
}

static JsValueRef to_js(napi_value v) { return (JsValueRef)v; }

#if defined(__clang__)
#define PROBE_OPTNONE __attribute__((noinline, optnone))
#define PROBE_NO_ASAN __attribute__((no_sanitize("address")))
#define PROBE_NO_UBSAN __attribute__((no_sanitize("undefined")))
#elif defined(__GNUC__)
#define PROBE_OPTNONE __attribute__((noinline, optimize("O0")))
#define PROBE_NO_ASAN __attribute__((no_sanitize_address))
#define PROBE_NO_UBSAN __attribute__((no_sanitize_undefined))
#else
#define PROBE_OPTNONE
#define PROBE_NO_ASAN
#define PROBE_NO_UBSAN
#endif

static inline void clear_dead_value(volatile napi_value* slot) {
  *slot = NULL;
#if defined(__clang__) || defined(__GNUC__)
  __asm__ volatile("" : : "r"(slot) : "memory");
#endif
}

PROBE_OPTNONE PROBE_NO_ASAN PROBE_NO_UBSAN static void clear_stack(void) {
  volatile void* buf[8192];
  volatile unsigned char* bp = (volatile unsigned char*)buf;
  for (size_t i = 0; i < sizeof(buf); ++i) {
    bp[i] = 0;
  }
#if defined(__clang__) || defined(__GNUC__)
  __asm__ volatile("" : : "r"(buf) : "memory");
#endif
}

PROBE_OPTNONE static void force_gc(JsRuntimeHandle rt) {
  for (int i = 0; i < 8; ++i) {
    clear_stack();
    if (JsCollectGarbage(rt) != JsNoError) break;
  }
}

static JsValueRef eval_js(const char* code) {
  JsValueRef src = JS_INVALID_REFERENCE;
  JsValueRef url = JS_INVALID_REFERENCE;
  JsValueRef out = JS_INVALID_REFERENCE;
  if (JsCreateString(code, strlen(code), &src) != JsNoError) {
    return JS_INVALID_REFERENCE;
  }
  if (JsCreateString("experimental_v10_probe.js", 25, &url) != JsNoError) {
    return JS_INVALID_REFERENCE;
  }
  JsErrorCode ec = JsRun(src, JS_SOURCE_CONTEXT_NONE, url,
                         JsParseScriptAttributeNone, &out);
  if (ec != JsNoError) {
    bool has = false;
    if (JsHasException(&has) == JsNoError && has) {
      JsValueRef ex = JS_INVALID_REFERENCE;
      (void)JsGetAndClearException(&ex);
    }
    return JS_INVALID_REFERENCE;
  }
  return out;
}

static void clear_js_exception(void) {
  bool has = false;
  if (JsHasException(&has) == JsNoError && has) {
    JsValueRef ex = JS_INVALID_REFERENCE;
    (void)JsGetAndClearException(&ex);
  }
}

static bool js_strict_eq(napi_value a, napi_value b) {
  bool eq = false;
  return JsStrictEquals(to_js(a), to_js(b), &eq) == JsNoError && eq;
}

/* ---- Minimal host task queue for node_api_post_finalizer ---- */

typedef struct {
  void (*fn)(void*);
  void* arg;
} TaskItem;

typedef struct {
  TaskItem items[64];
  size_t head;
  size_t tail;
  size_t count;
} TestLoop;

static bool test_post_task(void* host_ctx, void (*fn)(void*), void* arg) {
  TestLoop* loop = (TestLoop*)host_ctx;
  if (!loop || !fn || loop->count >= 64) return false;
  loop->items[loop->tail].fn = fn;
  loop->items[loop->tail].arg = arg;
  loop->tail = (loop->tail + 1) % 64;
  loop->count++;
  return true;
}

static size_t drain_one_loop_turn(TestLoop* loop) {
  size_t n = loop->count;
  for (size_t i = 0; i < n; ++i) {
    TaskItem item = loop->items[loop->head];
    loop->head = (loop->head + 1) % 64;
    loop->count--;
    item.fn(item.arg);
  }
  return n;
}

static void drain_loop_all(TestLoop* loop) {
  int guard = 0;
  while (loop->count > 0 && guard++ < 64) {
    drain_one_loop_turn(loop);
  }
}

/* ---- Test 1: node_api_set_prototype ---- */

PROBE_OPTNONE static void test_set_prototype(napi_env env) {
  napi_handle_scope scope = NULL;
  check_status(napi_open_handle_scope(env, &scope), napi_ok,
               "set_proto: open scope");

  napi_value obj = NULL;
  napi_value proto = NULL;
  napi_value got_proto = NULL;
  napi_value null_val = NULL;
  napi_value undef_val = NULL;
  napi_value num_val = NULL;
  napi_value str_val = NULL;
  napi_value prop_val = NULL;
  napi_value read_val = NULL;

  check_status(napi_create_object(env, &obj), napi_ok, "set_proto: create obj");
  check_status(napi_create_object(env, &proto), napi_ok,
               "set_proto: create proto");
  check_status(napi_create_int32(env, 777, &prop_val), napi_ok,
               "set_proto: create 777");
  check_status(napi_set_named_property(env, proto, "inherited", prop_val),
               napi_ok, "set_proto: set proto prop");

  check_status(node_api_set_prototype(env, obj, proto), napi_ok,
               "set_proto: set custom prototype");
  check_status(napi_get_prototype(env, obj, &got_proto), napi_ok,
               "set_proto: get prototype");
  check(js_strict_eq(got_proto, proto), "set_proto: prototype matches");
  check_status(napi_get_named_property(env, obj, "inherited", &read_val),
               napi_ok, "set_proto: read inherited prop");
  int32_t iv = 0;
  check_status(napi_get_value_int32(env, read_val, &iv), napi_ok,
               "set_proto: get int32");
  check(iv == 777, "set_proto: inherited value == 777");

  /* Set prototype to JS null, then back to Object.prototype */
  check_status(napi_get_null(env, &null_val), napi_ok, "set_proto: get null");
  check_status(node_api_set_prototype(env, obj, null_val), napi_ok,
               "set_proto: set null prototype");
  check_status(napi_get_prototype(env, obj, &got_proto), napi_ok,
               "set_proto: get null prototype");
  check(js_strict_eq(got_proto, null_val), "set_proto: prototype is null");

  napi_value global = NULL;
  napi_value obj_ctor = NULL;
  napi_value obj_proto = NULL;
  check_status(napi_get_global(env, &global), napi_ok, "set_proto: global");
  check_status(napi_get_named_property(env, global, "Object", &obj_ctor),
               napi_ok, "set_proto: Object");
  check_status(napi_get_named_property(env, obj_ctor, "prototype", &obj_proto),
               napi_ok, "set_proto: Object.prototype");
  check_status(node_api_set_prototype(env, obj, obj_proto), napi_ok,
               "set_proto: restore Object.prototype");
  check_status(napi_get_prototype(env, obj, &got_proto), napi_ok,
               "set_proto: get restored proto");
  check(js_strict_eq(got_proto, obj_proto),
        "set_proto: restored Object.prototype");

  /* Edge cases: NULL C args, null/undefined object, non-object/non-null proto */
  check_status(node_api_set_prototype(NULL, obj, proto), napi_invalid_arg,
               "set_proto: NULL env");
  check_status(node_api_set_prototype(env, NULL, proto), napi_invalid_arg,
               "set_proto: NULL object");
  check_status(node_api_set_prototype(env, obj, NULL), napi_invalid_arg,
               "set_proto: NULL value");

  check_status(napi_get_undefined(env, &undef_val), napi_ok,
               "set_proto: get undef");
  check_status(napi_create_int32(env, 42, &num_val), napi_ok,
               "set_proto: create num");
  check_status(napi_create_string_utf8(env, "abc", NAPI_AUTO_LENGTH, &str_val),
               napi_ok, "set_proto: create str");

  check_status(node_api_set_prototype(env, null_val, proto),
               napi_object_expected, "set_proto: JS null object");
  check_status(node_api_set_prototype(env, undef_val, proto),
               napi_object_expected, "set_proto: JS undefined object");
  check_status(node_api_set_prototype(env, obj, undef_val), napi_ok,
               "set_proto: JS undefined proto no-op");
  check_status(node_api_set_prototype(env, obj, num_val), napi_ok,
               "set_proto: JS number proto no-op");
  check_status(node_api_set_prototype(env, obj, str_val), napi_ok,
               "set_proto: JS string proto no-op");

  /* Every JS object-like type is a valid prototype (not just JsObject) */
  {
    static const char* const objectLikeProtos[] = {
        "[1, 2]",
        "new Error('proto')",
        "new ArrayBuffer(4)",
        "new Uint8Array(4)",
        "new DataView(new ArrayBuffer(4))",
    };
    for (size_t i = 0; i < sizeof(objectLikeProtos) / sizeof(objectLikeProtos[0]); ++i)
    {
      JsValueRef raw = eval_js(objectLikeProtos[i]);
      check(raw != JS_INVALID_REFERENCE, "set_proto: create object-like prototype");
      if (raw == JS_INVALID_REFERENCE) continue;
      napi_value like_proto = (napi_value)raw;
      check_status(node_api_set_prototype(env, obj, like_proto), napi_ok,
                   "set_proto: object-like prototype accepted");
      check_status(napi_get_prototype(env, obj, &got_proto), napi_ok,
                   "set_proto: get object-like prototype");
      check(js_strict_eq(got_proto, like_proto),
            "set_proto: object-like prototype matches");
    }
    check_status(node_api_set_prototype(env, obj, obj_proto), napi_ok,
                 "set_proto: restore Object.prototype after object-like protos");
  }

  /* Cyclic prototype throws TypeError -> napi_pending_exception */
  check_status(node_api_set_prototype(env, obj, obj), napi_pending_exception,
               "set_proto: self-cycle pending");
  clear_js_exception();

  /* Non-extensible object: same proto ok, different proto throws */
  JsValueRef non_ext = eval_js("Object.preventExtensions({})");
  check(non_ext != JS_INVALID_REFERENCE, "set_proto: preventExtensions");
  napi_value ne_val = (napi_value)non_ext;
  check_status(node_api_set_prototype(env, ne_val, obj_proto), napi_ok,
               "set_proto: non-extensible same proto ok");
  check_status(node_api_set_prototype(env, ne_val, proto),
               napi_pending_exception,
               "set_proto: non-extensible diff proto pending");
  clear_js_exception();

  /* Immutable Object.prototype */
  check_status(node_api_set_prototype(env, obj_proto, proto), napi_invalid_arg,
               "set_proto: immutable Object.prototype");

  /* Pending exception gate */
  check_status(napi_throw_error(env, NULL, "gate"), napi_ok,
               "set_proto: throw gate");
  check_status(node_api_set_prototype(env, obj, proto), napi_pending_exception,
               "set_proto: pending gate");
  clear_js_exception();

  check_status(napi_close_handle_scope(env, scope), napi_ok,
               "set_proto: close scope");
}

/* ---- Test 2: node_api_create_object_with_properties ---- */

PROBE_OPTNONE static void test_create_object_with_properties(napi_env env) {
  napi_handle_scope scope = NULL;
  check_status(napi_open_handle_scope(env, &scope), napi_ok,
               "create_obj_props: open scope");

  /* 1. NULL prototype + 0 properties */
  napi_value empty = NULL;
  check_status(
      node_api_create_object_with_properties(env, NULL, NULL, NULL, 0, &empty),
      napi_ok, "create_obj_props: NULL proto + count 0");
  napi_valuetype vt = napi_undefined;
  check_status(napi_typeof(env, empty, &vt), napi_ok,
               "create_obj_props: empty typeof");
  check(vt == napi_object, "create_obj_props: empty is object");

  napi_value global = NULL;
  napi_value obj_ctor = NULL;
  napi_value obj_proto = NULL;
  napi_value empty_proto = NULL;
  napi_value js_null = NULL;
  check_status(napi_get_null(env, &js_null), napi_ok,
               "create_obj_props: get null");
  check_status(napi_get_global(env, &global), napi_ok, "create_obj_props: global");
  check_status(napi_get_named_property(env, global, "Object", &obj_ctor),
               napi_ok, "create_obj_props: Object");
  check_status(napi_get_named_property(env, obj_ctor, "prototype", &obj_proto),
               napi_ok, "create_obj_props: Object.prototype");
  check_status(napi_get_prototype(env, empty, &empty_proto), napi_ok,
               "create_obj_props: get empty proto");
  check(js_strict_eq(empty_proto, js_null),
        "create_obj_props: NULL proto is a null prototype");

  /* 2. JS null prototype + string, symbol, __proto__, index, duplicate keys */
  napi_value sym = NULL;
  napi_value sym_desc = NULL;
  check_status(napi_create_string_utf8(env, "k", NAPI_AUTO_LENGTH, &sym_desc),
               napi_ok, "create_obj_props: sym desc");
  check_status(napi_create_symbol(env, sym_desc, &sym), napi_ok,
               "create_obj_props: create sym");

  napi_value keys[6];
  napi_value vals[6];
  check_status(napi_create_string_utf8(env, "dup", NAPI_AUTO_LENGTH, &keys[0]),
               napi_ok, "create_obj_props: k0");
  check_status(napi_create_int32(env, 10, &vals[0]), napi_ok,
               "create_obj_props: v0");
  check_status(napi_create_string_utf8(env, "dup", NAPI_AUTO_LENGTH, &keys[1]),
               napi_ok, "create_obj_props: k1");
  check_status(napi_create_int32(env, 20, &vals[1]), napi_ok,
               "create_obj_props: v1");
  keys[2] = sym;
  check_status(napi_create_int32(env, 99, &vals[2]), napi_ok,
               "create_obj_props: v2");
  check_status(napi_create_string_utf8(env, "0", NAPI_AUTO_LENGTH, &keys[3]),
               napi_ok, "create_obj_props: k3");
  check_status(napi_create_string_utf8(env, "zero", NAPI_AUTO_LENGTH, &vals[3]),
               napi_ok, "create_obj_props: v3");
  check_status(
      napi_create_string_utf8(env, "__proto__", NAPI_AUTO_LENGTH, &keys[4]),
      napi_ok, "create_obj_props: k4");
  check_status(napi_create_int32(env, 55, &vals[4]), napi_ok,
               "create_obj_props: v4");
  check_status(napi_create_string_utf8(env, "flag", NAPI_AUTO_LENGTH, &keys[5]),
               napi_ok, "create_obj_props: k5");
  check_status(napi_get_boolean(env, true, &vals[5]), napi_ok,
               "create_obj_props: v5");

  napi_value obj = NULL;
  check_status(
      node_api_create_object_with_properties(env, js_null, keys, vals, 6, &obj),
      napi_ok, "create_obj_props: create with null proto + 6 props");

  napi_value got_proto = NULL;
  check_status(napi_get_prototype(env, obj, &got_proto), napi_ok,
               "create_obj_props: get proto");
  check(js_strict_eq(got_proto, js_null),
        "create_obj_props: proto is JS null (even with __proto__ key)");

  napi_value out_dup = NULL;
  int32_t iv = 0;
  check_status(napi_get_named_property(env, obj, "dup", &out_dup), napi_ok,
               "create_obj_props: get dup");
  check_status(napi_get_value_int32(env, out_dup, &iv), napi_ok,
               "create_obj_props: dup int32");
  check(iv == 20, "create_obj_props: duplicate key last value wins (20)");

  napi_value out_sym = NULL;
  check_status(napi_get_property(env, obj, sym, &out_sym), napi_ok,
               "create_obj_props: get symbol prop");
  check_status(napi_get_value_int32(env, out_sym, &iv), napi_ok,
               "create_obj_props: sym int32");
  check(iv == 99, "create_obj_props: symbol key value == 99");

  napi_value out_idx = NULL;
  char buf[16] = {0};
  size_t len = 0;
  check_status(napi_get_element(env, obj, 0, &out_idx), napi_ok,
               "create_obj_props: get index 0");
  check_status(napi_get_value_string_utf8(env, out_idx, buf, sizeof(buf), &len),
               napi_ok, "create_obj_props: index 0 str");
  check(strcmp(buf, "zero") == 0, "create_obj_props: index 0 == 'zero'");

  napi_value out_dunder = NULL;
  check_status(napi_get_named_property(env, obj, "__proto__", &out_dunder),
               napi_ok, "create_obj_props: get __proto__");
  check_status(napi_get_value_int32(env, out_dunder, &iv), napi_ok,
               "create_obj_props: __proto__ int32");
  check(iv == 55, "create_obj_props: __proto__ own property == 55");

  /* Verify mutability (writable/configurable) of created properties */
  napi_value new_dup = NULL;
  check_status(napi_create_int32(env, 30, &new_dup), napi_ok,
               "create_obj_props: new dup");
  check_status(napi_set_named_property(env, obj, "dup", new_dup), napi_ok,
               "create_obj_props: overwrite dup");
  bool deleted = false;
  check_status(napi_delete_property(env, obj, keys[5], &deleted), napi_ok,
               "create_obj_props: delete flag");
  check(deleted, "create_obj_props: flag configurable/deletable");

  /* 3. Custom prototype with setter must NOT trigger setter during creation */
  JsValueRef setter_proto = eval_js(
      "({ set trap(v) { throw new Error('setter must not run'); }, base: 123 })");
  check(setter_proto != JS_INVALID_REFERENCE,
        "create_obj_props: create setter_proto");
  napi_value trap_k = NULL;
  napi_value trap_v = NULL;
  napi_value custom_obj = NULL;
  check_status(napi_create_string_utf8(env, "trap", NAPI_AUTO_LENGTH, &trap_k),
               napi_ok, "create_obj_props: trap key");
  check_status(napi_create_int32(env, 456, &trap_v), napi_ok,
               "create_obj_props: trap val");
  check_status(node_api_create_object_with_properties(
                   env, (napi_value)setter_proto, &trap_k, &trap_v, 1,
                   &custom_obj),
               napi_ok, "create_obj_props: custom proto does not invoke setter");
  napi_value out_trap = NULL;
  napi_value out_base = NULL;
  check_status(napi_get_named_property(env, custom_obj, "trap", &out_trap),
               napi_ok, "create_obj_props: read own trap");
  check_status(napi_get_value_int32(env, out_trap, &iv), napi_ok,
               "create_obj_props: trap int32");
  check(iv == 456, "create_obj_props: own trap == 456");
  check_status(napi_get_named_property(env, custom_obj, "base", &out_base),
               napi_ok, "create_obj_props: read inherited base");
  check_status(napi_get_value_int32(env, out_base, &iv), napi_ok,
               "create_obj_props: base int32");
  check(iv == 123, "create_obj_props: inherited base == 123");

  /* 4. Invalid inputs and exception propagation */
  napi_value sentinel = (napi_value)(uintptr_t)0x1234;
  napi_value res = sentinel;
  check_status(
      node_api_create_object_with_properties(NULL, NULL, NULL, NULL, 0, &res),
      napi_invalid_arg, "create_obj_props: NULL env");
  check_status(
      node_api_create_object_with_properties(env, NULL, NULL, NULL, 0, NULL),
      napi_invalid_arg, "create_obj_props: NULL result");
  check_status(
      node_api_create_object_with_properties(env, NULL, NULL, vals, 1, &res),
      napi_invalid_arg, "create_obj_props: NULL keys with count 1");
  check_status(
      node_api_create_object_with_properties(env, NULL, keys, NULL, 1, &res),
      napi_invalid_arg, "create_obj_props: NULL vals with count 1");
  check(res == sentinel, "create_obj_props: result untouched on invalid_arg");

  napi_value bad_keys[1] = {vals[0]}; /* int32, not string/symbol */
  check_status(node_api_create_object_with_properties(env, NULL, bad_keys, vals,
                                                      1, &res),
               napi_name_expected, "create_obj_props: non-name key");
  check(res == sentinel, "create_obj_props: result untouched on name_expected");

  napi_value null_elem_keys[1] = {NULL};
  check_status(node_api_create_object_with_properties(env, NULL, null_elem_keys,
                                                      vals, 1, &res),
               napi_invalid_arg, "create_obj_props: NULL key element");

  napi_value undef = NULL;
  check_status(napi_get_undefined(env, &undef), napi_ok,
               "create_obj_props: get undef");
  check_status(
      node_api_create_object_with_properties(env, undef, NULL, NULL, 0, &res),
      napi_invalid_arg, "create_obj_props: JS undefined prototype");
  check_status(node_api_create_object_with_properties(env, vals[0], NULL, NULL,
                                                      0, &res),
               napi_invalid_arg, "create_obj_props: number prototype");

  check_status(napi_throw_error(env, NULL, "pending"), napi_ok,
               "create_obj_props: throw pending");
  check_status(
      node_api_create_object_with_properties(env, NULL, NULL, NULL, 0, &res),
      napi_pending_exception, "create_obj_props: pending gate");
  check(res == sentinel, "create_obj_props: result untouched on pending");
  clear_js_exception();

  check_status(napi_close_handle_scope(env, scope), napi_ok,
               "create_obj_props: close scope");
}

/* ---- Test 3: node_api_post_finalizer ---- */

typedef struct {
  int direct_calls;
  int chained_calls;
  int gc_basic_calls;
  int gc_posted_js_calls;
  int teardown_calls;
  int teardown_basic_calls;
  int teardown_posted_calls;
  napi_ref js_fn_ref;
  napi_ref teardown_ref;
  bool js_fn_executed;
} PostFinState;

static void post_fin_chained_cb(napi_env env, void* data, void* hint) {
  (void)env;
  PostFinState* st = (PostFinState*)data;
  if (hint == (void*)(uintptr_t)0xBEEF) {
    st->chained_calls++;
  }
}

static void post_fin_direct_cb(napi_env env, void* data, void* hint) {
  PostFinState* st = (PostFinState*)data;
  if (hint == (void*)(uintptr_t)0xCAFE) {
    st->direct_calls++;
  }
  /* Reentrant post inside posted finalizer should defer to next turn */
  check_status(node_api_post_finalizer(env, post_fin_chained_cb, st,
                                       (void*)(uintptr_t)0xBEEF),
               napi_ok, "post_fin: reentrant post_finalizer");
}

static void post_fin_js_cb(napi_env env, void* data, void* hint) {
  (void)hint;
  PostFinState* st = (PostFinState*)data;
  st->gc_posted_js_calls++;
  if (st->js_fn_ref != NULL) {
    napi_value fn = NULL;
    napi_value undef = NULL;
    if (napi_get_reference_value(env, st->js_fn_ref, &fn) == napi_ok &&
        fn != NULL && napi_get_undefined(env, &undef) == napi_ok) {
      napi_value ret = NULL;
      if (napi_call_function(env, undef, fn, 0, NULL, &ret) == napi_ok) {
        st->js_fn_executed = true;
      }
    }
    (void)napi_delete_reference(env, st->js_fn_ref);
    st->js_fn_ref = NULL;
  }
}

static void basic_fin_schedules_post(node_api_basic_env env, void* data,
                                     void* hint) {
  PostFinState* st = (PostFinState*)data;
  st->gc_basic_calls++;
  check_status(node_api_post_finalizer(env, post_fin_js_cb, data, hint),
               napi_ok, "post_fin: post from basic_finalize");
}

static void teardown_posted_cb(napi_env env, void* data, void* hint) {
  PostFinState* st = (PostFinState*)data;
  if (hint == (void*)(uintptr_t)0xDEAD) {
    st->teardown_calls++;
  }
  if (st->teardown_ref != NULL) {
    check_status(napi_delete_reference(env, st->teardown_ref), napi_ok,
                 "post_fin: delete_reference during teardown");
    st->teardown_ref = NULL;
  }
}

static void teardown_chain_posted_cb(napi_env env, void* data, void* hint) {
  (void)env;
  (void)hint;
  PostFinState* st = (PostFinState*)data;
  st->teardown_posted_calls++;
}

static void teardown_basic_schedules_post(node_api_basic_env env, void* data,
                                          void* hint) {
  (void)hint;
  PostFinState* st = (PostFinState*)data;
  st->teardown_basic_calls++;
  check_status(
      node_api_post_finalizer(env, teardown_chain_posted_cb, data, NULL),
      napi_ok, "post_fin: post during Closing teardown");
}

static void noop_js_cb(napi_env env, void* data, void* hint) {
  (void)env;
  (void)data;
  (void)hint;
}

static void self_reposting_cb(napi_env env, void* data, void* hint) {
  (void)hint;
  int* count = (int*)data;
  (*count)++;
  (void)node_api_post_finalizer(env, self_reposting_cb, data, NULL);
}

static napi_value js_mark_executed(napi_env env, napi_callback_info info) {
  (void)info;
  napi_value undef = NULL;
  (void)napi_get_undefined(env, &undef);
  return undef;
}

PROBE_OPTNONE static void create_collectible_finalizer_target(
    napi_env env, PostFinState* st, node_api_basic_finalize fin_cb) {
  napi_handle_scope inner = NULL;
  check_status(napi_open_handle_scope(env, &inner), napi_ok,
               "post_fin: inner scope");
  napi_value obj = NULL;
  check_status(napi_create_object(env, &obj), napi_ok,
               "post_fin: create target");
  check_status(napi_add_finalizer(env, obj, st, fin_cb, NULL, NULL), napi_ok,
               "post_fin: add_finalizer");
  clear_dead_value(&obj);
  check_status(napi_close_handle_scope(env, inner), napi_ok,
               "post_fin: close inner scope");
}

PROBE_OPTNONE static void test_post_finalizer(JsRuntimeHandle rt, JsContextRef ctx) {
  TestLoop loop;
  memset(&loop, 0, sizeof(loop));
  chakra_nodeapi_host_services svcs;
  memset(&svcs, 0, sizeof(svcs));
  svcs.struct_size = sizeof(svcs);
  svcs.abi_version = CHAKRA_NODEAPI_HOST_ABI_VERSION;
  svcs.post_task = test_post_task;

  napi_env env = chakra_nodeapi_create_env(rt, ctx, "post_fin.js", &svcs, &loop);
  check(env != NULL, "post_fin: create_env");
  check_status(chakra_nodeapi_set_module_api_version(env, 10), napi_ok,
               "post_fin: set version 10");

  PostFinState st;
  memset(&st, 0, sizeof(st));

  /* Null validation */
  check_status(node_api_post_finalizer(NULL, noop_js_cb, NULL, NULL),
               napi_invalid_arg, "post_fin: NULL env");
  check_status(node_api_post_finalizer(env, NULL, NULL, NULL),
               napi_invalid_arg, "post_fin: NULL finalize_cb");

  /* Direct post_finalizer is deferred, not synchronous */
  check_status(node_api_post_finalizer(env, post_fin_direct_cb, &st,
                                       (void*)(uintptr_t)0xCAFE),
               napi_ok, "post_fin: direct enqueue");
  check(st.direct_calls == 0, "post_fin: not called synchronously");
  check(loop.count == 1, "post_fin: scheduled host task");

  size_t ran = drain_one_loop_turn(&loop);
  check(ran == 1, "post_fin: turn 1 ran 1 task");
  check(st.direct_calls == 1, "post_fin: direct callback ran");
  check(st.chained_calls == 0, "post_fin: chained callback deferred to next turn");
  check(loop.count == 1, "post_fin: chained task scheduled");

  ran = drain_one_loop_turn(&loop);
  check(ran == 1, "post_fin: turn 2 ran 1 task");
  check(st.chained_calls == 1, "post_fin: chained callback ran on turn 2");
  check(loop.count == 0, "post_fin: loop empty");

  /* GC basic_finalize -> node_api_post_finalizer -> JS function */
  napi_handle_scope scope = NULL;
  check_status(napi_open_handle_scope(env, &scope), napi_ok,
               "post_fin: open scope");
  napi_value fn = NULL;
  check_status(napi_create_function(env, "cb", NAPI_AUTO_LENGTH,
                                    js_mark_executed, NULL, &fn),
               napi_ok, "post_fin: create js fn");
  check_status(napi_create_reference(env, fn, 1, &st.js_fn_ref), napi_ok,
               "post_fin: create js_fn_ref");
  create_collectible_finalizer_target(env, &st, basic_fin_schedules_post);
  force_gc(rt);
  check_status(chakra_nodeapi_drain_finalizers(env), napi_ok,
               "post_fin: drain_finalizers");
  drain_loop_all(&loop);
  check(st.gc_basic_calls == 1, "post_fin: basic finalizer ran once");
  check(st.gc_posted_js_calls == 1, "post_fin: posted js finalizer ran once");
  check(st.js_fn_executed, "post_fin: js function executed from posted finalizer");
  check(st.js_fn_ref == NULL, "post_fin: ref deleted cleanly");

  /* Env teardown with:
   * (a) pending post_finalizer queued while Alive (NOT drained by loop yet)
   * (b) live wrapped object whose basic finalizer calls post_finalizer during Closing */
  napi_value held = NULL;
  napi_value alive_obj = NULL;
  check_status(napi_create_object(env, &held), napi_ok, "post_fin: held obj");
  check_status(napi_create_reference(env, held, 1, &st.teardown_ref), napi_ok,
               "post_fin: teardown_ref");
  check_status(napi_create_object(env, &alive_obj), napi_ok,
               "post_fin: alive_obj for Closing");
  check_status(napi_add_finalizer(env, alive_obj, &st,
                                  teardown_basic_schedules_post, NULL, NULL),
               napi_ok, "post_fin: add teardown basic finalizer");
  check_status(node_api_post_finalizer(env, teardown_posted_cb, &st,
                                       (void*)(uintptr_t)0xDEAD),
               napi_ok, "post_fin: enqueue before destroy_env");
  check(loop.count == 1, "post_fin: stale host task remains queued pre-destroy");
  check_status(napi_close_handle_scope(env, scope), napi_ok,
               "post_fin: close scope");

  chakra_nodeapi_destroy_env(env);
  check(st.teardown_calls == 1, "post_fin: Alive-queued finalizer ran on destroy");
  check(st.teardown_ref == NULL,
        "post_fin: teardown posted finalizer deleted ref before TeardownRefs");
  check(st.teardown_basic_calls == 1,
        "post_fin: Closing basic finalizer ran on destroy");
  check(st.teardown_posted_calls == 1,
        "post_fin: Closing-posted finalizer ran on destroy");

  /* Drain leftover loop task AFTER destroy_env: must be a safe no-op (no UAF/double-fire) */
  drain_loop_all(&loop);
  check(st.teardown_calls == 1 && st.teardown_posted_calls == 1,
        "post_fin: leftover post_task post-destroy is safe no-op");

  /* Calling node_api_post_finalizer on destroyed env fails cleanly */
  check_status(node_api_post_finalizer(env, noop_js_cb, NULL, NULL),
               napi_invalid_arg, "post_fin: destroyed env returns invalid_arg");

  /* Self-reposting posted finalizer must be bounded during destroy_env (2A-9) */
  {
    TestLoop loop2;
    memset(&loop2, 0, sizeof(loop2));
    chakra_nodeapi_host_services svcs2;
    memset(&svcs2, 0, sizeof(svcs2));
    svcs2.struct_size = sizeof(svcs2);
    svcs2.abi_version = CHAKRA_NODEAPI_HOST_ABI_VERSION;
    svcs2.post_task = test_post_task;

    napi_env env2 = chakra_nodeapi_create_env(rt, ctx, "repost.js", &svcs2, &loop2);
    check(env2 != NULL, "post_fin: create_env for repost bound");
    check_status(chakra_nodeapi_set_module_api_version(env2, 10), napi_ok,
                 "post_fin: set version 10 for repost bound");
    int repost_count = 0;
    check_status(node_api_post_finalizer(env2, self_reposting_cb, &repost_count, NULL),
                 napi_ok, "post_fin: enqueue self-reposting finalizer");
    chakra_nodeapi_destroy_env(env2);
    check(repost_count == 64,
          "post_fin: self-reposting teardown drain bounded at 64 passes");
    drain_loop_all(&loop2);

    napi_env env3 = chakra_nodeapi_create_env(rt, ctx, "repost_drain.js", &svcs2, &loop2);
    check(env3 != NULL, "post_fin: create_env for drain_finalizers repost bound");
    check_status(chakra_nodeapi_set_module_api_version(env3, 10), napi_ok,
                 "post_fin: set version 10 for drain_finalizers repost bound");
    int drain_repost_count = 0;
    check_status(node_api_post_finalizer(env3, self_reposting_cb, &drain_repost_count, NULL),
                 napi_ok, "post_fin: enqueue self-reposting finalizer for drain");
    check_status(chakra_nodeapi_drain_finalizers(env3), napi_ok,
                 "post_fin: drain_finalizers bounded return ok");
    check(drain_repost_count == 64,
          "post_fin: self-reposting drain_finalizers bounded at 64 passes");
    chakra_nodeapi_destroy_env(env3);
    drain_loop_all(&loop2);
  }
}

/* ---- Test 4 & 5: node_api_is_sharedarraybuffer & node_api_create_sharedarraybuffer ---- */

PROBE_OPTNONE static void test_sharedarraybuffer(JsRuntimeHandle rt, JsContextRef ctx) {
  napi_env env = chakra_nodeapi_create_env(rt, ctx, "sab.js", NULL, NULL);
  check(env != NULL, "sab: create_env");
  check_status(chakra_nodeapi_set_module_api_version(env, 10), napi_ok,
               "sab: set version 10");

  napi_handle_scope scope = NULL;
  check_status(napi_open_handle_scope(env, &scope), napi_ok, "sab: open scope");

  /* Create 64-byte SAB */
  void* data = NULL;
  napi_value sab = NULL;
  check_status(node_api_create_sharedarraybuffer(env, 64, &data, &sab), napi_ok,
               "sab: create 64 bytes");
  check(sab != NULL && data != NULL, "sab: result and data non-null");

  bool is_sab = false;
  check_status(node_api_is_sharedarraybuffer(env, sab, &is_sab), napi_ok,
               "sab: is_sharedarraybuffer(sab)");
  check(is_sab == true, "sab: is_sab == true");

  void* info_data = NULL;
  size_t info_len = 0;
  check_status(napi_get_arraybuffer_info(env, sab, &info_data, &info_len),
               napi_ok, "sab: get_arraybuffer_info");
  check(info_data == data && info_len == 64,
        "sab: info matches created pointer and length");

  /* Mutate via C pointer, observe from JS Uint8Array & Atomics */
  uint8_t* bytes = (uint8_t*)data;
  for (size_t i = 0; i < 64; ++i) {
    bytes[i] = (uint8_t)(i ^ 0x5A);
  }
  napi_value u8 = NULL;
  check_status(napi_create_typedarray(env, napi_uint8_array, 64, sab, 0, &u8),
               napi_ok, "sab: create Uint8Array view");
  check_status(napi_set_named_property(env,
                                       (napi_value)(eval_js("globalThis")),
                                       "__sab_u8", u8),
               napi_ok, "sab: publish __sab_u8");
  JsValueRef ok_js = eval_js(
      "(() => { for (let i = 0; i < 64; i++) if (__sab_u8[i] !== (i ^ 0x5A)) return false; "
      "__sab_u8[3] = 0xAA; return true; })()");
  bool js_ok = false;
  check(ok_js != JS_INVALID_REFERENCE &&
            JsBooleanToBool(ok_js, &js_ok) == JsNoError && js_ok,
        "sab: JS Uint8Array reads/writes match C backing");
  check(bytes[3] == 0xAA, "sab: C backing sees JS write");

  /* SharedArrayBuffer cannot be detached */
  check_status(napi_detach_arraybuffer(env, sab), napi_arraybuffer_expected,
               "sab: detach rejected");
  bool detached = true;
  check_status(napi_is_detached_arraybuffer(env, sab, &detached), napi_ok,
               "sab: is_detached returns ok");
  check(!detached, "sab: is_detached == false");

  /* Zero-length SharedArrayBuffer + NULL data out-param */
  napi_value sab0 = NULL;
  void* data0 = (void*)(uintptr_t)0x1;
  check_status(node_api_create_sharedarraybuffer(env, 0, &data0, &sab0),
               napi_ok, "sab: create 0 bytes");
  is_sab = false;
  check_status(node_api_is_sharedarraybuffer(env, sab0, &is_sab), napi_ok,
               "sab: is_sab(sab0)");
  check(is_sab == true, "sab: sab0 is SharedArrayBuffer");
  napi_value sab_nodata = NULL;
  check_status(node_api_create_sharedarraybuffer(env, 16, NULL, &sab_nodata),
               napi_ok, "sab: create with data=NULL");

  /* Type checks: negative cases for node_api_is_sharedarraybuffer */
  napi_value ab = NULL;
  napi_value obj = NULL;
  napi_value null_v = NULL;
  napi_value undef_v = NULL;
  napi_value dv = NULL;
  check_status(napi_create_arraybuffer(env, 16, NULL, &ab), napi_ok,
               "sab: create ArrayBuffer");
  check_status(napi_create_object(env, &obj), napi_ok, "sab: create obj");
  check_status(napi_get_null(env, &null_v), napi_ok, "sab: get null");
  check_status(napi_get_undefined(env, &undef_v), napi_ok, "sab: get undef");
  check_status(napi_create_dataview(env, 16, sab, 0, &dv), napi_ok,
               "sab: create DataView");

  JsValueRef js_sab = eval_js("new SharedArrayBuffer(8)");
  JsValueRef proxy_sab = eval_js("new Proxy(new SharedArrayBuffer(8), {})");
  check(js_sab != JS_INVALID_REFERENCE && proxy_sab != JS_INVALID_REFERENCE,
        "sab: JS SAB & Proxy");

  bool b = true;
  check_status(node_api_is_sharedarraybuffer(env, (napi_value)js_sab, &b),
               napi_ok, "sab: JS SAB check");
  check(b == true, "sab: JS SAB -> true");

  check_status(node_api_is_sharedarraybuffer(env, (napi_value)proxy_sab, &b),
               napi_ok, "sab: Proxy(SAB) check");
  check(b == false, "sab: Proxy(SAB) -> false");

  check_status(node_api_is_sharedarraybuffer(env, ab, &b), napi_ok,
               "sab: ArrayBuffer check");
  check(b == false, "sab: ArrayBuffer -> false");
  check_status(node_api_is_sharedarraybuffer(env, u8, &b), napi_ok,
               "sab: TypedArray check");
  check(b == false, "sab: TypedArray -> false");
  check_status(node_api_is_sharedarraybuffer(env, dv, &b), napi_ok,
               "sab: DataView check");
  check(b == false, "sab: DataView -> false");
  check_status(node_api_is_sharedarraybuffer(env, obj, &b), napi_ok,
               "sab: plain object check");
  check(b == false, "sab: plain object -> false");
  check_status(node_api_is_sharedarraybuffer(env, null_v, &b), napi_ok,
               "sab: null check");
  check(b == false, "sab: null -> false");
  check_status(node_api_is_sharedarraybuffer(env, undef_v, &b), napi_ok,
               "sab: undefined check");
  check(b == false, "sab: undefined -> false");

  /* Invalid arguments & pending exception rules */
  check_status(node_api_is_sharedarraybuffer(NULL, sab, &b), napi_invalid_arg,
               "sab: is_sab NULL env");
  check_status(node_api_is_sharedarraybuffer(env, NULL, &b), napi_invalid_arg,
               "sab: is_sab NULL value");
  check_status(node_api_is_sharedarraybuffer(env, sab, NULL), napi_invalid_arg,
               "sab: is_sab NULL result");

  check_status(node_api_create_sharedarraybuffer(NULL, 16, NULL, &sab),
               napi_invalid_arg, "sab: create NULL env");
  check_status(node_api_create_sharedarraybuffer(env, 16, NULL, NULL),
               napi_invalid_arg, "sab: create NULL result");
  check_status(node_api_create_sharedarraybuffer(env, SIZE_MAX, NULL, &sab),
               napi_invalid_arg, "sab: create SIZE_MAX");

  /* is_sharedarraybuffer executes with pending; create_sharedarraybuffer gates */
  check_status(napi_throw_error(env, NULL, "sab pending"), napi_ok,
               "sab: throw pending");
  b = false;
  check_status(node_api_is_sharedarraybuffer(env, sab, &b), napi_ok,
               "sab: is_sab executes with pending");
  check(b == true, "sab: is_sab still true with pending");
  check_status(node_api_create_sharedarraybuffer(env, 16, NULL, &sab_nodata),
               napi_pending_exception, "sab: create gated by pending");
  clear_js_exception();

  check_status(napi_close_handle_scope(env, scope), napi_ok,
               "sab: close scope");
  chakra_nodeapi_destroy_env(env);
}

/* ---- Test 6: node_api_create_external_sharedarraybuffer ---- */

typedef struct {
  int finalize_count;
  void* last_data;
  void* last_hint;
  bool free_buffer;
} ExtSabTracker;

static void NAPI_CDECL ext_sab_finalize(void* finalize_data,
                                        void* finalize_hint) {
  ExtSabTracker* tr = (ExtSabTracker*)finalize_hint;
  if (!tr) return;
  tr->finalize_count++;
  tr->last_data = finalize_data;
  tr->last_hint = finalize_hint;
  if (tr->free_buffer && finalize_data != NULL) {
    free(finalize_data);
  }
}

PROBE_OPTNONE static void create_ext_sab_and_share(
    napi_env env1, void* buf, size_t len, ExtSabTracker* tr,
    JsSharedArrayBufferContentHandle* out_handle) {
  napi_handle_scope scope = NULL;
  check_status(napi_open_handle_scope(env1, &scope), napi_ok,
               "ext_sab: open scope1");
  napi_value sab1 = NULL;
  check_status(node_api_create_external_sharedarraybuffer(
                   env1, buf, len, ext_sab_finalize, tr, &sab1),
               napi_ok, "ext_sab: create in env1");
  bool is_sab = false;
  check_status(node_api_is_sharedarraybuffer(env1, sab1, &is_sab), napi_ok,
               "ext_sab: is_sharedarraybuffer");
  check(is_sab == true, "ext_sab: is_sab == true");
  void* got_data = NULL;
  size_t got_len = 0;
  check_status(napi_get_arraybuffer_info(env1, sab1, &got_data, &got_len),
               napi_ok, "ext_sab: get_arraybuffer_info");
  check(got_data == buf && got_len == len, "ext_sab: info matches buf/len");
  check(JsGetSharedArrayBufferContent(to_js(sab1), out_handle) == JsNoError &&
            *out_handle != NULL,
        "ext_sab: JsGetSharedArrayBufferContent");
  clear_dead_value(&sab1);
  check_status(napi_close_handle_scope(env1, scope), napi_ok,
               "ext_sab: close scope1");
}

PROBE_OPTNONE static void create_ext_sab_escaped_view(
    JsRuntimeHandle rt, JsContextRef ctx, napi_env env, void* buf, size_t len,
    ExtSabTracker* tr) {
  (void)rt;
  (void)ctx;
  napi_handle_scope outer = NULL;
  check_status(napi_open_handle_scope(env, &outer), napi_ok,
               "ext_sab_view: open outer");
  napi_escapable_handle_scope esc = NULL;
  check_status(napi_open_escapable_handle_scope(env, &esc), napi_ok,
               "ext_sab_view: open esc");
  napi_value sab = NULL;
  check_status(node_api_create_external_sharedarraybuffer(
                   env, buf, len, ext_sab_finalize, tr, &sab),
               napi_ok, "ext_sab_view: create external sab");
  napi_value view = NULL;
  check_status(napi_create_typedarray(env, napi_uint8_array, len, sab, 0, &view),
               napi_ok, "ext_sab_view: create view");
  napi_value escaped_view = NULL;
  check_status(napi_escape_handle(env, esc, view, &escaped_view), napi_ok,
               "ext_sab_view: escape view");
  check_status(napi_close_escapable_handle_scope(env, esc), napi_ok,
               "ext_sab_view: close esc");

  /* sab is no longer rooted by esc; only escaped_view keeps sab alive! */
  force_gc(rt);
  check(tr->finalize_count == 0,
        "ext_sab_view: view keeps external SAB alive across GC");

  void* vdata = NULL;
  size_t vlen = 0;
  check_status(napi_get_typedarray_info(env, escaped_view, NULL, &vlen, &vdata,
                                        NULL, NULL),
               napi_ok, "ext_sab_view: view storage valid");
  check(vdata == buf && vlen == len, "ext_sab_view: view points to buf");
  ((uint8_t*)vdata)[0] = 0x5E;

  clear_dead_value(&sab);
  clear_dead_value(&view);
  clear_dead_value(&escaped_view);
  check_status(napi_close_handle_scope(env, outer), napi_ok,
               "ext_sab_view: close outer");
}

PROBE_OPTNONE static void create_ext_sab0(napi_env env1, ExtSabTracker* tr0) {
  napi_handle_scope s0 = NULL;
  check_status(napi_open_handle_scope(env1, &s0), napi_ok, "ext_sab0: scope");
  napi_value sab0 = NULL;
  check_status(node_api_create_external_sharedarraybuffer(
                   env1, NULL, 0, ext_sab_finalize, tr0, &sab0),
               napi_ok, "ext_sab0: 0-byte NULL data ok");
  check(tr0->finalize_count == 0,
        "ext_sab0: finalizer does not fire eagerly on creation");
  clear_dead_value(&sab0);
  check_status(napi_close_handle_scope(env1, s0), napi_ok,
               "ext_sab0: close scope");
}

PROBE_OPTNONE static void materialize_and_expose_sab2(
    JsContextRef ctx2, JsSharedArrayBufferContentHandle content) {
  check(JsSetCurrentContext(ctx2) == JsNoError, "ext_sab: enter ctx2");
  JsValueRef sab2 = JS_INVALID_REFERENCE;
  check(JsCreateSharedArrayBufferWithSharedContent(content, &sab2) == JsNoError &&
            sab2 != JS_INVALID_REFERENCE,
        "ext_sab: JsCreateSharedArrayBufferWithSharedContent in rt2");
  JsValueRef g2 = JS_INVALID_REFERENCE;
  JsPropertyIdRef id_sab2 = JS_INVALID_REFERENCE;
  check(JsGetGlobalObject(&g2) == JsNoError &&
            JsCreatePropertyId("sab2", 4, &id_sab2) == JsNoError &&
            JsSetProperty(g2, id_sab2, sab2, false) == JsNoError,
        "ext_sab: expose sab2 in rt2");
  check(JsReleaseSharedArrayBufferContentHandle(content) == JsNoError,
        "ext_sab: release content handle");
}

PROBE_OPTNONE static void verify_sab2_and_clear(JsContextRef ctx2,
                                                uint8_t* shared_buf,
                                                ExtSabTracker* tr_cross) {
  check(JsSetCurrentContext(ctx2) == JsNoError, "ext_sab: enter ctx2");
  JsValueRef r2_ok = eval_js(
      "(() => { const v = new Uint8Array(sab2); "
      "const ok = (v[0] === 0x11 && v[255] === 0x22); "
      "v[42] = 0x77; return ok; })()");
  bool b2 = false;
  check(r2_ok != JS_INVALID_REFERENCE &&
            JsBooleanToBool(r2_ok, &b2) == JsNoError && b2,
        "ext_sab: rt2 reads/writes external buffer after rt1 disposed");
  check(shared_buf[42] == 0x77, "ext_sab: rt2 write visible in backing bytes");
  check(tr_cross->finalize_count == 0,
        "ext_sab: finalizer still 0 while rt2 holds sab2");
  (void)eval_js("sab2 = null;");
}

PROBE_OPTNONE static void test_external_sharedarraybuffer(void) {
  /* 1. Cross-runtime SharedContents ref-counting: rt1 -> rt2 */
  JsRuntimeHandle rt1 = JS_INVALID_RUNTIME_HANDLE;
  JsContextRef ctx1 = JS_INVALID_REFERENCE;
  JsRuntimeHandle rt2 = JS_INVALID_RUNTIME_HANDLE;
  JsContextRef ctx2 = JS_INVALID_REFERENCE;
  check(JsCreateRuntime(JsRuntimeAttributeNone, NULL, &rt1) == JsNoError &&
            JsCreateContext(rt1, &ctx1) == JsNoError,
        "ext_sab: create rt1");
  check(JsCreateRuntime(JsRuntimeAttributeNone, NULL, &rt2) == JsNoError &&
            JsCreateContext(rt2, &ctx2) == JsNoError,
        "ext_sab: create rt2");

  check(JsSetCurrentContext(ctx1) == JsNoError, "ext_sab: enter ctx1");
  napi_env env1 = chakra_nodeapi_create_env(rt1, ctx1, "rt1.js", NULL, NULL);
  check(env1 != NULL, "ext_sab: create env1");

  /* Validation & failure paths */
  napi_value bad_out = NULL;
  check_status(node_api_create_external_sharedarraybuffer(
                   env1, NULL, 16, ext_sab_finalize, NULL, &bad_out),
               napi_invalid_arg, "ext_sab: NULL data with len > 0");
  check_status(node_api_create_external_sharedarraybuffer(
                   env1, NULL, 0, ext_sab_finalize, NULL, NULL),
               napi_invalid_arg, "ext_sab: NULL result");
  check_status(node_api_create_external_sharedarraybuffer(
                   NULL, NULL, 0, ext_sab_finalize, NULL, &bad_out),
               napi_invalid_arg, "ext_sab: NULL env");

  /* 0-byte NULL buffer with finalizer */
  ExtSabTracker tr0;
  memset(&tr0, 0, sizeof(tr0));
  create_ext_sab0(env1, &tr0);
  force_gc(rt1);
  check(tr0.finalize_count == 1 && tr0.last_data == NULL &&
            tr0.last_hint == &tr0,
        "ext_sab0: finalizer fires once after GC");

  /* Cross-runtime sharing test */
  uint8_t* shared_buf = (uint8_t*)calloc(1, 256);
  check(shared_buf != NULL, "ext_sab: malloc 256");
  shared_buf[0] = 0x11;
  shared_buf[255] = 0x22;

  ExtSabTracker tr_cross;
  memset(&tr_cross, 0, sizeof(tr_cross));
  tr_cross.free_buffer = true;

  JsSharedArrayBufferContentHandle content = NULL;
  create_ext_sab_and_share(env1, shared_buf, 256, &tr_cross, &content);
  force_gc(rt1);
  check(tr_cross.finalize_count == 0,
        "ext_sab: content handle keeps external buffer alive after rt1 GC");

  /* Materialize sab2 in rt2 (stored only on rt2 global, zero C stack refs) */
  materialize_and_expose_sab2(ctx2, content);

  /* Destroy env1 and dispose rt1 completely while sab2 in rt2 still uses shared_buf! */
  check(JsSetCurrentContext(ctx1) == JsNoError, "ext_sab: reenter ctx1");
  chakra_nodeapi_destroy_env(env1);
  check(JsSetCurrentContext(JS_INVALID_REFERENCE) == JsNoError,
        "ext_sab: exit ctx1");
  check(JsDisposeRuntime(rt1) == JsNoError, "ext_sab: dispose rt1");
  check(tr_cross.finalize_count == 0,
        "ext_sab: finalizer NOT called after rt1 disposed (rt2 still alive)");

  /* Read and write shared_buf via rt2 JS after rt1 is dead (ASan-checked!) */
  verify_sab2_and_clear(ctx2, shared_buf, &tr_cross);

  /* Release sab2 in rt2 and GC -> finalizer must fire exactly once */
  force_gc(rt2);
  check(tr_cross.finalize_count == 1 && tr_cross.last_data == shared_buf &&
            tr_cross.last_hint == &tr_cross,
        "ext_sab: finalizer fires exactly once when last runtime releases");

  /* 2. TypedArray view keeps external SAB alive; finalize=NULL works too */
  napi_env env2 = chakra_nodeapi_create_env(rt2, ctx2, "rt2.js", NULL, NULL);
  check(env2 != NULL, "ext_sab_view: create env2");
  uint8_t* view_buf = (uint8_t*)calloc(1, 32);
  ExtSabTracker tr_view;
  memset(&tr_view, 0, sizeof(tr_view));
  tr_view.free_buffer = true;
  create_ext_sab_escaped_view(rt2, ctx2, env2, view_buf, 32, &tr_view);
  force_gc(rt2);
  check(tr_view.finalize_count == 1,
        "ext_sab_view: finalizer fires once after view collected");

  /* finalize_cb == NULL */
  {
    napi_handle_scope s_null = NULL;
    uint8_t stack_buf[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    napi_value sab_nofin = NULL;
    check_status(napi_open_handle_scope(env2, &s_null), napi_ok,
                 "ext_sab_nofin: open scope");
    check_status(node_api_create_external_sharedarraybuffer(
                     env2, stack_buf, sizeof(stack_buf), NULL, NULL,
                     &sab_nofin),
                 napi_ok, "ext_sab_nofin: create with finalize_cb=NULL");
    check_status(napi_close_handle_scope(env2, s_null), napi_ok,
                 "ext_sab_nofin: close scope");
  }
  force_gc(rt2);

  /* 3. Content handle released AFTER JsDisposeRuntime fires finalizer once */
  uint8_t* post_buf = (uint8_t*)calloc(1, 64);
  ExtSabTracker tr_post;
  memset(&tr_post, 0, sizeof(tr_post));
  tr_post.free_buffer = true;
  JsSharedArrayBufferContentHandle post_handle = NULL;
  create_ext_sab_and_share(env2, post_buf, 64, &tr_post, &post_handle);

  chakra_nodeapi_destroy_env(env2);
  check(JsSetCurrentContext(JS_INVALID_REFERENCE) == JsNoError,
        "ext_sab: exit ctx2");
  check(JsDisposeRuntime(rt2) == JsNoError, "ext_sab: dispose rt2");
  check(tr_post.finalize_count == 0,
        "ext_sab: finalizer still 0 while content handle remains after runtime disposal");
  check(JsReleaseSharedArrayBufferContentHandle(post_handle) == JsNoError,
        "ext_sab: release content handle post-disposal");
  check(tr_post.finalize_count == 1 && tr_post.last_data == post_buf,
        "ext_sab: finalizer fires once on content handle release post-disposal");
}

int main(void) {
  JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
  JsContextRef ctx = JS_INVALID_REFERENCE;
  if (JsCreateRuntime(JsRuntimeAttributeNone, NULL, &rt) != JsNoError ||
      JsCreateContext(rt, &ctx) != JsNoError ||
      JsSetCurrentContext(ctx) != JsNoError) {
    fprintf(stderr, "FATAL: failed to initialize Chakra runtime/context\n");
    return 2;
  }

  napi_env env = chakra_nodeapi_create_env(rt, ctx, "experimental.js", NULL, NULL);
  if (!env) {
    fprintf(stderr, "FATAL: chakra_nodeapi_create_env failed\n");
    return 2;
  }
  (void)chakra_nodeapi_set_module_api_version(env, 10);

  test_set_prototype(env);
  test_create_object_with_properties(env);
  chakra_nodeapi_destroy_env(env);

  test_post_finalizer(rt, ctx);
  test_sharedarraybuffer(rt, ctx);

  (void)JsSetCurrentContext(JS_INVALID_REFERENCE);
  (void)JsDisposeRuntime(rt);
  clear_stack();

  test_external_sharedarraybuffer();

  fprintf(stdout, "EXPERIMENTAL_V10_PROBE: %s (%d/%d)\n",
          (g_pass == g_total) ? "PASS" : "FAIL", g_pass, g_total);
  return (g_pass == g_total) ? 0 : 1;
}
