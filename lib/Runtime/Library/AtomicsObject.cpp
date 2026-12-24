//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeLibraryPch.h"
#include "Math/JavascriptMath.h"
#include "AtomicsOperations.h"

#define ATOMICS_FUNCTION_ENTRY_CHECKS(length, methodName) \
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault); \
        ARGUMENTS(args, callInfo); \
        ScriptContext* scriptContext = function->GetScriptContext(); \
        Assert(!(callInfo.Flags & CallFlags_New)); \
        Var undefinedVar = scriptContext->GetLibrary()->GetUndefined(); \
        (void)(length); \
        (void)(methodName); \
        (void)undefinedVar;

#define ATOMICS_OPT_ARG(idx) ((args.Info.Count > (idx)) ? args[(idx)] : undefinedVar)


namespace Js
{
    namespace
    {
        // Reinterpret the low 64 bits as a signed integer without relying on
        // an implementation-defined uint64-to-int64 conversion (same helper
        // as TypedArray.cpp's ToBigInt64Element).
        inline int64 BigInt64Bits(uint64 bits)
        {
            const uint64 int64Max = 0x7fffffffffffffffULL;
            if (bits <= int64Max)
            {
                return static_cast<int64>(bits);
            }
            const int64 int64Min = -0x7fffffffffffffffLL - 1;
            return static_cast<int64>(bits - (int64Max + 1)) + int64Min;
        }

        // ToBigInt64 for the Atomics.wait/waitAsync value argument. ToBigInt
        // performs the observable conversion (including user code); the wait
        // witness comparison then uses the wrapped low 64 bits.
        int64 ToBigInt64Value(Var value, ScriptContext *scriptContext)
        {
            return BigInt64Bits(JavascriptConversion::ToBigInt(value, scriptContext)->ToUInt64Low());
        }
    }

    ArrayBufferBase* AtomicsObject::ValidateIntegerTypedArray(Var typedArray, ScriptContext *scriptContext, bool waitable, bool requireShared, bool writeAccess)
    {
        if (!VarIs<TypedArrayBase>(typedArray))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedTypedArrayObject);
        }

        TypeId typeId = JavascriptOperators::GetTypeId(typedArray);
        if (waitable)
        {
            // ValidateIntegerTypedArray(waitable): only Int32Array and
            // BigInt64Array may host a waiter list. BigUint64Array and every
            // non-integer element type are rejected before index/value
            // coercion.
            if (typeId != TypeIds_Int32Array && typeId != TypeIds_Int64Array)
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_InvalidOperationOnTypedArray);
            }
        }
        else
        {
            if (!(typeId == TypeIds_Int8Array || typeId == TypeIds_Uint8Array || typeId == TypeIds_Int16Array ||
                typeId == TypeIds_Uint16Array || typeId == TypeIds_Int32Array || typeId == TypeIds_Uint32Array ||
                typeId == TypeIds_Int64Array || typeId == TypeIds_Uint64Array))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_InvalidOperationOnTypedArray);
            }
        }

        TypedArrayBase *typedArrayBase = UnsafeVarTo<TypedArrayBase>(typedArray);
        ArrayBufferBase* arrayBuffer = typedArrayBase->GetArrayBuffer();
        if (arrayBuffer == nullptr || !VarIsCorrectType(arrayBuffer))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedTypedArrayObject);
        }

        // ValidateTypedArray throws TypeError for a detached buffer and for a
        // view that became out of bounds after a resize.
        if (arrayBuffer->IsDetached() || typedArrayBase->IsOutOfBounds())
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_DetachedTypedArray);
        }

        // ValidateTypedArray step 4: write-mode Atomics reject an immutable
        // backing buffer before index or value coercion.
        if (writeAccess && IsImmutableBuffer(arrayBuffer))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedArrayBufferObject);
        }

        if (requireShared && !arrayBuffer->IsSharedArrayBuffer())
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedSharedArrayBufferObject);
        }

        return arrayBuffer;
    }

    uint32 AtomicsObject::ValidateAtomicAccess(Var typedArray, Var requestIndex, ScriptContext *scriptContext)
    {
        Assert(VarIs<TypedArrayBase>(typedArray));

        // TypedArrayLength is read before index coercion; a getter may resize
        // or grow the buffer, but the access is checked against the captured
        // length.
        uint32 length = VarTo<TypedArrayBase>(typedArray)->GetLength();
        uint32 accessIndex = ArrayBuffer::ToIndex(
            requestIndex, JSERR_InvalidTypedArrayIndex, scriptContext, ArrayBuffer::MaxArrayBufferLength, false);

        if (accessIndex >= length)
        {
            JavascriptError::ThrowRangeError(scriptContext, JSERR_InvalidTypedArrayIndex);
        }

        return accessIndex;
    }

    void AtomicsObject::CheckAtomicAccessStillValid(TypedArrayBase *typedArray, uint32 accessIndex, ScriptContext *scriptContext, const char16 *funcName)
    {
        // The index getter above can detach a non-shared buffer or shrink a
        // resizable one. Load has no value conversion, so this is its only
        // revalidation point. The value-coercing operations revalidate inside
        // their TypedArray helpers after the value conversion (RevalidateAtomicAccess
        // follows the conversion in the spec), so they must not call this early.
        if (typedArray->IsDetachedBuffer() || typedArray->IsOutOfBounds() || accessIndex >= typedArray->GetLength())
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_DetachedTypedArray, funcName);
        }
    }

    TypedArrayBase * AtomicsObject::ValidateAndGetTypedArray(Var typedArray, Var index, _Out_ uint32 *accessIndex, ScriptContext *scriptContext, bool waitable, bool requireShared, bool writeAccess)
    {
        ValidateIntegerTypedArray(typedArray, scriptContext, waitable, requireShared, writeAccess);
        uint32 i = ValidateAtomicAccess(typedArray, index, scriptContext);
        if (accessIndex != nullptr)
        {
            *accessIndex = i;
        }

        return VarTo<TypedArrayBase>(typedArray);
    }

    Var AtomicsObject::EntryAdd(RecyclableObject* function, CallInfo callInfo, ...)
    {
        ATOMICS_FUNCTION_ENTRY_CHECKS(3, "Atomics.add");

        uint32 accessIndex = 0;
        TypedArrayBase *typedArrayBase = ValidateAndGetTypedArray(ATOMICS_OPT_ARG(1), ATOMICS_OPT_ARG(2), &accessIndex, scriptContext, false, false, true /*writeAccess*/);
        return typedArrayBase->TypedAdd(accessIndex, ATOMICS_OPT_ARG(3));
    }

    Var AtomicsObject::EntryAnd(RecyclableObject* function, CallInfo callInfo, ...)
    {
        ATOMICS_FUNCTION_ENTRY_CHECKS(3, "Atomics.and");

        uint32 accessIndex = 0;
        TypedArrayBase *typedArrayBase = ValidateAndGetTypedArray(ATOMICS_OPT_ARG(1), ATOMICS_OPT_ARG(2), &accessIndex, scriptContext, false, false, true /*writeAccess*/);
        return typedArrayBase->TypedAnd(accessIndex, ATOMICS_OPT_ARG(3));
    }

    Var AtomicsObject::EntryCompareExchange(RecyclableObject* function, CallInfo callInfo, ...)
    {
        ATOMICS_FUNCTION_ENTRY_CHECKS(4, "Atomics.compareExchange");

        uint32 accessIndex = 0;
        TypedArrayBase *typedArrayBase = ValidateAndGetTypedArray(ATOMICS_OPT_ARG(1), ATOMICS_OPT_ARG(2), &accessIndex, scriptContext, false, false, true /*writeAccess*/);
        return typedArrayBase->TypedCompareExchange(accessIndex, ATOMICS_OPT_ARG(3), ATOMICS_OPT_ARG(4));
    }

    Var AtomicsObject::EntryExchange(RecyclableObject* function, CallInfo callInfo, ...)
    {
        ATOMICS_FUNCTION_ENTRY_CHECKS(3, "Atomics.exchange");

        uint32 accessIndex = 0;
        TypedArrayBase *typedArrayBase = ValidateAndGetTypedArray(ATOMICS_OPT_ARG(1), ATOMICS_OPT_ARG(2), &accessIndex, scriptContext, false, false, true /*writeAccess*/);
        return typedArrayBase->TypedExchange(accessIndex, ATOMICS_OPT_ARG(3));
    }

    Var AtomicsObject::EntryIsLockFree(RecyclableObject* function, CallInfo callInfo, ...)
    {
        ATOMICS_FUNCTION_ENTRY_CHECKS(1, "Atomics.isLockFree");
        double size = JavascriptConversion::ToInteger(ATOMICS_OPT_ARG(1), scriptContext);
        // TODO : Currently for the size 1, 2 and 4 we are treating them lock free, we will take a look at this later.
        // Size 8 (BigInt64Array/BigUint64Array elements) is lock free exactly
        // on 64-bit targets, where the 64-bit Interlocked* RMW primitives used
        // by AtomicsOperations are single-copy-atomic instructions (ARM64
        // LSE/cas, x64 lock-prefixed). The value is deterministic per build
        // and never changes during execution, as the spec requires.
#if defined(TARGET_64)
        const bool isLockFree8 = true;
#else
        const bool isLockFree8 = false;
#endif
        return (size == 1.0 || size == 2.0 || size == 4.0 || (size == 8.0 && isLockFree8)) ? scriptContext->GetLibrary()->GetTrue() : scriptContext->GetLibrary()->GetFalse();
    }

    Var AtomicsObject::EntryPause(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        Assert(!(callInfo.Flags & CallFlags_New));

        // ES2026 25.4.12: no argument validation or coercion, no observable
        // effect other than timing. Use the architecture spin-wait hint.
        // Order matters: clang defines both _M_ARM64 (via the target
        // defines) and __aarch64__, but only MSVC provides __yield
        // without <arm_acle.h>; use the asm form for clang/GCC first.
#if defined(__aarch64__)
        __asm__ __volatile__("yield" ::: "memory");
#elif defined(_M_ARM64)
        __yield();
#else
        YieldProcessor();
#endif
        return scriptContext->GetLibrary()->GetUndefined();
    }

    Var AtomicsObject::EntryLoad(RecyclableObject* function, CallInfo callInfo, ...)
    {
        ATOMICS_FUNCTION_ENTRY_CHECKS(2, "Atomics.load");

        uint32 accessIndex = 0;
        TypedArrayBase *typedArrayBase = ValidateAndGetTypedArray(ATOMICS_OPT_ARG(1), ATOMICS_OPT_ARG(2), &accessIndex, scriptContext);
        CheckAtomicAccessStillValid(typedArrayBase, accessIndex, scriptContext, _u("Atomics.load"));
        return typedArrayBase->TypedLoad(accessIndex);
    }

    Var AtomicsObject::EntryOr(RecyclableObject* function, CallInfo callInfo, ...)
    {
        ATOMICS_FUNCTION_ENTRY_CHECKS(3, "Atomics.or");

        uint32 accessIndex = 0;
        TypedArrayBase *typedArrayBase = ValidateAndGetTypedArray(ATOMICS_OPT_ARG(1), ATOMICS_OPT_ARG(2), &accessIndex, scriptContext, false, false, true /*writeAccess*/);
        return typedArrayBase->TypedOr(accessIndex, ATOMICS_OPT_ARG(3));
    }

    Var AtomicsObject::EntryStore(RecyclableObject* function, CallInfo callInfo, ...)
    {
        ATOMICS_FUNCTION_ENTRY_CHECKS(3, "Atomics.store");

        uint32 accessIndex = 0;
        TypedArrayBase *typedArrayBase = ValidateAndGetTypedArray(ATOMICS_OPT_ARG(1), ATOMICS_OPT_ARG(2), &accessIndex, scriptContext, false, false, true /*writeAccess*/);
        return typedArrayBase->TypedStore(accessIndex, ATOMICS_OPT_ARG(3));
    }

    Var AtomicsObject::EntrySub(RecyclableObject* function, CallInfo callInfo, ...)
    {
        ATOMICS_FUNCTION_ENTRY_CHECKS(3, "Atomics.sub");

        uint32 accessIndex = 0;
        TypedArrayBase *typedArrayBase = ValidateAndGetTypedArray(ATOMICS_OPT_ARG(1), ATOMICS_OPT_ARG(2), &accessIndex, scriptContext, false, false, true /*writeAccess*/);
        return typedArrayBase->TypedSub(accessIndex, ATOMICS_OPT_ARG(3));
    }

    Var AtomicsObject::EntryWait(RecyclableObject* function, CallInfo callInfo, ...)
    {
        ATOMICS_FUNCTION_ENTRY_CHECKS(3, "Atomics.wait");

        uint32 accessIndex = 0;
        TypedArrayBase *typedArrayBase = ValidateAndGetTypedArray(ATOMICS_OPT_ARG(1), ATOMICS_OPT_ARG(2), &accessIndex, scriptContext, true /*waitable*/, true /*requireShared*/);

        // Waitable views are Int32Array (ToInt32 value) or BigInt64Array
        // (ToBigInt64 value); the raw int64 witness is read under the waiter
        // list lock below.
        const bool isBigInt64 = JavascriptOperators::GetTypeId(typedArrayBase) == TypeIds_Int64Array;
        int32 value = 0;
        int64 bigValue = 0;
        if (isBigInt64)
        {
            bigValue = ToBigInt64Value(ATOMICS_OPT_ARG(3), scriptContext);
        }
        else
        {
            value = JavascriptConversion::ToInt32(ATOMICS_OPT_ARG(3), scriptContext);
        }
        double timeoutMs = 0.0;
        bool infiniteTimeout = true;

        if (args.Info.Count > 4 && !JavascriptOperators::IsUndefinedObject(args[4]))
        {
            double t = JavascriptConversion::ToNumber(args[4], scriptContext);
            if (!(NumberUtilities::IsNan(t) || JavascriptNumber::IsPosInf(t)))
            {
                infiniteTimeout = false;
                if (!JavascriptNumber::IsNegInf(t) && t > 0.0)
                {
                    timeoutMs = t;
                }
            }
        }

        if (!AgentOfBuffer::AgentCanSuspend(scriptContext))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_CannotSuspendBuffer);
        }

        const uint32 bytesPerElement = typedArrayBase->GetBytesPerElement();
        Assert(bytesPerElement == 4 || bytesPerElement == 8);
        uint32 bufferIndex = (accessIndex * bytesPerElement) + typedArrayBase->GetByteOffset();
        Assert(bufferIndex < typedArrayBase->GetArrayBuffer()->GetByteLength());
        SharedArrayBuffer *sharedArrayBuffer = typedArrayBase->GetArrayBuffer()->GetAsSharedArrayBuffer();
        WaiterList *waiterList = sharedArrayBuffer->GetWaiterList(bufferIndex);

        bool notEqual = false;
        bool awoken = false;

        {
            AutoCriticalSection autoCS(waiterList->GetCriticalSectionForAccess());

            if (isBigInt64)
            {
                int64 w = AtomicsOperations::Load<int64>((int64*)typedArrayBase->GetByteBuffer() + accessIndex);
                notEqual = (bigValue != w);
            }
            else
            {
                int32 w = AtomicsOperations::Load<int32>((int32*)typedArrayBase->GetByteBuffer() + accessIndex);
                notEqual = (value != w);
            }

            if (!notEqual)
            {
                DWORD_PTR agent = (DWORD_PTR)scriptContext;
                Assert(sharedArrayBuffer->GetSharedContents()->IsValidAgent(agent));
#pragma prefast(suppress:__WARNING_CALLER_FAILING_TO_HOLD, "This is a prefast false-positive caused by it being unable to identify that the critical section used here is the same as the one held by the AutoCriticalSection")
                awoken = waiterList->AddAndSuspendWaiter(agent, timeoutMs, infiniteTimeout, scriptContext->GetThreadContext());
            }
        }

        if (scriptContext->GetThreadContext()->IsExecutionDisabled())
        {
            scriptContext->GetThreadContext()->CheckScriptInterrupt();
        }

        if (notEqual)
        {
            return scriptContext->GetLibrary()->CreateStringFromCppLiteral(_u("not-equal"));
        }

        return awoken ? scriptContext->GetLibrary()->CreateStringFromCppLiteral(_u("ok"))
            : scriptContext->GetLibrary()->CreateStringFromCppLiteral(_u("timed-out"));
    }

    Var AtomicsObject::CreateWaitAsyncResult(ScriptContext *scriptContext, bool async, Var value)
    {
        JavascriptLibrary* library = scriptContext->GetLibrary();
        DynamicObject* result = library->CreateObject();
        PropertyId asyncId = scriptContext->GetOrAddPropertyIdTracked(_u("async"));
        PropertyDescriptor descriptor;
        descriptor.SetWritable(true);
        descriptor.SetEnumerable(true);
        descriptor.SetConfigurable(true);

        descriptor.SetValue(async ? library->GetTrue() : library->GetFalse());
        JavascriptObject::DefineOwnPropertyHelper(result, asyncId, descriptor, scriptContext);
        descriptor.SetValue(value);
        JavascriptObject::DefineOwnPropertyHelper(result, PropertyIds::value, descriptor, scriptContext);
        return result;
    }

    Var AtomicsObject::EntryWaitAsync(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        Assert(!(callInfo.Flags & CallFlags_New));

        // DoWait(async): ValidateIntegerTypedArray (waitable = Int32Array or
        // BigInt64Array, shared only), then ValidateAtomicAccess captures
        // TypedArrayLength before ToIndex(index), then value (ToInt32 or
        // ToBigInt64 by element type), then timeout. Missing arguments
        // default to undefined/0/infinite like the rest of the Atomics
        // family; the typed-array argument itself must throw TypeError, not
        // RangeError. For BigInt64Array a missing value is a TypeError
        // (ToBigInt(undefined)).
        JavascriptLibrary* library = scriptContext->GetLibrary();
        Var undefinedVar = library->GetUndefined();
        Var typedArray = args.Info.Count > 1 ? args[1] : undefinedVar;
        Var index = args.Info.Count > 2 ? args[2] : undefinedVar;
        Var valueArg = args.Info.Count > 3 ? args[3] : undefinedVar;
        Var timeoutArg = args.Info.Count > 4 ? args[4] : undefinedVar;

        uint32 accessIndex = 0;
        TypedArrayBase *typedArrayBase = ValidateAndGetTypedArray(
            typedArray, index, &accessIndex, scriptContext, true /*waitable*/, true /*requireShared*/);

        // Waitable views are Int32Array (ToInt32 value) or BigInt64Array
        // (ToBigInt64 value); the raw int64 witness is read under the waiter
        // list lock below.
        const bool isBigInt64 = JavascriptOperators::GetTypeId(typedArrayBase) == TypeIds_Int64Array;
        int32 value = 0;
        int64 bigValue = 0;
        if (isBigInt64)
        {
            bigValue = ToBigInt64Value(valueArg, scriptContext);
        }
        else
        {
            value = JavascriptConversion::ToInt32(valueArg, scriptContext);
        }

        double timeoutNumber = JavascriptConversion::ToNumber(timeoutArg, scriptContext);
        bool infiniteTimeout = NumberUtilities::IsNan(timeoutNumber) || JavascriptNumber::IsPosInf(timeoutNumber);
        double realTimeout = 0;
        if (!infiniteTimeout && !JavascriptNumber::IsNegInf(timeoutNumber) && timeoutNumber > 0)
        {
            realTimeout = timeoutNumber;
        }

        const uint32 bytesPerElement = typedArrayBase->GetBytesPerElement();
        Assert(bytesPerElement == 4 || bytesPerElement == 8);
        uint32 bufferIndex = (accessIndex * bytesPerElement) + typedArrayBase->GetByteOffset();
        Assert(bufferIndex < typedArrayBase->GetArrayBuffer()->GetByteLength());
        SharedArrayBuffer *sharedArrayBuffer = typedArrayBase->GetArrayBuffer()->GetAsSharedArrayBuffer();
        WaiterList *waiterList = sharedArrayBuffer->GetWaiterList(bufferIndex);

        JavascriptSharedArrayBuffer* rootBuffer = static_cast<JavascriptSharedArrayBuffer*>(sharedArrayBuffer);
        JavascriptPromiseCapability* capability = JavascriptPromise::NewPromiseCapability(
            scriptContext->GetLibrary()->GetPromiseConstructor(), scriptContext);
        AtomicsAsyncWaiter* waiter = RecyclerNew(
            scriptContext->GetRecycler(), AtomicsAsyncWaiter, rootBuffer, capability, scriptContext);

        // A finite positive timeout is schedulable only when the host installed
        // the optional timer continuation callback. Without it (or while TTD is
        // recording/replaying -- the host timer queue is not modeled there) the
        // promise stays pending until notify: the S6b documented fallback.
        // TTD status: recording verified (finite timeouts stay pending, no
        // delayed-task scheduling); replay is not exercisable in the current
        // ch host due to a pre-existing host replay assert, so no replay
        // behavior is claimed; the release (non-TTD) path resolves normally.
        const bool scheduleTimeout =
            realTimeout > 0 && library->HasNativeHostTimerContinuationCallback()
#if ENABLE_TTD
            && !scriptContext->ShouldPerformRecordOrReplayAction()
#endif
            ;

        // S6e: when the shared content is marked cross-runtime (a host
        // extracted a content handle / created a wrapper from one) a foreign
        // ThreadContext may notify this waiter. The foreign notify cannot
        // touch this runtime's GC state, so it only sets the token's
        // wake-request latch; a monitor task scheduled here through the same
        // timer callback polls that latch and resolves "ok" on this thread.
        // Ordinary single-runtime waitAsync never gains polling: the host
        // timer callback must exist and the content must be cross-runtime.
        // Under TTD (no host timer queue) cross-agent waits keep the S6b
        // pending-until-same-thread-notify behavior.
        const bool isCrossRuntime =
            sharedArrayBuffer->GetSharedContents() != nullptr &&
            sharedArrayBuffer->GetSharedContents()->IsCrossRuntime()
#if ENABLE_TTD
            && !scriptContext->ShouldPerformRecordOrReplayAction()
#endif
            ;
        const bool hasWakeupHook = scriptContext->GetThreadContext()->HasCrossAgentWakeupCallback();
        const bool useDirectWakeup = isCrossRuntime && hasWakeupHook;
        const bool scheduleMonitor =
            isCrossRuntime &&
            !hasWakeupHook &&
            library->HasNativeHostTimerContinuationCallback();
        // No direct hook and no timer callback: remember the native token so a
        // later JsSetCrossAgentWakeupCallback can promote this waiter in place
        // instead of leaving it permanently unmonitored/deaf.
        const bool trackPendingPromotion =
            isCrossRuntime &&
            !hasWakeupHook &&
            !library->HasNativeHostTimerContinuationCallback();

        struct AutoWakeupHandleGuard
        {
            CrossAgentWakeupHandle* handle;
            ThreadContext* threadContext;
            AtomicsAsyncWaiter* registeredWaiter;
            AutoWakeupHandleGuard() : handle(nullptr), threadContext(nullptr), registeredWaiter(nullptr) {}
            ~AutoWakeupHandleGuard()
            {
                if (registeredWaiter != nullptr && threadContext != nullptr)
                {
                    registeredWaiter->SetOnCrossAgentWaiterList(false);
                    threadContext->UnregisterCrossAgentWaiter(registeredWaiter);
                    registeredWaiter = nullptr;
                }
                if (handle != nullptr)
                {
                    handle->Release();
                    handle = nullptr;
                }
            }
        } directWakeupGuard;

        if (useDirectWakeup)
        {
            directWakeupGuard.handle = scriptContext->GetThreadContext()->RetainCrossAgentWakeupHandle();
            if (directWakeupGuard.handle != nullptr)
            {
                directWakeupGuard.threadContext = scriptContext->GetThreadContext();
                directWakeupGuard.threadContext->RegisterCrossAgentWaiter(waiter);
                waiter->SetOnCrossAgentWaiterList(true);
                directWakeupGuard.registeredWaiter = waiter;
            }
        }

        bool notEqual = false;
        bool immediateTimeout = false;
        AtomicsAsyncWaiterRegistration* registration = nullptr;
        {
            AutoCriticalSection autoCS(waiterList->GetCriticalSectionForAccess());

            if (isBigInt64)
            {
                int64 witness = AtomicsOperations::Load<int64>((int64*)typedArrayBase->GetByteBuffer() + accessIndex);
                notEqual = (bigValue != witness);
            }
            else
            {
                int32 witness = AtomicsOperations::Load<int32>((int32*)typedArrayBase->GetByteBuffer() + accessIndex);
                notEqual = (value != witness);
            }

            if (!notEqual)
            {
                if (!infiniteTimeout && realTimeout == 0)
                {
                    immediateTimeout = true;
                }
                else
                {
                    // Register while holding the waiter-list lock so a concurrent notify
                    // cannot miss the waiter. The record is rooted by rootBuffer; the
                    // native token identifies it to notify and to the finalizer.
                    // In polling mode `monitored` starts false and is published only
                    // after the monitor task is created and enqueued below. Under direct
                    // wakeup mode (`J-P1-5`), the waiter is already on the runtime's
                    // wakeup list with a retained wakeup handle, so `monitored` is
                    // published immediately without starting the 2 ms polling loop.
                    const bool directMonitored = (directWakeupGuard.handle != nullptr);
                    registration = rootBuffer->AddAsyncWaiter(
                        waiter, scriptContext, scriptContext->GetThreadContext(), directMonitored);
                    if (directMonitored)
                    {
                        registration->wakeupHandle = directWakeupGuard.handle;
                        directWakeupGuard.handle = nullptr;
                        directWakeupGuard.registeredWaiter = nullptr;
                    }
                    waiterList->AddAsyncWaiter(registration);
                    if (scheduleTimeout || scheduleMonitor || directMonitored || trackPendingPromotion)
                    {
                        // Cache the native links while still under the lock so the
                        // timeout/monitor/wakeup paths can claim this registration later.
                        waiter->SetRegistration(registration);
                    }
                }
            }
        }

        if (registration != nullptr && trackPendingPromotion)
        {
            scriptContext->GetThreadContext()->RegisterPendingCrossAgentWaiter(registration);
        }

        if (notEqual)
        {
            return CreateWaitAsyncResult(scriptContext, false,
                scriptContext->GetLibrary()->CreateStringFromCppLiteral(_u("not-equal")));
        }

        if (immediateTimeout)
        {
            return CreateWaitAsyncResult(scriptContext, false,
                scriptContext->GetLibrary()->CreateStringFromCppLiteral(_u("timed-out")));
        }

        if (scheduleTimeout)
        {
            // ceil to whole milliseconds (a sub-millisecond wait rounds up to
            // 1 ms, so it can never reproduce the synchronous timed-out fast
            // path), clamped to UINT32_MAX ms (~49.7 days). Task
            // creation/enqueue failure (OOM) leaves the registration intact:
            // the promise stays pending and notify still works -- the
            // no-callback fallback.
            double ceilMs = JavascriptMath::Ceil(realTimeout);
            unsigned int delayMilliseconds =
                ceilMs >= (double)UINT32_MAX ? UINT32_MAX : (unsigned int)ceilMs;
            AtomicsWaitAsyncTimeoutTaskFunction* timeoutTask =
                library->CreateAtomicsWaitAsyncTimeoutTaskFunction(waiter);
            library->EnqueueDelayedTask(timeoutTask, delayMilliseconds);
            waiter->SetTimeoutTask(timeoutTask);
        }

        if (scheduleMonitor)
        {
            // Bounded-interval poll task; it re-enqueues itself while the
            // wait is pending and stops once settled/released. Create and
            // enqueue FIRST, then publish `monitored`: on task-creation OOM
            // the exception propagates and the registration keeps the S6b
            // contract (foreign notifies skip it, uncounted; same-thread
            // notify still resolves). This thread is the only drainer of the
            // host queue, so the task cannot run before publication
            // completes. A foreign notify that raced inside the (tiny)
            // registration-to-publication window simply skipped the waiter,
            // exactly as if it had arrived before registration.
            AtomicsWaitAsyncMonitorTaskFunction* monitorTask =
                library->CreateAtomicsWaitAsyncMonitorTaskFunction(waiter);
            library->EnqueueDelayedTask(monitorTask,
                AtomicsAsyncWaiter::MonitorPollIntervalMs);
            waiter->SetMonitorTask(monitorTask);
            {
                AutoCriticalSection autoCS(waiterList->GetCriticalSectionForAccess());
                registration->monitored = true;
            }
        }

        return CreateWaitAsyncResult(scriptContext, true, capability->GetPromise());
    }

    Var AtomicsObject::EntryNotify(RecyclableObject* function, CallInfo callInfo, ...)
    {
        // Atomics.notify ( typedArray [ , index [ , count ] ] ): index and count are optional
        // (an absent index is ToIndex(undefined), i.e. 0).
        ATOMICS_FUNCTION_ENTRY_CHECKS(0, "Atomics.notify");

        uint32 accessIndex = 0;
        Var viewArg = (args.Info.Count > 1) ? args[1] : scriptContext->GetLibrary()->GetUndefined();
        Var indexArg = (args.Info.Count > 2) ? args[2] : scriptContext->GetLibrary()->GetUndefined();
        TypedArrayBase *typedArrayBase = ValidateAndGetTypedArray(viewArg, indexArg, &accessIndex, scriptContext, true /*waitable*/);
        int32 count = INT_MAX;
        if (args.Info.Count > 3 && !JavascriptOperators::IsUndefinedObject(args[3]))
        {
            // ToIntegerOrInfinity, then clamp to the int32 count the waiter list
            // accepts. NaN -> +0 (test262 count-from-nans); +Infinity and any
            // value above INT_MAX mean "wake all"; -Infinity and <= 0 mean none.
            double d = JavascriptConversion::ToInteger(args[3], scriptContext);
            if (JavascriptNumber::IsPosInf(d) || d > (double)INT_MAX)
            {
                count = INT_MAX;
            }
            else if (JavascriptNumber::IsNegInf(d) || d <= 0)
            {
                count = 0;
            }
            else
            {
                count = (int32)d;
            }
        }

        // ES2020: notify accepts a non-shared Int32Array or BigInt64Array,
        // evaluates count, then returns zero because there is no shared
        // waiter list.
        if (!typedArrayBase->GetArrayBuffer()->IsSharedArrayBuffer())
        {
            return JavascriptNumber::ToVar(0, scriptContext);
        }

        const uint32 bytesPerElement = typedArrayBase->GetBytesPerElement();
        Assert(bytesPerElement == 4 || bytesPerElement == 8);
        uint32 bufferIndex = (accessIndex * bytesPerElement) + typedArrayBase->GetByteOffset();
        Assert(bufferIndex < typedArrayBase->GetArrayBuffer()->GetByteLength());
        SharedArrayBuffer *sharedArrayBuffer = typedArrayBase->GetArrayBuffer()->GetAsSharedArrayBuffer();
        WaiterList *waiterList = sharedArrayBuffer->GetWaiterList(bufferIndex);

        uint32 removed = 0;
        AtomicsAsyncWaiterRegistration* asyncAwoken = nullptr;
        ForeignWakeupBatch foreignWakeups;
        void* threadContext = scriptContext->GetThreadContext();
        {
            AutoCriticalSection autoCS(waiterList->GetCriticalSectionForAccess());
            removed = waiterList->RemoveAndWakeWaiters(count, threadContext, &asyncAwoken, &foreignWakeups);
        }

        // Invoke foreign wakeup callbacks strictly AFTER releasing WaiterList::csForAccess.
        foreignWakeups.InvokeAndRelease();

        // RemoveAndWakeWaiters prepends to the handoff list. Reverse it so
        // promises resolve in waiter-list (FIFO) order.
        AtomicsAsyncWaiterRegistration* fifoAwoken = nullptr;
        while (asyncAwoken != nullptr)
        {
            AtomicsAsyncWaiterRegistration* next = asyncAwoken->nextAwoken;
            asyncAwoken->nextAwoken = fifoAwoken;
            fifoAwoken = asyncAwoken;
            asyncAwoken = next;
        }
        asyncAwoken = fifoAwoken;

        // Resolve outside the critical section: promise resolution allocates and
        // may enqueue reactions. Same-ThreadContext cross-realm waiters are
        // allowed; their promise is resolved through the record's own
        // ScriptContext.
        while (asyncAwoken != nullptr)
        {
            AtomicsAsyncWaiterRegistration* registration = asyncAwoken;
            asyncAwoken = registration->nextAwoken;
            // A same-ThreadContext handoff token was never latched into a
            // notify-pass FIFO chain (only the foreign branch chains, and it
            // removes the token from the list), so its pass links are
            // permanently null -- reading them here needs no CS.
            Assert(registration->passPrev == nullptr && registration->passNext == nullptr);
            AtomicsAsyncWaiter* waiter = registration->record;
            if (!waiter->IsSettled() && registration->threadContext == threadContext)
            {
                waiter->ResolveOk(); // releases the registration token
            }
            else
            {
                waiter->Abandon();
            }
        }

        return JavascriptNumber::ToVar(removed, scriptContext);
    }

    Var AtomicsObject::EntryXor(RecyclableObject* function, CallInfo callInfo, ...)
    {
        ATOMICS_FUNCTION_ENTRY_CHECKS(3, "Atomics.xor");

        uint32 accessIndex = 0;
        TypedArrayBase *typedArrayBase = ValidateAndGetTypedArray(ATOMICS_OPT_ARG(1), ATOMICS_OPT_ARG(2), &accessIndex, scriptContext, false, false, true /*writeAccess*/);
        return typedArrayBase->TypedXor(accessIndex, ATOMICS_OPT_ARG(3));
    }
}
