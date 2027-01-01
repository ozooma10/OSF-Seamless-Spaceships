// Private Steam 1.16.244 airlock visual continuity prototype.
// Keeps the pinned EV4 control RoomObserver.dll untouched while testing:
//   1. Non-destructive isolation of foreign host LIGHs and OBB-overlapping host
//      BSReflectionProbes and BSDiffuseProbes in mounted airlock passages
//      (zero TESForm / save mutation; reversible runtime edits).
//   2. Preserving the chamber's fixed-EV4 IMGS across MovePlayerToInteriorCell exits and the
//      subsequent GalaxyCell ImageSpaceManager::Update frames until the endpoint volume takes over.
//   3. Snapping SceneDB HDR exposure adaptation on airlock volume entry and copying live
//      PreExposure across scenes synchronously on handoffs so Frame 0 never starts cold.
//   4. Eliminating Frame-0 prb=0 reflection dropouts: preserving warm probe captureCount across
//      handoffs (suppressing ProbeSettings forceResetFrame) and supplying Cell_ShipInteriorCube.dds
//      as the shared Global IBL fallback while mounted so first-visit Frame 0 never flashes black.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <numbers>
#include <optional>
#include <unordered_map>
#include <vector>

namespace
{
    using Queue = RE::BSService::TaskQueue;
    using GetProbeNodeFn = RE::NiAVObject* (*)(RE::TESObjectREFR*);

    // Verified Steam 1.16.244.0 / Address Library v21 bindings (see OSF RE rendering.doorway_portals):
    //   - ID 102642 + 0x1F75: call TESObjectCELL::GetImageSpace(newCell) (0xAEEDA0) -> [ImageSpaceManager+8].
    //   - ID 102642 + 0x1F88: call TESCell_GetEnvData(newCell) (0xAEEE40, ID 62677) -> SetBaseImageSpace (+0x40).
    //   - ID 62677 + 0x60: call 0xAEED00 inside TESCell_GetEnvData (queried for GalaxyCell 00018343 on exit).
    //   - ID 63500 (0xB5A960): GetReflectionProbeNode(TESObjectREFR*) -> NiAVObject* (vtable 0x4D71870).
    //   - ID 63503 (0xB5AD30): GetDiffuseProbeNode(TESObjectREFR*) -> NiAVObject* (same vtable 0x4D71870).
    //   - ID 69262 (0xD65660): Sky_UpdateGIFallbackCubemap; +0x0A1 (interior), +0x2E3 (exterior/space),
    //     +0x5F2 (empty fallback) intern the Global IBL cubemap path into SceneNodeDB+0x138.
    //   - ID 140411 + 0x1F72 (0x2921A02): call PrepareReflectionProbe(sub30, cam, settings, view) inside
    //     SceneSetupRenderPass_Prepare; view+0x24 is view->scene and settings+0x18 is forceResetFrame
    //     (0xFFFFFFFF disables the 0x29BA1C1 captureCount=0 wipe on already-warm cubemaps).
    //   - ID 837401 (0x5975168): SceneDB; +0x08 generations, +0xDC capacity;
    //     +0xF8 PreExposure column (+0x40 indexToSlot, +0x3C8 dense rows, stride 0x20, +0x00 float* pPreExposure;
    //       verified at 0x29212E5..0x2921328 and GPU readback xchg at 0x299C3A9..0x299C3E5);
    //     +0x130 -> +0x38 -> +0x08 array of 24-byte HDR adaptation entries (+0x00 GPU buffer ptr,
    //       +0x10 uint8_t bInitHistory; verified at 0x2986801..0x2987002, self-cleared after snap).
    //   - ExtraLight (ExtraDataType::kLight = 0x27) + 0x18: BSLight* (NiAVObject*, verified at 0x0F9B0B6);
    //     +0x198 fade, +0x19C baseIntensity, +0x1A0 altIntensity, +0x367 dirty byte.
    //   - BSReflectionProbe / BSDiffuseProbe +0x194: NiPoint3 halfExtents (verified at 0x2482624 / 0x2483011).
    //   - NiAVObject::UpdateWorldData(nullptr) (vtable +0x278) commits LightDB / ProbeDB immediately;
    //     NiAVObject::flags bit 45 (1ULL << 45, verified at 0x2BD50C7) skips parent*local multiply when set.
    constexpr std::uint64_t kMovePlayerToInteriorCellId = 102642;
    constexpr std::ptrdiff_t kMovePlayerCellImageSpaceCallOffset = 0x1F75;
    constexpr std::ptrdiff_t kMovePlayerCellEnvCallOffset = 0x1F88;
    constexpr std::uint64_t kCellEnvDataId = 62677;
    constexpr std::ptrdiff_t kCellImageSpaceCallOffset = 0x60;
    constexpr std::uint64_t kGetReflectionProbeNodeId = 63500;
    constexpr std::uint64_t kGetDiffuseProbeNodeId = 63503;
    constexpr std::uint64_t kSkyUpdateFallbackCubemapId = 69262;
    constexpr std::ptrdiff_t kSkyCubemapInteriorCallOffset = 0x0A1;
    constexpr std::ptrdiff_t kSkyCubemapExteriorCallOffset = 0x2E3;
    constexpr std::ptrdiff_t kSkyCubemapDefaultCallOffset = 0x5F2;
    constexpr std::uint64_t kSceneSetupPrepareId = 140411;
    constexpr std::ptrdiff_t kPrepareReflectionProbeCallOffset = 0x1F72;
    constexpr std::uint64_t kSceneDbId = 837401;

    constexpr RE::TESFormID kPostEffectVolumeBaseId = 0x43u;
    constexpr std::uint32_t kHandleIndexMask = 0x00FFFFFFu;
    constexpr std::uint32_t kInvalidHandle = 0x00FFFFFFu;
    constexpr std::uint32_t kNoProbeResetFrame = 0xFFFFFFFFu;

    constexpr std::ptrdiff_t kExtraLightPtrOffset = 0x18;
    constexpr std::ptrdiff_t kBsLightFadeOffset = 0x198;
    constexpr std::ptrdiff_t kBsLightBaseIntensityOffset = 0x19C;
    constexpr std::ptrdiff_t kBsLightAltIntensityOffset = 0x1A0;
    constexpr std::ptrdiff_t kBsLightDirtyByteOffset = 0x367;
    constexpr std::ptrdiff_t kProbeHalfExtentsOffset = 0x194;

    constexpr std::ptrdiff_t kSceneDbGenerationsOffset = 0x08;
    constexpr std::ptrdiff_t kSceneDbCapacityOffset = 0xDC;
    constexpr std::ptrdiff_t kSceneDbPreExposureColOffset = 0xF8;
    constexpr std::ptrdiff_t kSceneDbRenderStateOffset = 0x130;
    constexpr std::ptrdiff_t kDbColIndexToSlotOffset = 0x40;
    constexpr std::ptrdiff_t kDbColRowsOffset = 0x3C8;
    constexpr std::size_t kPreExposureRowStride = 0x20;
    constexpr std::ptrdiff_t kSceneRenderStateAdaptHolderOffset = 0x38;
    constexpr std::ptrdiff_t kSceneAdaptArrayOffset = 0x08;
    constexpr std::size_t kSceneAdaptEntryStride = 0x18;
    constexpr std::ptrdiff_t kSceneAdaptInitHistoryOffset = 0x10;

    constexpr std::ptrdiff_t kViewSceneHandleOffset = 0x24;
    constexpr std::ptrdiff_t kProbeSettingsResetFrameOffset = 0x18;

    constexpr std::uint64_t kNiLocalIdentityFlag = 1ULL << 45;
    constexpr float kIsolatedProbeScale = 0.001f;
    constexpr float kIsolatedProbeDropZ = 200.0f;
    constexpr float kDoorSillZ = -0.06f;
    constexpr float kProbeOverlapMargin = 0.25f;

    // Matches the expanded airlock PostEffectVolume envelope (half = 1.65, 3.2, 1.9 at z = 1.40).
    constexpr float kAirlockHalfX = 1.65f;
    constexpr float kAirlockHalfY = 3.20f;
    constexpr float kAirlockHalfZ = 1.90f;
    constexpr const char* kAirlockFallbackCubemap = "Data\\Textures\\Cubemaps\\Cell_ShipInteriorCube.dds";

    constexpr std::uint64_t kExitImgsPreserveWindowMs = 500u;
    constexpr std::uint64_t kProbeResetPreserveWindowMs = 500u;
    constexpr std::uint64_t kVolumeEntrySnapWindowMs = 1800u;

    std::atomic<bool> g_taskPending{};
    std::atomic<bool> g_airlockMounted{};
    std::atomic<RE::TESFormID> g_fixtureIndex{};
    std::atomic<RE::TESFormID> g_roomId{};
    std::atomic<RE::TESFormID> g_lastPlayerCell{};
    std::atomic<RE::TESFormID> g_endpointCells[2]{};
    std::atomic<std::uint32_t> g_lastActiveSceneHandle{ kInvalidHandle };
    std::atomic<std::uint64_t> g_preserveExitImgsUntilMs{};
    std::atomic<std::uint64_t> g_preserveProbesUntilMs{};
    std::atomic<bool> g_loggedExitCellImgs{};
    std::atomic<bool> g_loggedProbePreserve{};
    std::atomic<std::uint64_t> g_snapExposureUntilMs{};

    struct SavedLight
    {
        float fade{};
        float baseIntensity{};
        float altIntensity{};
    };

    struct SavedProbe
    {
        RE::NiTransform local{};
        std::uint64_t flags{};
    };

    struct SavedProbeIni
    {
        bool applied{};
        std::int32_t maxCaptures{ 1 };
        std::uint32_t minFaces{ 2u };
        std::uint32_t captureReq{ 2u };
        float fadeInHysteresis{ 0.98f };
    };

    struct EndpointFrame
    {
        bool valid{};
        RE::NiPoint3 origin{};
        float cosYaw{ 1.0f };
        float sinYaw{};

        [[nodiscard]] RE::NiPoint3 ToLocal(const RE::NiPoint3& world) const noexcept
        {
            const auto delta = world - origin;
            return {
                delta.x * cosYaw - delta.y * sinYaw,
                delta.x * sinYaw + delta.y * cosYaw,
                delta.z,
            };
        }

        [[nodiscard]] RE::NiPoint3 ToWorld(const RE::NiPoint3& local) const noexcept
        {
            return {
                origin.x + local.x * cosYaw + local.y * sinYaw,
                origin.y - local.x * sinYaw + local.y * cosYaw,
                origin.z + local.z,
            };
        }
    };

    struct EndpointState
    {
        RE::TESFormID cellId{};
        bool wasAttached{};
        bool scanned{};
        EndpointFrame frame{};
        std::vector<RE::TESFormID> mutedLightRefs;
        std::unordered_map<RE::TESFormID, SavedLight> savedLights;
        std::vector<RE::TESFormID> candidateProbeRefs;
        std::unordered_map<RE::TESFormID, SavedProbe> savedReflectionProbes;
        std::unordered_map<RE::TESFormID, SavedProbe> savedDiffuseProbes;
    };

    // Main-thread (TaskQueue drain) owned state only.
    std::array<EndpointState, 2> g_endpoints{};
    SavedProbeIni g_probeIni{};
    bool g_playerInEndpointVolume{};

    template <class T>
    [[nodiscard]] T ReadField(const std::byte* base, std::ptrdiff_t offset) noexcept
    {
        T value{};
        std::memcpy(&value, base + offset, sizeof(T));
        return value;
    }

    [[nodiscard]] float Distance(const RE::NiPoint3& a, const RE::NiPoint3& b) noexcept
    {
        const float dx = a.x - b.x;
        const float dy = a.y - b.y;
        const float dz = a.z - b.z;
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }

    [[nodiscard]] bool IsMountedEndpoint(RE::TESFormID cellId) noexcept
    {
        return cellId != 0 &&
               (cellId == g_endpointCells[0].load() || cellId == g_endpointCells[1].load());
    }

    // Request instant exposure adaptation (bInitHistory = 1) on every live scene slot with an
    // allocated GPU adaptation buffer. HDRHistogramReadLightAdapt_Exec self-clears the flag.
    [[nodiscard]] std::uint32_t SnapExposureHistory() noexcept
    {
        const auto dbAddr = REL::ID(kSceneDbId).address();
        if (!dbAddr) {
            return 0;
        }
        const auto* sceneDb = *reinterpret_cast<const std::byte* const*>(dbAddr);
        if (!sceneDb) {
            return 0;
        }
        const auto capacity = ReadField<std::uint32_t>(sceneDb, kSceneDbCapacityOffset);
        const auto* generations = ReadField<const std::uint8_t*>(sceneDb, kSceneDbGenerationsOffset);
        const auto* renderState = ReadField<const std::byte*>(sceneDb, kSceneDbRenderStateOffset);
        if (!generations || !renderState || capacity == 0) {
            return 0;
        }
        const auto* adaptHolder = ReadField<const std::byte*>(renderState, kSceneRenderStateAdaptHolderOffset);
        if (!adaptHolder) {
            return 0;
        }
        auto* adaptArray = ReadField<std::byte*>(adaptHolder, kSceneAdaptArrayOffset);
        if (!adaptArray) {
            return 0;
        }

        const auto limit = std::min<std::uint32_t>(capacity, 32u);
        std::uint32_t snapped = 0;
        for (std::uint32_t i = 0; i < limit; ++i) {
            if (generations[i] == 0) {
                continue;
            }
            auto* entry = adaptArray + static_cast<std::size_t>(i) * kSceneAdaptEntryStride;
            const auto* gpuBuffer = ReadField<const void*>(entry, 0);
            if (!gpuBuffer) {
                continue;
            }
            constexpr std::uint8_t kInit = 1u;
            std::memcpy(entry + kSceneAdaptInitHistoryOffset, &kInit, sizeof(kInit));
            ++snapped;
        }
        return snapped;
    }

    // Copy the departing scene's live PreExposure (*pPreExposure in SceneDB+0xF8) atomically to
    // every other live scene slot so Frame 0 of the destination scene starts at the exact same
    // adapted PreExposure instead of a cold (e.g. 3.27) or stale value from an earlier visit.
    [[nodiscard]] std::pair<std::uint32_t, float> SyncPreExposureAcrossScenes(std::uint32_t sourceHandle) noexcept
    {
        const auto dbAddr = REL::ID(kSceneDbId).address();
        if (!dbAddr) {
            return { 0u, 0.0f };
        }
        const auto* sceneDb = *reinterpret_cast<const std::byte* const*>(dbAddr);
        if (!sceneDb) {
            return { 0u, 0.0f };
        }
        const auto capacity = ReadField<std::uint32_t>(sceneDb, kSceneDbCapacityOffset);
        const auto* generations = ReadField<const std::uint8_t*>(sceneDb, kSceneDbGenerationsOffset);
        const auto* preExpCol = ReadField<const std::byte*>(sceneDb, kSceneDbPreExposureColOffset);
        if (!generations || !preExpCol || capacity == 0) {
            return { 0u, 0.0f };
        }
        const auto* indexToSlot = ReadField<const std::uint32_t*>(preExpCol, kDbColIndexToSlotOffset);
        const auto* rows = ReadField<const std::byte*>(preExpCol, kDbColRowsOffset);
        if (!indexToSlot || !rows) {
            return { 0u, 0.0f };
        }

        const auto limit = std::min<std::uint32_t>(capacity, 32u);
        auto resolvePtr = [&](std::uint32_t idx) noexcept -> LONG* {
            if (idx >= limit || generations[idx] == 0) {
                return nullptr;
            }
            const auto slot = indexToSlot[idx];
            if (slot >= capacity) {
                return nullptr;
            }
            return ReadField<LONG*>(rows, static_cast<std::ptrdiff_t>(slot) * kPreExposureRowStride);
        };

        float sourceVal = 0.0f;
        std::uint32_t sourceIdx = kInvalidHandle;
        if (sourceHandle != kInvalidHandle) {
            const auto idx = sourceHandle & kHandleIndexMask;
            const auto gen = static_cast<std::uint8_t>(sourceHandle >> 24);
            if (idx < limit && gen != 0 && generations[idx] == gen) {
                if (auto* ptr = resolvePtr(idx)) {
                    const LONG bits = ::InterlockedCompareExchange(ptr, 0, 0);
                    float value = 0.0f;
                    std::memcpy(&value, &bits, sizeof(value));
                    if (std::isfinite(value) && value > 0.1f && value < 500.0f) {
                        sourceVal = value;
                        sourceIdx = idx;
                    }
                }
            }
        }
        if (sourceIdx == kInvalidHandle) {
            return { 0u, 0.0f };
        }

        LONG sourceBits = 0;
        std::memcpy(&sourceBits, &sourceVal, sizeof(sourceBits));
        std::uint32_t copied = 0;
        for (std::uint32_t i = 0; i < limit; ++i) {
            if (i == sourceIdx) {
                continue;
            }
            if (auto* dst = resolvePtr(i)) {
                (void)::InterlockedExchange(dst, sourceBits);
                ++copied;
            }
        }
        return { copied, sourceVal };
    }

    void ArmExposureSnapWindow(std::uint64_t durationMs) noexcept
    {
        const auto target = ::GetTickCount64() + durationMs;
        auto current = g_snapExposureUntilMs.load();
        while (current < target && !g_snapExposureUntilMs.compare_exchange_weak(current, target)) {
        }
    }

    // Preserve the airlock chamber's fixed-EV4 Hable+Space LUT IMGS and EnvData on Room -> Endpoint exits
    // so MovePlayerToInteriorCell overwrites neither [ImageSpaceManager+8] (+0x1F75) nor [+0x40] (+0x1F88)
    // with the destination cell's auto-exposure XCIM during the frames before the endpoint PostEffectVolume ticks.
    template <std::ptrdiff_t CallOffset>
    struct ExitCellEnv
    {
        static void* Modified(RE::TESObjectCELL* cell)
        {
            const auto roomId = g_roomId.load();
            const auto prevCellId = g_lastPlayerCell.load();
            const auto nextCellId = cell ? cell->GetFormID() : 0u;
            if (roomId && nextCellId) {
                if (prevCellId == roomId && IsMountedEndpoint(nextCellId)) {
                    if (auto* roomCell = RE::TESForm::LookupByID<RE::TESObjectCELL>(roomId)) {
                        if constexpr (CallOffset == kMovePlayerCellImageSpaceCallOffset) {
                            const auto now = ::GetTickCount64();
                            g_preserveExitImgsUntilMs = now + kExitImgsPreserveWindowMs;
                            g_preserveProbesUntilMs = now + kProbeResetPreserveWindowMs;
                            g_loggedExitCellImgs = false;
                            g_loggedProbePreserve = false;
                            g_snapExposureUntilMs = 0;
                            const auto [copied, preExp] = SyncPreExposureAcrossScenes(g_lastActiveSceneHandle.load());
                            REX::INFO("[Continuity] Preserved chamber IMGS+EnvData on exit to {:08X} (from {:08X}) syncedPreExp={:.3f} (scenes={})",
                                nextCellId, roomId, preExp, copied);
                        }
                        return Original(roomCell);
                    }
                } else if (nextCellId == roomId && IsMountedEndpoint(prevCellId)) {
                    if constexpr (CallOffset == kMovePlayerCellImageSpaceCallOffset) {
                        const auto now = ::GetTickCount64();
                        g_preserveProbesUntilMs = now + kProbeResetPreserveWindowMs;
                        g_loggedProbePreserve = false;
                        g_snapExposureUntilMs = 0;
                        const auto [copied, preExp] = SyncPreExposureAcrossScenes(g_lastActiveSceneHandle.load());
                        REX::INFO("[Continuity] Synced PreExposure on entry to {:08X} (from {:08X}) preExp={:.3f} (scenes={})",
                            roomId, prevCellId, preExp, copied);
                    }
                }
            }
            return Original(cell);
        }

        inline static REL::THook Original{ REL::ID(kMovePlayerToInteriorCellId), CallOffset, Modified };
    };

    using ExitCellImageSpace = ExitCellEnv<kMovePlayerCellImageSpaceCallOffset>;
    using ExitCellEnvData = ExitCellEnv<kMovePlayerCellEnvCallOffset>;

    // ImageSpaceManager::Update (0xD6AE14 / 0xD6B0C5) queries TESCell_GetEnvData(GalaxyCell 00018343)
    // immediately after exiting the chamber into a space-mounted ship or station, briefly injecting
    // 0009A68A (auto EV 7.0) before the endpoint PostEffectVolume ticks. Keep the chamber's fixed EV4
    // IMGS active through that handoff window.
    struct CellImageSpace
    {
        static RE::TESImageSpace* Modified(RE::TESObjectCELL* cell)
        {
            const auto untilMs = g_preserveExitImgsUntilMs.load();
            const auto roomId = g_roomId.load();
            if (untilMs != 0 && roomId != 0 && cell && cell->GetFormID() != roomId &&
                ::GetTickCount64() < untilMs) {
                const auto* main = RE::Main::GetSingleton();
                if (main && !main->quitGame && !main->resetGame) {
                    if (auto* roomCell = RE::TESForm::LookupByID<RE::TESObjectCELL>(roomId)) {
                        if (!g_loggedExitCellImgs.exchange(true)) {
                            REX::INFO("[Continuity] Preserved CellImageSpace on exit for {:08X} -> {:08X}",
                                cell->GetFormID(), roomId);
                        }
                        return Original(roomCell);
                    }
                }
            }
            return Original(cell);
        }

        inline static REL::THook Original{ REL::ID(kCellEnvDataId), kCellImageSpaceCallOffset, Modified };
    };

    // Track the live scene handle from SceneSetupRenderPass_Prepare and prevent ProbeSettingsApply2's
    // forceResetFrame (settings+0x18) from wiping already-warm reflection probe cubemaps across airlock
    // handoffs (settings is a per-call stack copy at [rbp+0x120]; 0xFFFFFFFF is the engine's no-reset sentinel).
    struct PrepareReflectionProbeHook
    {
        static void Modified(void* sub30, std::uint32_t camArg, std::byte* settings, const std::byte* view)
        {
            if (view) {
                const auto sceneHandle = ReadField<std::uint32_t>(view, kViewSceneHandleOffset);
                if (sceneHandle != kInvalidHandle) {
                    g_lastActiveSceneHandle.store(sceneHandle, std::memory_order_relaxed);
                }
            }
            if (settings) {
                const auto untilMs = g_preserveProbesUntilMs.load();
                if (untilMs != 0 && ::GetTickCount64() < untilMs) {
                    const auto prevResetFrame = ReadField<std::uint32_t>(settings, kProbeSettingsResetFrameOffset);
                    if (prevResetFrame != kNoProbeResetFrame) {
                        std::memcpy(settings + kProbeSettingsResetFrameOffset, &kNoProbeResetFrame,
                            sizeof(kNoProbeResetFrame));
                        if (!g_loggedProbePreserve.exchange(true)) {
                            REX::INFO("[Continuity] Suppressed reflection probe resetFrame={} across airlock handoff",
                                prevResetFrame);
                        }
                    }
                }
            }
            Original(sub30, camArg, settings, view);
        }

        inline static REL::THook Original{ REL::ID(kSceneSetupPrepareId), kPrepareReflectionProbeCallOffset, Modified };
    };

    // While the airlock is mounted, supply Cell_ShipInteriorCube.dds as the shared SceneNodeDB+0x138
    // Global IBL fallback cubemap across Ship, Chamber and Station. Frame 1+ is dominated by our
    // Priority-3 local BSReflectionProbe; this eliminates the 1-frame pitch-black ceiling flash on
    // first-visit Frame 0 (prb=0) caused by falling back to outer-space Cell_SpaceCube.dds.
    template <std::ptrdiff_t CallOffset>
    struct SkyFallbackCubemapIntern
    {
        static void* Modified(void* outStr, const char* path, std::uint8_t caseSensitive)
        {
            if (g_airlockMounted.load()) {
                return Original(outStr, kAirlockFallbackCubemap, caseSensitive);
            }
            return Original(outStr, path, caseSensitive);
        }

        inline static REL::THook Original{ REL::ID(kSkyUpdateFallbackCubemapId), CallOffset, Modified };
    };

    struct SkyFallbackCubemapDefault
    {
        static void* Modified(void* outStr, const char* path)
        {
            if (g_airlockMounted.load()) {
                return Original(outStr, kAirlockFallbackCubemap);
            }
            return Original(outStr, path);
        }

        inline static REL::THook Original{ REL::ID(kSkyUpdateFallbackCubemapId), kSkyCubemapDefaultCallOffset, Modified };
    };

    using SkyFallbackCubemapInterior = SkyFallbackCubemapIntern<kSkyCubemapInteriorCallOffset>;
    using SkyFallbackCubemapExterior = SkyFallbackCubemapIntern<kSkyCubemapExteriorCallOffset>;

    [[nodiscard]] std::optional<RE::TESFormID> ResolveFixtureIndex()
    {
        const auto* data = RE::TESDataHandler::GetSingleton();
        if (!data) {
            return std::nullopt;
        }
        const auto& files = data->compiledFileCollection.files;
        for (std::uint32_t i = 0; i < files.size() && i < 0xFD; ++i) {
            if (files[i] && REX::STR::IEQUALS(files[i]->fileName, "OSFDockedRoom.esm")) {
                return i << 24;
            }
        }
        return std::nullopt;
    }

    template <class T>
    [[nodiscard]] T ApplyIniSetting(const char* key, T value)
    {
        auto* setting = RE::GetINISetting(key);
        if (!setting) {
            REX::WARN("[Continuity] INI setting not found: {}", key);
            return value;
        }
        const auto before = setting->GetValue<T>(value);
        if (setting->SetValue<T>(value)) {
            REX::INFO("[Continuity] Set {} : {} -> {}", key, before, value);
        } else {
            REX::WARN("[Continuity] Type mismatch for INI setting: {}", key);
        }
        return before;
    }

    void SetProbeConvergenceActive(bool active)
    {
        if (active == g_probeIni.applied) {
            return;
        }
        if (active) {
            // Keep maxCaptures small (2) so the capture free-list (0x29B8790) cannot underflow in large cells.
            // 6 faces renders an entire cubemap in one frame (0x29B8861 clamps to 6); 0.01 hysteresis matches
            // fReflectionProbeFastUpdateHysteresis so the nearest airlock probe reaches 99% weight on Frame 0.
            g_probeIni.maxCaptures = ApplyIniSetting<std::int32_t>("iReflectionProbesMaxCapturesPerFrame:Display", 2);
            g_probeIni.minFaces = ApplyIniSetting<std::uint32_t>("uMinReflectionProbeFacesToRenderPerFrame:Display", 6u);
            g_probeIni.captureReq = ApplyIniSetting<std::uint32_t>("uReflectionProbeCaptureCountRequirement:Display", 1u);
            g_probeIni.fadeInHysteresis = ApplyIniSetting<float>("fReflectionProbeFadeInHysteresis:Display", 0.01f);
            g_probeIni.applied = true;
            return;
        }
        (void)ApplyIniSetting<std::int32_t>("iReflectionProbesMaxCapturesPerFrame:Display", g_probeIni.maxCaptures);
        (void)ApplyIniSetting<std::uint32_t>("uMinReflectionProbeFacesToRenderPerFrame:Display", g_probeIni.minFaces);
        (void)ApplyIniSetting<std::uint32_t>("uReflectionProbeCaptureCountRequirement:Display", g_probeIni.captureReq);
        (void)ApplyIniSetting<float>("fReflectionProbeFadeInHysteresis:Display", g_probeIni.fadeInHysteresis);
        g_probeIni.applied = false;
    }

    [[nodiscard]] RE::NiAVObject* GetRefBsLight(RE::TESObjectREFR* ref) noexcept
    {
        if (!ref || !ref->extraDataList) {
            return nullptr;
        }
        const auto* extra = ref->extraDataList->GetByType(RE::ExtraDataType::kLight);
        if (!extra) {
            return nullptr;
        }
        return ReadField<RE::NiAVObject*>(reinterpret_cast<const std::byte*>(extra), kExtraLightPtrOffset);
    }

    [[nodiscard]] RE::NiAVObject* GetRefReflectionProbe(RE::TESObjectREFR* ref) noexcept
    {
        if (!ref) {
            return nullptr;
        }
        static const auto fn = reinterpret_cast<GetProbeNodeFn>(REL::ID(kGetReflectionProbeNodeId).address());
        return fn ? fn(ref) : nullptr;
    }

    [[nodiscard]] RE::NiAVObject* GetRefDiffuseProbe(RE::TESObjectREFR* ref) noexcept
    {
        if (!ref) {
            return nullptr;
        }
        static const auto fn = reinterpret_cast<GetProbeNodeFn>(REL::ID(kGetDiffuseProbeNodeId).address());
        return fn ? fn(ref) : nullptr;
    }

    [[nodiscard]] bool MuteRefLight(RE::TESObjectREFR* ref, std::unordered_map<RE::TESFormID, SavedLight>& saved) noexcept
    {
        auto* bsLightObj = GetRefBsLight(ref);
        if (!bsLightObj) {
            return false;
        }
        auto* bsLight = reinterpret_cast<std::byte*>(bsLightObj);
        const auto fade = ReadField<float>(bsLight, kBsLightFadeOffset);
        const auto baseInt = ReadField<float>(bsLight, kBsLightBaseIntensityOffset);
        const auto altInt = ReadField<float>(bsLight, kBsLightAltIntensityOffset);

        const auto id = ref->GetFormID();
        if (!saved.contains(id) && (fade != 0.0f || baseInt != 0.0f || altInt != 0.0f)) {
            saved.emplace(id, SavedLight{ fade, baseInt, altInt });
        }
        if (fade == 0.0f && baseInt == 0.0f && altInt == 0.0f) {
            return true;
        }
        constexpr float kZero = 0.0f;
        constexpr std::uint8_t kDirty = 1u;
        std::memcpy(bsLight + kBsLightFadeOffset, &kZero, sizeof(kZero));
        std::memcpy(bsLight + kBsLightBaseIntensityOffset, &kZero, sizeof(kZero));
        std::memcpy(bsLight + kBsLightAltIntensityOffset, &kZero, sizeof(kZero));
        std::memcpy(bsLight + kBsLightDirtyByteOffset, &kDirty, sizeof(kDirty));
        (void)bsLightObj->UpdateWorldData(nullptr);
        return true;
    }

    void ApplyProbeIsolation(RE::NiAVObject* probe, const SavedProbe& orig) noexcept
    {
        probe->local = orig.local;
        probe->local.scale = kIsolatedProbeScale;
        probe->local.translate.z = orig.local.translate.z - kIsolatedProbeDropZ;
        probe->flags &= ~kNiLocalIdentityFlag;
        (void)probe->UpdateWorldData(nullptr);
    }

    void RestoreProbes(const std::unordered_map<RE::TESFormID, SavedProbe>& saved, GetProbeNodeFn getter) noexcept
    {
        for (const auto& [id, orig] : saved) {
            auto* probe = getter(RE::TESForm::LookupByID<RE::TESObjectREFR>(id));
            if (!probe) {
                continue;
            }
            probe->local = orig.local;
            probe->flags = (probe->flags & ~kNiLocalIdentityFlag) | (orig.flags & kNiLocalIdentityFlag);
            (void)probe->UpdateWorldData(nullptr);
        }
    }

    void RestoreEndpoint(EndpointState& state) noexcept
    {
        for (const auto& [id, orig] : state.savedLights) {
            auto* bsLightObj = GetRefBsLight(RE::TESForm::LookupByID<RE::TESObjectREFR>(id));
            if (!bsLightObj) {
                continue;
            }
            auto* bsLight = reinterpret_cast<std::byte*>(bsLightObj);
            constexpr std::uint8_t kDirty = 1u;
            std::memcpy(bsLight + kBsLightFadeOffset, &orig.fade, sizeof(orig.fade));
            std::memcpy(bsLight + kBsLightBaseIntensityOffset, &orig.baseIntensity, sizeof(orig.baseIntensity));
            std::memcpy(bsLight + kBsLightAltIntensityOffset, &orig.altIntensity, sizeof(orig.altIntensity));
            std::memcpy(bsLight + kBsLightDirtyByteOffset, &kDirty, sizeof(kDirty));
            (void)bsLightObj->UpdateWorldData(nullptr);
        }
        RestoreProbes(state.savedReflectionProbes, GetRefReflectionProbe);
        RestoreProbes(state.savedDiffuseProbes, GetRefDiffuseProbe);
        state = {};
    }

    [[nodiscard]] bool InAirlockIsolationBox(std::size_t side, const RE::NiPoint3& local) noexcept
    {
        if (std::abs(local.x) > 2.5f || local.z < -0.5f || local.z > 3.5f) {
            return false;
        }
        // Kit A (side 0) projects along +Y [0, 4] with vestibule at y=-2.0;
        // Kit B (side 1) projects along -Y [-4, 0] with vestibule at y=+2.0.
        return side == 0 ? (local.y >= -3.5f && local.y <= 5.5f)
                         : (local.y >= -5.5f && local.y <= 3.5f);
    }

    // Matches the expanded airlock PostEffectVolume envelope (half = 1.65, 3.2, 1.9 at z = 1.40).
    [[nodiscard]] bool InAirlockVolumeBox(std::size_t side, const RE::NiPoint3& local) noexcept
    {
        if (std::abs(local.x) > kAirlockHalfX || local.z < -0.5f || local.z > 3.3f) {
            return false;
        }
        return side == 0 ? (local.y >= -1.2f && local.y <= 5.2f)
                         : (local.y >= -5.2f && local.y <= 1.2f);
    }

    [[nodiscard]] RE::NiPoint3 AirlockCenterLocal(std::size_t side) noexcept
    {
        return { 0.0f, side == 0 ? 2.0f : -2.0f, 1.40f };
    }

    [[nodiscard]] RE::NiPoint3 AirlockCenterWorld(std::size_t side, const EndpointFrame& frame) noexcept
    {
        return frame.ToWorld(AirlockCenterLocal(side));
    }

    // Test whether a BSReflectionProbe / BSDiffuseProbe's oriented bounding box (+0x194 halfExtents,
    // world transform) overlaps the mounted airlock box. Transforming all 8 airlock box corners into
    // probe-local space gives a conservative AABB overlap test against [-halfExtents, +halfExtents].
    [[nodiscard]] bool ProbeOverlapsAirlock(const RE::NiAVObject* probe, std::size_t side,
        const EndpointFrame& frame, RE::NiPoint3& outHalfExtents) noexcept
    {
        const auto rawHalf = ReadField<RE::NiPoint3>(reinterpret_cast<const std::byte*>(probe), kProbeHalfExtentsOffset);
        const float scale = std::abs(probe->world.scale);
        if (scale <= 1e-4f || rawHalf.x <= 0.0f || rawHalf.y <= 0.0f || rawHalf.z <= 0.0f) {
            return false;
        }
        outHalfExtents = { rawHalf.x * scale, rawHalf.y * scale, rawHalf.z * scale };
        const auto invRot = probe->world.rotate.Transpose();
        const auto& p = probe->world.translate;
        const auto centerLocal = AirlockCenterLocal(side);

        float minX = std::numeric_limits<float>::infinity();
        float minY = std::numeric_limits<float>::infinity();
        float minZ = std::numeric_limits<float>::infinity();
        float maxX = -minX;
        float maxY = -minY;
        float maxZ = -minZ;

        for (int sx : { -1, 1 }) {
            for (int sy : { -1, 1 }) {
                for (int sz : { -1, 1 }) {
                    const RE::NiPoint3 cornerLocal{
                        centerLocal.x + static_cast<float>(sx) * kAirlockHalfX,
                        centerLocal.y + static_cast<float>(sy) * kAirlockHalfY,
                        centerLocal.z + static_cast<float>(sz) * kAirlockHalfZ,
                    };
                    const auto localDelta = invRot * (frame.ToWorld(cornerLocal) - p);
                    minX = std::min(minX, localDelta.x);
                    minY = std::min(minY, localDelta.y);
                    minZ = std::min(minZ, localDelta.z);
                    maxX = std::max(maxX, localDelta.x);
                    maxY = std::max(maxY, localDelta.y);
                    maxZ = std::max(maxZ, localDelta.z);
                }
            }
        }
        return maxX >= -(outHalfExtents.x + kProbeOverlapMargin) && minX <= (outHalfExtents.x + kProbeOverlapMargin) &&
               maxY >= -(outHalfExtents.y + kProbeOverlapMargin) && minY <= (outHalfExtents.y + kProbeOverlapMargin) &&
               maxZ >= -(outHalfExtents.z + kProbeOverlapMargin) && minZ <= (outHalfExtents.z + kProbeOverlapMargin);
    }

    void IsolateProbeKind(std::size_t side, EndpointState& state, const char* kind, GetProbeNodeFn getter,
        std::unordered_map<RE::TESFormID, SavedProbe>& saved)
    {
        const auto airlockCenter = AirlockCenterWorld(side, state.frame);
        for (const auto id : state.candidateProbeRefs) {
            auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
            auto* probe = getter(ref);
            if (!probe) {
                continue;
            }
            if (const auto it = saved.find(id); it != saved.end()) {
                if (probe->local.scale > kIsolatedProbeScale * 2.0f) {
                    ApplyProbeIsolation(probe, it->second);
                }
                continue;
            }
            RE::NiPoint3 halfExtents{};
            if (!ProbeOverlapsAirlock(probe, side, state.frame, halfExtents)) {
                continue;
            }
            const float dist = Distance(probe->world.translate, airlockCenter);
            const SavedProbe orig{ probe->local, probe->flags };
            saved.emplace(id, orig);
            ApplyProbeIsolation(probe, orig);
            REX::INFO("[Continuity] Isolated foreign {} side={} cell={:08X} ref={:08X} dist={:.2f} half=({:.2f},{:.2f},{:.2f}) origScale={:.3f}",
                kind, side, state.cellId, id, dist, halfExtents.x, halfExtents.y, halfExtents.z, orig.local.scale);
        }
    }

    void IsolateEndpointProbes(std::size_t side, EndpointState& state)
    {
        if (!state.frame.valid || state.candidateProbeRefs.empty()) {
            return;
        }
        IsolateProbeKind(side, state, "ReflectionProbe", GetRefReflectionProbe, state.savedReflectionProbes);
        IsolateProbeKind(side, state, "DiffuseProbe", GetRefDiffuseProbe, state.savedDiffuseProbes);
    }

    void UpdateEndpoint(std::size_t side, RE::TESFormID fixtureIndex)
    {
        auto& state = g_endpoints[side];
        const auto doorId = fixtureIndex + 0x810u + static_cast<RE::TESFormID>(side);
        const auto holdingCellId = fixtureIndex + 0x800u + static_cast<RE::TESFormID>(side);
        auto* door = RE::TESForm::LookupByID<RE::TESObjectREFR>(doorId);
        auto* cell = door ? door->parentCell : nullptr;
        const auto cellId = cell ? cell->GetFormID() : 0u;
        const bool mounted = cell && cellId != holdingCellId && cell->IsInterior();

        if (!mounted) {
            if (state.cellId != 0) {
                RestoreEndpoint(state);
            }
            g_endpointCells[side] = 0;
            return;
        }

        g_endpointCells[side] = cellId;
        if (state.cellId != cellId) {
            RestoreEndpoint(state);
            state.cellId = cellId;
        }

        const bool attached = cell->IsAttached();
        if (!attached) {
            state.wasAttached = false;
            return;
        }

        if (!state.scanned || !state.wasAttached) {
            state.wasAttached = true;
            // Reconstruct the mounted airlock frame from the placed fixture door.
            // Door A sits at local (0, 0, -0.06) yaw +pi/2; Door B at (0, 0, -0.06) yaw -pi/2.
            const auto doorPos = door->GetPosition();
            const float halfPi = std::numbers::pi_v<float> * 0.5f;
            const float yaw = std::remainder(door->GetAngleZ() + (side == 0 ? -halfPi : halfPi),
                2.0f * std::numbers::pi_v<float>);
            state.frame = EndpointFrame{
                .valid = true,
                .origin = { doorPos.x, doorPos.y, doorPos.z - kDoorSillZ },
                .cosYaw = std::cos(yaw),
                .sinYaw = std::sin(yaw),
            };
            const auto airlockCenter = AirlockCenterWorld(side, state.frame);

            std::vector<RE::TESFormID> foundLights;
            std::vector<RE::TESFormID> foundProbes;
            cell->ForEachReference([&](const RE::NiPointer<RE::TESObjectREFR>& ref) {
                if (!ref || ref->parentCell != cell || ref->IsDeleted() || ref->IsDisabled()) {
                    return RE::BSContainer::ForEachResult::kContinue;
                }
                const auto id = ref->GetFormID();
                if ((id & 0xFF000000u) == fixtureIndex) {
                    return RE::BSContainer::ForEachResult::kContinue;
                }
                const auto base = ref->GetBaseObject();
                if (!base) {
                    return RE::BSContainer::ForEachResult::kContinue;
                }
                if (base->Is(RE::FormType::kLIGH)) {
                    if (InAirlockIsolationBox(side, state.frame.ToLocal(ref->GetPosition()))) {
                        foundLights.push_back(id);
                    }
                } else if (base->GetFormID() == kPostEffectVolumeBaseId) {
                    if (Distance(ref->GetPosition(), airlockCenter) <= 64.0f) {
                        foundProbes.push_back(id);
                    }
                }
                return RE::BSContainer::ForEachResult::kContinue;
            });

            state.mutedLightRefs = std::move(foundLights);
            state.candidateProbeRefs = std::move(foundProbes);
            state.scanned = true;
            std::size_t applied = 0;
            for (const auto id : state.mutedLightRefs) {
                if (MuteRefLight(RE::TESForm::LookupByID<RE::TESObjectREFR>(id), state.savedLights)) {
                    ++applied;
                }
            }
            REX::INFO("[Continuity] Isolated side={} cell={:08X} foreignLights={} mutedNow={} candidateProbes={}",
                side, cellId, state.mutedLightRefs.size(), applied, state.candidateProbeRefs.size());
            IsolateEndpointProbes(side, state);
            return;
        }

        // Re-apply cheaply in case a light/probe attached asynchronously or a controller touched it.
        for (const auto id : state.mutedLightRefs) {
            (void)MuteRefLight(RE::TESForm::LookupByID<RE::TESObjectREFR>(id), state.savedLights);
        }
        IsolateEndpointProbes(side, state);
    }

    void TickMainThread()
    {
        const auto* main = RE::Main::GetSingleton();
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!main || main->quitGame || main->resetGame || !player || !player->parentCell) {
            SetProbeConvergenceActive(false);
            g_airlockMounted = false;
            g_preserveExitImgsUntilMs = 0;
            g_preserveProbesUntilMs = 0;
            g_snapExposureUntilMs = 0;
            g_lastPlayerCell = 0;
            g_lastActiveSceneHandle = kInvalidHandle;
            g_endpointCells[0] = 0;
            g_endpointCells[1] = 0;
            g_playerInEndpointVolume = false;
            for (auto& ep : g_endpoints) {
                ep = {};
            }
            return;
        }

        auto fixtureIndex = g_fixtureIndex.load();
        if (!fixtureIndex) {
            const auto resolved = ResolveFixtureIndex();
            if (!resolved) {
                return;
            }
            fixtureIndex = *resolved;
            g_fixtureIndex = fixtureIndex;
            g_roomId = fixtureIndex + 0x802u;
        }

        const auto playerCellId = player->parentCell->GetFormID();
        const auto prevCellId = g_lastPlayerCell.exchange(playerCellId);
        UpdateEndpoint(0, fixtureIndex);
        UpdateEndpoint(1, fixtureIndex);
        const bool anyMounted = g_endpointCells[0].load() != 0 || g_endpointCells[1].load() != 0;
        g_airlockMounted = anyMounted;
        SetProbeConvergenceActive(anyMounted);

        // Snap HDR exposure adaptation history when walking from a host ship/station interior into
        // our fixed-EV4 airlock PostEffectVolume so adaptation converges before threshold screenshots.
        bool inEndpointVolume = false;
        const auto playerPos = player->GetPosition();
        for (std::size_t side = 0; side < g_endpoints.size(); ++side) {
            const auto& ep = g_endpoints[side];
            if (ep.cellId == playerCellId && ep.frame.valid &&
                InAirlockVolumeBox(side, ep.frame.ToLocal(playerPos))) {
                inEndpointVolume = true;
                break;
            }
        }
        const auto roomId = g_roomId.load();
        if (inEndpointVolume && !g_playerInEndpointVolume && prevCellId != roomId) {
            const auto snapped = SnapExposureHistory();
            ArmExposureSnapWindow(kVolumeEntrySnapWindowMs);
            REX::INFO("[Continuity] Entered airlock volume in cell={:08X}; armed exposure snap ({}ms, scenes={})",
                playerCellId, kVolumeEntrySnapWindowMs, snapped);
        }
        g_playerInEndpointVolume = inEndpointVolume;

        if (const auto snapUntil = g_snapExposureUntilMs.load(); snapUntil != 0) {
            if (::GetTickCount64() < snapUntil) {
                (void)SnapExposureHistory();
            } else {
                g_snapExposureUntilMs = 0;
            }
        }
    }

    void Pump() noexcept
    {
        auto* queue = Queue::GetSingleton();
        if (!queue || !Queue::IsQueueEnabled() || Queue::GetDrainOwnerThreadID() == ::GetCurrentThreadId() ||
            g_taskPending.exchange(true)) {
            return;
        }
        try {
            queue->AddTask([]() noexcept {
                if (Queue::GetDrainOwnerThreadID() == ::GetCurrentThreadId()) {
                    try {
                        TickMainThread();
                    } catch (const std::exception& error) {
                        REX::ERROR("[Continuity] Tick failed: {}", error.what());
                    }
                }
                g_taskPending = false;
            });
        } catch (const std::bad_alloc&) {
            g_taskPending = false;
        }
    }
}

SFSE_PLUGIN_LOAD(const SFSE::LoadInterface* sfse)
{
    if (sfse->RuntimeVersion() != SFSE::RUNTIME_SF_1_16_244) {
        return false;
    }
    SFSE::Init(sfse, { .trampoline = true });
    if (!ExitCellImageSpace::Original.GetEnabled() || !ExitCellEnvData::Original.GetEnabled() ||
        !CellImageSpace::Original.GetEnabled() || !PrepareReflectionProbeHook::Original.GetEnabled() ||
        !SkyFallbackCubemapInterior::Original.GetEnabled() || !SkyFallbackCubemapExterior::Original.GetEnabled() ||
        !SkyFallbackCubemapDefault::Original.GetEnabled()) {
        REX::ERROR("[Continuity] Required continuity hooks failed to install");
        return false;
    }
    if (!REL::ID(kGetReflectionProbeNodeId).address() || !REL::ID(kGetDiffuseProbeNodeId).address() ||
        !REL::ID(kSceneDbId).address()) {
        REX::ERROR("[Continuity] Required engine addresses failed to resolve");
        return false;
    }
    const auto* messages = SFSE::GetMessagingInterface();
    return messages && messages->RegisterListener([](SFSE::MessagingInterface::Message* message) {
        if (message && message->type == SFSE::MessagingInterface::kPostPostDataLoad) {
            if (const auto* tasks = SFSE::GetTaskInterface()) {
                tasks->AddPermanentTask(Pump);
            }
        }
    });
}
