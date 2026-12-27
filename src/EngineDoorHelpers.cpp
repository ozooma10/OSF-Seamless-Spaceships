#include "EngineBindings.h"
#include "EngineSceneWalk.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <mutex>

namespace OSF::Seamless::Engine
{
    namespace
    {
        struct ResolvedBayHull
        {
            std::uint32_t         baseFormId{ 0u };
            HorizontalBayHullSpec spec{};
        };

        std::mutex                   g_bayHullsMutex;
        std::vector<ResolvedBayHull> g_bayHulls;
        bool                         g_bayHullsInitialized{ false };

        [[nodiscard]] bool EqualsAsciiIgnoreCase(const char* lhs, std::string_view rhs) noexcept
        {
            if (!lhs) {
                return false;
            }
            const auto toLower = [](unsigned char ch) noexcept -> unsigned char {
                return (ch >= 'A' && ch <= 'Z') ? static_cast<unsigned char>(ch - 'A' + 'a') : ch;
            };
            std::size_t i = 0u;
            for (; i < rhs.size(); ++i) {
                if (lhs[i] == '\0' || toLower(static_cast<unsigned char>(lhs[i])) != toLower(static_cast<unsigned char>(rhs[i]))) {
                    return false;
                }
            }
            return lhs[i] == '\0';
        }

        [[nodiscard]] constexpr RE::FormType ToFormType(BayHullFormKind kind) noexcept
        {
            return kind == BayHullFormKind::kStatic ? RE::FormType::kSTAT : RE::FormType::kMSTT;
        }

        [[nodiscard]] bool MatchesResolvedForm(std::uint32_t formId, RE::FormType expectedType) noexcept
        {
            const auto* const form = formId != 0u ? RE::TESForm::LookupByID(formId) : nullptr;
            return form && form->Is(expectedType);
        }

        [[nodiscard]] std::uint32_t ResolvePluginFormId(
            std::string_view pluginName, std::uint32_t localFormId, RE::FormType expectedType) noexcept
        {
            if (pluginName.empty()) {
                return MatchesResolvedForm(localFormId, expectedType) ? localFormId : 0u;
            }
            auto* const data = RE::TESDataHandler::GetSingleton();
            if (!data) {
                return 0u;
            }

            const auto& compiled = data->compiledFileCollection;
            for (std::uint32_t i = 0u; i < compiled.files.size() && i < 0xFDu; ++i) {
                const auto* const file = compiled.files[i];
                if (!file || !EqualsAsciiIgnoreCase(file->fileName, pluginName)) {
                    continue;
                }
                const std::uint32_t id = (i << 24) | (localFormId & 0x00FFFFFFu);
                return MatchesResolvedForm(id, expectedType) ? id : 0u;
            }
            for (std::uint32_t i = 0u; i < compiled.mediumFiles.size() && i <= 0xFFu; ++i) {
                const auto* const file = compiled.mediumFiles[i];
                if (!file || !EqualsAsciiIgnoreCase(file->fileName, pluginName)) {
                    continue;
                }
                const std::uint32_t id = 0xFD000000u | (i << 16) | (localFormId & 0xFFFFu);
                return MatchesResolvedForm(id, expectedType) ? id : 0u;
            }
            for (std::uint32_t i = 0u; i < compiled.smallFiles.size() && i <= 0xFFFu; ++i) {
                const auto* const file = compiled.smallFiles[i];
                if (!file || !EqualsAsciiIgnoreCase(file->fileName, pluginName)) {
                    continue;
                }
                const std::uint32_t id = 0xFE000000u | (i << 12) | (localFormId & 0xFFFu);
                return MatchesResolvedForm(id, expectedType) ? id : 0u;
            }
            return 0u;
        }

        [[nodiscard]] std::vector<ResolvedBayHull> SnapshotBayHulls()
        {
            std::scoped_lock lock{ g_bayHullsMutex };
            if (!g_bayHullsInitialized) {
                // Before OnDataLoaded (or in isolated observer builds), still recognize vanilla uncut bay shells.
                std::vector<ResolvedBayHull> vanilla;
                for (const auto& spec : kHorizontalBayHulls) {
                    if (spec.plugin.empty()) {
                        vanilla.push_back({ .baseFormId = spec.localFormId, .spec = spec });
                    }
                }
                return vanilla;
            }
            return g_bayHulls;
        }

        struct MatchedBayHull
        {
            std::uint32_t         refFormId{ 0u };
            HorizontalBayHullKind kind{ HorizontalBayHullKind::kNone };
            float                 seamOffsetLocal{ 0.0f };
            float                 distSq{ (std::numeric_limits<float>::max)() };
        };

        [[nodiscard]] std::optional<MatchedBayHull> FindMatchingBayHull(
            RE::TESObjectREFR*  ship,
            RE::TESWorldSpace*  ws,
            RE::TESObjectCELL*  extCell,
            const DoorEndpoint& bayDoor,
            Vec2                bayToCabin)
        {
            const auto hulls = SnapshotBayHulls();
            if (hulls.empty() || (!ship && !ws)) {
                return std::nullopt;
            }

            std::vector<RE::TESObjectCELL*> cells;
            if (ship) {
                cells = CollectLandedShipCells(ship, ws, extCell);
            } else {
                if (extCell && !extCell->IsInterior()) {
                    cells.push_back(extCell);
                }
                if (auto* const persist = ws ? ws->GetPersistentCell(false) : nullptr;
                    persist && std::find(cells.begin(), cells.end(), persist) == cells.end()) {
                    cells.push_back(persist);
                }
            }

            std::optional<MatchedBayHull> best;
            for (auto* const cell : cells) {
                if (!cell || cell->IsInterior()) {
                    continue;
                }
                cell->ForEachReference([&](const RE::NiPointer<RE::TESObjectREFR>& ref) {
                    if (!ref || ref->IsDisabled() || ref->IsDeleted()) {
                        return RE::BSContainer::ForEachResult::kContinue;
                    }
                    const auto base = ref->GetBaseObject();
                    if (!base) {
                        return RE::BSContainer::ForEachResult::kContinue;
                    }
                    const std::uint32_t baseId = base->GetFormID();
                    const auto          it = std::ranges::find(hulls, baseId, &ResolvedBayHull::baseFormId);
                    if (it == hulls.end()) {
                        return RE::BSContainer::ForEachResult::kContinue;
                    }
                    const auto hullPos = ToVec3(ref->GetPosition());
                    const auto seamOffset = ComputeBayHullSeamOffset(
                        bayDoor, bayToCabin, hullPos,
                        it->spec.halfExtentMeters, it->spec.minDoorDeltaZ, it->spec.maxDoorDeltaZ);
                    if (!seamOffset) {
                        return RE::BSContainer::ForEachResult::kContinue;
                    }
                    const float dx = bayDoor.pos.x - hullPos.x;
                    const float dy = bayDoor.pos.y - hullPos.y;
                    const float dz = bayDoor.pos.z - hullPos.z;
                    const float distSq = dx * dx + dy * dy + dz * dz;
                    const bool  takesPriority =
                        !best ||
                        (it->spec.kind == HorizontalBayHullKind::kUncutInteriorWall &&
                         best->kind != HorizontalBayHullKind::kUncutInteriorWall) ||
                        (it->spec.kind == best->kind && distSq < best->distSq);
                    if (takesPriority) {
                        best = MatchedBayHull{
                            .refFormId = ref->GetFormID(),
                            .kind = it->spec.kind,
                            .seamOffsetLocal = *seamOffset,
                            .distSq = distSq
                        };
                    }
                    return RE::BSContainer::ForEachResult::kContinue;
                });
            }
            return best;
        }

        [[nodiscard]] RE::DoorTeleportData* TeleportOf(RE::TESObjectREFR& door)
        {
            const auto* const extra = door.extraDataList ? door.extraDataList->GetByType<RE::ExtraTeleport>() : nullptr;
            return extra ? extra->teleportData : nullptr;
        }
    }

    // During an open hold only the destination has to resolve. GoThroughDoor checks the
    // partner and all eligibility flags again at the actual crossing.
    bool ResolveBayDestination(RE::TESObjectREFR& door, RE::TESObjectCELL*& cell)
    {
        const auto* const teleport = TeleportOf(door);
        cell = teleport ? teleport->GetCell() : nullptr;
        return cell || (teleport && teleport->GetWorldSpace());
    }

    bool IsDoorBarred(const RE::TESObjectREFR& door)
    {
        using isActivationBlocked_t = bool (*)(const RE::TESObjectREFR*);
        static REL::Relocation<isActivationBlocked_t> isActivationBlocked{ REL::ID(IDs::RefIsActivationBlocked) };
        return door.IsLocked() || isActivationBlocked(&door);
    }

    bool InspectDoor(RE::TESObjectREFR* doorRef, DoorInfo& out)
    {
        out = DoorInfo{};
        auto* const teleport = doorRef ? TeleportOf(*doorRef) : nullptr;
        if (!teleport) {
            return false;
        }

        out.doorRef = doorRef;
        out.teleportData = teleport;
        out.sourceCell = doorRef->parentCell;
        out.doorFormId = doorRef->GetFormID();
        if (const auto base = doorRef->GetBaseObject(); base) {
            out.baseFormId = base->GetFormID();
        }
        out.sourceCellFormId = out.sourceCell ? out.sourceCell->GetFormID() : 0u;
        out.transitionCell = teleport->transitionCell;
        out.skipsLoadScreen = teleport->flags.any(RE::DoorTeleportData::Flag::kNoLoadScreen);
        out.linkedDoorHandle = teleport->linkedDoor.get_handle();
        out.doorPos = doorRef->GetPosition();
        out.doorRot = doorRef->GetAngle();
        out.destPos = teleport->position;
        out.isBarred = IsDoorBarred(*doorRef);

        out.destCell = teleport->GetCell();
        out.destWorldSpace = teleport->GetWorldSpace();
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
        if (handle == 0u) {
            return {};
        }
        // A BSPointerHandle is just this number, but it has no constructor that takes one.
        return reinterpret_cast<const RE::BSPointerHandle<RE::TESObjectREFR>&>(handle).get();
    }

    DoorOpenState GetDoorOpenState(RE::TESObjectREFR* doorRef) noexcept
    {
        if (!doorRef) {
            return DoorOpenState::kNone;
        }
        using getOpenState_t = DoorOpenState (*)(RE::TESObjectREFR*);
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
        if (!doorRef || !HasDoorAnimGraph(doorRef)) {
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
        if (!doorRef) {
            return false;
        }
        if (!IsDoorMoving(GetDoorOpenState(doorRef))) {
            return false;
        }
        using removeAnim_t = void (*)(RE::TESObjectREFR*);
        using flagFn_t = void (*)(RE::TESObjectREFR*, std::uint32_t);
        static REL::Relocation<removeAnim_t> removeAnimFn{ REL::ID(IDs::DoorAnimInProgressRemove) };
        static REL::Relocation<flagFn_t>     clearOpenFlagFn{ REL::ID(IDs::DoorClearOpenStateFlag) };

        for (int attempt = 0; attempt < 4; ++attempt) {
            removeAnimFn(doorRef);
            if (!IsDoorMoving(GetDoorOpenState(doorRef))) {
                clearOpenFlagFn(doorRef, 4u);
                return true;
            }
        }
        return false;
    }

    float MeasureDoorPose(RE::TESObjectREFR& door) noexcept
    {
        const auto root = door.Get3D(false);
        float      meters = 0.0f;
        WalkSceneGraphBounded(root.get(), [&](const RE::NiAVObject& piece, int) {
            meters += piece.world.translate.GetDistance(root->world.translate);
        });
        return meters;
    }

    namespace
    {
        // Plays one of the door form's own sounds the way its open and close handlers do.
        void PlayDoorSound(
            RE::TESObjectREFR* doorRef, RE::BGSAudio::WwiseSoundHook RE::TESObjectDOOR::*which, RE::TESObjectREFR* emitter) noexcept
        {
            if (!doorRef) {
                return;
            }
            if (const auto* player = RE::PlayerCharacter::GetSingleton(); player) {
                const auto suppAddr = reinterpret_cast<std::uintptr_t>(player) + 0xDD4u;
                if (ProbeReadable(suppAddr, sizeof(std::uint32_t))) {
                    std::uint32_t suppressed = 0u;
                    std::memcpy(&suppressed, reinterpret_cast<const void*>(suppAddr), sizeof(suppressed));
                    if (suppressed != 0u) {
                        return;
                    }
                }
            }

            const auto        base = doorRef->GetBaseObject();
            const auto* const door = base ? base->As<RE::TESObjectDOOR>() : nullptr;
            if (!door) {
                return;
            }
            const auto& sound = door->*which;
            if (sound.startEvent.highGUID == 0u && sound.startEvent.lowGUID == 0u && !sound.eventData) {
                return;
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
            playSound(outHandle, &sound, emitter ? emitter : doorRef, paramsPtr, callback);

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
        }
    }

    void PlayDoorOpenSound(RE::TESObjectREFR* doorRef, RE::TESObjectREFR* emitter) noexcept
    {
        PlayDoorSound(doorRef, &RE::TESObjectDOOR::openSound, emitter);
    }

    void PlayDoorCloseSound(RE::TESObjectREFR* doorRef) noexcept
    {
        PlayDoorSound(doorRef, &RE::TESObjectDOOR::closeSound, nullptr);
    }

    bool SetRefVisualHidden(RE::TESObjectREFR* ref, bool hidden) noexcept
    {
        if (!ref) {
            return false;
        }
        auto root = ref->Get3D(false);
        if (!root) {
            return false;
        }
        root->SetAppCulled(hidden);
        return true;
    }

    std::uint64_t SetRefPartsHidden(RE::TESObjectREFR* ref, bool hidden, std::uint64_t parts) noexcept
    {
        constexpr std::uint64_t kAppCulled = 1;
        constexpr std::size_t   kMostParts = 64;

        if (!ref) {
            return 0;
        }
        const auto        root = ref->Get3D(false);
        const auto* const node = root ? root->GetAsNiNode() : nullptr;
        if (!node || !node->children) {
            return 0;
        }
        std::uint64_t     changed = 0;
        const std::size_t count = (std::min)(static_cast<std::size_t>(node->childrenSize), kMostParts);
        for (std::size_t i = 0; i < count; ++i) {
            auto* const         part = node->children[i];
            const std::uint64_t bit = 1ull << i;
            if (part && (parts & bit) != 0 && ((part->flags & kAppCulled) != 0) != hidden) {
                part->SetAppCulled(hidden);
                changed |= bit;
            }
        }
        return changed;
    }

    RE::BGSOpenCloseForm* GetDoorOpenCloseForm(RE::TESObjectREFR* doorRef) noexcept
    {
        if (!doorRef) {
            return nullptr;
        }
        const auto base = doorRef->GetBaseObject();
        return base ? base->As<RE::TESObjectDOOR>() : nullptr;
    }

    void InitModdedBayHulls()
    {
        std::vector<ResolvedBayHull> resolved;
        resolved.reserve(kHorizontalBayHulls.size());
        std::size_t moddedCount = 0u;

        for (const auto& spec : kHorizontalBayHulls) {
            const auto expectedType = ToFormType(spec.formKind);
            const std::uint32_t runtimeId = ResolvePluginFormId(spec.plugin, spec.localFormId, expectedType);
            if (runtimeId == 0u) {
                continue;
            }
            resolved.push_back({ .baseFormId = runtimeId, .spec = spec });
            if (!spec.plugin.empty()) {
                ++moddedCount;
                REX::DEBUG("[Ship] Resolved modded bay hull '{}' 0x{:X} -> 0x{:08X} (kind={} halfExtent={:.1f}m)",
                    spec.plugin, spec.localFormId, runtimeId, static_cast<std::uint32_t>(spec.kind), spec.halfExtentMeters);
            }
        }

        {
            std::scoped_lock lock{ g_bayHullsMutex };
            g_bayHulls = std::move(resolved);
            g_bayHullsInitialized = true;
        }
        if (moddedCount > 0u) {
            REX::INFO("[Ship] Registered {} modded landing bay hull(s)", moddedCount);
        }
    }

    std::optional<PairedShipDoor> InspectPairedShipDoor(
        const DoorInfo&     doorInfo,
        const RE::NiPoint3& fallbackInteriorPointA,
        RE::TESWorldSpace*  expectedExitWs,
        std::uint32_t       shipFormId)
    {
        if (doorInfo.linkedDoorHandle == 0u ||
            doorInfo.isBarred ||
            doorInfo.transitionCell != nullptr ||
            doorInfo.skipsLoadScreen) {
            return std::nullopt;
        }

        auto linkedRef = ResolveLinkedDoor(doorInfo.linkedDoorHandle);
        if (!linkedRef || linkedRef->IsDisabled() || linkedRef->IsDeleted()) {
            return std::nullopt;
        }

        RE::TESWorldSpace* const targetWs = doorInfo.destWorldSpace ? doorInfo.destWorldSpace : expectedExitWs;
        if (doorInfo.isExteriorDest) {
            if (!linkedRef->parentCell) {
                return std::nullopt;
            }
            if (!linkedRef->parentCell->IsInterior() && targetWs != nullptr &&
                linkedRef->parentCell->cellWorldspace != targetWs) {
                return std::nullopt;
            }
        } else {
            if (!doorInfo.destCell || linkedRef->parentCell != doorInfo.destCell) {
                return std::nullopt;
            }
        }

        PairedShipDoor      result{};
        result.linkedDoorFormId = linkedRef->GetFormID();
        const auto          doorBPos = linkedRef->GetPosition();
        const auto          doorBRot = linkedRef->GetAngle();
        const auto          linkedBase = linkedRef->GetBaseObject();
        const std::uint32_t linkedBaseId = linkedBase ? linkedBase->GetFormID() : 0u;

        auto scaleArchetype = [](DoorArchetypeInfo arch, const RE::TESObjectREFR* ref) noexcept {
            if (arch.thinAxis != DoorThinAxis::kNone && ref) {
                const float sc = std::clamp(ReadRefScale(ref), 0.25f, 4.0f);
                if (std::fabs(sc - 1.0f) > 0.01f) {
                    arch.planeOffsetLocal *= sc;
                    arch.seamOffsetLocal *= sc;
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
        if (doorInfo.isExteriorDest && destPosB.GetDistance(doorBPos) > 15.0f && doorInfo.teleportData != nullptr) {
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
            const float revDist = linkedInfo.destPos.GetDistance(doorInfo.doorPos);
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

        result.frame = BuildDoorwayFrame(epA, epB);
        if (!result.frame.valid) {
            return std::nullopt;
        }

        // Crossing at the seam leads through both door frames, so it needs their collision out of the way.
        if (auto* const ship = RE::TESForm::LookupByID<RE::TESObjectREFR>(shipFormId); ship) {
            const bool               boarding = !doorInfo.isExteriorDest;
            DoorEndpoint             bayDoor = boarding ? epA : epB;
            const Vec2               bayToCabin = boarding ? result.frame.nAOut : Vec2{ -result.frame.nBIn.x, -result.frame.nBIn.y };
            RE::TESWorldSpace* const extWs =
                boarding ? (doorInfo.sourceCell ? doorInfo.sourceCell->cellWorldspace : nullptr) : targetWs;
            RE::TESObjectCELL* const extCell = boarding ? doorInfo.sourceCell : linkedRef->parentCell;

            if (const auto matched = FindMatchingBayHull(ship, extWs, extCell, bayDoor, bayToCabin)) {
                result.bayHullKind = matched->kind;
                if (matched->kind == HorizontalBayHullKind::kUncutOuterShell) {
                    result.uncutOuterHullFormId = matched->refFormId;
                }
                bayDoor.archetype.seamOffsetLocal = matched->seamOffsetLocal;
            }

            const auto shipPos = ship->GetPosition();
            (void)MoveFrameToSeam(
                result.frame, bayDoor, boarding ? epB.pos : epA.pos,
                Vec3{ shipPos.x, shipPos.y, shipPos.z }, ship->GetAngle().z, boarding);
        }
        return result;
    }

    RE::bhkWorld* GetCellHavokWorldPtr(RE::TESObjectCELL* cell) noexcept
    {
        if (!cell) {
            return nullptr;
        }
        if (!ProbeReadable(reinterpret_cast<std::uintptr_t>(cell), sizeof(RE::TESObjectCELL)) || !cell->extraDataList) {
            return nullptr;
        }
        using getHavokWorld_t = RE::bhkWorld* (*)(RE::ExtraDataList*);
        static REL::Relocation<getHavokWorld_t> getHavokWorldFn{ REL::ID(IDs::ExtraDataListGetHavokWorld) };
        return getHavokWorldFn(cell->extraDataList.get());
    }

    RE::bhkWorld* GetExteriorHavokWorldPtr() noexcept
    {
        static REL::Relocation<std::uintptr_t*> extWorldPtrPtr{ REL::ID(IDs::ExteriorHavokWorldPtrPtr) };
        const std::uintptr_t holder = *extWorldPtrPtr;
        if (holder == 0u || !ProbeReadable(holder, sizeof(std::uintptr_t))) {
            return nullptr;
        }
        RE::bhkWorld* world = nullptr;
        std::memcpy(&world, reinterpret_cast<const void*>(holder), sizeof(world));
        return world;
    }

    RE::bhkWorld* ResolveRefHavokWorld(RE::TESObjectREFR* ref) noexcept
    {
        if (!ref) {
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

    bool IsValidHavokWorld(const RE::bhkWorld* world) noexcept
    {
        if (!world) {
            return false;
        }
        const auto addr = reinterpret_cast<std::uintptr_t>(world);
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
        if (!ref) {
            return false;
        }
        auto root = ref->Get3D(false);
        if (!root) {
            return false;
        }

        RE::bhkWorld* havokWorld = nullptr;
        if (!suppressed) {
            havokWorld = ResolveRefHavokWorld(ref);
            if (!IsValidHavokWorld(havokWorld)) {
                return false;
            }
        }

        std::uint32_t toggled = 0u;
        WalkSceneGraphBounded(root.get(), [&](RE::NiAVObject& obj, int) noexcept {
            auto* const collision = obj.collisionObject ? obj.collisionObject->GetAsBhkNPCollisionObject() : nullptr;
            if (!collision) {
                return;
            }
            if (suppressed) {
                collision->RemoveFromWorld();
            } else {
                collision->AddToWorld(havokWorld);
            }
            ++toggled;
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
