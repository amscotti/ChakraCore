//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeDebugPch.h"

#ifdef ENABLE_SCRIPT_DEBUGGING
#include "Language/InterpreterStackFrame.h"
#include "Language/JavascriptStackWalker.h"
#include "Library/JavascriptAsyncFunction.h"
#include "Library/JavascriptGenerator.h"
#include "Library/JavascriptPromise.h"

// Guard against ChakraCore SAL macro `#define __valid` colliding with
// GCC 14 libstdc++ `<bits/parse_numbers.h>` (`using __valid = true_type;`)
// pulled in transitively by `<chrono>` / `<thread>`.
#pragma push_macro("__valid")
#undef __valid
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#pragma pop_macro("__valid")
namespace Js
{
    DebugManager::DebugManager(ThreadContext* _pThreadContext, AllocationPolicyManager * allocationPolicyManager) :
        pCurrentInterpreterLocation(nullptr),
        secondaryCurrentSourceContext(0),
        debugSessionNumber(0),
        pThreadContext(_pThreadContext),
        isAtDispatchHalt(false),
        mutationNewValuePid(Js::Constants::NoProperty),
        mutationPropertyNamePid(Js::Constants::NoProperty),
        mutationTypePid(Js::Constants::NoProperty),
        diagnosticPageAllocator(allocationPolicyManager, Js::Configuration::Global.flags, PageAllocatorType_Diag, 0),
        evalCodeRegistrationCount(0),
        anonymousCodeRegistrationCount(0),
        jscriptBlockRegistrationCount(0),
        isDebuggerAttaching(false),
        nextBreakPointId(0),
        localsDisplayFlags(LocalsDisplayFlags_None),
        dispatchHaltFrameAddress(nullptr)
    {
        Assert(_pThreadContext != nullptr);
#if DBG
        // diagnosticPageAllocator may be used in multiple thread, but it's usage is synchronized.
        diagnosticPageAllocator.SetDisableThreadAccessCheck();
        diagnosticPageAllocator.debugName = _u("Diagnostic");
#endif
    }

    void DebugManager::Close()
    {
        this->diagnosticPageAllocator.Close();

        if (this->pConsoleScope)
        {
            this->pConsoleScope.Unroot(this->pThreadContext->GetRecycler());
        }
#if DBG
        this->pThreadContext->EnsureNoReturnedValueList();
#endif
        this->pThreadContext = nullptr;
    }

    DebugManager::~DebugManager()
    {
        Assert(this->pThreadContext == nullptr);
    }

    DebuggingFlags* DebugManager::GetDebuggingFlags()
    {
        return &this->debuggingFlags;
    }

    intptr_t DebugManager::GetDebuggingFlagsAddr() const
    {
        return (intptr_t)&this->debuggingFlags;
    }

    ReferencedArenaAdapter* DebugManager::GetDiagnosticArena()
    {
        if (pCurrentInterpreterLocation)
        {
            return pCurrentInterpreterLocation->referencedDiagnosticArena;
        }
        return nullptr;
    }

    DWORD_PTR DebugManager::AllocateSecondaryHostSourceContext()
    {
        Assert(secondaryCurrentSourceContext < ULONG_MAX);
        return secondaryCurrentSourceContext++; // The context is not valid, use the secondary context for identify the function body for further use.
    }

    void DebugManager::SetCurrentInterpreterLocation(InterpreterHaltState* pHaltState)
    {
        Assert(pHaltState);
        Assert(!pCurrentInterpreterLocation);

        pCurrentInterpreterLocation = pHaltState;

        AutoAllocatorObjectPtr<ArenaAllocator, HeapAllocator> pDiagArena(HeapNew(ArenaAllocator, _u("DiagHaltState"), this->pThreadContext->GetPageAllocator(), Js::Throw::OutOfMemory), &HeapAllocator::Instance);
        AutoAllocatorObjectPtr<ReferencedArenaAdapter, HeapAllocator> referencedDiagnosticArena(HeapNew(ReferencedArenaAdapter, pDiagArena), &HeapAllocator::Instance);
        pCurrentInterpreterLocation->referencedDiagnosticArena = referencedDiagnosticArena;

        pThreadContext->GetRecycler()->RegisterExternalGuestArena(pDiagArena);
        debugSessionNumber++;

        pDiagArena.Detach();
        referencedDiagnosticArena.Detach();
    }

    void DebugManager::UnsetCurrentInterpreterLocation()
    {
        Assert(pCurrentInterpreterLocation);

        if (pCurrentInterpreterLocation)
        {
            // pCurrentInterpreterLocation->referencedDiagnosticArena could be null if we ran out of memory during SetCurrentInterpreterLocation
            if (pCurrentInterpreterLocation->referencedDiagnosticArena)
            {
                pThreadContext->GetRecycler()->UnregisterExternalGuestArena(pCurrentInterpreterLocation->referencedDiagnosticArena->Arena());
                pCurrentInterpreterLocation->referencedDiagnosticArena->DeleteArena();
                pCurrentInterpreterLocation->referencedDiagnosticArena->Release();
            }

            pCurrentInterpreterLocation = nullptr;
        }
    }

    bool DebugManager::IsMatchTopFrameStackAddress(DiagStackFrame* frame) const
    {
        return (frame != nullptr) && 
            (this->pCurrentInterpreterLocation != nullptr) &&
            (this->pCurrentInterpreterLocation->topFrame != nullptr) &&
            (this->pCurrentInterpreterLocation->topFrame->GetStackAddress() == frame->GetStackAddress());
    }

#ifdef ENABLE_MUTATION_BREAKPOINT
    MutationBreakpoint* DebugManager::GetActiveMutationBreakpoint() const
    {
        Assert(this->pCurrentInterpreterLocation);
        return this->pCurrentInterpreterLocation->activeMutationBP;
    }
#endif

    DynamicObject* DebugManager::GetConsoleScope(ScriptContext* scriptContext)
    {
        Assert(scriptContext);

        if (!this->pConsoleScope)
        {
            this->pConsoleScope.Root(scriptContext->GetLibrary()->CreateConsoleScopeActivationObject(), this->pThreadContext->GetRecycler());
        }

        return (DynamicObject*)CrossSite::MarshalVar(scriptContext, (Var)this->pConsoleScope);
    }

    FrameDisplay *DebugManager::GetFrameDisplay(ScriptContext* scriptContext, DynamicObject* scopeAtZero, DynamicObject* scopeAtOne)
    {
        // The scope chain for console eval looks like:
        //  - dummy empty object - new vars, let, consts, functions get added here
        //  - Active scope object containing all globals visible at this break (if at break)
        //  - Global this object so that existing properties are updated here
        //  - Console-1 Scope - all new globals will go here (like x = 1;)
        //  - NullFrameDisplay

        FrameDisplay* environment = JavascriptOperators::OP_LdFrameDisplay(this->GetConsoleScope(scriptContext), const_cast<FrameDisplay *>(&NullFrameDisplay), scriptContext);

        environment = JavascriptOperators::OP_LdFrameDisplay(scriptContext->GetGlobalObject()->ToThis(), environment, scriptContext);

        if (scopeAtOne != nullptr)
        {
            environment = JavascriptOperators::OP_LdFrameDisplay((Var)scopeAtOne, environment, scriptContext);
        }

        environment = JavascriptOperators::OP_LdFrameDisplay((Var)scopeAtZero, environment, scriptContext);
        return environment;
    }

    void DebugManager::UpdateConsoleScope(DynamicObject* copyFromScope, ScriptContext* scriptContext)
    {
        Assert(copyFromScope != nullptr);
        DynamicObject* consoleScope = this->GetConsoleScope(scriptContext);

        uint32 newPropCount = copyFromScope->GetPropertyCount();
        for (uint32 i = 0; i < newPropCount; i++)
        {
            Js::PropertyId propertyId = copyFromScope->GetPropertyId((Js::PropertyIndex)i);
            // For deleted properties we won't have a property id
            if (propertyId != Js::Constants::NoProperty)
            {
                PropertyDescriptor propertyDescriptor;
                BOOL gotPropertyValue = JavascriptOperators::GetOwnPropertyDescriptor(copyFromScope, propertyId, scriptContext, &propertyDescriptor);
                AssertMsg(gotPropertyValue, "DebugManager::UpdateConsoleScope Should have got valid value?");

                OUTPUT_TRACE(Js::ConsoleScopePhase, _u("Adding property '%s'\n"), scriptContext->GetPropertyName(propertyId)->GetBuffer());

                BOOL updateSuccess = JavascriptOperators::SetPropertyDescriptor(consoleScope, propertyId, propertyDescriptor);
                AssertMsg(updateSuccess, "DebugManager::UpdateConsoleScope Unable to update property value. Am I missing a scenario?");
            }
        }

        OUTPUT_TRACE(Js::ConsoleScopePhase, _u("Number of properties on console scope object after update are %d\n"), consoleScope->GetPropertyCount());
    }

#if DBG
    void DebugManager::ValidateDebugAPICall()
    {
        Js::JavascriptStackWalker walker(this->pThreadContext->GetScriptEntryExit()->scriptContext);
        Js::JavascriptFunction* javascriptFunction = nullptr;
        if (walker.GetCaller(&javascriptFunction))
        {
            if (javascriptFunction != nullptr)
            {
                void *topJsFrameAddr = (void *)walker.GetCurrentArgv();
                Assert(this->dispatchHaltFrameAddress != nullptr);
                if (topJsFrameAddr < this->dispatchHaltFrameAddress)
                {
                    // we found the script frame after the break mode.
                    AssertMsg(false, "There are JavaScript frames between current API and dispatch halt");
                }
            }
        }
    }
#endif
}

AutoSetDispatchHaltFlag::AutoSetDispatchHaltFlag(Js::ScriptContext *scriptContext, ThreadContext *threadContext) :
    m_scriptContext(scriptContext),
    m_threadContext(threadContext)
{
    Assert(m_scriptContext != nullptr);
    Assert(m_threadContext != nullptr);

    Assert(!m_threadContext->GetDebugManager()->IsAtDispatchHalt());
    m_threadContext->GetDebugManager()->SetDispatchHalt(true);

    Assert(!m_scriptContext->GetDebugContext()->GetProbeContainer()->IsPrimaryBrokenToDebuggerContext());
    m_scriptContext->GetDebugContext()->GetProbeContainer()->SetIsPrimaryBrokenToDebuggerContext(true);
}
AutoSetDispatchHaltFlag::~AutoSetDispatchHaltFlag()
{
    Assert(m_threadContext->GetDebugManager()->IsAtDispatchHalt());
    m_threadContext->GetDebugManager()->SetDispatchHalt(false);

    Assert(m_scriptContext->GetDebugContext()->GetProbeContainer()->IsPrimaryBrokenToDebuggerContext());
    m_scriptContext->GetDebugContext()->GetProbeContainer()->SetIsPrimaryBrokenToDebuggerContext(false);
}

namespace Js
{
    namespace
    {
        static const uint32 kDefaultSamplingIntervalMicros = 1000;
        static const uint32 kMinSamplingIntervalMicros = 100;
        static const uint32 kMaxSamplingIntervalMicros = 10000000;
        static const size_t kMaxProfileStackDepth = 128;
        static const size_t kMaxProfileNodes = 100000;
        static const size_t kMaxProfileSamples = 1000000;
        static const uint32 kMaxAllowedAsyncStackDepth = 64;
        static const uint32 kMaxFramesPerAsyncLevel = 32;

        static int64_t NowMonotonicMicros()
        {
            using namespace std::chrono;
            return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
        }

        static void AppendJsonEscapedUtf16(std::string& out, const char16* str, size_t len)
        {
            out.push_back('"');
            if (str != nullptr)
            {
                static const char kHex[] = "0123456789abcdef";
                for (size_t i = 0; i < len; ++i)
                {
                    uint16_t ch = static_cast<uint16_t>(str[i]);
                    switch (ch)
                    {
                    case '"':  out.append("\\\""); break;
                    case '\\': out.append("\\\\"); break;
                    case '\b': out.append("\\b"); break;
                    case '\f': out.append("\\f"); break;
                    case '\n': out.append("\\n"); break;
                    case '\r': out.append("\\r"); break;
                    case '\t': out.append("\\t"); break;
                    default:
                        if (ch >= 0x20 && ch <= 0x7e)
                        {
                            out.push_back(static_cast<char>(ch));
                        }
                        else
                        {
                            char esc[6];
                            esc[0] = '\\';
                            esc[1] = 'u';
                            esc[2] = kHex[(ch >> 12) & 0xf];
                            esc[3] = kHex[(ch >> 8) & 0xf];
                            esc[4] = kHex[(ch >> 4) & 0xf];
                            esc[5] = kHex[ch & 0xf];
                            out.append(esc, 6);
                        }
                        break;
                    }
                }
            }
            out.push_back('"');
        }

        static void AppendJsonEscapedAscii(std::string& out, const char* str, size_t len)
        {
            out.push_back('"');
            if (str != nullptr)
            {
                static const char kHex[] = "0123456789abcdef";
                for (size_t i = 0; i < len; ++i)
                {
                    unsigned char ch = static_cast<unsigned char>(str[i]);
                    switch (ch)
                    {
                    case '"':  out.append("\\\""); break;
                    case '\\': out.append("\\\\"); break;
                    case '\b': out.append("\\b"); break;
                    case '\f': out.append("\\f"); break;
                    case '\n': out.append("\\n"); break;
                    case '\r': out.append("\\r"); break;
                    case '\t': out.append("\\t"); break;
                    default:
                        if (ch >= 0x20 && ch <= 0x7e)
                        {
                            out.push_back(static_cast<char>(ch));
                        }
                        else
                        {
                            char esc[6];
                            esc[0] = '\\';
                            esc[1] = 'u';
                            esc[2] = '0';
                            esc[3] = '0';
                            esc[4] = kHex[(ch >> 4) & 0xf];
                            esc[5] = kHex[ch & 0xf];
                            out.append(esc, 6);
                        }
                        break;
                    }
                }
            }
            out.push_back('"');
        }

        static std::string Utf16ToAsciiJsonEscapedContent(const char16* str, size_t len)
        {
            std::string result;
            if (str == nullptr || len == 0)
            {
                return result;
            }
            result.reserve(len);
            static const char kHex[] = "0123456789abcdef";
            for (size_t i = 0; i < len; ++i)
            {
                uint16_t ch = static_cast<uint16_t>(str[i]);
                switch (ch)
                {
                case '"':  result.append("\\\""); break;
                case '\\': result.append("\\\\"); break;
                case '\b': result.append("\\b"); break;
                case '\f': result.append("\\f"); break;
                case '\n': result.append("\\n"); break;
                case '\r': result.append("\\r"); break;
                case '\t': result.append("\\t"); break;
                default:
                    if (ch >= 0x20 && ch <= 0x7e)
                    {
                        result.push_back(static_cast<char>(ch));
                    }
                    else
                    {
                        char esc[6];
                        esc[0] = '\\';
                        esc[1] = 'u';
                        esc[2] = kHex[(ch >> 12) & 0xf];
                        esc[3] = kHex[(ch >> 8) & 0xf];
                        esc[4] = kHex[(ch >> 4) & 0xf];
                        esc[5] = kHex[ch & 0xf];
                        result.append(esc, 6);
                    }
                    break;
                }
            }
            return result;
        }

        struct RawFrameInfo
        {
            const char16* functionName;
            uint32 functionNameLength;
            uint32 scriptId;
            const char16* url;
            uint32 urlLength;
            int32 lineNumber;
            int32 columnNumber;
        };

        static bool ExtractFunctionBodyFrame(
            FunctionBody* body,
            uint32 byteCodeOffset,
            RawFrameInfo* outFrame)
        {
            if (body == nullptr || outFrame == nullptr)
            {
                return false;
            }
            Utf8SourceInfo* sourceInfo = body->GetUtf8SourceInfo();
            if (sourceInfo != nullptr && sourceInfo->GetIsLibraryCode())
            {
                return false;
            }

            const char16* displayName = body->GetDisplayName();
            uint32 displayNameLen = body->GetDisplayNameLength();
            if (displayName == nullptr ||
                (displayNameLen == 11 && wmemcmp(displayName, _u("Global code"), 11) == 0))
            {
                displayName = _u("");
                displayNameLen = 0;
            }

            uint32 scriptId = sourceInfo != nullptr ? sourceInfo->GetSourceInfoId() : 0;
            const char16* url = _u("");
            uint32 urlLen = 0;
            if (sourceInfo != nullptr &&
                !sourceInfo->IsDynamic() &&
                sourceInfo->GetSrcInfo() != nullptr &&
                sourceInfo->GetSrcInfo()->sourceContextInfo != nullptr &&
                sourceInfo->GetSrcInfo()->sourceContextInfo->url != nullptr)
            {
                url = sourceInfo->GetSrcInfo()->sourceContextInfo->url;
                urlLen = static_cast<uint32>(wcslen(url));
            }

            ULONG line = body->GetLineNumber();
            LONG col = static_cast<LONG>(body->GetColumnNumber());
            if (sourceInfo != nullptr && !sourceInfo->GetIsLibraryCode())
            {
                ULONG bcLine = 0;
                LONG bcCol = 0;
                if (body->GetLineCharOffset(static_cast<int>(byteCodeOffset), &bcLine, &bcCol, false /* canAllocateLineCache */))
                {
                    line = bcLine;
                    col = bcCol;
                }
            }

            outFrame->functionName = displayName;
            outFrame->functionNameLength = displayNameLen;
            outFrame->scriptId = scriptId;
            outFrame->url = url;
            outFrame->urlLength = urlLen;
            outFrame->lineNumber = static_cast<int32>(line);
            outFrame->columnNumber = static_cast<int32>(col >= 0 ? col : 0);
            return true;
        }

        static const char16* CopyUtf16ToRecycler(Recycler* recycler, const char16* src, uint32 len)
        {
            if (src == nullptr || len == 0)
            {
                return nullptr;
            }
            char16* copy = RecyclerNewArrayLeaf(recycler, char16, len);
            js_memcpy_s(copy, len * sizeof(char16), src, len * sizeof(char16));
            return copy;
        }

        static JavascriptString* CreateJsStringFromAsciiJson(ScriptContext* scriptContext, const std::string& json)
        {
            if (json.size() > MaxCharCount)
            {
                return nullptr;
            }
            const charcount_t len = static_cast<charcount_t>(json.size());
            char16* buf = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, len + 1);
            for (charcount_t i = 0; i < len; ++i)
            {
                buf[i] = static_cast<char16>(static_cast<unsigned char>(json[i]));
            }
            buf[len] = _u('\0');
            return JavascriptString::NewWithBuffer(buf, len, scriptContext);
        }

        struct CpuFrameKey
        {
            std::string functionNameEscaped;
            std::string urlEscaped;
            uint32 scriptId;
            int32 lineNumber;
            int32 columnNumber;

            bool operator==(const CpuFrameKey& other) const
            {
                return scriptId == other.scriptId &&
                    lineNumber == other.lineNumber &&
                    columnNumber == other.columnNumber &&
                    functionNameEscaped == other.functionNameEscaped &&
                    urlEscaped == other.urlEscaped;
            }
        };

        struct CpuFrameKeyHash
        {
            size_t operator()(const CpuFrameKey& k) const
            {
                size_t h = std::hash<std::string>()(k.functionNameEscaped);
                h ^= std::hash<std::string>()(k.urlEscaped) + 0x9e3779b9 + (h << 6) + (h >> 2);
                h ^= static_cast<size_t>(k.scriptId) * 2654435761u;
                h ^= static_cast<size_t>(k.lineNumber) * 40503u;
                h ^= static_cast<size_t>(k.columnNumber) * 12289u;
                return h;
            }
        };

        struct CpuProfileNode
        {
            uint32 id;
            CpuFrameKey callFrame;
            uint32 hitCount;
            std::vector<uint32> children;
            std::unordered_map<CpuFrameKey, uint32, CpuFrameKeyHash> childByFrame;
        };
    }

    class DiagCpuProfiler
    {
    public:
        DiagCpuProfiler(ThreadContext* threadContext, uint32 intervalMicros)
            : threadContext(threadContext),
              samplingIntervalMicros(intervalMicros),
              startTimeMicros(NowMonotonicMicros()),
              lastSampleTimeMicros(startTimeMicros),
              endTimeMicros(startTimeMicros),
              stopRequested(false),
              stopped(false),
              capturing(false)
        {
            // Node id 1 is always the Chrome DevTools "(root)" sentinel node.
            CpuProfileNode root;
            root.id = 1;
            root.callFrame.functionNameEscaped = "(root)";
            root.callFrame.urlEscaped = "";
            root.callFrame.scriptId = 0;
            root.callFrame.lineNumber = -1;
            root.callFrame.columnNumber = -1;
            root.hitCount = 0;
            nodes.push_back(std::move(root));
        }

        ~DiagCpuProfiler()
        {
            StopAndJoin();
        }

        bool StartThread()
        {
            try
            {
                samplerThread = std::thread([this]()
                {
                    this->SamplerLoop();
                });
                return true;
            }
            catch (...)
            {
                return false;
            }
        }

        void StopAndJoin()
        {
            if (stopped)
            {
                return;
            }
            {
                std::lock_guard<std::mutex> lock(stopMutex);
                stopRequested = true;
            }
            stopCv.notify_all();
            if (samplerThread.joinable())
            {
                samplerThread.join();
            }
            endTimeMicros = NowMonotonicMicros();
            if (endTimeMicros < startTimeMicros)
            {
                endTimeMicros = startTimeMicros;
            }
            stopped = true;
        }

        void CaptureSample(ScriptContext* scriptContext)
        {
            if (capturing || stopped || scriptContext == nullptr)
            {
                return;
            }
            if (!JavascriptStackWalker::IsWalkable(scriptContext))
            {
                return;
            }

            struct AutoResetCapturing
            {
                bool& flag;
                AutoResetCapturing(bool& f) : flag(f) { flag = true; }
                ~AutoResetCapturing() { flag = false; }
            } guard(capturing);

            try
            {
                if (samples.size() >= kMaxProfileSamples)
                {
                    return;
                }

                std::vector<CpuFrameKey> stackFrames;
                stackFrames.reserve(16);

                JavascriptStackWalker walker(scriptContext);
                JavascriptFunction* jsFunction = nullptr;
                while (stackFrames.size() < kMaxProfileStackDepth && walker.GetCaller(&jsFunction))
                {
                    if (jsFunction == nullptr)
                    {
                        continue;
                    }

                    CpuFrameKey key;
                    if (VarIs<ScriptFunction>(jsFunction))
                    {
                        ScriptFunction* scriptFunc = VarTo<ScriptFunction>(jsFunction);
                        FunctionBody* body = scriptFunc->GetFunctionBody();
                        RawFrameInfo raw;
                        if (!ExtractFunctionBodyFrame(body, walker.GetByteCodeOffset(), &raw))
                        {
                            continue;
                        }
                        key.functionNameEscaped = Utf16ToAsciiJsonEscapedContent(raw.functionName, raw.functionNameLength);
                        key.urlEscaped = Utf16ToAsciiJsonEscapedContent(raw.url, raw.urlLength);
                        key.scriptId = raw.scriptId;
                        key.lineNumber = raw.lineNumber;
                        key.columnNumber = raw.columnNumber;
                    }
                    else
                    {
                        FunctionInfo* info = jsFunction->GetFunctionInfo();
                        FunctionProxy* proxy = info != nullptr ? info->GetFunctionProxy() : nullptr;
                        if (proxy != nullptr && proxy->GetDisplayName() != nullptr && proxy->GetDisplayNameLength() > 0)
                        {
                            key.functionNameEscaped = Utf16ToAsciiJsonEscapedContent(
                                proxy->GetDisplayName(),
                                proxy->GetDisplayNameLength());
                        }
                        else
                        {
                            key.functionNameEscaped = "(native)";
                        }
                        key.urlEscaped = "";
                        key.scriptId = 0;
                        key.lineNumber = -1;
                        key.columnNumber = -1;
                    }

                    stackFrames.push_back(std::move(key));
                }

                // Walk root-to-leaf to insert into the call-tree trie.
                uint32 currentNodeIdx = 0; // index 0 == node id 1 ("(root)")
                for (size_t rev = stackFrames.size(); rev > 0; --rev)
                {
                    const CpuFrameKey& frame = stackFrames[rev - 1];
                    auto it = nodes[currentNodeIdx].childByFrame.find(frame);
                    if (it != nodes[currentNodeIdx].childByFrame.end())
                    {
                        currentNodeIdx = it->second;
                    }
                    else
                    {
                        if (nodes.size() >= kMaxProfileNodes)
                        {
                            break;
                        }
                        uint32 newIdx = static_cast<uint32>(nodes.size());
                        uint32 newId = newIdx + 1;

                        CpuProfileNode childNode;
                        childNode.id = newId;
                        childNode.callFrame = frame;
                        childNode.hitCount = 0;
                        nodes.push_back(std::move(childNode));
                        try
                        {
                            nodes[currentNodeIdx].children.push_back(newId);
                            try
                            {
                                nodes[currentNodeIdx].childByFrame.emplace(frame, newIdx);
                            }
                            catch (...)
                            {
                                nodes[currentNodeIdx].children.pop_back();
                                throw;
                            }
                        }
                        catch (...)
                        {
                            nodes.pop_back();
                            throw;
                        }
                        currentNodeIdx = newIdx;
                    }
                }

                nodes[currentNodeIdx].hitCount++;
                int64_t nowMicros = NowMonotonicMicros();
                int64_t delta = nowMicros >= lastSampleTimeMicros ? (nowMicros - lastSampleTimeMicros) : 0;
                lastSampleTimeMicros = nowMicros;
                samples.push_back(nodes[currentNodeIdx].id);
                timeDeltas.push_back(delta);
            }
            catch (...)
            {
                // Drop sample cleanly on native OOM; never throw into JS execution.
            }
        }

        bool SerializeJson(std::string* outJson) const
        {
            if (outJson == nullptr)
            {
                return false;
            }
            try
            {
                std::string json;
                json.reserve(nodes.size() * 128 + samples.size() * 16 + 128);
                json.append("{\"nodes\":[");
                for (size_t i = 0; i < nodes.size(); ++i)
                {
                    const CpuProfileNode& node = nodes[i];
                    if (i > 0)
                    {
                        json.push_back(',');
                    }
                    json.append("{\"id\":");
                    json.append(std::to_string(node.id));
                    json.append(",\"callFrame\":{\"functionName\":\"");
                    json.append(node.callFrame.functionNameEscaped);
                    json.append("\",\"scriptId\":\"");
                    json.append(std::to_string(node.callFrame.scriptId));
                    json.append("\",\"url\":\"");
                    json.append(node.callFrame.urlEscaped);
                    json.append("\",\"lineNumber\":");
                    json.append(std::to_string(node.callFrame.lineNumber));
                    json.append(",\"columnNumber\":");
                    json.append(std::to_string(node.callFrame.columnNumber));
                    json.append("},\"hitCount\":");
                    json.append(std::to_string(node.hitCount));
                    json.append(",\"children\":[");
                    for (size_t c = 0; c < node.children.size(); ++c)
                    {
                        if (c > 0)
                        {
                            json.push_back(',');
                        }
                        json.append(std::to_string(node.children[c]));
                    }
                    json.append("]}");
                }
                json.append("],\"startTime\":");
                json.append(std::to_string(startTimeMicros));
                json.append(",\"endTime\":");
                json.append(std::to_string(endTimeMicros));
                json.append(",\"samples\":[");
                for (size_t i = 0; i < samples.size(); ++i)
                {
                    if (i > 0)
                    {
                        json.push_back(',');
                    }
                    json.append(std::to_string(samples[i]));
                }
                json.append("],\"timeDeltas\":[");
                for (size_t i = 0; i < timeDeltas.size(); ++i)
                {
                    if (i > 0)
                    {
                        json.push_back(',');
                    }
                    json.append(std::to_string(timeDeltas[i]));
                }
                json.append("]}");
                *outJson = std::move(json);
                return true;
            }
            catch (...)
            {
                return false;
            }
        }

    private:
        void SamplerLoop()
        {
            std::unique_lock<std::mutex> lock(stopMutex);
            while (!stopRequested)
            {
                stopCv.wait_for(
                    lock,
                    std::chrono::microseconds(samplingIntervalMicros),
                    [this]() { return this->stopRequested; });
                if (stopRequested)
                {
                    break;
                }
                threadContext->RequestCpuProfileSample();
            }
        }

        ThreadContext* threadContext;
        uint32 samplingIntervalMicros;
        int64_t startTimeMicros;
        int64_t lastSampleTimeMicros;
        int64_t endTimeMicros;
        std::mutex stopMutex;
        std::condition_variable stopCv;
        bool stopRequested;
        bool stopped;
        bool capturing;
        std::thread samplerThread;
        std::vector<CpuProfileNode> nodes;
        std::vector<uint32> samples;
        std::vector<int64_t> timeDeltas;
    };

    bool DiagStartCpuProfiler(ThreadContext* threadContext, uint32 samplingIntervalMicros)
    {
        if (threadContext == nullptr || threadContext->IsCpuProfilerActive())
        {
            return false;
        }
        uint32 interval = samplingIntervalMicros == 0 ? kDefaultSamplingIntervalMicros : samplingIntervalMicros;
        if (interval < kMinSamplingIntervalMicros)
        {
            interval = kMinSamplingIntervalMicros;
        }
        else if (interval > kMaxSamplingIntervalMicros)
        {
            interval = kMaxSamplingIntervalMicros;
        }

        DiagCpuProfiler* profiler = new (std::nothrow) DiagCpuProfiler(threadContext, interval);
        if (profiler == nullptr)
        {
            return false;
        }
        // Publish profiler before starting thread so the first tick sees an active profiler
        // on the owner thread; rollback cleanly if thread creation fails.
        threadContext->ConsumeCpuProfileSamplePending();
        threadContext->SetCpuProfiler(profiler);
        if (!profiler->StartThread())
        {
            threadContext->SetCpuProfiler(nullptr);
            threadContext->ConsumeCpuProfileSamplePending();
            delete profiler;
            return false;
        }
        return true;
    }

    JavascriptString* DiagStopCpuProfilerAndFormatJson(ThreadContext* threadContext, ScriptContext* scriptContext)
    {
        if (threadContext == nullptr || scriptContext == nullptr)
        {
            return nullptr;
        }
        DiagCpuProfiler* profiler = threadContext->GetCpuProfiler();
        if (profiler == nullptr)
        {
            return nullptr;
        }

        profiler->StopAndJoin();
        threadContext->SetCpuProfiler(nullptr);
        threadContext->ConsumeCpuProfileSamplePending();

        std::string json;
        bool ok = profiler->SerializeJson(&json);
        delete profiler;

        if (!ok)
        {
            return nullptr;
        }
        return CreateJsStringFromAsciiJson(scriptContext, json);
    }

    static DiagAsyncStackTraceNode* CloneTrimmedAsyncParent(
        DiagAsyncStackTraceNode* parent,
        uint32 maxRemainingDepth,
        Recycler* recycler)
    {
        if (parent == nullptr || maxRemainingDepth == 0)
        {
            return nullptr;
        }
        if (parent->depth <= maxRemainingDepth)
        {
            return parent;
        }
        DiagAsyncStackTraceNode* trimmedParent = CloneTrimmedAsyncParent(parent->parent, maxRemainingDepth - 1, recycler);
        DiagAsyncStackTraceNode* clone = RecyclerNewStructZ(recycler, DiagAsyncStackTraceNode);
        clone->parent = trimmedParent;
        clone->description = parent->description;
        clone->frames = parent->frames;
        clone->frameCount = parent->frameCount;
        clone->depth = (trimmedParent != nullptr ? trimmedParent->depth : 0) + 1;
        return clone;
    }

    void DiagOnPromiseReactionRegistered(
        JavascriptPromiseReaction* resolveReaction,
        JavascriptPromiseReaction* rejectReaction,
        RecyclableObject* fulfillmentHandler,
        ScriptContext* scriptContext)
    {
        if (scriptContext == nullptr)
        {
            return;
        }
        ThreadContext* threadContext = scriptContext->GetThreadContext();
        if (threadContext == nullptr)
        {
            return;
        }
        uint32 maxDepth = threadContext->GetAsyncStackTraceDepth();
        if (maxDepth == 0)
        {
            return;
        }
        if (maxDepth > kMaxAllowedAsyncStackDepth)
        {
            maxDepth = kMaxAllowedAsyncStackDepth;
        }

        Recycler* recycler = scriptContext->GetRecycler();
        if (recycler == nullptr || recycler->IsHeapEnumInProgress())
        {
            return;
        }

        RawFrameInfo captured[kMaxFramesPerAsyncLevel];
        uint32 frameCount = 0;

        const char* description = "Promise.then";
        FunctionBody* suspendedBody = nullptr;
        if (fulfillmentHandler != nullptr && VarIs<JavascriptAsyncSpawnStepFunction>(fulfillmentHandler))
        {
            description = "await";
            JavascriptAsyncSpawnStepFunction* stepFn = VarTo<JavascriptAsyncSpawnStepFunction>(fulfillmentHandler);
            JavascriptGenerator* gen = stepFn->generator;
            if (gen != nullptr && gen->GetFrame() != nullptr)
            {
                InterpreterStackFrame* frame = gen->GetFrame();
                FunctionBody* body = frame->GetFunctionBody();
                uint32 bcOffset = frame->GetReader() != nullptr ? frame->GetReader()->GetCurrentOffset() : 0;
                if (ExtractFunctionBodyFrame(body, bcOffset, &captured[frameCount]))
                {
                    suspendedBody = body;
                    frameCount++;
                }
            }
        }

        if (JavascriptStackWalker::IsWalkable(scriptContext))
        {
            JavascriptStackWalker walker(scriptContext);
            JavascriptFunction* jsFunction = nullptr;
            while (frameCount < kMaxFramesPerAsyncLevel && walker.GetCaller(&jsFunction))
            {
                if (jsFunction == nullptr || !VarIs<ScriptFunction>(jsFunction))
                {
                    continue;
                }
                FunctionBody* body = VarTo<ScriptFunction>(jsFunction)->GetFunctionBody();
                if (frameCount == 1 && suspendedBody != nullptr && body == suspendedBody)
                {
                    continue;
                }
                if (ExtractFunctionBodyFrame(body, walker.GetByteCodeOffset(), &captured[frameCount]))
                {
                    frameCount++;
                }
            }
        }

        DiagAsyncStackTraceNode* currentParent = threadContext->GetCurrentAsyncStackTrace();
        DiagAsyncStackTraceNode* parent = nullptr;
        if (maxDepth > 1 && currentParent != nullptr)
        {
            // Amortized O(1) retention bound: share the parent chain directly until
            // depth reaches 2 * maxDepth, then trim back to maxDepth - 1 once.
            // DiagFormatAsyncStackTraceJson always caps readout at maxDepth.
            if (currentParent->depth >= 2 * maxDepth)
            {
                parent = CloneTrimmedAsyncParent(currentParent, maxDepth - 1, recycler);
            }
            else
            {
                parent = currentParent;
            }
        }

        if (frameCount == 0 && parent == nullptr)
        {
            return;
        }

        DiagAsyncStackTraceNode* node = RecyclerNewStructZ(recycler, DiagAsyncStackTraceNode);
        node->parent = parent;
        node->description = description;
        node->frameCount = frameCount;
        node->depth = (parent != nullptr ? parent->depth : 0) + 1;

        if (frameCount > 0)
        {
            DiagAsyncStackFrame* frames = RecyclerNewArray(recycler, DiagAsyncStackFrame, frameCount);
            for (uint32 i = 0; i < frameCount; ++i)
            {
                frames[i].functionName = CopyUtf16ToRecycler(recycler, captured[i].functionName, captured[i].functionNameLength);
                frames[i].functionNameLength = captured[i].functionNameLength;
                frames[i].scriptId = captured[i].scriptId;
                frames[i].url = CopyUtf16ToRecycler(recycler, captured[i].url, captured[i].urlLength);
                frames[i].urlLength = captured[i].urlLength;
                frames[i].lineNumber = captured[i].lineNumber;
                frames[i].columnNumber = captured[i].columnNumber;
            }
            node->frames = frames;
        }

        if (resolveReaction != nullptr)
        {
            resolveReaction->SetAsyncStackTrace(node);
        }
        if (rejectReaction != nullptr)
        {
            rejectReaction->SetAsyncStackTrace(node);
        }
    }

    JavascriptString* DiagFormatAsyncStackTraceJson(ThreadContext* threadContext, ScriptContext* scriptContext)
    {
        if (threadContext == nullptr || scriptContext == nullptr)
        {
            return nullptr;
        }

        std::string json;
        try
        {
            uint32 maxDepth = threadContext->GetAsyncStackTraceDepth();
            DiagAsyncStackTraceNode* cur = maxDepth > 0 ? threadContext->GetCurrentAsyncStackTrace() : nullptr;

            json.push_back('[');
            uint32 emitted = 0;
            while (cur != nullptr && emitted < maxDepth)
            {
                if (emitted > 0)
                {
                    json.push_back(',');
                }
                json.append("{\"description\":");
                const char* desc = cur->description != nullptr ? cur->description : "async";
                AppendJsonEscapedAscii(json, desc, strlen(desc));
                json.append(",\"callFrames\":[");
                for (uint32 i = 0; i < cur->frameCount && cur->frames != nullptr; ++i)
                {
                    if (i > 0)
                    {
                        json.push_back(',');
                    }
                    const DiagAsyncStackFrame& f = cur->frames[i];
                    json.append("{\"functionName\":");
                    AppendJsonEscapedUtf16(json, f.functionName, f.functionNameLength);
                    json.append(",\"scriptId\":\"");
                    json.append(std::to_string(f.scriptId));
                    json.append("\",\"url\":");
                    AppendJsonEscapedUtf16(json, f.url, f.urlLength);
                    json.append(",\"lineNumber\":");
                    json.append(std::to_string(f.lineNumber));
                    json.append(",\"columnNumber\":");
                    json.append(std::to_string(f.columnNumber));
                    json.push_back('}');
                }
                json.append("]}");
                cur = cur->parent;
                emitted++;
            }
            json.push_back(']');
        }
        catch (...)
        {
            return nullptr;
        }

        return CreateJsStringFromAsciiJson(scriptContext, json);
    }
}

void ThreadContext::CaptureCpuProfileSample(Js::ScriptContext * scriptContext)
{
    if (!this->ConsumeCpuProfileSamplePending())
    {
        return;
    }
    Js::DiagCpuProfiler * profiler = this->cpuProfiler;
    if (profiler != nullptr)
    {
        profiler->CaptureSample(scriptContext);
    }
}

void ThreadContext::StopAndDestroyCpuProfiler()
{
    Js::DiagCpuProfiler * profiler = this->cpuProfiler;
    if (profiler != nullptr)
    {
        profiler->StopAndJoin();
        this->cpuProfiler = nullptr;
        this->ConsumeCpuProfileSamplePending();
        delete profiler;
    }
    else
    {
        this->ConsumeCpuProfileSamplePending();
    }
}

void ThreadContext::SetAsyncStackTraceDepth(uint32 maxDepth)
{
    if (maxDepth > Js::kMaxAllowedAsyncStackDepth)
    {
        maxDepth = Js::kMaxAllowedAsyncStackDepth;
    }
    this->asyncStackTraceMaxDepth = maxDepth;
    if (maxDepth == 0)
    {
        this->SetCurrentAsyncStackTrace(nullptr);
    }
}
#endif
