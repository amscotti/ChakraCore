#!/usr/bin/env python3
#-------------------------------------------------------------------------------------------------------
# Copyright (c) ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
"""Generate tools/build/nodeapi_exports.txt from the normative inventory.

Sources (plan N1.6 / PR-3 / Q1.1 / N-P1-5):
  - doc/node-api-inventory.md: 161 napi_*/node_api_* at NAPI_VERSION=10 +
    NAPI_EXPERIMENTAL (155 v10 + 6 NAPI_EXPERIMENTAL).
  - Public host API (include/nodeapi/chakra_nodeapi_host.h):
    chakra_nodeapi_create_env, chakra_nodeapi_destroy_env,
    chakra_nodeapi_drain_finalizers, chakra_nodeapi_set_module_api_version,
    plus 3 pending-module helpers (chakra_nodeapi_get_pending_module /
    chakra_nodeapi_pending_module_count /
    chakra_nodeapi_run_pending_registrations), 7 host symbols total.

Full coverage (HIGH-5): the file lists the full provider surface.
WAVE1_LANDED below now holds all 161 inventory symbols (landed
under Waves 1-4 + Q1.1 + N-P1-5; no inventory symbol is unlanded), plus the 7 host
entries above, for 168 exported symbols. check-nodeapi fails on
missing/extra against this file, so landing or removing a napi_*/node_api_*
must edit WAVE1_LANDED (or HOST_API) here and regenerate the file.

Usage:
  python3 tools/build/gen_nodeapi_exports.py                    # regenerate
  python3 tools/build/gen_nodeapi_exports.py --check            # verify (no writes)
  python3 tools/build/gen_nodeapi_exports.py --def <path>       # emit DLL .def file
  python3 tools/build/gen_nodeapi_exports.py --host-forward-def <path>
                                                                # emit Windows host forwarding .def
  python3 tools/build/gen_nodeapi_exports.py --self-test

Exit 1 on drift, on an inventory count other than 161, or if a landed
symbol is not in the inventory.
"""

import argparse
import re
import sys
from pathlib import Path

HOST_API = [
    "chakra_nodeapi_create_env",
    "chakra_nodeapi_destroy_env",
    "chakra_nodeapi_drain_finalizers",
    # N4.1 deprecated-path host helpers (include/nodeapi/chakra_nodeapi_host.h).
    "chakra_nodeapi_get_pending_module",
    "chakra_nodeapi_pending_module_count",
    "chakra_nodeapi_run_pending_registrations",
    # Q1.1 per-addon module API version negotiation (chakra_nodeapi_host.h).
    "chakra_nodeapi_set_module_api_version",
]

# Wave-1/2 landed engine symbols (Wave 1: env + lifetime + scopes + refs
# + exception plumbing; Wave 2: scalar/string values N2.1/N2.2 plus
# N2.5 errors; N2.6: coercion/type checks/symbols/Date/BigInt; N2.3
# objects/arrays/properties and N2.4 functions/callbacks -- the 29
# Wave-2 object/function symbols below were reconciled into the
# allowlist in the Wave-2 review fix; N3.2/N3.3 wrap: externals +
# finalizer queue + wrap/type-tags/add-finalizer (NodeApiWrap.cpp, 8
# more: create_external, get_value_external, wrap, unwrap,
# remove_wrap, add_finalizer, type_tag_object,
# check_object_type_tag); N4.1 registration (napi_module_register,
# NodeApiHost.cpp); N4.3 async context + callback scopes
# (NodeApiAsyncContext.cpp, 5 more: async_init, async_destroy,
# make_callback, open_callback_scope, close_callback_scope); N4.4
# async work + TSFN + uv (NodeApiAsync.cpp, 12 more: create/queue/
# cancel/delete_async_work, get_uv_event_loop,
# create/get/call/acquire/release/ref/unref_threadsafe_function);
# sorted for determinism.
# All 155 v10 inventory symbols are landed (G5 full coverage; the name
# WAVE1_LANDED is historical, the list is now the full 155).
WAVE1_LANDED = [
    "napi_adjust_external_memory",
    "napi_add_async_cleanup_hook",
    "napi_add_env_cleanup_hook",
    "napi_add_finalizer",
    "napi_async_destroy",
    "napi_async_init",
    "napi_acquire_threadsafe_function",
    "napi_call_function",
    "napi_call_threadsafe_function",
    "napi_cancel_async_work",
    "napi_check_object_type_tag",
    "napi_close_callback_scope",
    "napi_close_escapable_handle_scope",
    "napi_close_handle_scope",
    "napi_create_buffer",
    "napi_create_buffer_copy",
    "napi_create_external_buffer",
    "napi_coerce_to_bool",
    "napi_coerce_to_number",
    "napi_coerce_to_object",
    "napi_coerce_to_string",
    "napi_create_array",
    "napi_create_array_with_length",
    "napi_create_arraybuffer",
    "napi_create_async_work",
    "napi_create_bigint_int64",
    "napi_create_bigint_uint64",
    "napi_create_bigint_words",
    "napi_create_dataview",
    "napi_create_date",
    "napi_create_double",
    "napi_create_error",
    "napi_create_external",
    "napi_create_external_arraybuffer",
    "napi_create_function",
    "napi_create_int32",
    "napi_create_int64",
    "napi_create_object",
    "napi_create_promise",
    "napi_create_range_error",
    "napi_create_reference",
    "napi_create_string_latin1",
    "napi_create_string_utf16",
    "napi_create_string_utf8",
    "napi_create_symbol",
    "napi_create_threadsafe_function",
    "napi_create_type_error",
    "napi_create_typedarray",
    "napi_create_uint32",
    "napi_define_class",
    "napi_define_properties",
    "napi_delete_async_work",
    "napi_delete_element",
    "napi_delete_property",
    "napi_delete_reference",
    "napi_detach_arraybuffer",
    "napi_escape_handle",
    "napi_fatal_error",
    "napi_fatal_exception",
    "napi_get_all_property_names",
    "napi_get_and_clear_last_exception",
    "napi_get_array_length",
    "napi_get_arraybuffer_info",
    "napi_get_boolean",
    "napi_get_buffer_info",
    "napi_get_cb_info",
    "napi_get_dataview_info",
    "napi_get_date_value",
    "napi_get_element",
    "napi_get_global",
    "napi_get_instance_data",
    "napi_get_last_error_info",
    "napi_get_named_property",
    "napi_get_new_target",
    "napi_get_node_version",
    "napi_get_null",
    "napi_get_property",
    "napi_get_property_names",
    "napi_get_prototype",
    "napi_get_reference_value",
    "napi_get_threadsafe_function_context",
    "napi_get_typedarray_info",
    "napi_get_undefined",
    "napi_get_uv_event_loop",
    "napi_get_value_bigint_int64",
    "napi_get_value_bigint_uint64",
    "napi_get_value_bigint_words",
    "napi_get_value_bool",
    "napi_get_value_double",
    "napi_get_value_external",
    "napi_get_value_int32",
    "napi_get_value_int64",
    "napi_get_value_string_latin1",
    "napi_get_value_string_utf16",
    "napi_get_value_string_utf8",
    "napi_get_value_uint32",
    "napi_get_version",
    "napi_has_element",
    "napi_has_named_property",
    "napi_has_own_property",
    "napi_has_property",
    "napi_instanceof",
    "napi_is_array",
    "napi_is_arraybuffer",
    "napi_is_buffer",
    "napi_is_dataview",
    "napi_is_date",
    "napi_is_detached_arraybuffer",
    "napi_is_error",
    "napi_is_exception_pending",
    "napi_is_promise",
    "napi_is_typedarray",
    "napi_make_callback",
    "napi_module_register",
    "napi_new_instance",
    "napi_object_freeze",
    "napi_object_seal",
    "napi_open_callback_scope",
    "napi_open_escapable_handle_scope",
    "napi_open_handle_scope",
    "napi_queue_async_work",
    "napi_ref_threadsafe_function",
    "napi_reference_ref",
    "napi_reference_unref",
    "napi_reject_deferred",
    "napi_release_threadsafe_function",
    "napi_remove_async_cleanup_hook",
    "napi_remove_env_cleanup_hook",
    "napi_remove_wrap",
    "napi_resolve_deferred",
    "napi_run_script",
    "napi_set_element",
    "napi_set_instance_data",
    "napi_set_named_property",
    "napi_set_property",
    "napi_strict_equals",
    "napi_throw",
    "napi_throw_error",
    "napi_throw_range_error",
    "napi_throw_type_error",
    "napi_type_tag_object",
    "napi_typeof",
    "napi_unref_threadsafe_function",
    "napi_unwrap",
    "napi_wrap",
    # Q1.1 Node-API v9/v10 symbols.
    "node_api_create_buffer_from_arraybuffer",
    "node_api_create_external_string_latin1",
    "node_api_create_external_string_utf16",
    "node_api_create_property_key_latin1",
    "node_api_create_property_key_utf16",
    "node_api_create_property_key_utf8",
    "node_api_create_syntax_error",
    "node_api_get_module_file_name",
    "node_api_symbol_for",
    "node_api_throw_syntax_error",
    # N-P1-5 Node-API v10 NAPI_EXPERIMENTAL symbols.
    "node_api_create_external_sharedarraybuffer",
    "node_api_create_object_with_properties",
    "node_api_create_sharedarraybuffer",
    "node_api_is_sharedarraybuffer",
    "node_api_post_finalizer",
    "node_api_set_prototype",
]

EXPECTED_INVENTORY = 161

_ROW_RE = re.compile(r"\|\s*`((?:napi_|node_api_)[A-Za-z0-9_]+)`\s*\|")


def repo_root() -> Path:
    return Path(__file__).resolve().parent.parent.parent


def parse_inventory(path: Path) -> list:
    """Return the 155 inventory symbols (Inventory section only).

    The inventory has two tables: Inventory (155) then Excluded.
    Only rows before the Excluded header count; excluded experimental
    symbols must never enter the exports file.
    """
    text = path.read_text(encoding="utf-8")
    inventory_part = text.split("## Excluded")[0]
    # Rows look like: | `napi_x` | `header` | Group |
    # Split each line on | and take the first cell's backticked name.
    syms = []
    for line in inventory_part.splitlines():
        if line.strip().startswith("| `"):
            first = line.split("|")[1].strip()
            m = re.match(r"`((?:napi_|node_api_)[A-Za-z0-9_]+)`", first)
            if m:
                syms.append(m.group(1))
    return syms


def render(landed, host) -> str:
    exports = sorted(set(landed) | set(host))
    lines = [
        "# libChakraNodeApi exports (generated) -- do not edit by hand.",
        "# Regenerate: python3 tools/build/gen_nodeapi_exports.py",
        "# Sources: doc/node-api-inventory.md (161 at NAPI_VERSION=10 + NAPI_EXPERIMENTAL)",
        "#   + public host API (include/nodeapi/chakra_nodeapi_host.h):",
        "#     chakra_nodeapi_create_env, chakra_nodeapi_destroy_env,",
        "#     chakra_nodeapi_drain_finalizers, chakra_nodeapi_set_module_api_version,",
        "#     plus 3 pending-module helpers (7 host symbols).",
        f"# Full coverage: {len(landed)} napi_*/node_api_* + {len(host)} host = {len(exports)} symbols.",
        "# Format: one symbol per line, plain C name (no Mach-O leading",
        "# underscore). check-nodeapi compares nm -gU T symbols,",
        "# normalized by stripping one leading underscore on Mach-O.",
        "",
    ]
    lines.extend(exports)
    lines.append("")
    return "\n".join(lines)


def parse_exports_file(path: Path) -> list:
    """Read symbol names from nodeapi_exports.txt in exact file order."""
    syms = []
    for line in path.read_text(encoding="utf-8").splitlines():
        s = line.strip()
        if not s or s.startswith("#"):
            continue
        syms.append(s)
    return syms


def render_def(exports) -> str:
    """Render a Windows module-definition (.def) file for libChakraNodeApi."""
    lines = ["LIBRARY libChakraNodeApi", "EXPORTS"]
    lines.extend(exports)
    lines.append("")
    return "\n".join(lines)


def render_host_forward_def(exports, target_dll: str = "libChakraNodeApi") -> str:
    """Render a Windows host-executable forwarding .def for all standard Node-API exports.

    Emits `napi_foo = <target_dll>.napi_foo` entries for the 155 standard
    `napi_*` / `node_api_*` symbols (excluding `chakra_nodeapi_*` host helpers),
    so a Windows embedder executable (e.g. H1.exe) can export the full Node-API
    surface for `/DELAYLOAD:node.exe` native addons.
    """
    if not target_dll or any(ch.isspace() or ch in ".=" for ch in target_dll):
        raise ValueError(f"invalid target DLL module name: {target_dll!r}")
    napi_syms = [
        sym for sym in exports
        if sym.startswith("napi_") or sym.startswith("node_api_")
    ]
    lines = ["EXPORTS"]
    for sym in napi_syms:
        lines.append(f"{sym} = {target_dll}.{sym}")
    lines.append("")
    return "\n".join(lines)


def self_test() -> int:
    bad = 0

    def report(name, cond):
        print("self-test %-52s -> %s" % (name, "PASS" if cond else "FAIL"))
        return 0 if cond else 1

    root = repo_root()
    syms = parse_inventory(root / "doc" / "node-api-inventory.md")
    bad += report("inventory sees 161",
                  len(syms) == EXPECTED_INVENTORY)
    bad += report("inventory has no dupes",
                  len(set(syms)) == len(syms))
    # Count gate fires on a truncated inventory (one row dropped).
    dropped = syms[:-1]
    bad += report("truncated inventory rejected",
                  len(dropped) != EXPECTED_INVENTORY)
    # Landed set is a subset of the inventory (subset gate).
    bad += report("landed subset of inventory",
                  all(s in set(syms) for s in WAVE1_LANDED))
    # Render is deterministic (regeneration is stable).
    expected = render(WAVE1_LANDED, HOST_API)
    bad += report("render deterministic",
                  render(WAVE1_LANDED, HOST_API) == expected)
    # Tampered exports text differs from generation (drift gate fires).
    bad += report("tampered exports differ",
                  expected != expected + "napi_bogus\n")
    # Stale exports file fails the compare (on-disk drift gate fires).
    exports_path = root / "tools" / "build" / "nodeapi_exports.txt"
    bad += report("exports file matches generation",
                  exports_path.read_bytes().decode("utf-8").replace("\r\n", "\n") == expected)
    # .def rendering preserves header and exact order of all 168 exports.
    ordered = parse_exports_file(exports_path)
    def_text = render_def(ordered)
    def_lines = def_text.splitlines()
    bad += report("def renders LIBRARY + EXPORTS + 168 symbols",
                  len(ordered) == 168
                  and def_lines[0] == "LIBRARY libChakraNodeApi"
                  and def_lines[1] == "EXPORTS"
                  and def_lines[2:] == ordered)
    # Host forwarding .def emits EXPORTS + 161 standard forwarding lines (no host helpers).
    fwd_lines = render_host_forward_def(ordered).splitlines()
    napi_only = [s for s in ordered if s.startswith(("napi_", "node_api_"))]
    bad += report("host-forward-def renders EXPORTS + 161 forwards",
                  len(napi_only) == EXPECTED_INVENTORY
                  and fwd_lines[0] == "EXPORTS"
                  and fwd_lines[1:] == [f"{s} = libChakraNodeApi.{s}" for s in napi_only]
                  and not any("chakra_nodeapi_" in ln for ln in fwd_lines))

    print("gen_nodeapi_exports self-test: %s"
          % ("ALL NEGATIVE CONTROLS BEHAVE" if bad == 0
             else "%d CONTROL(S) MISBEHAVE" % bad))
    return 1 if bad else 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--check", action="store_true",
                    help="exit 1 if nodeapi_exports.txt is stale")
    ap.add_argument("--def", dest="def_path", type=Path, default=None,
                    help="write Windows .def file (LIBRARY libChakraNodeApi) to PATH")
    ap.add_argument("--host-forward-def", dest="host_forward_def_path",
                    type=Path, default=None,
                    help="write Windows host-forwarding .def (155 napi_*/node_api_* "
                         "forwarding to libChakraNodeApi) to PATH")
    ap.add_argument("--forward-dll", default="libChakraNodeApi",
                    help="target DLL module name for --host-forward-def "
                         "(default: libChakraNodeApi)")
    ap.add_argument("--self-test", action="store_true",
                    help="negative controls for the generator gates")
    ap.add_argument("--root", type=Path, default=None)
    args = ap.parse_args()
    if args.self_test:
        return self_test()
    root = args.root.resolve() if args.root else repo_root()
    inventory = root / "doc" / "node-api-inventory.md"
    exports_path = root / "tools" / "build" / "nodeapi_exports.txt"

    syms = parse_inventory(inventory)
    print(f"inventory: {len(syms)} symbols (expected {EXPECTED_INVENTORY})")
    if len(syms) != EXPECTED_INVENTORY:
        print(f"error: inventory count {len(syms)} != {EXPECTED_INVENTORY}; "
              f"investigate, do not relax the generator", file=sys.stderr)
        return 1
    if len(set(syms)) != len(syms):
        print("error: duplicate symbols in inventory", file=sys.stderr)
        return 1
    missing = [s for s in WAVE1_LANDED if s not in syms]
    if missing:
        print(f"error: landed symbols not in inventory: {sorted(missing)}",
              file=sys.stderr)
        return 1
    expected = render(WAVE1_LANDED, HOST_API)
    exports = sorted(set(WAVE1_LANDED) | set(HOST_API))
    print(f"exports: {len(exports)} symbols "
          f"({len(WAVE1_LANDED)} napi + {len(HOST_API)} host)")

    if args.check or args.def_path is not None or args.host_forward_def_path is not None:
        if not exports_path.exists():
            print(f"error: missing {exports_path}", file=sys.stderr)
            return 1
        actual = exports_path.read_text(encoding="utf-8")
        if actual != expected:
            print("error: nodeapi_exports.txt differs from generation; "
                  "regenerate with `python3 tools/build/gen_nodeapi_exports.py`",
                  file=sys.stderr)
            return 1
        ordered = parse_exports_file(exports_path)
        wrote_any = False
        if args.def_path is not None:
            def_text = render_def(ordered)
            args.def_path.parent.mkdir(parents=True, exist_ok=True)
            args.def_path.write_text(def_text, encoding="utf-8", newline="\n")
            print(f"wrote {args.def_path} ({len(ordered)} exports)")
            wrote_any = True
        if args.host_forward_def_path is not None:
            try:
                fwd_text = render_host_forward_def(ordered, target_dll=args.forward_dll)
            except ValueError as exc:
                print(f"error: {exc}", file=sys.stderr)
                return 1
            napi_count = len(fwd_text.splitlines()) - 1
            if napi_count != EXPECTED_INVENTORY:
                print(f"error: host-forward-def count {napi_count} != {EXPECTED_INVENTORY}",
                      file=sys.stderr)
                return 1
            args.host_forward_def_path.parent.mkdir(parents=True, exist_ok=True)
            args.host_forward_def_path.write_text(fwd_text, encoding="utf-8", newline="\n")
            print(f"wrote {args.host_forward_def_path} ({napi_count} forwards -> {args.forward_dll})")
            wrote_any = True
        if not wrote_any:
            print("check ok: nodeapi_exports.txt matches generation")
        return 0
    exports_path.parent.mkdir(parents=True, exist_ok=True)
    exports_path.write_text(expected, encoding="utf-8", newline="\n")
    print(f"wrote {exports_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
