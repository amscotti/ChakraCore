//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

// Ownership record (doc/memory-management.md section 3):
//
// Resource / creation call:   HiddenObjectState base subobject for native internal-slot payloads
//                             stored in DynamicObject's InternalPropertyIds::HiddenObject slot
//                             (shared across IntlModernState and TemporalState).
// Domain / allocator:         Recycler heap; concrete derived classes choose the exact Recycler
//                             bucket matching their payload (RecyclerNewLeaf for pure-POD states,
//                             RecyclerNewWithBarrier for GC-pointer-bearing states without native
//                             handles, RecyclerNewWithBarrierFinalized when native handles require
//                             Dispose).
// Physical base / release:    Owned exclusively by the Recycler. Derived classes with native
//                             handles override Dispose(bool) and invoke InvalidateMagic().
// Logical / borrowed views:   TryGetHiddenObjectState validates the tagged/vtable/alignment
//                             filters and inspects magic + domain through the common
//                             HiddenObjectState base class before any derived static_cast,
//                             preventing strict-aliasing and vptr UB when objects from different
//                             domains (e.g. Intl vs Temporal) are passed to cross-domain methods.
// Owner / transfer point:     Attached to a DynamicObject via SetInternalProperty(HiddenObject).
// Borrow invalidation:        Dispose/finalization clears magic and domain to Invalid. Borrowers
//                             must not cache raw pointers across user-code reentrancy or GC.
// Thread / context:           Owning ScriptContext thread only; Dispose is idempotent.
// Bounds / exhaustion:        Fixed O(1) header (vptr + magic + domain + kind).
// Tests:                      test/Temporal/temporal_t1_instant.js (cross-domain Intl/Temporal
//                             receiver rejection under ASan/UBSan and -CollectGarbage).

namespace Js
{
    enum class HiddenObjectStateDomain : uint8
    {
        Invalid = 0,
        IntlModern = 1,
        Temporal = 2
    };

    class HiddenObjectState : public FinalizableObject
    {
    private:
        FieldNoBarrier(const void*) magic;
        FieldNoBarrier(HiddenObjectStateDomain) domain;
        FieldNoBarrier(uint8) kind;

    protected:
        HiddenObjectState(const void* magicValue, HiddenObjectStateDomain domainValue, uint8 kindValue) :
            magic(magicValue),
            domain(domainValue),
            kind(kindValue)
        {
        }

    public:
        const void* GetMagic() const { return magic; }
        HiddenObjectStateDomain GetDomain() const { return domain; }
        uint8 GetRawKind() const { return kind; }

        bool MatchesDomain(const void* expectedMagic, HiddenObjectStateDomain expectedDomain) const
        {
            return magic == expectedMagic && domain == expectedDomain;
        }

        void InvalidateMagic()
        {
            magic = nullptr;
            domain = HiddenObjectStateDomain::Invalid;
        }

        virtual void Finalize(bool isShutdown) override { Dispose(isShutdown); }
        virtual void Dispose(bool isShutdown) override { InvalidateMagic(); }
        virtual void Mark(Recycler* recycler) override { AssertMsg(false, "Mark not implemented"); }
    };

    inline HiddenObjectState* TryGetHiddenObjectState(
        DynamicObject* obj,
        const void* expectedMagic,
        HiddenObjectStateDomain expectedDomain)
    {
        if (obj == nullptr)
        {
            return nullptr;
        }

        Var hidden = nullptr;
        if (!obj->GetInternalProperty(obj, InternalPropertyIds::HiddenObject, &hidden, nullptr, obj->GetScriptContext()) ||
            hidden == nullptr ||
            TaggedInt::Is(hidden) ||
#if FLOATVAR
            JavascriptNumber::Is_NoTaggedIntCheck(hidden) ||
#endif
            VirtualTableInfo<DynamicObject>::HasVirtualTable(hidden)
#if !defined(USED_IN_STATIC_LIB)
            || VirtualTableInfo<CrossSiteObject<DynamicObject>>::HasVirtualTable(hidden)
#endif
            )
        {
            return nullptr;
        }

        if ((reinterpret_cast<uintptr_t>(hidden) & (sizeof(void*) - 1)) != 0)
        {
            return nullptr;
        }

        HiddenObjectState* state = reinterpret_cast<HiddenObjectState*>(hidden);
        if (!state->MatchesDomain(expectedMagic, expectedDomain))
        {
            return nullptr;
        }

        return state;
    }
} // namespace Js
