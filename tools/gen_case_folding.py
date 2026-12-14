#!/usr/bin/env python3
#-------------------------------------------------------------------------------------------------------
# Copyright (c) ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
"""Derive, regenerate, and verify ChakraCore's RegExp case-folding table.

Reads and validates ``transforms[]`` in ``lib/Parser/CaseInsensitive.cpp`` against
system ICU's ``u_foldCase(..., U_FOLD_CASE_DEFAULT)`` (via ``ctypes`` against
Homebrew ``icu4c`` on macOS or system ``libicuuc`` on Linux) or an explicit
UCD ``CaseFolding.txt`` file.

Design invariants preserved from ``lib/Parser/CaseInsensitive.cpp``:
- ``MappingSource::UnicodeData`` represents legacy BMP ``/i`` equivalence classes
  (ECMA-262 non-Unicode ``ToUpper`` semantics) and is preserved verbatim when
  regenerating ``CaseFolding`` entries, split only around ``CaseFolding``
  overrides.
- ``MappingSource::CaseFolding`` carries Simple + Common (``C + S``) mappings
  for ``/ui`` and ``/vi`` (``codepoint_t`` lookups and ``Canonicalize``).
- Whenever a code point appears in both ``CaseFolding`` and ``UnicodeData``,
  the ``CaseFolding`` override entry precedes the ``UnicodeData`` entry at the
  same code point so ``codepoint_t`` / ``Canonicalize`` lookups select it first
  while ``char16`` lookups skip it.
- ``transforms[]`` is non-decreasing by both ``lo`` and ``hi`` so binary search
  and sequential table scans are exact, and every class has size 2..4 with the
  minimum code point as canonical representative (<= 0xFFFF for cross-plane
  classes such as ``{0x00DF, 0x1E9E, 0x1DF95}``).

Usage:
  python3 tools/gen_case_folding.py --check
  python3 tools/gen_case_folding.py --write
  python3 tools/gen_case_folding.py --self-test
"""

import argparse
import ctypes
import ctypes.util
import glob
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest


HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
DEFAULT_CPP = ROOT / "lib" / "Parser" / "CaseInsensitive.cpp"

MAX_CODEPOINT = 0x10FFFF
EQUIV_CLASS_SIZE = 4
U_FOLD_CASE_DEFAULT = 0

ROW_RE = re.compile(
    r"\{\s*(\d+),\s*MappingSource::(UnicodeData|CaseFolding),\s*"
    r"(0x[0-9a-fA-F]+),\s*(0x[0-9a-fA-F]+),\s*"
    r"(-?\d+),\s*(-?\d+),\s*(-?\d+),\s*(-?\d+)\s*\}"
)

TRANSFORMS_BLOCK_RE = re.compile(
    r"(?P<header>[ \t]*//[^\n]*\n)*"
    r"[ \t]*static constexpr Transform transforms\[\] =\s*\n"
    r"[ \t]*\{\s*\n"
    r"(?P<body>.*?)"
    r"[ \t]*\};",
    re.DOTALL,
)


def _find_icu_library():
    """Locate libicuuc shared library on macOS (Homebrew/Xcode) or Linux."""
    candidates = []
    env_lib = os.environ.get("CHAKRA_ICU_LIB")
    if env_lib:
        candidates.append(env_lib)

    if sys.platform == "darwin":
        for prefix in ("/opt/homebrew/opt", "/usr/local/opt"):
            for pattern in (
                f"{prefix}/icu4c*/lib/libicuuc.*.dylib",
                f"{prefix}/icu4c*/lib/libicuuc.dylib",
            ):
                candidates.extend(sorted(glob.glob(pattern), reverse=True))
        found = ctypes.util.find_library("icuuc")
        if found:
            candidates.append(found)
    else:
        found = ctypes.util.find_library("icuuc")
        if found:
            candidates.append(found)
        for pattern in (
            "/usr/lib/*/libicuuc.so*",
            "/usr/lib64/libicuuc.so*",
            "/usr/local/lib/libicuuc.so*",
        ):
            candidates.extend(sorted(glob.glob(pattern), reverse=True))

    seen = set()
    for path in candidates:
        if path and path not in seen:
            seen.add(path)
            if os.path.exists(path) or "/" not in path:
                return path
    return None


def _resolve_icu_symbol(lib_path, lib, base_name):
    """Resolve an ICU C symbol, accounting for versioned suffixes (e.g. _79)."""
    if hasattr(lib, base_name):
        return getattr(lib, base_name)

    if sys.platform == "darwin" and os.path.exists(lib_path):
        out = subprocess.check_output(["nm", "-gU", lib_path], text=True)
        for line in out.splitlines():
            sym = line.split()[-1].lstrip("_")
            if sym == base_name or sym.startswith(base_name + "_"):
                return getattr(lib, sym)
    elif os.path.exists(lib_path):
        out = subprocess.check_output(["nm", "-D", "--defined-only", lib_path], text=True)
        for line in out.splitlines():
            sym = line.split()[-1]
            if sym == base_name or sym.startswith(base_name + "_"):
                return getattr(lib, sym)

    for ver in range(90, 49, -1):
        name = f"{base_name}_{ver}"
        if hasattr(lib, name):
            return getattr(lib, name)

    raise RuntimeError(f"Could not resolve ICU symbol {base_name} in {lib_path}")


def _format_uversion(uversion_array):
    parts = [int(uversion_array[i]) for i in range(4)]
    while len(parts) > 2 and parts[-1] == 0:
        parts.pop()
    return ".".join(str(p) for p in parts)


def load_icu_case_folding():
    """Return (classes_by_cp, metadata_dict) from system ICU u_foldCase."""
    lib_path = _find_icu_library()
    if not lib_path:
        raise RuntimeError(
            "Unable to locate libicuuc; install icu4c or pass --ucd CaseFolding.txt"
        )
    lib = ctypes.CDLL(lib_path)

    u_foldCase = _resolve_icu_symbol(lib_path, lib, "u_foldCase")
    u_foldCase.argtypes = [ctypes.c_int32, ctypes.c_uint32]
    u_foldCase.restype = ctypes.c_int32

    u_getVersion = _resolve_icu_symbol(lib_path, lib, "u_getVersion")
    u_getVersion.argtypes = [ctypes.c_uint8 * 4]
    u_getVersion.restype = None

    u_getUnicodeVersion = _resolve_icu_symbol(lib_path, lib, "u_getUnicodeVersion")
    u_getUnicodeVersion.argtypes = [ctypes.c_uint8 * 4]
    u_getUnicodeVersion.restype = None

    icu_ver_arr = (ctypes.c_uint8 * 4)()
    uni_ver_arr = (ctypes.c_uint8 * 4)()
    u_getVersion(icu_ver_arr)
    u_getUnicodeVersion(uni_ver_arr)

    groups = {}
    for cp in range(MAX_CODEPOINT + 1):
        folded = u_foldCase(cp, U_FOLD_CASE_DEFAULT)
        groups.setdefault(folded, []).append(cp)

    cp_to_class = {}
    num_classes = 0
    max_size = 0
    cross_plane = []
    for members in groups.values():
        if len(members) <= 1:
            continue
        sorted_members = tuple(sorted(members))
        num_classes += 1
        max_size = max(max_size, len(sorted_members))
        if sorted_members[0] <= 0xFFFF and sorted_members[-1] > 0xFFFF:
            cross_plane.append(sorted_members)
        for cp in sorted_members:
            cp_to_class[cp] = sorted_members

    meta = {
        "source": "ICU",
        "lib_path": lib_path,
        "icu_version": _format_uversion(icu_ver_arr),
        "unicode_version": _format_uversion(uni_ver_arr),
        "num_classes": num_classes,
        "max_class_size": max_size,
        "cross_plane_classes": cross_plane,
    }
    return cp_to_class, meta


def parse_casefolding_txt(text):
    """Parse UCD CaseFolding.txt (Simple 'S' + Common 'C' mappings) into equiv classes."""
    parent = {}

    def find(x):
        while parent.get(x, x) != x:
            parent[x] = parent.get(parent[x], parent[x])
            x = parent[x]
        return x

    def union(a, b):
        parent.setdefault(a, a)
        parent.setdefault(b, b)
        ra, rb = find(a), find(b)
        if ra != rb:
            if ra < rb:
                parent[rb] = ra
            else:
                parent[ra] = rb

    version = None
    for raw_line in text.splitlines():
        if version is None and raw_line.startswith("# CaseFolding-"):
            version = raw_line.split("# CaseFolding-", 1)[1].split(".txt", 1)[0].strip()
        line = raw_line.split("#", 1)[0].strip()
        if not line:
            continue
        fields = [f.strip() for f in line.split(";")]
        if len(fields) < 3:
            continue
        code_hex, status, mapping = fields[0], fields[1], fields[2]
        if status not in ("C", "S"):
            continue
        src_cp = int(code_hex, 16)
        targets = [int(tok, 16) for tok in mapping.split()]
        if len(targets) != 1:
            raise ValueError(f"Expected 1 target for status {status} at {code_hex}: {mapping}")
        union(src_cp, targets[0])

    groups = {}
    for cp in parent:
        groups.setdefault(find(cp), []).append(cp)

    cp_to_class = {}
    num_classes = 0
    max_size = 0
    cross_plane = []
    for members in groups.values():
        if len(members) <= 1:
            continue
        sorted_members = tuple(sorted(members))
        num_classes += 1
        max_size = max(max_size, len(sorted_members))
        if sorted_members[0] <= 0xFFFF and sorted_members[-1] > 0xFFFF:
            cross_plane.append(sorted_members)
        for cp in sorted_members:
            cp_to_class[cp] = sorted_members

    meta = {
        "source": "UCD",
        "unicode_version": version or "unknown",
        "num_classes": num_classes,
        "max_class_size": max_size,
        "cross_plane_classes": cross_plane,
    }
    return cp_to_class, meta


def parse_transforms_from_cpp(cpp_text):
    """Parse Transform rows from CaseInsensitive.cpp."""
    match = TRANSFORMS_BLOCK_RE.search(cpp_text)
    if not match:
        raise ValueError("Could not locate static constexpr Transform transforms[] in C++ source")
    body = match.group("body")
    rows = []
    for line in body.splitlines():
        stripped = line.strip()
        if not stripped or stripped.startswith("//"):
            continue
        m = ROW_RE.match(stripped.rstrip(","))
        if not m:
            raise ValueError(f"Unrecognized transform row: {stripped}")
        rows.append((
            int(m.group(1)),
            m.group(2),
            int(m.group(3), 16),
            int(m.group(4), 16),
            int(m.group(5)),
            int(m.group(6)),
            int(m.group(7)),
            int(m.group(8)),
        ))
    if not rows:
        raise ValueError("Parsed 0 transform rows from CaseInsensitive.cpp")
    return rows


def apply_transform(row, cp, char16_mode=False):
    """Simulate Transform::Apply(cp, outEquiv) from CaseInsensitive.cpp."""
    skip, _src, lo, hi, d0, d1, d2, d3 = row
    if not (lo <= cp <= hi):
        raise ValueError(f"Code point {hex(cp)} outside row range [{hex(lo)}, {hex(hi)}]")

    canon = (cp + d0) if ((lo + 1) % skip == cp % skip) else cp

    def map_target(delta):
        target = cp + delta
        if char16_mode and target > 0xFFFF:
            if canon > 0xFFFF:
                raise ValueError(f"Cross-plane canonical rep {hex(canon)} exceeds BMP")
            return canon
        return target

    if lo % skip == cp % skip:
        return [canon, map_target(d1), map_target(d2), map_target(d3)]
    return [canon, cp, cp, cp]


def validate_rows(rows):
    """Verify all structural and compile-time invariants of transforms[]."""
    errors = []
    if not rows:
        return ["transforms[] is empty"]

    seen_by_source = {"UnicodeData": set(), "CaseFolding": set()}
    cf_codepoints = set()

    for idx, row in enumerate(rows):
        skip, src, lo, hi, d0, d1, d2, d3 = row
        if skip not in (1, 2):
            errors.append(f"row {idx}: invalid skipCountOfRange {skip} (expected 1 or 2)")
        if lo > hi:
            errors.append(f"row {idx}: lo ({hex(lo)}) > hi ({hex(hi)})")
        if skip > 0 and ((1 + hi - lo) % skip) != 0:
            errors.append(
                f"row {idx}: range length {1 + hi - lo} not divisible by skip={skip}"
            )
        if d0 == d1 and d0 == d2 and d0 == d3:
            errors.append(f"row {idx}: all four deltas equal ({d0}); trivial entry")

        if idx > 0:
            prev = rows[idx - 1]
            if lo < prev[2] or hi < prev[3]:
                errors.append(
                    f"row {idx}: transforms[] not sorted non-decreasing by (lo, hi): "
                    f"[{hex(prev[2])}..{hex(prev[3])}] -> [{hex(lo)}..{hex(hi)}]"
                )

        if lo <= hi and skip in (1, 2):
            for c in range(lo, hi + 1):
                if c in seen_by_source[src]:
                    errors.append(f"row {idx}: duplicate coverage of {hex(c)} in {src}")
                seen_by_source[src].add(c)
                if src == "CaseFolding":
                    cf_codepoints.add(c)
                eq = apply_transform(row, c, char16_mode=False)
                canon = eq[0]
                if any(x < 0 or x > MAX_CODEPOINT for x in eq):
                    errors.append(f"row {idx} at {hex(c)}: out-of-range target {eq}")
                uniq = sorted(set(eq))
                if not (2 <= len(uniq) <= EQUIV_CLASS_SIZE):
                    errors.append(
                        f"row {idx} at {hex(c)}: invalid equiv class size {len(uniq)}"
                    )
                if canon != uniq[0]:
                    errors.append(
                        f"row {idx} at {hex(c)}: canon {hex(canon)} != min {hex(uniq[0])}"
                    )
                if uniq[-1] > 0xFFFF and canon > 0xFFFF and src == "UnicodeData":
                    errors.append(
                        f"row {idx} at {hex(c)}: UnicodeData cross-plane canon {hex(canon)} > 0xFFFF"
                    )
                if uniq[-1] > 0xFFFF and uniq[0] <= 0xFFFF and canon > 0xFFFF:
                    errors.append(
                        f"row {idx} at {hex(c)}: mixed-plane canon {hex(canon)} > 0xFFFF"
                    )

    # Verify ordering where CaseFolding overrides UnicodeData: CaseFolding must precede
    # UnicodeData at the same code point so codepoint_t / Canonicalize lookups hit it first.
    first_hit = {}
    for row in rows:
        skip, src, lo, hi, *_ = row
        for c in range(lo, hi + 1):
            if c not in first_hit:
                first_hit[c] = src
    for c in cf_codepoints:
        if first_hit.get(c) != "CaseFolding":
            errors.append(
                f"code point {hex(c)} in CaseFolding is shadowed by {first_hit.get(c)}"
            )

    return errors


def simulate_range_to_equiv_class(rows, tblidx, l, h, accept_fn, char16_mode=False):
    """Simulate RangeToEquivClass(tblidx, l, h, acth, equivl, acceptSource)."""
    if rows[-1][3] >= l:
        while tblidx < len(rows) and (rows[tblidx][3] < l or not accept_fn(rows[tblidx][1])):
            tblidx += 1
        if tblidx < len(rows):
            row = rows[tblidx]
            interl = max(l, row[2])
            interh = min(h, row[3] if row[0] == 1 else interl)
            if interl <= interh:
                if l < interl:
                    return tblidx, False, interl - 1, [l] * EQUIV_CLASS_SIZE
                return tblidx, True, interh, apply_transform(row, interl, char16_mode)
    return tblidx, False, h, [l] * EQUIV_CLASS_SIZE


def simulate_canonicalize(rows, cp):
    """Simulate CaseInsensitive::Canonicalize(cp)."""
    if cp < 0x80:
        return (cp - 32) if (0x61 <= cp <= 0x7A) else cp
    lo, hi = 0, len(rows)
    while lo < hi:
        mid = (lo + hi) // 2
        if rows[mid][3] < cp:
            lo = mid + 1
        else:
            hi = mid
    if lo >= len(rows) or rows[lo][2] > cp:
        return cp
    _, non_trivial, _, equiv = simulate_range_to_equiv_class(
        rows, lo, cp, cp, lambda s: s in ("CaseFolding", "UnicodeData"), char16_mode=False
    )
    return equiv[0] if non_trivial else cp


def extract_source_classes(rows, source_filter):
    """Extract {cp: sorted_tuple_equiv_class} via RangeToEquivClass range walk."""
    tblidx = 0
    l = 0
    limit = 0xFFFF if source_filter == "UnicodeData" else MAX_CODEPOINT
    is_char16 = source_filter == "UnicodeData"
    accept = (
        (lambda s: s == "UnicodeData")
        if source_filter == "UnicodeData"
        else (lambda s: s in ("CaseFolding", "UnicodeData"))
    )
    out = {}
    while l <= limit:
        tblidx, non_trivial, acth, _ = simulate_range_to_equiv_class(
            rows, tblidx, l, limit, accept, char16_mode=is_char16
        )
        if non_trivial:
            row = rows[tblidx]
            for c in range(l, acth + 1):
                eq = apply_transform(row, c, char16_mode=is_char16)
                out[c] = tuple(sorted(set(eq)))
        l = acth + 1
    return out


def deltas_for_codepoint(cp, members):
    """Compute (delta0, delta1, delta2, delta3) for cp in sorted equiv class."""
    if len(members) < 2 or len(members) > EQUIV_CLASS_SIZE:
        raise ValueError(f"Unsupported equiv class size {len(members)} for {hex(cp)}: {members}")
    canon = members[0]
    others = [m for m in members if m != canon and m != cp]
    if cp == canon:
        seq = [others[0]] + others[1:]
        while len(seq) < 3:
            seq.append(seq[-1])
        return (0, seq[0] - cp, seq[1] - cp, seq[2] - cp)

    d1 = 0
    d2 = (others[0] - cp) if len(others) >= 1 else 0
    d3 = (others[1] - cp) if len(others) >= 2 else d2
    return (canon - cp, d1, d2, d3)


def coalesce_entries(raw_entries):
    """Coalesce sorted per-codepoint entries into skip=1 and skip=2 Transform rows."""
    out = []
    i = 0
    n = len(raw_entries)
    while i < n:
        # Coalesce consecutive alternating pairs (c, c+1) with (0,1,1,1) / (-1,0,0,0) into skip=2.
        if (
            i + 1 < n
            and raw_entries[i][0] == raw_entries[i + 1][0]
            and raw_entries[i][1] + 1 == raw_entries[i + 1][1]
            and raw_entries[i][2] == (0, 1, 1, 1)
            and raw_entries[i + 1][2] == (-1, 0, 0, 0)
        ):
            src = raw_entries[i][0]
            lo = raw_entries[i][1]
            j = i + 2
            while (
                j + 1 < n
                and raw_entries[j][0] == src
                and raw_entries[j + 1][0] == src
                and raw_entries[j][1] == raw_entries[j - 1][1] + 1
                and raw_entries[j + 1][1] == raw_entries[j][1] + 1
                and raw_entries[j][2] == (0, 1, 1, 1)
                and raw_entries[j + 1][2] == (-1, 0, 0, 0)
            ):
                j += 2
            hi = raw_entries[j - 1][1]
            out.append((2, src, lo, hi, -1, 1, 1, 1))
            i = j
            continue

        src, lo, deltas = raw_entries[i]
        hi = lo
        j = i + 1
        while (
            j < n
            and raw_entries[j][0] == src
            and raw_entries[j][1] == hi + 1
            and raw_entries[j][2] == deltas
        ):
            hi = raw_entries[j][1]
            j += 1
        out.append((1, src, lo, hi, *deltas))
        i = j
    return out


def generate_transforms(unicode_data_map, case_folding_map):
    """Build complete transforms[] rows from UnicodeData (/i) and CaseFolding (/ui, /vi)."""
    raw_entries = []
    for cp in range(MAX_CODEPOINT + 1):
        in_ud = cp in unicode_data_map
        in_cf = cp in case_folding_map
        if in_cf and (not in_ud or case_folding_map[cp] != unicode_data_map[cp]):
            raw_entries.append(("CaseFolding", cp, deltas_for_codepoint(cp, case_folding_map[cp])))
        if in_ud:
            raw_entries.append(("UnicodeData", cp, deltas_for_codepoint(cp, unicode_data_map[cp])))
    return coalesce_entries(raw_entries)


def format_transforms_block(rows, meta):
    """Format the transforms[] declaration + header comment for CaseInsensitive.cpp."""
    if meta["source"] == "ICU":
        src_desc = f"ICU {meta['icu_version']} / Unicode {meta['unicode_version']}"
        fn_desc = "u_foldCase(..., U_FOLD_CASE_DEFAULT)"
    else:
        src_desc = f"UCD CaseFolding-{meta['unicode_version']}.txt"
        fn_desc = "Simple + Common (C + S) mappings"

    lines = [
        f"        // Simple + Common (C + S) case-folding entries aligned with {src_desc}",
        f"        // {fn_desc}. UnicodeData entries for /i are preserved",
        "        // verbatim (split only around CaseFolding overrides). Cross-plane class",
        "        // {0x00DF, 0x1E9E, 0x1DF95} is supported via codepoint_t lookups in /ui and /vi.",
        "        static constexpr Transform transforms[] =",
        "        {",
    ]
    for skip, src, lo, hi, d0, d1, d2, d3 in rows:
        lines.append(
            f"            {{ {skip}, MappingSource::{src}, 0x{lo:04x}, 0x{hi:04x}, {d0}, {d1}, {d2}, {d3} }},"
        )
    lines.append("        };")
    return "\n".join(lines)


def check_parity(cpp_path, reference_map, meta):
    """Check CaseInsensitive.cpp invariants and parity with reference_map."""
    cpp_text = Path(cpp_path).read_text(encoding="utf-8")
    rows = parse_transforms_from_cpp(cpp_text)
    struct_errors = validate_rows(rows)
    if struct_errors:
        return False, struct_errors, {}

    actual_cf = extract_source_classes(rows, "CaseFolding")
    actual_ud = extract_source_classes(rows, "UnicodeData")

    mismatches = []
    for cp in sorted(set(actual_cf) | set(reference_map)):
        if actual_cf.get(cp) != reference_map.get(cp):
            mismatches.append(
                f"cp 0x{cp:04x}: CaseInsensitive.cpp={actual_cf.get(cp)} vs "
                f"{meta['source']}={reference_map.get(cp)}"
            )

    # Verify Canonicalize() partitions 0..MAX_CODEPOINT identically to reference_map.
    canon_groups = {}
    for cp in range(MAX_CODEPOINT + 1):
        canon_groups.setdefault(simulate_canonicalize(rows, cp), []).append(cp)
    canon_classes = {
        cp: tuple(sorted(members))
        for members in canon_groups.values()
        if len(members) > 1
        for cp in members
    }
    if canon_classes != reference_map:
        mismatches.append("Canonicalize() partition differs from reference equivalence classes")

    # Verify cross-plane BMP clamping does not emit >0xFFFF in char16 mode.
    for row in rows:
        skip, src, lo, hi, *_ = row
        for c in range(lo, min(hi, 0xFFFF) + 1):
            if src == "UnicodeData":
                eq16 = apply_transform(row, c, char16_mode=True)
                if any(v > 0xFFFF for v in eq16):
                    mismatches.append(f"char16 apply at 0x{c:04x} exceeded 0xFFFF: {eq16}")

    stats = {
        "rows": len(rows),
        "unicodedata_codepoints": len(actual_ud),
        "casefolding_codepoints": len(actual_cf),
        "reference_classes": meta["num_classes"],
        "max_class_size": meta["max_class_size"],
        "cross_plane_classes": meta["cross_plane_classes"],
    }
    return len(mismatches) == 0, mismatches, stats


def write_case_insensitive_cpp(cpp_path, reference_map, meta):
    """Regenerate transforms[] in CaseInsensitive.cpp and verify parity."""
    path = Path(cpp_path)
    cpp_text = path.read_text(encoding="utf-8")
    existing_rows = parse_transforms_from_cpp(cpp_text)
    existing_ud = extract_source_classes(existing_rows, "UnicodeData")

    new_rows = generate_transforms(existing_ud, reference_map)
    errors = validate_rows(new_rows)
    if errors:
        raise RuntimeError("Generated transforms[] failed validation:\n" + "\n".join(errors))

    new_block = format_transforms_block(new_rows, meta)
    new_text, count = TRANSFORMS_BLOCK_RE.subn(lambda _m: new_block, cpp_text, count=1)
    if count != 1:
        raise RuntimeError("Expected exactly one transforms[] block in CaseInsensitive.cpp")

    path.write_text(new_text, encoding="utf-8", newline="\n")
    ok, parity_errors, stats = check_parity(path, reference_map, meta)
    if not ok:
        raise RuntimeError("Post-write parity check failed:\n" + "\n".join(parity_errors[:20]))
    return stats


def load_reference(ucd_path=None):
    if ucd_path:
        text = Path(ucd_path).read_text(encoding="utf-8")
        return parse_casefolding_txt(text)
    return load_icu_case_folding()


class SelfTest(unittest.TestCase):
    def test_deltas_and_apply_all_sizes(self):
        # 2-member class
        cls2 = (0x0041, 0x0061)
        row_a = (1, "UnicodeData", 0x0041, 0x0041, *deltas_for_codepoint(0x0041, cls2))
        row_a_low = (1, "UnicodeData", 0x0061, 0x0061, *deltas_for_codepoint(0x0061, cls2))
        self.assertEqual(apply_transform(row_a, 0x0041), [0x0041, 0x0061, 0x0061, 0x0061])
        self.assertEqual(apply_transform(row_a_low, 0x0061), [0x0041, 0x0061, 0x0061, 0x0061])

        # 4-member Greek theta class
        cls4 = (0x0398, 0x03B8, 0x03D1, 0x03F4)
        for cp in cls4:
            row = (1, "CaseFolding", cp, cp, *deltas_for_codepoint(cp, cls4))
            eq = apply_transform(row, cp)
            self.assertEqual(eq[0], 0x0398)
            self.assertEqual(tuple(sorted(set(eq))), cls4)

        # Cross-plane class {0x00DF, 0x1E9E, 0x1DF95}
        cls_cp = (0x00DF, 0x1E9E, 0x1DF95)
        for cp in cls_cp:
            row = (1, "CaseFolding", cp, cp, *deltas_for_codepoint(cp, cls_cp))
            eq_full = apply_transform(row, cp, char16_mode=False)
            self.assertEqual(eq_full[0], 0x00DF)
            self.assertEqual(tuple(sorted(set(eq_full))), cls_cp)
            if cp <= 0xFFFF:
                eq16 = apply_transform(row, cp, char16_mode=True)
                self.assertTrue(all(x <= 0xFFFF for x in eq16))
                self.assertEqual(eq16[0], 0x00DF)

    def test_coalesce_skip2_and_override_split(self):
        ud = {
            0x0041: (0x0041, 0x0061),
            0x0042: (0x0042, 0x0062),
            0x004B: (0x004B, 0x006B),
            0x004C: (0x004C, 0x006C),
            0x0061: (0x0041, 0x0061),
            0x0062: (0x0042, 0x0062),
            0x006B: (0x004B, 0x006B),
            0x006C: (0x004C, 0x006C),
            0x0100: (0x0100, 0x0101),
            0x0101: (0x0100, 0x0101),
            0x0102: (0x0102, 0x0103),
            0x0103: (0x0102, 0x0103),
        }
        cf = dict(ud)
        cf[0x004B] = (0x004B, 0x006B, 0x212A)
        cf[0x006B] = (0x004B, 0x006B, 0x212A)
        cf[0x212A] = (0x004B, 0x006B, 0x212A)

        rows = generate_transforms(ud, cf)
        self.assertEqual(validate_rows(rows), [])
        # Check skip=2 alternating range coalesced into one row
        self.assertIn((2, "UnicodeData", 0x0100, 0x0103, -1, 1, 1, 1), rows)
        # Check 0x004B CaseFolding precedes 0x004B UnicodeData
        idx_cf = next(i for i, r in enumerate(rows) if r[1] == "CaseFolding" and r[2] == 0x004B)
        idx_ud = next(i for i, r in enumerate(rows) if r[1] == "UnicodeData" and r[2] <= 0x004B <= r[3])
        self.assertLess(idx_cf, idx_ud)

    def test_validate_rejects_bad_tables(self):
        self.assertTrue(validate_rows([]))
        # Four identical deltas
        self.assertTrue(validate_rows([(1, "UnicodeData", 0x41, 0x41, 0, 0, 0, 0)]))
        # Unsorted
        self.assertTrue(validate_rows([
            (1, "UnicodeData", 0x42, 0x42, 0, 32, 32, 32),
            (1, "UnicodeData", 0x41, 0x41, 0, 32, 32, 32),
        ]))
        # Bad skip=2 range length (odd number of code points)
        self.assertTrue(validate_rows([(2, "UnicodeData", 0x100, 0x102, -1, 1, 1, 1)]))
        # UnicodeData shadowing CaseFolding at same cp
        self.assertTrue(validate_rows([
            (1, "UnicodeData", 0x4B, 0x4B, 0, 32, 32, 32),
            (1, "CaseFolding", 0x4B, 0x4B, 0, 32, 8415, 8415),
        ]))

    def test_parse_casefolding_txt_filters_full_and_turkish(self):
        sample = """\
# CaseFolding-17.0.0.txt
0041; C; 0061; # LATIN CAPITAL LETTER A
0049; T; 0131; # LATIN CAPITAL LETTER I (Turkic)
00DF; F; 0073 0073; # LATIN SMALL LETTER SHARP S (Full)
00DF; S; 1E9E; # (hypothetical simple)
1E9E; C; 00DF; # LATIN CAPITAL LETTER SHARP S
"""
        cp_map, meta = parse_casefolding_txt(sample)
        self.assertEqual(meta["unicode_version"], "17.0.0")
        self.assertEqual(cp_map[0x0041], (0x0041, 0x0061))
        self.assertNotIn(0x0049, cp_map)
        self.assertNotIn(0x0131, cp_map)
        self.assertEqual(cp_map[0x00DF], (0x00DF, 0x1E9E))

    def test_repo_check_and_temp_write_roundtrip(self):
        if not DEFAULT_CPP.exists():
            self.skipTest(f"Missing {DEFAULT_CPP}")
        ref_map, meta = load_reference(None)
        ok, errors, _ = check_parity(DEFAULT_CPP, ref_map, meta)
        self.assertTrue(ok, f"Repo CaseInsensitive.cpp check failed: {errors[:5]}")

        orig_rows = parse_transforms_from_cpp(DEFAULT_CPP.read_text(encoding="utf-8"))
        orig_ud = extract_source_classes(orig_rows, "UnicodeData")

        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_cpp = Path(tmpdir) / "CaseInsensitive.cpp"
            shutil.copy2(DEFAULT_CPP, tmp_cpp)
            write_case_insensitive_cpp(tmp_cpp, ref_map, meta)
            first_write = tmp_cpp.read_text(encoding="utf-8")
            write_case_insensitive_cpp(tmp_cpp, ref_map, meta)
            second_write = tmp_cpp.read_text(encoding="utf-8")
            self.assertEqual(first_write, second_write, "--write must be idempotent")

            regen_rows = parse_transforms_from_cpp(second_write)
            self.assertEqual(extract_source_classes(regen_rows, "UnicodeData"), orig_ud)
            self.assertEqual(extract_source_classes(regen_rows, "CaseFolding"), ref_map)


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Derive, verify, and regenerate CaseInsensitive.cpp case-folding table."
    )
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true", help="Verify CaseInsensitive.cpp parity (default)")
    mode.add_argument("--write", action="store_true", help="Regenerate transforms[] in CaseInsensitive.cpp")
    mode.add_argument("--self-test", action="store_true", help="Run internal unit tests")
    parser.add_argument("--cpp", default=str(DEFAULT_CPP), help="Path to CaseInsensitive.cpp")
    parser.add_argument("--ucd", default=None, help="Optional path to UCD CaseFolding.txt instead of ICU")
    args = parser.parse_args(argv)

    if args.self_test:
        suite = unittest.defaultTestLoader.loadTestsFromTestCase(SelfTest)
        result = unittest.TextTestRunner(verbosity=2).run(suite)
        return 0 if result.wasSuccessful() else 1

    ref_map, meta = load_reference(args.ucd)
    if args.write:
        stats = write_case_insensitive_cpp(args.cpp, ref_map, meta)
        print(
            f"Wrote {args.cpp}: {stats['rows']} transform rows, "
            f"{stats['casefolding_codepoints']} /ui+/vi mapped code points across "
            f"{stats['reference_classes']} equivalence classes "
            f"({meta['source']} Unicode {meta['unicode_version']})."
        )
        return 0

    ok, errors, stats = check_parity(args.cpp, ref_map, meta)
    if not ok:
        print(f"FAIL: {len(errors)} discrepancy(ies) in {args.cpp}:", file=sys.stderr)
        for err in errors[:30]:
            print(f"  {err}", file=sys.stderr)
        return 1

    cp_desc = ", ".join(
        "{" + ", ".join(f"0x{c:04X}" for c in cls) + "}" for cls in stats["cross_plane_classes"]
    )
    ver_label = (
        f"ICU {meta['icu_version']} / Unicode {meta['unicode_version']}"
        if meta["source"] == "ICU"
        else f"UCD CaseFolding-{meta['unicode_version']}"
    )
    print(
        f"OK: {args.cpp} matches {ver_label} ({stats['rows']} transform rows, "
        f"{stats['reference_classes']} equiv classes, max size {stats['max_class_size']}, "
        f"{stats['unicodedata_codepoints']} /i BMP + {stats['casefolding_codepoints']} /ui+/vi "
        f"code points; cross-plane: {cp_desc or 'none'})."
    )
    print(
        "Note: Any Test262 property-escapes/generated/Changes_When_Casefolded drift "
        "(e.g. U+A7DD in Unicode 18.0 vs Test262 Unicode 17.0.0) comes from ICU's "
        "u_hasBinaryProperty(), not CaseInsensitive.cpp."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
