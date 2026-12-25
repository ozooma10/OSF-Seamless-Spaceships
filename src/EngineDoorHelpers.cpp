#include "EngineBindings.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace OSF::Seamless::Engine
{
    namespace
    {
        std::atomic<bool> g_doorHelpersVerified{ false };
        std::atomic<bool> g_doorLockHelperVerified{ false };
        std::atomic<bool> g_doorAudioHelpersVerified{ false };
        std::atomic<bool> g_visualHideHelpersVerified{ false };
        std::atomic<bool> g_havokHelpersVerified{ false };

        constexpr std::uint32_t kMaxSceneWalkVisited = 512u;
        constexpr int           kMaxSceneWalkDepth = 10;
        constexpr std::uint16_t kMaxNodeChildren = 512u;

        [[nodiscard]] bool CheckCall(const char* label, std::uint64_t callerId, std::ptrdiff_t offset, std::uint64_t targetId) noexcept
        {
            const auto     callsite = REL::ID(callerId).address() + static_cast<std::uintptr_t>(offset);
            const auto     expectedTarget = REL::ID(targetId).address();
            std::uintptr_t actualTarget = 0u;
            if (!VerifyCallRel32(callsite, expectedTarget, actualTarget)) {
                REX::ERROR("[Door] Verification FAILED for {} at RVA 0x{:X}: expected RVA 0x{:X}, got RVA 0x{:X}",
                    label, ToRva(callsite), ToRva(expectedTarget), ToRva(actualTarget));
                return false;
            }
            return true;
        }

        [[nodiscard]] bool CheckSlot(const char* label, std::uint64_t vtableId, std::size_t slot, std::uint64_t expectedId) noexcept
        {
            const auto     vtbl = REL::ID(vtableId).address();
            const auto     expected = REL::ID(expectedId).address();
            std::uintptr_t actual = 0u;
            if (!VerifyVtableSlot(vtbl, slot, expected, actual)) {
                REX::ERROR("[Door] Verification FAILED for {} slot {}: expected RVA 0x{:X}, got RVA 0x{:X}",
                    label, slot, ToRva(expected), ToRva(actual));
                return false;
            }
            return true;
        }

        [[nodiscard]] float Dist3D(const RE::NiPoint3& a, const RE::NiPoint3& b) noexcept
        {
            const float dx = a.x - b.x;
            const float dy = a.y - b.y;
            const float dz = a.z - b.z;
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }

        // Safe RTTI cast using verified NiNodeVtable slot 3 (returns `this` on NiNode/BSFadeNode, nullptr otherwise).
        [[nodiscard]] RE::NiNode* SafeGetAsNiNode(RE::NiAVObject* obj) noexcept
        {
            if (!obj || !ProbeReadable(reinterpret_cast<std::uintptr_t>(obj), sizeof(RE::NiAVObject))) {
                return nullptr;
            }
            std::uintptr_t vtbl = 0u;
            std::memcpy(&vtbl, obj, sizeof(vtbl));
            if (vtbl == 0u ||
                !ProbeReadable(vtbl, (Offsets::kNiNodeGetAsNiNodeSlot + 1u) * sizeof(std::uintptr_t))) {
                return nullptr;
            }
            using asNiNode_t = RE::NiNode* (*)(RE::NiAVObject*);
            asNiNode_t asNiNodeFn = nullptr;
            std::memcpy(
                &asNiNodeFn,
                reinterpret_cast<const void*>(vtbl + Offsets::kNiNodeGetAsNiNodeSlot * sizeof(std::uintptr_t)),
                sizeof(asNiNodeFn));
            if (!asNiNodeFn) {
                return nullptr;
            }
            RE::NiNode* const node = asNiNodeFn(obj);
            if (!node || !ProbeReadable(reinterpret_cast<std::uintptr_t>(node), sizeof(RE::NiNode))) {
                return nullptr;
            }
            return node;
        }

        // Safe RTTI cast on obj->collisionObject via verified bhkNPCollisionObject slot 39 (BhkNPAsSelf 37610).
        [[nodiscard]] void* SafeGetAsBhkNP(RE::NiAVObject* obj, std::uintptr_t& outColVtbl) noexcept
        {
            outColVtbl = 0u;
            if (!obj || !ProbeReadable(reinterpret_cast<std::uintptr_t>(obj), sizeof(RE::NiAVObject))) {
                return nullptr;
            }
            auto* const colRaw = obj->collisionObject.get();
            if (!colRaw) {
                return nullptr;
            }
            const auto colAddr = reinterpret_cast<std::uintptr_t>(colRaw);
            if (!ProbeReadable(colAddr, sizeof(std::uintptr_t))) {
                return nullptr;
            }
            std::uintptr_t colVtbl = 0u;
            std::memcpy(&colVtbl, reinterpret_cast<const void*>(colAddr), sizeof(colVtbl));
            if (colVtbl == 0u ||
                !ProbeReadable(colVtbl, (Offsets::kBhkNPRemoveFromWorldSlot + 1u) * sizeof(std::uintptr_t))) {
                return nullptr;
            }
            using asBhkNP_t = void* (*)(void*);
            asBhkNP_t asBhkNPFn = nullptr;
            std::memcpy(
                &asBhkNPFn,
                reinterpret_cast<const void*>(colVtbl + Offsets::kBhkNPAsSelfSlot * sizeof(std::uintptr_t)),
                sizeof(asBhkNPFn));
            if (!asBhkNPFn) {
                return nullptr;
            }
            void* const bhkNP = asBhkNPFn(colRaw);
            if (!bhkNP) {
                return nullptr;
            }
            outColVtbl = colVtbl;
            return bhkNP;
        }

        [[nodiscard]] bool ToggleBhkNPCollision(
            RE::NiAVObject* obj,
            bool            suppressed,
            void*           havokWorld) noexcept
        {
            std::uintptr_t colVtbl = 0u;
            void* const    bhkNP = SafeGetAsBhkNP(obj, colVtbl);
            if (!bhkNP) {
                return false;
            }
            if (suppressed) {
                using removeFromWorld_t = void (*)(void*);
                removeFromWorld_t removeFn = nullptr;
                std::memcpy(
                    &removeFn,
                    reinterpret_cast<const void*>(colVtbl + Offsets::kBhkNPRemoveFromWorldSlot * sizeof(std::uintptr_t)),
                    sizeof(removeFn));
                if (!removeFn) {
                    return false;
                }
                removeFn(bhkNP);
                return true;
            }
            if (!IsValidHavokWorld(havokWorld)) {
                return false;
            }
            using addToWorld_t = void (*)(void*, void*, void*);
            addToWorld_t addFn = nullptr;
            std::memcpy(
                &addFn,
                reinterpret_cast<const void*>(colVtbl + Offsets::kBhkNPAddToWorldSlot * sizeof(std::uintptr_t)),
                sizeof(addFn));
            if (!addFn) {
                return false;
            }
            addFn(bhkNP, havokWorld, nullptr);
            return true;
        }

        void SetAppCulled(RE::NiAVObject* obj, bool culled) noexcept
        {
            using setAppCulled_t = void (*)(RE::NiAVObject*, bool);
            static REL::Relocation<setAppCulled_t> setAppCulledFn{ REL::ID(IDs::NiAVObjectSetAppCulled) };
            setAppCulledFn(obj, culled);
        }

        template <class Fn>
        void WalkSceneGraphBounded(RE::NiAVObject* root, Fn&& visit)
        {
            std::uint32_t visited = 0u;
            auto          walk = [&](auto&& self, RE::NiAVObject* obj, int depth) -> void {
                if (!obj || depth > kMaxSceneWalkDepth || visited >= kMaxSceneWalkVisited) {
                    return;
                }
                if (!ProbeReadable(reinterpret_cast<std::uintptr_t>(obj), sizeof(RE::NiAVObject))) {
                    return;
                }
                ++visited;
                visit(obj);

                RE::NiNode* const node = SafeGetAsNiNode(obj);
                if (!node || !node->children || node->childrenSize == 0u || node->childrenSize > kMaxNodeChildren) {
                    return;
                }
                if (!ProbeReadable(
                        reinterpret_cast<std::uintptr_t>(node->children),
                        static_cast<std::size_t>(node->childrenSize) * sizeof(RE::NiAVObject*))) {
                    return;
                }
                for (std::uint16_t i = 0u; i < node->childrenSize && visited < kMaxSceneWalkVisited; ++i) {
                    if (auto* child = node->children[i]; child) {
                        self(self, child, depth + 1);
                    }
                }
            };
            walk(walk, root, 0);
        }
    }

    bool VerifyDoorOpenHelpers() noexcept
    {
        g_doorHelpersVerified.store(false, std::memory_order_release);
        const bool ok =
            CheckCall("GetSmartPointer->Lookup", IDs::HandleGetSmartPointer, Offsets::kGetSmartPtrLookupCall, IDs::HandleManagerLookup) &&
            CheckCall("SetOpenState->GetOpenState", IDs::DoorSetOpenState, Offsets::kSetOpenStateGetStateCall, IDs::DoorGetOpenState) &&
            CheckCall("SetOpenState->SetOpenStateImpl", IDs::DoorSetOpenState, Offsets::kSetOpenStateImplCall, IDs::DoorSetOpenStateImpl) &&
            CheckCall("SetOpenStateImpl->SendAnimGraph", IDs::DoorSetOpenStateImpl, Offsets::kSetOpenStateImplAnimCall, IDs::DoorSendAnimGraphOpenClose) &&
            CheckCall("SetOpenStateImpl->SetOpenFlag", IDs::DoorSetOpenStateImpl, Offsets::kSetOpenStateImplSetFlagCall, IDs::DoorSetOpenStateFlag) &&
            CheckCall("SetOpenStateImpl->ClearOpenFlag", IDs::DoorSetOpenStateImpl, Offsets::kSetOpenStateImplClrFlagCall, IDs::DoorClearOpenStateFlag) &&
            CheckCall("DoorAnimTaskDtor->Remove", IDs::DoorAnimTaskDtor, Offsets::kDoorAnimTaskDtorRemoveCall, IDs::DoorAnimInProgressRemove);
        g_doorHelpersVerified.store(ok, std::memory_order_release);
        if (ok) {
            REX::INFO("[Door] Verified door open/close & handle helpers");
        }
        return ok;
    }

    bool VerifyDoorLockHelper() noexcept
    {
        g_doorLockHelperVerified.store(false, std::memory_order_release);
        const bool ok =
            CheckCall("RefrGetLock->ExtraLock", IDs::RefrGetLock, Offsets::kGetLockExtraLockCall, IDs::ExtraDataListGetByType) &&
            CheckCall("RefrGetLock->ExtraTeleport", IDs::RefrGetLock, Offsets::kGetLockExtraTeleportCall, IDs::ExtraDataListGetByType) &&
            CheckCall("RefrGetLock->Lookup1", IDs::RefrGetLock, Offsets::kGetLockLookup1Call, IDs::HandleManagerLookup) &&
            CheckCall("RefrGetLock->Lookup2", IDs::RefrGetLock, Offsets::kGetLockLookup2Call, IDs::HandleManagerLookup) &&
            CheckCall("RefrGetLock->PartnerExtraLock", IDs::RefrGetLock, Offsets::kGetLockPartnerExtraLockCall, IDs::ExtraDataListGetByType);
        g_doorLockHelperVerified.store(ok, std::memory_order_release);
        if (ok) {
            REX::INFO("[Door] Verified partner-aware TESObjectREFR::GetLock (RVA 0x{:X})", ToRva(REL::ID(IDs::RefrGetLock).address()));
        }
        return ok;
    }

    bool VerifyDoorAudioHelpers() noexcept
    {
        g_doorAudioHelpersVerified.store(false, std::memory_order_release);
        const bool ok =
            CheckSlot("Door::CloseStart", IDs::DoorOpenCloseVtable, Offsets::kDoorCloseStartVtableSlot, IDs::DoorCloseStart) &&
            CheckCall("DoorCloseStart->ParamsCtor", IDs::DoorCloseStart, Offsets::kDoorCloseStartParamsCtorCall, IDs::AudioPlayParamsCtor) &&
            CheckCall("DoorCloseStart->PlaySound", IDs::DoorCloseStart, Offsets::kDoorCloseStartPlaySoundCall, IDs::AudioPlaySound) &&
            CheckCall("AudioPlaySound->PlaySoundImpl", IDs::AudioPlaySound, Offsets::kAudioPlaySoundImplCall, IDs::AudioPlaySoundImpl);
        g_doorAudioHelpersVerified.store(ok, std::memory_order_release);
        return ok;
    }

    bool VerifyVisualHideHelpers() noexcept
    {
        g_visualHideHelpersVerified.store(false, std::memory_order_release);
        const bool ok =
            CheckSlot("NiAVObject::SetAppCulled", IDs::NiAVObjectVtable, Offsets::kNiAVObjectSetAppCulledSlot, IDs::NiAVObjectSetAppCulled) &&
            CheckSlot("NiNode::SetAppCulled", IDs::NiNodeVtable, Offsets::kNiAVObjectSetAppCulledSlot, IDs::NiAVObjectSetAppCulled) &&
            CheckSlot("BSFadeNode::SetAppCulled", IDs::BSFadeNodeVtable, Offsets::kNiAVObjectSetAppCulledSlot, IDs::NiAVObjectSetAppCulled);
        g_visualHideHelpersVerified.store(ok, std::memory_order_release);
        return ok;
    }

    bool VerifyHavokHelpers() noexcept
    {
        g_havokHelpersVerified.store(false, std::memory_order_release);
        static constexpr std::uint8_t kMovRaxRip[3] = { 0x48, 0x8B, 0x05 };
        const bool                    ok =
            CheckSlot("NiAVObject::SetAppCulled", IDs::NiAVObjectVtable, Offsets::kNiAVObjectSetAppCulledSlot, IDs::NiAVObjectSetAppCulled) &&
            CheckSlot("NiNode::SetAppCulled", IDs::NiNodeVtable, Offsets::kNiAVObjectSetAppCulledSlot, IDs::NiAVObjectSetAppCulled) &&
            CheckSlot("BSFadeNode::SetAppCulled", IDs::BSFadeNodeVtable, Offsets::kNiAVObjectSetAppCulledSlot, IDs::NiAVObjectSetAppCulled) &&
            CheckSlot("NiNode::GetAsNiNode", IDs::NiNodeVtable, Offsets::kNiNodeGetAsNiNodeSlot, IDs::BhkNPAsSelf) &&
            CheckSlot("BSFadeNode::GetAsNiNode", IDs::BSFadeNodeVtable, Offsets::kNiNodeGetAsNiNodeSlot, IDs::BhkNPAsSelf) &&
            CheckSlot("BhkNP::AsSelf", IDs::BhkNPCollisionObjectVtable, Offsets::kBhkNPAsSelfSlot, IDs::BhkNPAsSelf) &&
            CheckSlot("BhkNP::AddToWorld", IDs::BhkNPCollisionObjectVtable, Offsets::kBhkNPAddToWorldSlot, IDs::BhkNPAddToWorld) &&
            CheckSlot("BhkNP::RemoveFromWorld", IDs::BhkNPCollisionObjectVtable, Offsets::kBhkNPRemoveFromWorldSlot, IDs::BhkNPRemoveFromWorld) &&
            CheckCall("ExtraDataListGetHavokWorld->GetByType", IDs::ExtraDataListGetHavokWorld, Offsets::kGetHavokWorldExtraDataCall, IDs::ExtraDataListGetByType) &&
            CheckCall("AttachToSceneNode->GetHavokWorld", IDs::AttachToSceneNode, Offsets::kAttachSceneNodeHavokWorldCall, IDs::ExtraDataListGetHavokWorld) &&
            VerifyRipTarget("AttachToSceneNode->ExteriorHavokWorldPtrPtr", IDs::AttachToSceneNode,
                Offsets::kAttachSceneNodeExtHavokWorldLoad, kMovRaxRip, sizeof(kMovRaxRip), IDs::ExteriorHavokWorldPtrPtr);

        g_havokHelpersVerified.store(ok, std::memory_order_release);
        if (ok) {
            g_visualHideHelpersVerified.store(true, std::memory_order_release);
            REX::INFO("[Door] Verified collision helpers (BhkNPAdd=0x{:X}, BhkNPRemove=0x{:X}, GetHavokWorld=0x{:X})",
                ToRva(REL::ID(IDs::BhkNPAddToWorld).address()),
                ToRva(REL::ID(IDs::BhkNPRemoveFromWorld).address()),
                ToRva(REL::ID(IDs::ExtraDataListGetHavokWorld).address()));
        }
        return ok;
    }

    bool IsDoorLockedSafe(const RE::TESObjectREFR* doorRef)
    {
        if (!doorRef || !doorRef->extraDataList) {
            return false;
        }
        if (g_doorLockHelperVerified.load(std::memory_order_acquire)) {
            using getLock_t = RE::REFR_LOCK* (*)(const RE::TESObjectREFR*);
            static REL::Relocation<getLock_t> getLockFn{ REL::ID(IDs::RefrGetLock) };
            RE::REFR_LOCK* const              lock = getLockFn(doorRef);
            if (!lock || !ProbeReadable(reinterpret_cast<std::uintptr_t>(lock), sizeof(RE::REFR_LOCK))) {
                return false;
            }
            return lock->IsLocked();
        }

        auto checkSingle = [](const RE::TESObjectREFR* ref) -> bool {
            if (!ref || !ref->extraDataList) {
                return false;
            }
            auto* extraLock = static_cast<RE::ExtraLock*>(GetExtraDataSafe(ref->extraDataList.get(), RE::ExtraDataType::kLock));
            if (!extraLock || !extraLock->lock ||
                !ProbeReadable(reinterpret_cast<std::uintptr_t>(extraLock->lock), sizeof(RE::REFR_LOCK))) {
                return false;
            }
            return extraLock->lock->IsLocked();
        };
        if (checkSingle(doorRef)) {
            return true;
        }
        auto* extraTel = static_cast<RE::ExtraTeleport*>(GetExtraDataSafe(doorRef->extraDataList.get(), RE::ExtraDataType::kTeleport));
        if (extraTel && extraTel->teleportData &&
            ProbeReadable(reinterpret_cast<std::uintptr_t>(extraTel->teleportData), sizeof(DoorTeleportDataRaw))) {
            const auto* td = reinterpret_cast<const DoorTeleportDataRaw*>(extraTel->teleportData);
            if (auto partner = ResolveLinkedDoor(td->linkedDoorHandle); partner) {
                return checkSingle(partner.get());
            }
        }
        return false;
    }

    bool InspectDoor(RE::TESObjectREFR* doorRef, DoorInfo& out)
    {
        out = DoorInfo{};
        if (!doorRef || !doorRef->extraDataList) {
            return false;
        }

        auto* extraTel = static_cast<RE::ExtraTeleport*>(GetExtraDataSafe(doorRef->extraDataList.get(), RE::ExtraDataType::kTeleport));
        if (!extraTel || !extraTel->teleportData) {
            return false;
        }
        auto* td = reinterpret_cast<DoorTeleportDataRaw*>(extraTel->teleportData);
        if (!ProbeReadable(reinterpret_cast<std::uintptr_t>(td), sizeof(DoorTeleportDataRaw))) {
            return false;
        }

        using getCell_t = RE::TESObjectCELL* (*)(DoorTeleportDataRaw*);
        using getWs_t = RE::TESWorldSpace* (*)(DoorTeleportDataRaw*);
        static REL::Relocation<getCell_t> getTeleportCell{ REL::ID(IDs::DoorTeleportGetCell) };
        static REL::Relocation<getWs_t>   getTeleportWorldSpace{ REL::ID(IDs::DoorTeleportGetWorldSpace) };

        out.doorRef = doorRef;
        out.teleportData = td;
        out.sourceCell = doorRef->parentCell;
        out.doorFormId = doorRef->GetFormID();
        if (const auto base = doorRef->GetBaseObject(); base) {
            out.baseFormId = base->GetFormID();
        }
        out.sourceCellFormId = out.sourceCell ? out.sourceCell->GetFormID() : 0u;
        out.transitionCell = td->transitionCell;
        out.flags = td->flags;
        out.linkedDoorHandle = td->linkedDoorHandle;
        out.doorPos = doorRef->GetPosition();
        out.doorRot = doorRef->GetAngle();
        out.destPos = td->position;
        out.isLocked = IsDoorLockedSafe(doorRef);

        out.destCell = getTeleportCell(td);
        out.destWorldSpace = getTeleportWorldSpace(td);
        out.sourceCellKind = ClassifyInteriorCell(out.sourceCell);

        if (out.destCell) {
            out.destCellFormId = out.destCell->GetFormID();
            out.destCellKind = ClassifyInteriorCell(out.destCell);
            out.isExteriorDest = (out.destCellKind == InteriorCellKind::kNotInterior ||
                                  out.destCellKind == InteriorCellKind::kSpaceshipExterior);
        } else if (out.destWorldSpace) {
            out.destCellKind = InteriorCellKind::kNotInterior;
            out.isExteriorDest = true;
        } else {
            return false;
        }

        if (out.destWorldSpace) {
            out.destWorldSpaceFormId = out.destWorldSpace->GetFormID();
        }

        if (out.linkedDoorHandle != 0u &&
            (out.sourceCellKind == InteriorCellKind::kSpaceshipInterior ||
             out.destCellKind == InteriorCellKind::kSpaceshipInterior ||
             out.destCellKind == InteriorCellKind::kSpaceshipExterior)) {
            if (auto linkedRef = ResolveLinkedDoor(out.linkedDoorHandle); linkedRef) {
                out.linkedDoorParentCell = linkedRef->parentCell;
            }
        }
        return true;
    }

    RE::NiPointer<RE::TESObjectREFR> ResolveLinkedDoor(std::uint32_t handle) noexcept
    {
        RE::NiPointer<RE::TESObjectREFR> out;
        if (!g_doorHelpersVerified.load(std::memory_order_acquire) || handle == 0u) {
            return out;
        }
        using getSmartPtr_t = RE::NiPointer<RE::TESObjectREFR>& (*)(RE::NiPointer<RE::TESObjectREFR>&, const std::uint32_t*);
        static REL::Relocation<getSmartPtr_t> fn{ REL::ID(IDs::HandleGetSmartPointer) };
        fn(out, &handle);
        return out;
    }

    std::uint8_t GetDoorOpenState(RE::TESObjectREFR* doorRef) noexcept
    {
        if (!g_doorHelpersVerified.load(std::memory_order_acquire) || !doorRef) {
            return 0u;
        }
        using getOpenState_t = std::uint8_t (*)(RE::TESObjectREFR*);
        static REL::Relocation<getOpenState_t> fn{ REL::ID(IDs::DoorGetOpenState) };
        return fn(doorRef);
    }

    bool HasDoorAnimGraph(RE::TESObjectREFR* doorRef) noexcept
    {
        if (!doorRef) {
            return false;
        }
        RE::BSTSmartPointer<RE::BSAnimationGraphManager> mgr;
        return doorRef->GetAnimationGraphManagerImpl(mgr) && static_cast<bool>(mgr);
    }

    bool SetDoorOpenAnim(RE::TESObjectREFR* doorRef, bool open, bool instant) noexcept
    {
        if (!g_doorHelpersVerified.load(std::memory_order_acquire) || !doorRef || !HasDoorAnimGraph(doorRef)) {
            return false;
        }
        using sendAnim_t = bool (*)(RE::TESObjectREFR*, bool, bool);
        static REL::Relocation<sendAnim_t> sendAnimFn{ REL::ID(IDs::DoorSendAnimGraphOpenClose) };
        if (!sendAnimFn(doorRef, open, instant)) {
            return false;
        }
        using flagFn_t = void (*)(RE::TESObjectREFR*, std::uint32_t);
        if (open) {
            static REL::Relocation<flagFn_t> setOpenFlagFn{ REL::ID(IDs::DoorSetOpenStateFlag) };
            setOpenFlagFn(doorRef, 4u);
        } else {
            static REL::Relocation<flagFn_t> clearOpenFlagFn{ REL::ID(IDs::DoorClearOpenStateFlag) };
            clearOpenFlagFn(doorRef, 4u);
        }
        return true;
    }

    bool ClearDoorAnimInProgress(RE::TESObjectREFR* doorRef) noexcept
    {
        if (!g_doorHelpersVerified.load(std::memory_order_acquire) || !doorRef) {
            return false;
        }
        std::uint8_t state = GetDoorOpenState(doorRef);
        if (state != 2u && state != 4u) {
            return false;
        }
        using removeAnim_t = void (*)(RE::TESObjectREFR*);
        using clearFlag_t = void (*)(RE::TESObjectREFR*, std::uint32_t);
        static REL::Relocation<removeAnim_t> removeAnimFn{ REL::ID(IDs::DoorAnimInProgressRemove) };
        static REL::Relocation<clearFlag_t>  clearOpenFlagFn{ REL::ID(IDs::DoorClearOpenStateFlag) };

        for (int attempt = 0; attempt < 4 && (state == 2u || state == 4u); ++attempt) {
            removeAnimFn(doorRef);
            state = GetDoorOpenState(doorRef);
        }
        if (state != 2u && state != 4u) {
            clearOpenFlagFn(doorRef, 4u);
            return true;
        }
        return false;
    }

    // Plays the door form's own sound the way its close handler does.
    bool PlayDoorCloseSound(RE::TESObjectREFR* doorRef) noexcept
    {
        if (!g_doorAudioHelpersVerified.load(std::memory_order_acquire) || !doorRef) {
            return false;
        }
        if (const auto* player = RE::PlayerCharacter::GetSingleton(); player) {
            const auto suppAddr = reinterpret_cast<std::uintptr_t>(player) + 0xDD4u;
            if (ProbeReadable(suppAddr, sizeof(std::uint32_t))) {
                std::uint32_t suppressed = 0u;
                std::memcpy(&suppressed, reinterpret_cast<const void*>(suppAddr), sizeof(suppressed));
                if (suppressed != 0u) {
                    return false;
                }
            }
        }

        const auto  basePtr = doorRef->GetBaseObject();
        const auto* baseObj = basePtr.get();
        if (!baseObj || !baseObj->Is(RE::FormType::kDOOR)) {
            return false;
        }

        const auto soundAddr = reinterpret_cast<std::uintptr_t>(baseObj) + Offsets::kDoorCloseSoundOffset;
        if (!ProbeReadable(soundAddr, sizeof(RE::BGSAudio::WwiseSoundHook))) {
            return false;
        }
        std::uint64_t soundWords[6]{};
        static_assert(sizeof(soundWords) == sizeof(RE::BGSAudio::WwiseSoundHook));
        std::memcpy(soundWords, reinterpret_cast<const void*>(soundAddr), sizeof(soundWords));
        if (soundWords[0] == 0u && soundWords[1] == 0u && soundWords[5] == 0u) {
            return false;
        }

        alignas(16) std::byte playParams[0x68]{};
        alignas(16) std::byte callback[0x28]{};
        std::uint32_t         outHandle[4]{};

        using paramsCtor_t = void* (*)(void*);
        using playSound_t = void* (*)(void*, const void*, RE::TESObjectREFR*, void*, void*);
        using freeVec_t = void (*)(void*, void*);
        using releaseStr_t = void (*)(void*);

        static REL::Relocation<paramsCtor_t> paramsCtor{ REL::ID(IDs::AudioPlayParamsCtor) };
        static REL::Relocation<playSound_t>  playSound{ REL::ID(IDs::AudioPlaySound) };
        static REL::Relocation<freeVec_t>    freeVec{ REL::ID(IDs::AudioPlayParamsFreeVec) };
        static REL::Relocation<releaseStr_t> releaseStr{ REL::ID(IDs::BSFixedStringRelease) };

        void* const paramsPtr = paramsCtor(playParams);
        playSound(outHandle, reinterpret_cast<const void*>(soundAddr), doorRef, paramsPtr, callback);

        void* vec2 = nullptr;
        void* vec1 = nullptr;
        std::memcpy(&vec2, playParams + 0x48u, sizeof(vec2));
        std::memcpy(&vec1, playParams + 0x30u, sizeof(vec1));
        if (vec2 != nullptr) {
            freeVec(nullptr, vec2);
        }
        if (vec1 != nullptr) {
            freeVec(nullptr, vec1);
        }
        releaseStr(playParams + 0x20u);
        releaseStr(playParams + 0x18u);
        return true;
    }

    bool SetRefVisualHidden(RE::TESObjectREFR* ref, bool hidden) noexcept
    {
        if (!g_visualHideHelpersVerified.load(std::memory_order_acquire) || !ref) {
            return false;
        }
        auto root = ref->Get3D(false);
        if (!root) {
            return false;
        }
        SetAppCulled(root.get(), hidden);
        return true;
    }

    std::uint64_t SetRefPartsHidden(RE::TESObjectREFR* ref, bool hidden, std::uint64_t parts) noexcept
    {
        constexpr std::uint64_t kAppCulled = 1;
        constexpr std::size_t   kMostParts = 64;

        if (!g_visualHideHelpersVerified.load(std::memory_order_acquire) || !ref) {
            return 0;
        }
        const auto        root = ref->Get3D(false);
        const auto* const node = SafeGetAsNiNode(root.get());
        if (!node || !node->children) {
            return 0;
        }
        std::uint64_t     changed = 0;
        const std::size_t count = (std::min)(static_cast<std::size_t>(node->childrenSize), kMostParts);
        for (std::size_t i = 0; i < count; ++i) {
            auto* const         part = node->children[i];
            const std::uint64_t bit = 1ull << i;
            if (part && (parts & bit) != 0 && ((part->flags & kAppCulled) != 0) != hidden) {
                SetAppCulled(part, hidden);
                changed |= bit;
            }
        }
        return changed;
    }

    void* ResolveDoorOpenCloseSelf(RE::TESObjectREFR* doorRef) noexcept
    {
        if (!doorRef) {
            return nullptr;
        }
        const auto  basePtr = doorRef->GetBaseObject();
        const auto* baseObj = basePtr.get();
        if (!baseObj || !baseObj->Is(RE::FormType::kDOOR)) {
            return nullptr;
        }
        const auto subObjAddr = reinterpret_cast<std::uintptr_t>(baseObj) + 0x138u;
        if (!ProbeReadable(subObjAddr, sizeof(std::uintptr_t))) {
            return nullptr;
        }
        std::uintptr_t vtbl = 0u;
        std::memcpy(&vtbl, reinterpret_cast<const void*>(subObjAddr), sizeof(vtbl));
        static const auto kExpectedOpenCloseVtbl = REL::ID(IDs::DoorOpenCloseVtable).address();
        if (vtbl != kExpectedOpenCloseVtbl) {
            return nullptr;
        }
        return reinterpret_cast<void*>(subObjAddr);
    }

    bool InspectPairedShipDoor(
        const DoorInfo&     doorInfo,
        const RE::NiPoint3& fallbackInteriorPointA,
        RE::TESWorldSpace*  expectedExitWs,
        std::uint32_t       shipFormId,
        DoorwayFrame&       outFrame,
        std::uint32_t&      outLinkedDoorFormId)
    {
        outFrame = DoorwayFrame{};
        outLinkedDoorFormId = 0u;

        if (!g_doorHelpersVerified.load(std::memory_order_acquire) ||
            doorInfo.linkedDoorHandle == 0u ||
            doorInfo.isLocked ||
            doorInfo.transitionCell != nullptr ||
            (doorInfo.flags & kTeleportFlagNoFade) != 0u) {
            return false;
        }

        auto linkedRef = ResolveLinkedDoor(doorInfo.linkedDoorHandle);
        if (!linkedRef || linkedRef->IsDisabled() || linkedRef->IsDeleted()) {
            return false;
        }

        RE::TESWorldSpace* const targetWs = doorInfo.destWorldSpace ? doorInfo.destWorldSpace : expectedExitWs;
        if (doorInfo.isExteriorDest) {
            if (!linkedRef->parentCell) {
                return false;
            }
            if (!linkedRef->parentCell->IsInterior() && targetWs != nullptr &&
                linkedRef->parentCell->cellWorldspace != targetWs) {
                return false;
            }
        } else {
            if (!doorInfo.destCell || linkedRef->parentCell != doorInfo.destCell) {
                return false;
            }
        }

        outLinkedDoorFormId = linkedRef->GetFormID();
        const auto          doorBPos = linkedRef->GetPosition();
        const auto          doorBRot = linkedRef->GetAngle();
        const auto          linkedBase = linkedRef->GetBaseObject();
        const std::uint32_t linkedBaseId = linkedBase ? linkedBase->GetFormID() : 0u;

        auto scaleArchetype = [](DoorArchetypeInfo arch, const RE::TESObjectREFR* ref) noexcept {
            if (arch.thinAxis != DoorThinAxis::kAny && ref) {
                const float sc = std::clamp(ReadRefScale(ref), 0.25f, 4.0f);
                if (std::fabs(sc - 1.0f) > 0.01f) {
                    arch.planeOffsetLocal *= sc;
                    arch.seamOffsetLocal *= sc;
                    arch.apertureWidth *= sc;
                    arch.apertureHeight *= sc;
                }
            }
            return arch;
        };

        DoorEndpoint epA{};
        epA.pos = Vec3{ doorInfo.doorPos.x, doorInfo.doorPos.y, doorInfo.doorPos.z };
        epA.rot = Vec3{ doorInfo.doorRot.x, doorInfo.doorRot.y, doorInfo.doorRot.z };
        epA.interiorSidePoint = Vec3{ fallbackInteriorPointA.x, fallbackInteriorPointA.y, fallbackInteriorPointA.z };
        epA.archetype = scaleArchetype(GetShipDoorArchetypeGeometry(doorInfo.baseFormId), doorInfo.doorRef);

        DoorEndpoint epB{};
        epB.pos = Vec3{ doorBPos.x, doorBPos.y, doorBPos.z };
        epB.rot = Vec3{ doorBRot.x, doorBRot.y, doorBRot.z };
        RE::NiPoint3 destPosB = doorInfo.destPos;
        if (doorInfo.isExteriorDest && Dist3D(destPosB, doorBPos) > 15.0f && doorInfo.teleportData != nullptr) {
            const float yaw = doorInfo.teleportData->rotation.z;
            if (std::isfinite(yaw)) {
                destPosB = RE::NiPoint3{
                    doorBPos.x + std::sin(yaw) * 3.5f,
                    doorBPos.y + std::cos(yaw) * 3.5f,
                    doorBPos.z
                };
            }
        }
        epB.interiorSidePoint = Vec3{ destPosB.x, destPosB.y, destPosB.z };
        epB.archetype = scaleArchetype(GetShipDoorArchetypeGeometry(linkedBaseId), linkedRef.get());
        if (doorInfo.teleportData) {
            epB.hasExpectedOutwardYaw = true;
            epB.expectedOutwardYaw = doorInfo.teleportData->rotation.z;
        }

        DoorInfo linkedInfo{};
        if (InspectDoor(linkedRef.get(), linkedInfo)) {
            const float revDist = Dist3D(linkedInfo.destPos, doorInfo.doorPos);
            const bool  reverseMatchesInt =
                !linkedInfo.isExteriorDest &&
                linkedInfo.destCellFormId == doorInfo.sourceCellFormId &&
                revDist <= 15.0f;
            const bool reverseMatchesExt =
                linkedInfo.isExteriorDest &&
                doorInfo.sourceCellKind == InteriorCellKind::kNotInterior &&
                doorInfo.sourceCell != nullptr &&
                linkedInfo.destWorldSpace != nullptr &&
                doorInfo.sourceCell->cellWorldspace == linkedInfo.destWorldSpace &&
                revDist <= 15.0f;
            if (reverseMatchesInt || reverseMatchesExt) {
                epA.interiorSidePoint = Vec3{ linkedInfo.destPos.x, linkedInfo.destPos.y, linkedInfo.destPos.z };
                if (linkedInfo.teleportData) {
                    epA.hasExpectedOutwardYaw = true;
                    epA.expectedOutwardYaw = linkedInfo.teleportData->rotation.z;
                }
            }
        }

        outFrame = BuildDoorwayFrame(epA, epB);
        // Crossing at the seam leads through both door frames, so it needs their collision out of the way.
        if (const auto* ship = RE::TESForm::LookupByID<RE::TESObjectREFR>(shipFormId); ship && g_havokHelpersVerified.load(std::memory_order_acquire)) {
            const bool boarding = !doorInfo.isExteriorDest;
            const auto shipPos = ship->GetPosition();
            (void)MoveFrameToSeam(
                outFrame, boarding ? epA : epB, boarding ? epB.pos : epA.pos,
                Vec3{ shipPos.x, shipPos.y, shipPos.z }, ship->GetAngle().z, boarding);
        }
        return outFrame.valid;
    }

    void* GetCellHavokWorldPtr(RE::TESObjectCELL* cell) noexcept
    {
        if (!g_havokHelpersVerified.load(std::memory_order_acquire) || !cell) {
            return nullptr;
        }
        if (!ProbeReadable(reinterpret_cast<std::uintptr_t>(cell), sizeof(RE::TESObjectCELL)) || !cell->extraDataList) {
            return nullptr;
        }
        using getHavokWorld_t = void* (*)(RE::ExtraDataList*);
        static REL::Relocation<getHavokWorld_t> getHavokWorldFn{ REL::ID(IDs::ExtraDataListGetHavokWorld) };
        return getHavokWorldFn(cell->extraDataList.get());
    }

    void* GetExteriorHavokWorldPtr() noexcept
    {
        if (!g_havokHelpersVerified.load(std::memory_order_acquire)) {
            return nullptr;
        }
        static REL::Relocation<std::uintptr_t*> extWorldPtrPtr{ REL::ID(IDs::ExteriorHavokWorldPtrPtr) };
        if (!extWorldPtrPtr || !ProbeReadable(extWorldPtrPtr.address(), sizeof(std::uintptr_t))) {
            return nullptr;
        }
        const std::uintptr_t holder = *extWorldPtrPtr;
        if (holder == 0u || !ProbeReadable(holder, sizeof(std::uintptr_t))) {
            return nullptr;
        }
        void* bhkWorld = nullptr;
        std::memcpy(&bhkWorld, reinterpret_cast<const void*>(holder), sizeof(bhkWorld));
        return bhkWorld;
    }

    void* ResolveRefHavokWorld(RE::TESObjectREFR* ref) noexcept
    {
        if (!g_havokHelpersVerified.load(std::memory_order_acquire) || !ref) {
            return nullptr;
        }
        if (!ProbeReadable(reinterpret_cast<std::uintptr_t>(ref), sizeof(RE::TESObjectREFR)) || !ref->parentCell) {
            return nullptr;
        }
        auto* const cell = ref->parentCell;
        if (!ProbeReadable(reinterpret_cast<std::uintptr_t>(cell), sizeof(RE::TESObjectCELL))) {
            return nullptr;
        }
        return cell->IsInterior() ? GetCellHavokWorldPtr(cell) : GetExteriorHavokWorldPtr();
    }

    bool IsValidHavokWorld(void* bhkWorld) noexcept
    {
        if (!bhkWorld) {
            return false;
        }
        const auto addr = reinterpret_cast<std::uintptr_t>(bhkWorld);
        if (!ProbeReadable(addr + 0x50u, sizeof(void*))) {
            return false;
        }
        void* hknpWorld = nullptr;
        std::memcpy(&hknpWorld, reinterpret_cast<const void*>(addr + 0x50u), sizeof(hknpWorld));
        return hknpWorld != nullptr;
    }

    bool SetRefCollisionSuppressed(
        RE::TESObjectREFR* ref,
        bool               suppressed) noexcept
    {
        if (!g_havokHelpersVerified.load(std::memory_order_acquire) || !ref) {
            return false;
        }
        auto root = ref->Get3D(false);
        if (!root) {
            return false;
        }

        void* havokWorld = nullptr;
        if (!suppressed) {
            havokWorld = ResolveRefHavokWorld(ref);
            if (!IsValidHavokWorld(havokWorld)) {
                return false;
            }
        }

        std::uint32_t toggled = 0u;
        WalkSceneGraphBounded(root.get(), [&](RE::NiAVObject* obj) noexcept {
            if (ToggleBhkNPCollision(obj, suppressed, havokWorld)) {
                ++toggled;
            }
        });
        return toggled > 0u;
    }

    std::vector<RE::TESObjectCELL*> CollectLandedShipCells(
        RE::TESObjectREFR* homeShip,
        RE::TESWorldSpace* ws,
        RE::TESObjectCELL* extraExtCell)
    {
        // Snapshot candidate exterior cells first so TES::gridLock never nests with cell reference locks.
        std::vector<RE::TESObjectCELL*> cellsToScan;
        if (!homeShip) {
            return cellsToScan;
        }
        auto                            addUniqueExtCell = [&](RE::TESObjectCELL* cell) {
            if (!cell || !ProbeReadable(reinterpret_cast<std::uintptr_t>(cell), sizeof(RE::TESObjectCELL)) ||
                cell->IsInterior()) {
                return;
            }
            if (std::find(cellsToScan.begin(), cellsToScan.end(), cell) == cellsToScan.end()) {
                cellsToScan.push_back(cell);
            }
        };

        addUniqueExtCell(homeShip->parentCell);
        addUniqueExtCell(extraExtCell);
        if (ws) {
            addUniqueExtCell(ws->GetPersistentCell(false));
            for (auto* const cell : CollectAttachedGridCells(ws)) {
                addUniqueExtCell(cell);
            }
        }
        return cellsToScan;
    }
}
