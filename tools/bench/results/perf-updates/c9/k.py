#-------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
import pathlib, subprocess, re, sys
OPS = pathlib.Path("lib/Runtime/Language/JavascriptOperators.cpp"); TA = pathlib.Path("lib/Runtime/Library/TypedArray.cpp"); TAH = pathlib.Path("lib/Runtime/Library/TypedArray.h")
FINAL = {"ops": pathlib.Path("out/perf/c9/JavascriptOperators.cpp.c9final").read_text(encoding="utf-8"), "ta": pathlib.Path("out/perf/c9/TypedArray.cpp.c9final").read_text(encoding="utf-8"), "tah": pathlib.Path("out/perf/c9/TypedArray.h.c9final").read_text(encoding="utf-8")}
VALID_INLINE = '''        bool IsValidIntegerIndex(PropertyId propertyId, ScriptContext* scriptContext) const
        {
            const PropertyRecord* propertyRecord = scriptContext->GetPropertyName(propertyId);
            return !propertyRecord->IsSymbol() && propertyRecord->IsNumeric() && propertyRecord->GetNumericValue() < GetLength();
        }
'''
FINDER_INLINE = '''        static TypedArrayBase* FromPrototypeChainOf(RecyclableObject* object)
        {
            for (RecyclableObject* prototype = object->GetPrototype(); prototype != nullptr; prototype = prototype->GetPrototype())
            {
                if (VarIs<TypedArrayBase>(prototype))
                {
                    return UnsafeVarTo<TypedArrayBase>(prototype);
                }
            }
            return nullptr;
        }
'''
FINDER = FINAL["ta"][FINAL["ta"].index("    TypedArrayBase* TypedArrayBase::FromPrototypeChainOf(RecyclableObject* object)"):FINAL["ta"].index("    bool TypedArrayBase::IsValidIntegerIndex(PropertyId propertyId, ScriptContext* scriptContext) const")]
VALID = FINAL["ta"][FINAL["ta"].index("    bool TypedArrayBase::IsValidIntegerIndex(PropertyId propertyId, ScriptContext* scriptContext) const"):FINAL["ta"].index("    BOOL TypedArrayBase::SetProperty(PropertyId propertyId, Var value, PropertyOperationFlags flags, PropertyValueInfo* info)\n")]
assert FINDER and VALID and FINDER.startswith("    TypedArrayBase*") and VALID.startswith("    bool ")
def ab(files, reps, only=None):
    cmd = ["python3", "tools/bench/ab.py", "--a", "out/perf-round4-reference/jit/ch", "--b", "out/jit/bin/ch", "--reps", str(reps)] + (["--only", only] if only else []) + files
    r = subprocess.run(cmd, capture_output=True, text=True)
    return {m.group(1): (m.group(2), m.group(3), m.group(4)) for m in re.finditer(r"^\s+(\S+)\s+A=\s*([\d.]+) \(\+/- [\d.]+\)\s+B=\s*([\d.]+) \(\+/- [\d.]+\)\s+B/A=\s*[\d.]+\s+([+-][\d.]+)%", r.stdout, flags=re.M)}
def measure(label):
    b = subprocess.run(["mise", "exec", "--", "zig", "build", "-Dprofile=jit", "-Dwasm=true"], capture_output=True, text=True)
    if b.returncode != 0:
        err = [l for l in b.stderr.split("\n") if "error:" in l][:2]; print("%-44s BUILD FAILED %s" % (label, " | ".join(err)[:200]), flush=True); return None
    import os
    t = ab(["out/perf/c9/typeof-only.js"], 7); i = ab(["out/perf/c9/solo-includes.js"], 7)
    s = ab(["tools/bench/micro/60_misc.js"], 5, "obj.write.keyed,re.exec.literal.global") if os.environ.get("FULL") else {}
    ok = subprocess.run(["out/jit/bin/ch", "test/typedarray/set-through-prototype-chain.js"], capture_output=True, text=True).stdout.strip()[:4]
    f = lambda d, k: "%s%s" % (d[k][0] if k in d else "?", "")
    line = "typeof %s->%s %s | includes %s->%s %s | indexOf %s->%s | keyed %s | exec %s | test %s" % (f(t, "typeof.mixed.1e6"), (t.get("typeof.mixed.1e6", ("", ""))[1] and "->" + t["typeof.mixed.1e6"][1]), "", f(i, "ta.includes.i32.absent"), i.get("ta.includes.i32.absent", ("", ""))[1], "", i.get("ta.indexOf.i32.absent", ("", ""))[0], i.get("ta.indexOf.i32.absent", ("", ""))[1], s.get("obj.write.keyed", ("", ""))[1], s.get("re.exec.literal.global", ("", ""))[1], ok)
    print("%-44s %s" % (label, re.sub(r"\s+", " ", line)), flush=True)
    return t, i, s
def write_ta(text): TA.write_text(text, encoding="utf-8", newline="")
base_ta = FINAL["ta"].replace(FINDER, "").replace(VALID, "")
tickets = sys.argv[1:]
for name in tickets:
    OPS.write_text(FINAL["ops"], encoding="utf-8", newline=""); TAH.write_text(FINAL["tah"], encoding="utf-8", newline="")
    if name == "F3":
        write_ta(FINAL["ta"])
    elif name == "K1":   # validity first, then the finder
        write_ta(base_ta.replace("    BOOL TypedArrayBase::SetProperty(PropertyId propertyId, Var value, PropertyOperationFlags flags, PropertyValueInfo* info)\n", VALID + FINDER + "    BOOL TypedArrayBase::SetProperty(PropertyId propertyId, Var value, PropertyOperationFlags flags, PropertyValueInfo* info)\n"))
    elif name == "K2":   # validity inline in the header, finder out-of-line at the old position
        TAH.write_text(FINAL["tah"].replace("        bool IsValidIntegerIndex(PropertyId propertyId, ScriptContext* scriptContext) const;\n", '''        bool IsValidIntegerIndex(PropertyId propertyId, ScriptContext* scriptContext) const
        {
            const PropertyRecord* propertyRecord = scriptContext->GetPropertyName(propertyId);
            return !propertyRecord->IsSymbol() && propertyRecord->IsNumeric() && propertyRecord->GetNumericValue() < GetLength();
        }
'''), encoding="utf-8", newline="")
        write_ta(base_ta.replace("    BOOL TypedArrayBase::SetProperty(PropertyId propertyId, Var value, PropertyOperationFlags flags, PropertyValueInfo* info)\n", FINDER + "    BOOL TypedArrayBase::SetProperty(PropertyId propertyId, Var value, PropertyOperationFlags flags, PropertyValueInfo* info)\n"))
    elif name == "K3":   # finder inline in the header, validity out-of-line at the old position
        TAH.write_text(FINAL["tah"].replace("        static TypedArrayBase* FromPrototypeChainOf(RecyclableObject* object);\n", '''        static TypedArrayBase* FromPrototypeChainOf(RecyclableObject* object)
        {
            for (RecyclableObject* prototype = object->GetPrototype(); prototype != nullptr; prototype = prototype->GetPrototype())
            {
                if (VarIs<TypedArrayBase>(prototype))
                {
                    return UnsafeVarTo<TypedArrayBase>(prototype);
                }
            }
            return nullptr;
        }
'''), encoding="utf-8", newline="")
        write_ta(base_ta.replace("    BOOL TypedArrayBase::SetProperty(PropertyId propertyId, Var value, PropertyOperationFlags flags, PropertyValueInfo* info)\n", VALID + "    BOOL TypedArrayBase::SetProperty(PropertyId propertyId, Var value, PropertyOperationFlags flags, PropertyValueInfo* info)\n"))
    elif name == "K5":   # both inline in the header: TypedArray.cpp is not touched
        TAH.write_text(FINAL["tah"].replace("        bool IsValidIntegerIndex(PropertyId propertyId, ScriptContext* scriptContext) const;\n", VALID_INLINE).replace("        static TypedArrayBase* FromPrototypeChainOf(RecyclableObject* object);\n", FINDER_INLINE), encoding="utf-8", newline="")
        write_ta(base_ta)
    elif name == "K6":   # validity inline in the header, the finder after the last property method
        TAH.write_text(FINAL["tah"].replace("        bool IsValidIntegerIndex(PropertyId propertyId, ScriptContext* scriptContext) const;\n", VALID_INLINE), encoding="utf-8", newline="")
        a = base_ta.index("    BOOL TypedArrayBase::IsDetachedTypedArray(Var aValue)"); e2 = base_ta.index("\n    }\n", a) + len("\n    }\n")
        write_ta(base_ta[:e2] + "\n" + FINDER + base_ta[e2:])
    elif name == "K7":   # validity inline in the header, the finder at the top of the TypedArrayBase section
        TAH.write_text(FINAL["tah"].replace("        bool IsValidIntegerIndex(PropertyId propertyId, ScriptContext* scriptContext) const;\n", VALID_INLINE), encoding="utf-8", newline="")
        a = base_ta.index("    BOOL TypedArrayBase::HasOwnProperty(PropertyId propertyId)\n")
        write_ta(base_ta[:a] + FINDER + base_ta[a:])
    elif name == "K8":   # validity inline in the header, the finder at the very end of TypedArray.cpp
        TAH.write_text(FINAL["tah"].replace("        bool IsValidIntegerIndex(PropertyId propertyId, ScriptContext* scriptContext) const;\n", VALID_INLINE), encoding="utf-8", newline="")
        stripped = base_ta.rstrip("\n"); assert stripped.endswith("}")
        write_ta(stripped[:-1] + "\n" + FINDER + "}\n")
    elif name == "K9":   # both inline in the header, the finder declared after the property methods
        TAH.write_text(FINAL["tah"].replace("        bool IsValidIntegerIndex(PropertyId propertyId, ScriptContext* scriptContext) const;\n", VALID_INLINE).replace("        static TypedArrayBase* FromPrototypeChainOf(RecyclableObject* object);\n", "").replace("        static Var CommonSet(Arguments& args);\n", FINDER_INLINE + "        static Var CommonSet(Arguments& args);\n"), encoding="utf-8", newline="")
        write_ta(base_ta)
    elif name == "K14":  # validity inline, finder out-of-line; the store decision placed after the property store in the operators file
        TAH.write_text(FINAL["tah"].replace("        bool IsValidIntegerIndex(PropertyId propertyId, ScriptContext* scriptContext) const;\n", VALID_INLINE), encoding="utf-8", newline="")
        write_ta(base_ta.replace("    BOOL TypedArrayBase::SetProperty(PropertyId propertyId, Var value, PropertyOperationFlags flags, PropertyValueInfo* info)\n", FINDER + "    BOOL TypedArrayBase::SetProperty(PropertyId propertyId, Var value, PropertyOperationFlags flags, PropertyValueInfo* info)\n"))
        ops = FINAL["ops"]; a = ops.index("    // A store whose prototype-chain walk stopped at a typed array is decided by that typed array's\n"); e = ops.index("    // Returns true if a result was written.\n")
        block = ops[a:e]; ops = ops[:a] + ops[e:]
        anchor2 = "    template <bool unscopables>\n    BOOL JavascriptOperators::SetProperty_Internal("
        decl = "    static bool FinishStoreOnTypedArrayPrototype(RecyclableObject* object, Var receiver, uint32 index, PropertyOperationFlags propertyOperationFlags,\n        ScriptContext* scriptContext, _Out_ BOOL* result);\n    static bool FinishStoreOnTypedArrayPrototype(RecyclableObject* object, Var receiver, PropertyId propertyId, PropertyOperationFlags propertyOperationFlags,\n        ScriptContext* scriptContext, _Out_ BOOL* result);\n\n"
        wp = "    template<typename PropertyKeyType>\n    BOOL JavascriptOperators::SetPropertyWPCache("
        assert ops.count(wp) == 1 and ops.count(anchor2) == 1
        ops = ops.replace(wp, decl + wp).replace(anchor2, block + anchor2)
        OPS.write_text(ops, encoding="utf-8", newline="")
    elif name == "K15":  # as K14, and the overloads merged into one taking a precomputed validity (no key overloads)
        TAH.write_text(FINAL["tah"].replace("        bool IsValidIntegerIndex(PropertyId propertyId, ScriptContext* scriptContext) const;\n", VALID_INLINE), encoding="utf-8", newline="")
        write_ta(base_ta.replace("    BOOL TypedArrayBase::SetProperty(PropertyId propertyId, Var value, PropertyOperationFlags flags, PropertyValueInfo* info)\n", FINDER + "    BOOL TypedArrayBase::SetProperty(PropertyId propertyId, Var value, PropertyOperationFlags flags, PropertyValueInfo* info)\n"))
    elif name == "K4":   # both after the last property-method of the class (IsDetachedTypedArray)
        anchor = "    BOOL TypedArrayBase::IsDetachedTypedArray(Var aValue)"
        e = base_ta.index(anchor); e2 = base_ta.index("\n    }\n", e) + len("\n    }\n")
        write_ta(base_ta[:e2] + "\n" + FINDER + VALID + base_ta[e2:])
    measure(name)
OPS.write_text(FINAL["ops"], encoding="utf-8", newline=""); TA.write_text(FINAL["ta"], encoding="utf-8", newline=""); TAH.write_text(FINAL["tah"], encoding="utf-8", newline="")
