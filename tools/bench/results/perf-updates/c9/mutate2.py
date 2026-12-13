#-------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
import pathlib, subprocess, time
F = {"ops": pathlib.Path("lib/Runtime/Language/JavascriptOperators.cpp"), "ta": pathlib.Path("lib/Runtime/Library/TypedArray.cpp"), "tah": pathlib.Path("lib/Runtime/Library/TypedArray.h")}
FINAL = {k: pathlib.Path("out/perf/c9/" + {"ops": "JavascriptOperators.cpp", "ta": "TypedArray.cpp", "tah": "TypedArray.h"}[k] + ".c9final").read_text(encoding="utf-8") for k in F}
def site(key):
    return {
        "S1 numeric-index store": "        else if (flags == None_NoProto && FinishStoreOnTypedArrayPrototype(object, receiver, index, propertyOperationFlags, scriptContext, &typedArrayResult))",
        "S2 cached property store": "            else if (flags == None_NoProto && FinishStoreOnTypedArrayPrototype(object, receiver, propertyKey, propertyOperationFlags, requestContext, &typedArrayResult))",
        "S3 property store": "        if (!isRoot && flags == None_NoProto &&\n            FinishStoreOnTypedArrayPrototype(object, receiver, propertyId, propertyOperationFlags, requestContext, result))",
        "S4 numeric-index store, primitive receiver": "        else if (flags == None_NoProto && FinishStoreOnTypedArrayPrototype(object, receiver, index, propertyOperationFlags, requestContext, &typedArrayResult))",
        "S5 property store, primitive receiver": "        else if (flags == None_NoProto && FinishStoreOnTypedArrayPrototype(object, receiver, propertyId, propertyOperationFlags, requestContext, &typedArrayResult))",
    }[key]
mutants = [("M1 " + k, "ops", site(k), site(k).replace("flags == None_NoProto", "false")) for k in ("S1 numeric-index store", "S2 cached property store", "S3 property store", "S4 numeric-index store, primitive receiver", "S5 property store, primitive receiver")]
mutants += [
 ("M6 off by one: index <= length", "tah", "        bool IsValidIntegerIndex(uint32 index) const { return index < GetLength(); }", "        bool IsValidIntegerIndex(uint32 index) const { return index <= GetLength(); }"),
 ("M6b every non-symbol key treated as a valid index", "tah", "            return !propertyRecord->IsSymbol() && propertyRecord->IsNumeric() && propertyRecord->GetNumericValue() < GetLength();", "            return !propertyRecord->IsSymbol() && GetLength() > 0;"),
 ("M7 immutable branch removed", "ops", "        if (IsImmutableBuffer(typedArray->GetArrayBuffer()))\n        {\n            JavascriptError::ThrowCantAssignIfStrictMode(propertyOperationFlags, scriptContext);\n            *result = FALSE;\n            return true;\n        }\n", ""),
 ("M8 same-receiver condition removed", "ops", "        if ((Var)typedArray == receiver)\n        {\n            return false;\n        }\n", ""),
 ("M9 finder never finds a typed array", "ta", "            if (VarIs<TypedArrayBase>(prototype))\n            {\n                return UnsafeVarTo<TypedArrayBase>(prototype);\n            }", "            if (false)\n            {\n                return UnsafeVarTo<TypedArrayBase>(prototype);\n            }"),
]
import sys
only = set(sys.argv[1:])
for name, f, old, new in mutants:
    if only and name.split()[0] not in only: continue
    assert FINAL[f].count(old) == 1, (name, FINAL[f].count(old))
    F[f].write_text(FINAL[f].replace(old, new), encoding="utf-8", newline="")
    t0 = time.time()
    b = subprocess.run(["mise", "exec", "--", "zig", "build", "-Dprofile=jit", "-Dwasm=true"], capture_output=True, text=True)
    r = subprocess.run(["out/jit/bin/ch", "test/typedarray/set-through-prototype-chain.js"], capture_output=True, text=True)
    text = r.stdout + r.stderr
    failing = [l.split(":")[0].strip() for l in text.split("\n") if ": got " in l]
    print("%-52s build %s (%d s) | %s | %d checks fail: %s" % (name, "ok" if b.returncode == 0 else "FAILED", time.time() - t0, ([l for l in text.split("\n") if l.strip()] or [""])[0][:40], len(failing), " ".join(failing)[:300]), flush=True)
    F[f].write_text(FINAL[f], encoding="utf-8", newline="")
b = subprocess.run(["mise", "exec", "--", "zig", "build", "-Dprofile=jit", "-Dwasm=true"], capture_output=True, text=True)
for m in ("", "-forceNative -off:simpleJit -bgJitDelay:0"):
    r = subprocess.run(["out/jit/bin/ch"] + m.split() + ["test/typedarray/set-through-prototype-chain.js"], capture_output=True, text=True)
    print("restored [%s]: build %s | %s" % (m or "default", "ok" if b.returncode == 0 else "FAILED", r.stdout.strip()[:40]), flush=True)
print("MUTATIONS_DONE")
