//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

#include "Library/TemporalShared.h"

namespace Js
{
    namespace Temporal
    {
        class TemporalInstantState : public TemporalState
        {
        private:
            // Stored as two 64-bit halves to keep natural 8-byte alignment in Recycler leaf buckets
            // across all architectures while representing exact signed 128-bit epoch nanoseconds.
            FieldNoBarrier(int64) epochNsHi;
            FieldNoBarrier(uint64) epochNsLo;

        public:
            explicit TemporalInstantState(Int128 epochNanoseconds) :
                TemporalState(TemporalKind::Instant),
                epochNsHi(static_cast<int64>(static_cast<UInt128>(epochNanoseconds) >> 64)),
                epochNsLo(static_cast<uint64>(static_cast<UInt128>(epochNanoseconds)))
            {
            }

            static TemporalInstantState* New(Recycler* recycler, Int128 epochNanoseconds)
            {
                return RecyclerNewLeaf(recycler, TemporalInstantState, epochNanoseconds);
            }

            Int128 GetEpochNanoseconds() const
            {
                UInt128 combined = (static_cast<UInt128>(static_cast<uint64>(epochNsHi)) << 64) |
                    static_cast<UInt128>(epochNsLo);
                return static_cast<Int128>(combined);
            }
        };

        void InitializeNow(JavascriptLibrary* library, DynamicObject* temporalObject);
        void InitializeInstant(JavascriptLibrary* library, DynamicObject* temporalObject);

        DynamicObject* CreateInstant(Int128 epochNanoseconds, ScriptContext* scriptContext);
        DynamicObject* CreateInstantWithNewTarget(
            Int128 epochNanoseconds,
            Var newTarget,
            ScriptContext* scriptContext);

        Int128 ToTemporalInstantEpochNanoseconds(Var item, ScriptContext* scriptContext);

        const char16* TryGetInstantDebuggerDisplayName(const FunctionInfo* functionInfo);
    } // namespace Temporal
} // namespace Js
