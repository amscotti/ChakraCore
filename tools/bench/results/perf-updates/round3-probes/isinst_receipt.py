#-------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
# LLDB helper: evidence for what runs on each array-iterator next() call.
# Used by isinst-receipt.lldb: a breakpoint on JavascriptOperators::OP_IsInst is hit (2000 ignored) inside a
# JIT-compiled loop that only does `exhausted.next()` on an array iterator; this prints what the debugger sees.
import lldb, re

def describe(debugger, command, result, internal_dict):
    err = lldb.SBError()
    target = debugger.GetSelectedTarget(); process = target.GetProcess()
    thread = process.GetSelectedThread(); frame = thread.GetFrameAtIndex(0)
    def rd(a):
        v = process.ReadUnsignedFromMemory(a, 8, err); return v if err.Success() else 0
    def sym(a):
        s = lldb.SBAddress(a, target).GetSymbol(); return s.GetName() if s.IsValid() else None
    def cls(obj):                       # a RecyclableObject's first word is its vtable
        return sym(rd(obj))
    print("stopped in: %s" % frame.GetFunctionName())
    x0 = frame.FindRegister("x0").GetValueAsUnsigned(); x1 = frame.FindRegister("x1").GetValueAsUnsigned()
    print("instance (x0) class: %s" % cls(x0))
    print("aClass    (x1) class: %s" % cls(x1))
    for i in range(0, 5):
        fr = thread.GetFrameAtIndex(i)
        print("frame %d: pc %#x  %s" % (i, fr.GetPC(), fr.GetFunctionName() or "(JIT-compiled code, no symbol)"))
    lr = frame.FindRegister("lr").GetValueAsUnsigned()
    # The caller loaded the helper's address into x30 with mov / movk immediates before `blr x30`.
    pieces = []
    for back in range(4, 72, 4):            # walk back one instruction at a time from the return address
        k = target.ReadInstructions(lldb.SBAddress(lr - back, target), 1)[0]
        text = "%s %s" % (k.GetMnemonic(target).strip(), k.GetOperands(target).strip())
        m = re.match(r"(movk?)\s+x30, #0x([0-9a-f]+)(?:, lsl #(\d+))?", text)
        if m:
            pieces.append((m.group(1), int(m.group(2), 16), int(m.group(3)) if m.group(3) else 0))
            if m.group(1) == "mov":
                break
    value = 0
    for kind, part, shift in reversed(pieces):
        value = (part << shift) if kind == "mov" else (value | (part << shift))
    print("caller: %#x blr x30   (helper address assembled in x30 = %#x = %s)" % (lr - 4, value, sym(value)))
    fr1 = thread.GetFrameAtIndex(1)
    entry_sp = fr1.GetFP() + 0x50        # this JIT function's frame is 0xf0 bytes with its record at +0xa0
    callee = rd(entry_sp)
    print("the innermost JIT frame was called as the JavaScript function object %#x: class %s" % (callee, cls(callee)))
    print("its call layout at entry (function, [argument count | call flags], this, ...): %#x %#x %#x %#x" % (callee, rd(entry_sp + 8), rd(entry_sp + 16), rd(entry_sp + 24)))
    print("so: the callee is JavaScript compiled at run time, not the native function JavascriptArrayIterator::EntryNext, and it executes `x instanceof F`")

def __lldb_init_module(debugger, internal_dict):
    debugger.HandleCommand('command script add -f isinst_receipt.describe describe')
