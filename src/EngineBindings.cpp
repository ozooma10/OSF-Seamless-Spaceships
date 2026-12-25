#include "EngineBindings.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <span>

namespace OSF::Seamless::Engine
{
    namespace
    {
        std::atomic<bool> g_emptyFramePumpVerified{ false };

        struct alignas(16) EmptyRenderFrameData
        {
            std::byte data[0x240]{};
        };
        static_assert(sizeof(EmptyRenderFrameData) == 0x240);

        struct alignas(8) NoopWaitCallback
        {
            std::uintptr_t vtable{ 0 };
            std::uint64_t  storage[3]{};
            void*          self{ nullptr };
        };
        static_assert(sizeof(NoopWaitCallback) == 0x28);
        static_assert(offsetof(NoopWaitCallback, self) == 0x20);

        [[nodiscard]] double QueryQpcFrequencyMs() noexcept
        {
            LARGE_INTEGER freq{};
            ::QueryPerformanceFrequency(&freq);
            return freq.QuadPart > 0 ? (1000.0 / static_cast<double>(freq.QuadPart)) : 0.0;
        }

        [[nodiscard]] std::uintptr_t ResolveSaveLoadManager() noexcept
        {
            static REL::Relocation<std::uintptr_t*> mgrPtr{ REL::ID(IDs::SaveLoadManagerPtr) };
            const std::uintptr_t                    mgr = mgrPtr ? *mgrPtr : 0u;
            if (mgr == 0u || !ProbeReadable(mgr + 0x50u, sizeof(std::uint32_t) * 2u)) {
                return 0u;
            }
            return mgr;
        }

        [[nodiscard]] std::uintptr_t ResolveActiveThirdPersonState(std::uintptr_t* outCam = nullptr) noexcept
        {
            if (outCam) {
                *outCam = 0u;
            }
            static REL::Relocation<std::uintptr_t*> camPtr{ REL::ID(IDs::PlayerCameraPtr) };
            const std::uintptr_t                    cam = camPtr ? *camPtr : 0u;
            if (cam == 0u || !ProbeReadable(cam + 0x10u, sizeof(std::uintptr_t))) {
                return 0u;
            }
            std::uintptr_t state = 0u;
            std::memcpy(&state, reinterpret_cast<const void*>(cam + 0x10u), sizeof(state));
            if (state == 0u || !ProbeReadable(state + 0x50u, sizeof(std::uint32_t))) {
                return 0u;
            }
            std::uint32_t stateId = 0u;
            std::memcpy(&stateId, reinterpret_cast<const void*>(state + 0x50u), sizeof(stateId));
            if (stateId < 0x14u) {
                return 0u;
            }
            if (!ProbeReadable(state + 0x190u, 0x294u - 0x190u)) {
                return 0u;
            }
            if (outCam) {
                *outCam = cam;
            }
            return state;
        }
    }

    double NowMs() noexcept
    {
        static const double kScaleMs = QueryQpcFrequencyMs();
        LARGE_INTEGER       now{};
        ::QueryPerformanceCounter(&now);
        return static_cast<double>(now.QuadPart) * kScaleMs;
    }

    std::uintptr_t ToRva(std::uintptr_t addr) noexcept
    {
        static const auto kBase = reinterpret_cast<std::uintptr_t>(::GetModuleHandleA("Starfield.exe"));
        return (kBase != 0u && addr >= kBase) ? (addr - kBase) : 0u;
    }

    // Fast SEH page probe for hot/per-frame paths (VirtualQuery stalls ~4-5 ms in Starfield's live address space).
    bool ProbeReadable(std::uintptr_t addr, std::size_t size) noexcept
    {
        if (addr < 0x10000u || size == 0u) {
            return false;
        }
        const std::uintptr_t end = addr + size;
        if (end < addr || end > 0x00007FFFFFFEFFFFull) {
            return false;
        }
        __try {
            volatile std::uint8_t sink = *reinterpret_cast<const volatile std::uint8_t*>(addr);
            for (std::uintptr_t page = (addr & ~std::uintptr_t{ 0xFFFu }) + 0x1000u; page < end; page += 0x1000u) {
                sink = *reinterpret_cast<const volatile std::uint8_t*>(page);
            }
            sink = *reinterpret_cast<const volatile std::uint8_t*>(end - 1u);
            (void)sink;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    // Authoritative VirtualQuery range check: init-time hook verification only.
    bool IsReadableRange(std::uintptr_t addr, std::size_t size) noexcept
    {
        if (addr < 0x10000u || size == 0u) {
            return false;
        }
        std::uintptr_t cursor = addr;
        const auto     end = addr + size;
        if (end < addr) {
            return false;
        }
        while (cursor < end) {
            MEMORY_BASIC_INFORMATION mbi{};
            if (::VirtualQuery(reinterpret_cast<LPCVOID>(cursor), &mbi, sizeof(mbi)) == 0) {
                return false;
            }
            if (mbi.State != MEM_COMMIT) {
                return false;
            }
            const DWORD prot = mbi.Protect & 0xFFu;
            if ((mbi.Protect & PAGE_GUARD) != 0 || prot == PAGE_NOACCESS) {
                return false;
            }
            const auto regionEnd = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
            if (regionEnd <= cursor) {
                return false;
            }
            cursor = (end < regionEnd) ? end : regionEnd;
        }
        return true;
    }

    bool VerifyCallRel32(
        std::uintptr_t  callsite,
        std::uintptr_t  expectedTarget,
        std::uintptr_t& outActualTarget) noexcept
    {
        outActualTarget = 0u;
        if (!IsReadableRange(callsite, 5u)) {
            return false;
        }
        std::uint8_t opcode = 0u;
        std::int32_t disp = 0;
        std::memcpy(&opcode, reinterpret_cast<const void*>(callsite), 1u);
        if (opcode != 0xE8u) {
            return false;
        }
        std::memcpy(&disp, reinterpret_cast<const void*>(callsite + 1u), 4u);
        outActualTarget = static_cast<std::uintptr_t>(
            static_cast<std::intptr_t>(callsite + 5u) + static_cast<std::intptr_t>(disp));
        return outActualTarget == expectedTarget;
    }

    bool VerifyVtableSlot(
        std::uintptr_t  vtableAddr,
        std::size_t     slot,
        std::uintptr_t  expectedTarget,
        std::uintptr_t& outActualTarget) noexcept
    {
        outActualTarget = 0u;
        const auto slotAddr = vtableAddr + (sizeof(std::uintptr_t) * slot);
        if (!IsReadableRange(slotAddr, sizeof(std::uintptr_t))) {
            return false;
        }
        std::memcpy(&outActualTarget, reinterpret_cast<const void*>(slotAddr), sizeof(std::uintptr_t));
        return outActualTarget == expectedTarget;
    }

    bool VerifyRipTarget(
        const char*         label,
        std::uint64_t       funcId,
        std::ptrdiff_t      offset,
        const std::uint8_t* expectedPrefix,
        std::size_t         prefixLen,
        std::uint64_t       expectedGlobalId) noexcept
    {
        const std::size_t    insnLen = prefixLen + 4u;
        const std::uintptr_t site = REL::ID(funcId).address() + static_cast<std::uintptr_t>(offset);
        const std::uintptr_t expectedTarget = REL::ID(expectedGlobalId).address();

        if (!IsReadableRange(site, insnLen)) {
            REX::ERROR("[Bind] Verification FAILED for {} at RVA 0x{:X}: unreadable", label, ToRva(site));
            return false;
        }
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(site);
        if (std::memcmp(bytes, expectedPrefix, prefixLen) != 0) {
            REX::ERROR("[Bind] Verification FAILED for {} at RVA 0x{:X}: opcode prefix mismatch", label, ToRva(site));
            return false;
        }
        std::int32_t disp = 0;
        std::memcpy(&disp, bytes + prefixLen, sizeof(disp));
        const auto actualTarget = static_cast<std::uintptr_t>(
            static_cast<std::intptr_t>(site + insnLen) + static_cast<std::intptr_t>(disp));
        if (actualTarget != expectedTarget) {
            REX::ERROR("[Bind] Verification FAILED for {} at RVA 0x{:X}: expected RVA 0x{:X}, got RVA 0x{:X}",
                label, ToRva(site), ToRva(expectedTarget), ToRva(actualTarget));
            return false;
        }
        return true;
    }

    std::uint64_t QueryAvailablePhysicalMemoryMB() noexcept
    {
        MEMORYSTATUSEX status{};
        status.dwLength = sizeof(status);
        if (!::GlobalMemoryStatusEx(&status)) {
            return 0u;
        }
        return static_cast<std::uint64_t>(status.ullAvailPhys / (1024ull * 1024ull));
    }

    RE::BSExtraData* GetExtraDataSafe(RE::ExtraDataList* list, RE::ExtraDataType type)
    {
        if (!list) {
            return nullptr;
        }
        using func_t = RE::BSExtraData* (*)(RE::ExtraDataList*, std::uint8_t);
        static REL::Relocation<func_t> fn{ REL::ID(IDs::ExtraDataListGetByType) };
        return fn(list, static_cast<std::uint8_t>(type));
    }

    InteriorCellKind ClassifyInteriorCell(const RE::TESObjectCELL* cell) noexcept
    {
        if (!cell) {
            return InteriorCellKind::kUnknown;
        }
        const auto addr = reinterpret_cast<std::uintptr_t>(cell);
        if (!ProbeReadable(addr + 0x48u, 0x18u)) {
            return InteriorCellKind::kUnknown;
        }

        std::uint32_t  flags = 0u;
        std::uintptr_t interiorData = 0u;
        std::memcpy(&flags, reinterpret_cast<const void*>(addr + 0x48u), sizeof(flags));
        std::memcpy(&interiorData, reinterpret_cast<const void*>(addr + 0x58u), sizeof(interiorData));

        bool         hasInteriorData = false;
        std::uint8_t subtype = 0u;
        if (interiorData != 0u) {
            if (!ProbeReadable(interiorData + 0x68u, sizeof(subtype))) {
                return InteriorCellKind::kUnknown;
            }
            hasInteriorData = true;
            std::memcpy(&subtype, reinterpret_cast<const void*>(interiorData + 0x68u), sizeof(subtype));
        }
        return ClassifyCellFlagsAndSubtype(flags, hasInteriorData, subtype);
    }

    void ComputeExteriorGridCoords(
        RE::TESWorldSpace*  ws,
        const RE::NiPoint3& pos,
        std::int32_t&       outGx,
        std::int32_t&       outGy) noexcept
    {
        outGx = static_cast<std::int32_t>(std::floor(pos.x * 0.01f));
        outGy = static_cast<std::int32_t>(std::floor(pos.y * 0.01f));
        const auto wsAddr = reinterpret_cast<std::uintptr_t>(ws);
        if (ws && ProbeReadable(wsAddr + 0xF0u, 0xAu)) {
            std::uint8_t wsFlags = 0u;
            std::memcpy(&wsFlags, reinterpret_cast<const void*>(wsAddr + 0xF0u), 1u);
            if ((wsFlags & 0x40u) != 0u) {
                std::int16_t fixedX = 0;
                std::int16_t fixedY = 0;
                std::memcpy(&fixedX, reinterpret_cast<const void*>(wsAddr + 0xF6u), 2u);
                std::memcpy(&fixedY, reinterpret_cast<const void*>(wsAddr + 0xF8u), 2u);
                outGx = fixedX;
                outGy = fixedY;
            }
        }
    }

    std::uint8_t ReadCellStateByteSafe(const RE::TESObjectCELL* cell) noexcept
    {
        if (!cell) {
            return 0u;
        }
        const auto addr = reinterpret_cast<std::uintptr_t>(cell) + 0x4Fu;
        if (!ProbeReadable(addr, sizeof(std::uint8_t))) {
            return 0u;
        }
        std::uint8_t st = 0u;
        std::memcpy(&st, reinterpret_cast<const void*>(addr), sizeof(st));
        return st;
    }

    std::vector<RE::TESObjectCELL*> CollectAttachedGridCells(RE::TESWorldSpace* ws)
    {
        std::vector<RE::TESObjectCELL*> cells;
        const auto* const               tes = RE::TES::GetSingleton();
        if (!tes || !ws || tes->worldSpace != ws) {
            return cells;
        }
        const RE::BSAutoReadLock locker{ tes->gridLock };
        if (!tes->gridCells || tes->gridCellCount > 1024u) {
            return cells;
        }
        for (const auto* entry : std::span{ tes->gridCells, tes->gridCellCount }) {
            if (!entry || !ProbeReadable(reinterpret_cast<std::uintptr_t>(entry), sizeof(RE::TES::GridCellEntry)) ||
                (((entry->state & 0x70000000u) + 0xD0000000u) & 0xEFFFFFFFu) != 0u) {
                continue;
            }
            auto* const cell = entry->cell;
            if (cell && ProbeReadable(reinterpret_cast<std::uintptr_t>(cell), sizeof(RE::TESObjectCELL)) &&
                !cell->IsInterior() && cell->cellWorldspace == ws && ReadCellStateByteSafe(cell) == 0x0Au) {
                cells.push_back(cell);
            }
        }
        return cells;
    }

    bool IsCellFullyLoaded(const RE::TESObjectCELL* cell) noexcept
    {
        if (ReadCellStateByteSafe(cell) != 0x0Au) {
            return false;
        }
        // Read as SwitchInteriorCell+0x0AA4 and SwitchExteriorGrid+0x058D do: LoadedData +0x160 counts loads and +0x164
        // models, and a cell without LoadedData has nothing left to load.
        std::uintptr_t loadedData = 0u;
        std::memcpy(&loadedData, reinterpret_cast<const std::uint8_t*>(cell) + 0x120u, sizeof(loadedData));
        if (loadedData == 0u) {
            return true;
        }
        std::array<std::int32_t, 2> pending{};
        if (!ProbeReadable(loadedData + 0x160u, sizeof(pending))) {
            return false;
        }
        std::memcpy(pending.data(), reinterpret_cast<const void*>(loadedData + 0x160u), sizeof(pending));
        return pending[0] <= 0 && pending[1] <= 0;
    }

    bool AreCellsAroundFullyLoaded(RE::TESWorldSpace* ws, const RE::NiPoint3& pos)
    {
        constexpr float kRadius = 50.0f;
        std::int32_t    minX = 0, minY = 0, maxX = 0, maxY = 0;
        ComputeExteriorGridCoords(ws, { pos.x - kRadius, pos.y - kRadius, pos.z }, minX, minY);
        ComputeExteriorGridCoords(ws, { pos.x + kRadius, pos.y + kRadius, pos.z }, maxX, maxY);
        const auto loaded = std::ranges::count_if(CollectAttachedGridCells(ws), [&](const auto* cell) {
            const auto* const at = cell->cellData.exterior;
            return at && at->cellX >= minX && at->cellX <= maxX && at->cellY >= minY && at->cellY <= maxY && IsCellFullyLoaded(cell);
        });
        return loaded == (maxX - minX + 1) * (maxY - minY + 1);
    }

    RE::Setting* FindNavMeshWaitSetting() noexcept
    {
        auto* const setting = RE::GetINISetting("bEnableNavMeshGenerationWait:NavMeshGen");
        return setting && setting->Is<bool>() ? setting : nullptr;
    }

    RE::Setting* FindPapyrusPostLoadUpdateSetting() noexcept
    {
        auto* setting = RE::GetINISetting("fPostLoadUpdateTimeMS:Papyrus");
        if (!setting || !setting->Is<float>()) {
            return nullptr;
        }
        const float value = setting->GetFloat();
        if (!(value >= 0.0f && value <= 60000.0f)) {
            return nullptr;
        }
        return setting;
    }

    std::uint8_t ReadGlobalSkipLoadingScreen() noexcept
    {
        static REL::Relocation<std::uint8_t*> flag{ REL::ID(IDs::GlobalSkipLoadingScreen) };
        return flag ? *flag : 0u;
    }

    void WriteGlobalSkipLoadingScreen(std::uint8_t value) noexcept
    {
        static REL::Relocation<std::uint8_t*> flag{ REL::ID(IDs::GlobalSkipLoadingScreen) };
        if (flag) {
            *flag = value;
        }
    }

    std::uint8_t ReadGlobalLoadingScreenActive() noexcept
    {
        static REL::Relocation<std::uint8_t*> flag{ REL::ID(IDs::GlobalLoadingScreenActive) };
        return flag ? *flag : 0u;
    }

    void WriteGlobalLoadingScreenActive(std::uint8_t value) noexcept
    {
        static REL::Relocation<std::uint8_t*> flag{ REL::ID(IDs::GlobalLoadingScreenActive) };
        if (flag) {
            *flag = value;
        }
    }

    std::uint8_t ReadGlobalLoadingMenuSpinnerOnly() noexcept
    {
        static REL::Relocation<std::uint8_t*> flag{ REL::ID(IDs::GlobalLoadingMenuSpinnerOnly) };
        return flag ? *flag : 0u;
    }

    void WriteGlobalLoadingMenuSpinnerOnly(std::uint8_t value) noexcept
    {
        static REL::Relocation<std::uint8_t*> flag{ REL::ID(IDs::GlobalLoadingMenuSpinnerOnly) };
        if (flag) {
            *flag = value;
        }
    }

    std::uint8_t ReadGlobalAllowDeferredHavokAdd() noexcept
    {
        static REL::Relocation<std::uint8_t*> flag{ REL::ID(IDs::GlobalAllowDeferredHavokAdd) };
        return flag ? *flag : 1u;
    }

    void WriteGlobalAllowDeferredHavokAdd(std::uint8_t value) noexcept
    {
        static REL::Relocation<std::uint8_t*> flag{ REL::ID(IDs::GlobalAllowDeferredHavokAdd) };
        if (flag) {
            *flag = value;
        }
    }

    bool ClearPlayerPendingTravelAutosaveBit(RE::PlayerCharacter* player) noexcept
    {
        if (!player) {
            return false;
        }
        const auto flagAddr = reinterpret_cast<std::uintptr_t>(player) + 0x112Cu;
        if (!ProbeReadable(flagAddr, sizeof(std::uint8_t))) {
            return false;
        }
        auto* const flagPtr = reinterpret_cast<std::uint8_t*>(flagAddr);
        if ((*flagPtr & 0x02u) == 0u) {
            return false;
        }
        *flagPtr = static_cast<std::uint8_t>(*flagPtr & ~0x02u);
        return true;
    }

    bool IsSaveLoadManagerAutosavePending() noexcept
    {
        const std::uintptr_t mgr = ResolveSaveLoadManager();
        if (mgr == 0u) {
            return false;
        }
        std::uint32_t queuedTasks = 0u;
        std::memcpy(&queuedTasks, reinterpret_cast<const void*>(mgr + 0x50u), sizeof(queuedTasks));
        return (queuedTasks & 0x01u) != 0u;
    }

    bool ClearSaveLoadManagerPendingAutosave() noexcept
    {
        const std::uintptr_t mgr = ResolveSaveLoadManager();
        if (mgr == 0u) {
            return false;
        }
        auto* const queuedTasks = reinterpret_cast<std::uint32_t*>(mgr + 0x50u);
        if ((*queuedTasks & 0x01u) == 0u) {
            return false;
        }
        *queuedTasks = (*queuedTasks & ~0x01u);
        return true;
    }

    bool QueueSaveLoadManagerAutosave(std::uint32_t delayFrames) noexcept
    {
        const std::uintptr_t mgr = ResolveSaveLoadManager();
        if (mgr == 0u) {
            return false;
        }
        auto* const queuedTasks = reinterpret_cast<std::uint32_t*>(mgr + 0x50u);
        auto* const delayPtr = reinterpret_cast<std::uint32_t*>(mgr + 0x54u);
        if (*delayPtr < delayFrames) {
            *delayPtr = delayFrames;
        }
        *queuedTasks |= 0x01u;
        return true;
    }

    bool IsPlayerInCombat(const RE::PlayerCharacter* player) noexcept
    {
        if (!player) {
            return false;
        }
        const auto combatAddr = reinterpret_cast<std::uintptr_t>(player) + 0x112Bu;
        if (!ProbeReadable(combatAddr, sizeof(std::uint8_t))) {
            return false;
        }
        std::uint8_t flag = 0u;
        std::memcpy(&flag, reinterpret_cast<const void*>(combatAddr), sizeof(flag));
        return (flag & 0x01u) != 0u;
    }

    bool IsPlayerInDialogue() noexcept
    {
        if (const auto* ui = RE::UI::GetSingleton(); ui && ui->IsMenuOpen("DialogueMenu")) {
            return true;
        }
        static REL::Relocation<std::uintptr_t*> mtmPtr{ REL::ID(IDs::MenuTopicManagerPtr) };
        const std::uintptr_t                    mtm = mtmPtr ? *mtmPtr : 0u;
        if (mtm != 0u && ProbeReadable(mtm + 0xF8u, sizeof(std::uint8_t))) {
            std::uint8_t active = 0u;
            std::memcpy(&active, reinterpret_cast<const void*>(mtm + 0xF8u), sizeof(active));
            if (active != 0u) {
                return true;
            }
        }
        return false;
    }

    std::uint32_t GetMainWorldSceneId() noexcept
    {
        static REL::Relocation<std::uintptr_t*> mainGlobalsPtr{ REL::ID(IDs::RenderState_MainGlobals) };
        const std::uintptr_t                    base = mainGlobalsPtr ? *mainGlobalsPtr : 0u;
        if (base == 0u || !ProbeReadable(base + 0x3D0u, 0x118u)) {
            return 0xFFFFFFu;
        }
        std::uint8_t alt = 0u;
        std::memcpy(&alt, reinterpret_cast<const void*>(base + 0x4E0u), sizeof(alt));
        std::uint32_t handle = 0xFFFFFFu;
        std::memcpy(&handle, reinterpret_cast<const void*>(base + (alt ? 0x3D4u : 0x3D0u)), sizeof(handle));
        return handle & 0xFFFFFFu;
    }

    void RestartExposure() noexcept
    {
        static REL::Relocation<std::uint8_t*> instantEyeAdaptFlag{ REL::ID(IDs::GlobalInstantEyeAdaptReset) };
        *instantEyeAdaptFlag = 1u;
    }

    void SnapFadeNodes() noexcept
    {
        static REL::Relocation<void (*)()> snapFadeNodes{ REL::ID(IDs::SnapCellFadeNodes) };
        snapFadeNodes();
    }

    void RunMinimalExteriorFinalizer() noexcept
    {
        // 1. Clear BGSLODManager loading-mode throttle flag (EndLoadingScreen+0x0360)
        {
            static REL::Relocation<std::uintptr_t*> lodMgrPtr{ REL::ID(IDs::BGSLODManagerPtr) };
            const std::uintptr_t                    lodMgr = lodMgrPtr ? *lodMgrPtr : 0u;
            if (lodMgr != 0u && ProbeReadable(lodMgr + 0xE9u, sizeof(std::uint8_t))) {
                *reinterpret_cast<std::uint8_t*>(lodMgr + 0xE9u) = 0u;
            }
        }

        // 2. Kick BGSPlanetManager render-thread surface/atmosphere commit (EndLoadingScreen+0x0341..+0x034F)
        {
            static REL::Relocation<std::uintptr_t*> planetMgrPtr{ REL::ID(IDs::BGSPlanetManagerPtr) };
            const std::uintptr_t                    planetMgr = planetMgrPtr ? *planetMgrPtr : 0u;
            if (planetMgr != 0u && ProbeReadable(planetMgr + 0x168u, sizeof(std::uintptr_t))) {
                const std::uintptr_t planetSub = *reinterpret_cast<const std::uintptr_t*>(planetMgr + 0x168u);
                if (planetSub != 0u &&
                    ProbeReadable(planetSub + 0x30u, sizeof(std::uintptr_t)) &&
                    ProbeReadable(planetSub + 0xA8u, sizeof(std::uint8_t))) {
                    const std::uintptr_t renderTarget30 = *reinterpret_cast<const std::uintptr_t*>(planetSub + 0x30u);
                    *reinterpret_cast<std::uint8_t*>(planetSub + 0xA8u) = 1u;
                    if (renderTarget30 != 0u) {
                        using queueCommit_t = void* (*)(void*);
                        static REL::Relocation<queueCommit_t> queueCommitFn{ REL::ID(IDs::EndLoadingScreen_QueueRenderCommit) };
                        (void)queueCommitFn(reinterpret_cast<void*>(planetSub));
                    }
                }
            }
        }

        // 3. Snap exterior fade nodes to full opacity (EndLoadingScreen+0x0354)
        SnapFadeNodes();

        // 4. Restore deferred Havok adds (EndLoadingScreen+0x0751)
        WriteGlobalAllowDeferredHavokAdd(1u);

        // 5. Ensure loading-screen active bit is cleared (EndLoadingScreen+0x0758)
        WriteGlobalLoadingScreenActive(0u);
    }

    float GetActorPitch(RE::Actor* actor) noexcept
    {
        if (!actor) {
            return 0.0f;
        }
        using getPitch_t = float (*)(RE::Actor*);
        static REL::Relocation<getPitch_t> getPitchFn{ REL::ID(IDs::Actor_GetPitch) };
        const float                        pitch = getPitchFn(actor);
        return std::isfinite(pitch) ? pitch : 0.0f;
    }

    ThirdPersonCameraSnapshot CaptureThirdPersonCameraSnapshot(RE::PlayerCharacter* player) noexcept
    {
        ThirdPersonCameraSnapshot snap{};
        snap.lookPitch = GetActorPitch(player);
        const std::uintptr_t state = ResolveActiveThirdPersonState();
        if (state == 0u) {
            return snap;
        }
        std::memcpy(&snap.currentYaw, reinterpret_cast<const void*>(state + 0x230u), sizeof(snap.currentYaw));
        std::memcpy(&snap.targetYaw, reinterpret_cast<const void*>(state + 0x22Cu), sizeof(snap.targetYaw));
        std::memcpy(&snap.freeRotX, reinterpret_cast<const void*>(state + 0x1E4u), sizeof(snap.freeRotX));
        std::memcpy(&snap.freeRotY, reinterpret_cast<const void*>(state + 0x1E8u), sizeof(snap.freeRotY));
        std::memcpy(&snap.collisionDistFrac, reinterpret_cast<const void*>(state + 0x250u), sizeof(snap.collisionDistFrac));
        std::memcpy(&snap.freeRotEnabled, reinterpret_cast<const void*>(state + 0x288u), sizeof(snap.freeRotEnabled));
        std::memcpy(&snap.holsteredAbsYaw, reinterpret_cast<const void*>(state + 0x28Fu), sizeof(snap.holsteredAbsYaw));
        std::memcpy(&snap.prevCamWorldPos, reinterpret_cast<const void*>(state + 0x190u), sizeof(Vec3));
        std::memcpy(&snap.uncollidedCamWorldPos, reinterpret_cast<const void*>(state + 0x19Cu), sizeof(Vec3));
        std::memcpy(&snap.pushOffCurrent, reinterpret_cast<const void*>(state + 0x1CCu), sizeof(Vec3));
        std::memcpy(&snap.pushOffTarget, reinterpret_cast<const void*>(state + 0x1D8u), sizeof(Vec3));

        if (!std::isfinite(snap.currentYaw) || !std::isfinite(snap.targetYaw) || !std::isfinite(snap.collisionDistFrac)) {
            ThirdPersonCameraSnapshot fallback{};
            fallback.lookPitch = snap.lookPitch;
            return fallback;
        }
        if (!std::isfinite(snap.freeRotX)) {
            snap.freeRotX = 0.0f;
        }
        if (!std::isfinite(snap.freeRotY)) {
            snap.freeRotY = 0.0f;
        }
        auto isFiniteV3 = [](Vec3 v) noexcept {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
        };
        if (isFiniteV3(snap.prevCamWorldPos) && isFiniteV3(snap.uncollidedCamWorldPos) &&
            isFiniteV3(snap.pushOffCurrent) && isFiniteV3(snap.pushOffTarget)) {
            snap.hasWorldVectors = true;
        } else {
            snap.prevCamWorldPos = {};
            snap.uncollidedCamWorldPos = {};
            snap.pushOffCurrent = {};
            snap.pushOffTarget = {};
        }
        snap.collisionDistFrac = std::clamp(snap.collisionDistFrac, 0.0f, 1.0f);
        snap.valid = true;
        return snap;
    }

    bool SyncThirdPersonCameraForSeamlessArrival(
        RE::PlayerCharacter*             player,
        const ThirdPersonCameraSnapshot* continuousSnap,
        float                            deltaYawRad,
        const DoorwayFrame*              frame) noexcept
    {
        if (!player) {
            return false;
        }
        const auto playerAddr = reinterpret_cast<std::uintptr_t>(player);
        if (!ProbeReadable(playerAddr + 0x88u, sizeof(float)) || !ProbeReadable(playerAddr + 0xE2Cu, sizeof(float))) {
            return false;
        }

        std::uintptr_t       cam = 0u;
        const std::uintptr_t state = ResolveActiveThirdPersonState(&cam);
        if (state == 0u || cam == 0u) {
            return false;
        }

        const bool useContinuous = (continuousSnap != nullptr && continuousSnap->valid && std::isfinite(deltaYawRad));
        if (!useContinuous) {
            static REL::Relocation<std::uintptr_t*> ctrlPtr{ REL::ID(IDs::PlayerControlsPtr) };
            static REL::Relocation<const float*>    switchDelayPtr{ REL::ID(IDs::Camera1st3rdSwitchDelay) };
            const std::uintptr_t                    ctrl = ctrlPtr ? *ctrlPtr : 0u;
            if (ctrl != 0u && switchDelayPtr && ProbeReadable(ctrl + 0xACu, 8u)) {
                std::uint8_t held = 0u;
                float        holdTime = 0.0f;
                std::memcpy(&held, reinterpret_cast<const void*>(ctrl + 0xB2u), sizeof(held));
                std::memcpy(&holdTime, reinterpret_cast<const void*>(ctrl + 0xACu), sizeof(holdTime));
                if (held != 0u && holdTime > *switchDelayPtr) {
                    return false;
                }
            }
        }

        float newYaw = 0.0f;
        if (useContinuous) {
            newYaw = WrapAngle2Pi(continuousSnap->currentYaw + deltaYawRad);
        } else {
            float rotZ = 0.0f;
            float headingOffset = 0.0f;
            std::memcpy(&rotZ, reinterpret_cast<const void*>(playerAddr + 0x88u), sizeof(rotZ));
            std::memcpy(&headingOffset, reinterpret_cast<const void*>(playerAddr + 0xE2Cu), sizeof(headingOffset));
            newYaw = WrapAngle2Pi(headingOffset + rotZ);
        }
        if (!std::isfinite(newYaw)) {
            return false;
        }

        if (useContinuous) {
            const std::int32_t zeroCount = 0;
            std::memcpy(reinterpret_cast<void*>(state + 0x284u), &zeroCount, sizeof(zeroCount));
            const float zeroRamp = 0.0f;
            std::memcpy(reinterpret_cast<void*>(state + 0x250u), &continuousSnap->collisionDistFrac, sizeof(float));
            std::memcpy(reinterpret_cast<void*>(state + 0x254u), &zeroRamp, sizeof(zeroRamp));

            if (frame && frame->valid && continuousSnap->hasWorldVectors) {
                const auto prevB = TransformPointAcrossDoorway(*frame, continuousSnap->prevCamWorldPos);
                const auto uncolB = TransformPointAcrossDoorway(*frame, continuousSnap->uncollidedCamWorldPos);
                if (prevB.valid && uncolB.valid) {
                    std::memcpy(reinterpret_cast<void*>(state + 0x190u), &prevB.posB, sizeof(Vec3));
                    std::memcpy(reinterpret_cast<void*>(state + 0x19Cu), &uncolB.posB, sizeof(Vec3));
                }
                if (std::fabs(deltaYawRad) > 1e-4f) {
                    const float c = std::cos(deltaYawRad);
                    const float s = std::sin(deltaYawRad);
                    const Vec3  rotPushCur{
                        continuousSnap->pushOffCurrent.x * c + continuousSnap->pushOffCurrent.y * s,
                        -continuousSnap->pushOffCurrent.x * s + continuousSnap->pushOffCurrent.y * c,
                        continuousSnap->pushOffCurrent.z
                    };
                    const Vec3 rotPushTgt{
                        continuousSnap->pushOffTarget.x * c + continuousSnap->pushOffTarget.y * s,
                        -continuousSnap->pushOffTarget.x * s + continuousSnap->pushOffTarget.y * c,
                        continuousSnap->pushOffTarget.z
                    };
                    std::memcpy(reinterpret_cast<void*>(state + 0x1CCu), &rotPushCur, sizeof(Vec3));
                    std::memcpy(reinterpret_cast<void*>(state + 0x1D8u), &rotPushTgt, sizeof(Vec3));
                }
            }

            const std::uint8_t oneShotReset = 1u;
            std::memcpy(reinterpret_cast<void*>(state + 0x292u), &oneShotReset, sizeof(oneShotReset));

            if (std::fabs(deltaYawRad) > 1e-4f) {
                const float newTargetYaw = WrapAngle2Pi(continuousSnap->targetYaw + deltaYawRad);
                std::memcpy(reinterpret_cast<void*>(state + 0x230u), &newYaw, sizeof(newYaw));
                std::memcpy(reinterpret_cast<void*>(state + 0x22Cu), &newTargetYaw, sizeof(newTargetYaw));
                if (continuousSnap->freeRotEnabled != 0u && continuousSnap->holsteredAbsYaw != 0u) {
                    const float rotFreeX = WrapAngle2Pi(continuousSnap->freeRotX + deltaYawRad);
                    std::memcpy(reinterpret_cast<void*>(state + 0x1E4u), &rotFreeX, sizeof(rotFreeX));
                }
            }
        } else {
            std::memcpy(reinterpret_cast<void*>(state + 0x230u), &newYaw, sizeof(newYaw));
            std::memcpy(reinterpret_cast<void*>(state + 0x22Cu), &newYaw, sizeof(newYaw));
            const std::uint8_t oneShotReset = 1u;
            std::memcpy(reinterpret_cast<void*>(state + 0x292u), &oneShotReset, sizeof(oneShotReset));

            std::uint8_t freeRotEnabled = 0u;
            std::memcpy(&freeRotEnabled, reinterpret_cast<const void*>(state + 0x288u), sizeof(freeRotEnabled));
            if (freeRotEnabled != 0u) {
                std::uint8_t holsteredAbsYaw = 0u;
                std::memcpy(&holsteredAbsYaw, reinterpret_cast<const void*>(state + 0x28Fu), sizeof(holsteredAbsYaw));
                const float freeRotX = (holsteredAbsYaw != 0u) ? newYaw : 0.0f;
                std::memcpy(reinterpret_cast<void*>(state + 0x1E4u), &freeRotX, sizeof(freeRotX));
            }
        }

        using resetRigidBody_t = void (*)(std::uintptr_t);
        static REL::Relocation<resetRigidBody_t> resetRigidBody{ REL::ID(IDs::PlayerCameraResetRigidBody) };
        resetRigidBody(cam);
        return true;
    }

    bool RestoreThirdPersonCameraYawAfterMoveInt(
        const ThirdPersonCameraSnapshot& snap,
        float                            deltaYawRad) noexcept
    {
        if (!snap.valid || !std::isfinite(deltaYawRad)) {
            return false;
        }
        const std::uintptr_t state = ResolveActiveThirdPersonState();
        if (state == 0u) {
            return false;
        }
        const float restoredCurrentYaw = WrapAngle2Pi(snap.currentYaw + deltaYawRad);
        if (!std::isfinite(restoredCurrentYaw)) {
            return false;
        }
        std::memcpy(reinterpret_cast<void*>(state + 0x230u), &restoredCurrentYaw, sizeof(restoredCurrentYaw));
        if (std::fabs(deltaYawRad) > 1e-4f) {
            const float restoredTargetYaw = WrapAngle2Pi(snap.targetYaw + deltaYawRad);
            if (std::isfinite(restoredTargetYaw)) {
                std::memcpy(reinterpret_cast<void*>(state + 0x22Cu), &restoredTargetYaw, sizeof(restoredTargetYaw));
            }
        }
        return true;
    }

    bool VerifyCreationRendererEmptyFramePump() noexcept
    {
        g_emptyFramePumpVerified.store(false, std::memory_order_release);

        const auto     flushCallsite = REL::ID(IDs::CreationRendererFlushEmptyFrame).address() +
                                       static_cast<std::uintptr_t>(Offsets::kFlushEmptyFrameSubmitCall);
        const auto     expectedSubmit = REL::ID(IDs::CreationRendererSubmitFrame).address();
        std::uintptr_t actualSubmit = 0u;
        if (!VerifyCallRel32(flushCallsite, expectedSubmit, actualSubmit)) {
            REX::ERROR("[Hook] Verification FAILED for FlushEmptyFrame->SubmitFrame at RVA 0x{:X}: expected RVA 0x{:X}, got RVA 0x{:X}",
                ToRva(flushCallsite), ToRva(expectedSubmit), ToRva(actualSubmit));
            return false;
        }

        const auto     noopVtable = REL::ID(IDs::CreationRendererNoopCallbackVtable).address();
        const auto     expectedDtor = REL::ID(IDs::CreationRendererNoopCallbackDtor).address();
        const auto     expectedInvoke = REL::ID(IDs::CreationRendererNoopCallbackInvoke).address();
        std::uintptr_t actualFn = 0u;
        if (!VerifyVtableSlot(noopVtable, 0u, expectedDtor, actualFn) ||
            !VerifyVtableSlot(noopVtable, 2u, expectedInvoke, actualFn) ||
            !VerifyVtableSlot(noopVtable, 3u, expectedInvoke, actualFn)) {
            REX::ERROR("[Hook] Verification FAILED for NoopWaitCallback vtable slots");
            return false;
        }

        static constexpr std::uint8_t kMovRaxRip[3] = { 0x48, 0x8B, 0x05 };
        static constexpr std::uint8_t kMovRbxRip[3] = { 0x48, 0x8B, 0x1D };
        if (!VerifyRipTarget("SubmitFrame->FrameSyncPtr", IDs::CreationRendererSubmitFrame,
                Offsets::kSubmitFrameSyncPtrLoad, kMovRaxRip, sizeof(kMovRaxRip), IDs::CreationRendererFrameSyncPtr) ||
            !VerifyRipTarget("SubmitFrame->RendererPtr", IDs::CreationRendererSubmitFrame,
                Offsets::kSubmitFrameRendererPtrLoad, kMovRbxRip, sizeof(kMovRbxRip), IDs::CreationRendererPtr)) {
            return false;
        }

        g_emptyFramePumpVerified.store(true, std::memory_order_release);
        REX::INFO("[Hook] Verified CreationRenderer empty-frame pump (SubmitFrame RVA 0x{:X})", ToRva(expectedSubmit));
        return true;
    }

    bool IsSyncStreamingFlushWaiting() noexcept
    {
        static REL::Relocation<std::uintptr_t*> globalA{ REL::ID(IDs::PendingLoaderGlobalA) };
        const std::uintptr_t                    mgrA = *globalA;
        if (mgrA == 0u || !ProbeReadable(mgrA + 0x54Cu, sizeof(std::uint32_t))) {
            return false;
        }
        std::uint32_t flushState = 6u;
        std::memcpy(&flushState, reinterpret_cast<const void*>(mgrA + 0x54Cu), sizeof(flushState));
        return flushState < 6u;
    }

    bool PumpCreationRendererEmptyFrame() noexcept
    {
        if (!g_emptyFramePumpVerified.load(std::memory_order_acquire)) {
            return false;
        }

        static REL::Relocation<std::uintptr_t*> frameSyncHolderPtr{ REL::ID(IDs::CreationRendererFrameSyncPtr) };
        static REL::Relocation<std::uintptr_t*> rendererPtr{ REL::ID(IDs::CreationRendererPtr) };

        const std::uintptr_t syncHolder = *frameSyncHolderPtr;
        if (syncHolder == 0u || !ProbeReadable(syncHolder, sizeof(std::uintptr_t))) {
            return false;
        }
        std::uintptr_t syncObj = 0u;
        std::memcpy(&syncObj, reinterpret_cast<const void*>(syncHolder), sizeof(syncObj));
        if (syncObj == 0u || !ProbeReadable(syncObj, sizeof(std::uintptr_t))) {
            return false;
        }

        const std::uintptr_t renderer = *rendererPtr;
        if (renderer == 0u || !ProbeReadable(renderer + 0x30u, sizeof(std::uintptr_t))) {
            return false;
        }

        EmptyRenderFrameData    frame{};
        constexpr std::uint32_t kZero = 0u;
        constexpr std::uint32_t kInlineEmptyCap = 0x80000000u;
        std::memcpy(frame.data + 0x000u, &kZero, sizeof(kZero));
        std::memcpy(frame.data + 0x008u, &kInlineEmptyCap, sizeof(kInlineEmptyCap));
        std::memcpy(frame.data + 0x210u, &kZero, sizeof(kZero));
        std::memcpy(frame.data + 0x218u, &kInlineEmptyCap, sizeof(kInlineEmptyCap));

        NoopWaitCallback cb{};
        cb.vtable = REL::ID(IDs::CreationRendererNoopCallbackVtable).address();
        cb.self = &cb;

        using submitFrame_t = void (*)(void*, void*);
        static REL::Relocation<submitFrame_t> submitFrameFn{ REL::ID(IDs::CreationRendererSubmitFrame) };
        submitFrameFn(frame.data, &cb);

        if (cb.self != nullptr) {
            using dtor_t = void* (*)(void*, bool);
            if (cb.self == &cb) {
                static REL::Relocation<dtor_t> noopDtor{ REL::ID(IDs::CreationRendererNoopCallbackDtor) };
                noopDtor(cb.self, false);
            } else {
                std::uintptr_t vtbl = 0u;
                std::memcpy(&vtbl, cb.self, sizeof(vtbl));
                if (vtbl != 0u && ProbeReadable(vtbl, sizeof(std::uintptr_t))) {
                    dtor_t dtorFn = nullptr;
                    std::memcpy(&dtorFn, reinterpret_cast<const void*>(vtbl), sizeof(dtorFn));
                    if (dtorFn) {
                        dtorFn(cb.self, true);
                    }
                }
            }
        }
        return true;
    }
}
