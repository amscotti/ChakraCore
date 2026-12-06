//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

namespace Js
{
    struct InterpreterHaltState;

    class DebugManager
    {
        friend class RecyclableObjectDisplay;
        friend class RecyclableArrayWalker;
        template <typename TData> friend class RecyclableCollectionObjectWalker;
        template <typename TData> friend class RecyclableCollectionObjectDisplay;
        friend class RecyclableKeyValueDisplay;
        friend class ProbeContainer;

    private:
        InterpreterHaltState* pCurrentInterpreterLocation; // NULL if not Halted at a Probe
        DWORD_PTR secondaryCurrentSourceContext;           // For resolving ambiguity among generated files, e.g. eval, anonymous, etc.
        uint32 debugSessionNumber;                          // A unique number, which will be used to sync all probecontainer when on break
        RecyclerRootPtr<Js::DynamicObject> pConsoleScope;
        ThreadContext* pThreadContext;
        bool isAtDispatchHalt;
        PageAllocator diagnosticPageAllocator;

        int evalCodeRegistrationCount;
        int anonymousCodeRegistrationCount;
        int jscriptBlockRegistrationCount;
        bool isDebuggerAttaching;
        DebuggingFlags debuggingFlags;
        UINT nextBreakPointId;
        DWORD localsDisplayFlags;
        void * dispatchHaltFrameAddress;
    public:
        StepController stepController;
        AsyncBreakController asyncBreakController;
        PropertyId mutationNewValuePid;                    // Holds the property id of $newValue$ property for object mutation breakpoint
        PropertyId mutationPropertyNamePid;                // Holds the property id of $propertyName$ property for object mutation breakpoint
        PropertyId mutationTypePid;                        // Holds the property id of $mutationType$ property for object mutation breakpoint

        DebugManager(ThreadContext* _pThreadContext, AllocationPolicyManager * allocationPolicyManager);
        ~DebugManager();
        void Close();

        DebuggingFlags* GetDebuggingFlags();
        intptr_t GetDebuggingFlagsAddr() const;

        bool IsAtDispatchHalt() const { return this->isAtDispatchHalt; }
        void SetDispatchHalt(bool set) { this->isAtDispatchHalt = set; }

        ReferencedArenaAdapter* GetDiagnosticArena();
        DWORD_PTR AllocateSecondaryHostSourceContext();
        void SetCurrentInterpreterLocation(InterpreterHaltState* pHaltState);
        void UnsetCurrentInterpreterLocation();
        bool IsMatchTopFrameStackAddress(DiagStackFrame* frame) const;
        uint32 GetDebugSessionNumber() const { return debugSessionNumber; }
#ifdef ENABLE_MUTATION_BREAKPOINT
        MutationBreakpoint* GetActiveMutationBreakpoint() const;
#endif
        DynamicObject* GetConsoleScope(ScriptContext* scriptContext);
        FrameDisplay *GetFrameDisplay(ScriptContext* scriptContext, DynamicObject* scopeAtZero, DynamicObject* scopeAtOne);
        void UpdateConsoleScope(DynamicObject* copyFromScope, ScriptContext* scriptContext);
        PageAllocator * GetDiagnosticPageAllocator() { return &this->diagnosticPageAllocator; }
        void SetDispatchHaltFrameAddress(void * returnAddress) { this->dispatchHaltFrameAddress = returnAddress; }
        DWORD_PTR GetDispatchHaltFrameAddress() const { return (DWORD_PTR)this->dispatchHaltFrameAddress; }
#if DBG
        void ValidateDebugAPICall();
#endif
        void SetDebuggerAttaching(bool attaching) { this->isDebuggerAttaching = attaching; }
        bool IsDebuggerAttaching() const { return this->isDebuggerAttaching; }

        enum DynamicFunctionType
        {
            DFT_EvalCode,
            DFT_AnonymousCode,
            DFT_JScriptBlock
        };

        int GetNextId(DynamicFunctionType eFunc)
        {
            switch (eFunc)
            {
            case DFT_EvalCode: return ++evalCodeRegistrationCount;
            case DFT_AnonymousCode: return ++anonymousCodeRegistrationCount;
            case DFT_JScriptBlock: return ++jscriptBlockRegistrationCount;
            }

            return -1;
        }

        UINT GetNextBreakpointId()
        {
            return ++nextBreakPointId;
        }

        enum LocalsDisplayFlags
        {
            LocalsDisplayFlags_None = 0x0,
            LocalsDisplayFlags_NoGroupMethods = 0x1
        };

        void SetLocalsDisplayFlags(LocalsDisplayFlags localsDisplayFlags)
        {
            this->localsDisplayFlags |= localsDisplayFlags;
        }

        bool IsLocalsDisplayFlagsSet(LocalsDisplayFlags localsDisplayFlags)
        {
            return (this->localsDisplayFlags & localsDisplayFlags) == (DWORD)localsDisplayFlags;
        }
    };

    /*
     * Ownership record (doc/memory-management.md section 3) for DiagAsyncStackTraceNode:
     * - Resource / creation call: DiagAsyncStackTraceNode (RecyclerNewStructZ),
     *   DiagAsyncStackFrame[] (RecyclerNewArray), and UTF-16 char16[] copies
     *   (RecyclerNewArrayLeaf) created in DiagOnPromiseReactionRegistered.
     * - Domain / allocator: ScriptContext Recycler GC heap. All pointer fields use Field(...)
     *   write barriers; description points to static string literals ("await" / "Promise.then").
     *   No native allocations or custom finalizers.
     * - Owner / transfer / publication: Published onto JavascriptPromiseReaction::asyncStackTrace
     *   (shared across resolveReaction and rejectReaction for one PerformPromiseThen call) and
     *   temporarily published onto ThreadContext::recyclableData->currentAsyncStackTrace via
     *   stack RAII AutoAsyncStackTrace while EntryReactionTaskFunction runs.
     * - Borrow invalidation: Recycler traces live reactions and recyclableData->currentAsyncStackTrace;
     *   copied char16 buffers decouple snapshot lifetime from FunctionBody/SourceContextInfo.
     * - Reentrancy / user code: Capture uses read-only JavascriptStackWalker and suspended
     *   JavascriptGenerator frame metadata; zero user JS runs.
     * - Thread/context: Single bound runtime owner thread.
     * - Failure / cleanup: Unreachable chains are swept by Recycler; AutoAsyncStackTrace restores
     *   the previous chain pointer on normal exit and JS exception unwind.
     * - Bounds: maxDepth clamped to 64 (0 disables with zero allocation); max 32 frames per level;
     *   parent chain trimmed to <= maxDepth headers on registration to prevent unbounded retention.
     */
    struct DiagAsyncStackFrame
    {
        Field(const char16*) functionName;
        Field(uint32) functionNameLength;
        Field(uint32) scriptId;
        Field(const char16*) url;
        Field(uint32) urlLength;
        Field(int32) lineNumber;
        Field(int32) columnNumber;
    };

    struct DiagAsyncStackTraceNode
    {
        Field(DiagAsyncStackTraceNode*) parent;
        Field(const char*) description;
        Field(DiagAsyncStackFrame*) frames;
        Field(uint32) frameCount;
        Field(uint32) depth;
    };

    /*
     * Ownership record (doc/memory-management.md section 3) for DiagCpuProfiler:
     * - Resource / creation call: DiagCpuProfiler allocated on the native C++ heap
     *   (new (std::nothrow)) in DiagCpuProfiler::CreateAndStart, owning a native call-tree trie,
     *   sample/timestamp vectors, synchronization primitives, and one std::thread sampler thread.
     * - Domain / allocator: Native C++ heap (operator new/delete) and OS thread. Zero Recycler
     *   allocations on the sampler thread or during CaptureSample().
     * - Owner / transfer / publication: Owned exclusively by ThreadContext::cpuProfiler.
     *   Published only after sampler thread starts cleanly; cleared to nullptr only after join().
     * - Thread/context: Sampler thread ONLY waits on stopCv and sets ThreadContext's atomic
     *   cpuProfileSamplePending flag (release store). It never touches Recycler, ScriptContext,
     *   JS stacks, or trie containers. JS/owner thread exclusively mutates the trie at GC-safe
     *   points (interpreter entry, backward branches, CheckScriptInterrupt, ProbeStack) and
     *   owns creation, serialization, stop/join, and deletion.
     * - Failure / teardown: Partial startup (std::thread failure / OOM) rolls back before
     *   publication. JsDiagStopCpuProfiler, JsDisposeRuntime, ThreadContext::CloseForJSRT, and
     *   ThreadContext::~ThreadContext all call ThreadContext::StopAndDestroyCpuProfiler() to
     *   join the sampler thread and delete the profiler before ThreadContext destruction.
     * - Bounds: interval default 1000 us if 0, clamped to [100, 10000000] us; max stack depth 128;
     *   max 100000 trie nodes and 1000000 samples (excess samples dropped gracefully).
     */
    class DiagCpuProfiler;

    bool DiagStartCpuProfiler(ThreadContext* threadContext, uint32 samplingIntervalMicros);
    JavascriptString* DiagStopCpuProfilerAndFormatJson(ThreadContext* threadContext, ScriptContext* scriptContext);
    JavascriptString* DiagFormatAsyncStackTraceJson(ThreadContext* threadContext, ScriptContext* scriptContext);
}

class AutoSetDispatchHaltFlag
{
public:
    AutoSetDispatchHaltFlag(Js::ScriptContext *scriptContext, ThreadContext *threadContext);
    ~AutoSetDispatchHaltFlag();
private:
    // Primary reason for caching both because once we break to debugger our engine is open for re-entrancy. That means the
    // connection to scriptcontet to threadcontext can go away (imagine the GC is called when we are broken)
    Js::ScriptContext * m_scriptContext;
    ThreadContext * m_threadContext;
};

