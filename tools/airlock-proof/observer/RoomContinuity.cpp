// Private Steam 1.16.244 airlock visual continuity prototype.
// Keeps the pinned EV4 control RoomObserver.dll untouched while testing:
//   1. Non-destructive isolation of foreign host LIGHs and VolumeDB OBB-overlapping host
//      BSReflectionProbes and BSDiffuseProbes in mounted airlock passages
//      (zero TESForm / save mutation; reversible runtime edits).
//   2. Preserving the chamber's fixed-EV4 IMGS across MovePlayerToInteriorCell exits and the
//      subsequent GalaxyCell ImageSpaceManager::Update frames until the endpoint volume takes over.
//   3. Rapid HDR exposure convergence via bInstantLightAdapt on airlock volume entry and copying
//      live PreExposure across scenes synchronously on handoffs so Frame 0 never starts cold.
//   4. Eliminating Frame-0 prb=0 reflection dropouts: moving RenderSceneSubGraph[100]
//      ReflectionProbe to [37] (immediately after [36] Lighting, before [41] Probe / [43] Indirect),
//      packing freshly 6-face-queued Frame-0 probes in ProbePack so Frame 0 renders, blends and
//      samples the local cubemap + SH in the same frame, suppressing ProbeSettings forceResetFrame
//      across handoffs, and supplying Cell_ShipInteriorCube.dds as the shared Global IBL fallback.
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <numbers>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
    using Queue = RE::BSService::TaskQueue;
    using GetProbeNodeFn = RE::NiAVObject* (*)(RE::TESObjectREFR*);

    // Verified Steam 1.16.244.0 / Address Library v21 bindings (see OSF RE rendering.doorway_portals):
    //   - ID 102642 + 0x1F75: call TESObjectCELL::GetImageSpace(newCell) (0xAEEDA0) -> [ImageSpaceManager+8].
    //   - ID 102642 + 0x1F88: call TESCell_GetEnvData(newCell) (0xAEEE40, ID 62677) -> SetBaseImageSpace (+0x40).
    //   - ID 62677 + 0x60: call 0xAEED00 inside TESCell_GetEnvData (queried for GalaxyCell 00018343 on exit).
    //   - ID 63500 (0xB5A960): GetReflectionProbeNode(TESObjectREFR*) -> BSReflectionProbe (0x170 B;
    //     ReflectionProbeDB handle at +0x130, VolumeDB handle at +0x134, fallback halfExtents at +0x13C;
    //     verified at 0x2496857, 0x2496B46, 0x2496E46 and GetOBB 0x2496F10).
    //   - ID 63503 (0xB5AD30): GetDiffuseProbeNode(TESObjectREFR*) -> BSDiffuseProbe (0x1B0 B;
    //     VolumeDB handle at +0x188, fallback halfExtents at +0x194; verified at 0x2482EA0..0x2482F70).
    //   - ID 69262 (0xD65660): Sky_UpdateGIFallbackCubemap; +0x0A1 (interior), +0x2E3 (exterior/space),
    //     +0x5F2 (empty fallback) intern the Global IBL cubemap path into SceneNodeDB+0x138.
    //   - ID 140411 + 0x1DB0 (0x2921840): call PackSceneLight(&lightHandle, packedList, viewCtx, arg4, arg5, arg6)
    //     (0x2A7E880); appends each scene light from view->bindings->lightHandles into the GPU light list.
    //     When exiting Chamber into a space-mounted station with exterior models retained (e.g. The Eye
    //     0001285B / exterior 0001285A), Frame 0 transiently carries ~152 non-EV-clamped exterior space
    //     lights (~4.57M lumens) before Frame 1 detaches them. Filtering those non-EV-clamped >500-lumen
    //     lights during the handoff window prevents Frame-0 blowout and blown-out Frame-0 probe captures.
    //   - ID 140411 + 0x1F72 (0x2921A02): call PrepareReflectionProbe(sub30, cam, settings, view) inside
    //     SceneSetupRenderPass_Prepare; view+0x24 is view->scene, settings+0x14 is bFastCaptureMode
    //     (forces 6 faces and 0.0 blend hysteresis), settings+0x18 is forceResetFrame (0xFFFFFFFF disables
    //     the 0x29BA1C1 captureCount=0 wipe), and settings+0x20/+0x24/+0x28/+0x30 are blend hysteresis values.
    //   - ID 140411 + 0x1F9B (0x2921A2B): call AllocatePackedProbeBuffers(allocator, sub30) (0x291EB90);
    //     counts probes with captureCount > 0 in sub30+0x18..+0x20 and allocates [out+0x40..0x70].
    //   - ID 140411 + 0x2164 (0x2921BF4): call ProbePack(packCtx, probeHandle, idx) (ID 140433, 0x2924FD0);
    //     queues 6-face captures at 0x2925135..0x29252CA, checks captureCount > 0 at 0x29252F1, and reads
    //     fadeWeight at 0x29255A9.
    //   - ID 140411 + 0x2C79 (0x2922709): call BuildIndirectHeader(outBuf, view, mode, flag) (0x2A60A40);
    //     populates the 0xA0D0-byte GI block copied to SPerSceneConstants+0x1630. +0x8C (cb[363].w) is
    //     bHasPrecomputedGI (from LightingDB+0xE8 byte 0) and +0x98 is active baked GI volume count.
    //     In stations with precomputed GI (e.g. The Eye 0001285B), Indirect_s3_v0 multiplies local probe
    //     contributions by the station's baked GI occlusion grid (which predates the dynamically mounted
    //     airlock), whereas Chamber/Ship/Den have bHasPrecomputedGI == 0.
    //   - ID 142258 + 0x1668 (0x29BA558): call AllocOrFreeProbeVramSlot(sub30, entry, 1) (ID 142253, 0x29B8790)
    //     inside PrepareReflectionProbe; pops a VRAM cubemap/SH slot from the LIFO stack [sub30+0x2430..0x2438].
    //     ThinDeferredLighting samples ReflectionProbeSHAtlas_Blended[vramSlot] unconditionally during capture,
    //     so reusing the departing airlock probe's converged EV4 slot prevents stale host-station SH contamination.
    //   - ID 834950 (0x5934640) & ID 835180 (0x5937B60): writable .data RenderSceneSubGraph pass descriptor
    //     array (101 entries, stride 0x88). All 43 inputs of [100] ReflectionProbe are produced by [0..36]
    //     (last producer [36] Lighting -> ClusteredDataLists); [40] Probe and [42] Indirect consume its outputs.
    //   - ID 837387 (0x59750F8): ReflectionProbeDB; +0x08 generations, +0xDC capacity, +0x138 flags column
    //     (+0x40 indexToSlot, +0x3C8 dense 3-byte rows: row[0]==0 && row[1]==0 marks local probes), +0x160 runtime
    //     tables (+0x08 fadeState[idx]{fadingIn, fadeWeight}, +0x20 captureCount[idx]{count, blendAge},
    //      +0x28 captureJob[idx]{flags, startFace, endFace}, +0x38 state[idx], +0x40 vramSlot[idx]).
    //   - ID 837388 (0x5975100): ReflectionProbeSettingsDB; +0x08 generations, +0xDC capacity, +0xF0 column
    //     (+0x40 indexToSlot, +0x3C8 dense 0x3C-byte rows read by SceneSetup 0x2921989 and BlendAllProbes 0x2B21662).
    //   - ID 837389 (0x5975108): VolumeDB; +0x10 generations (cap 0x800), +0xF0 -> +0x08 -> +0x08 rows
    //     (stride 0x28: +0x00 center, +0x0C halfExtents, +0x18 quat[4] xyzw).
    //   - ID 837401 (0x5975168): SceneDB; +0x08 generations, +0xDC capacity, +0xF8 PreExposure column
    //     (+0x40 indexToSlot, +0x3C8 dense rows, stride 0x20, +0x00 float* pPreExposure).
    //   - ID 933208 (0x5F9FB10): bAlwaysInstantEyeAdapt (1-byte global in .data; sole .text xref 0x2986E43 in
    //     HDRHistogramReadLightAdapt_Exec, forcing adaptRateUp = adaptRateDown = 0.8 per frame).
    //   - ExtraLight (ExtraDataType::kLight = 0x27) + 0x18: BSLight* (NiAVObject*, verified at 0x0F9B0B6);
    //     +0x198 fade, +0x19C baseIntensity, +0x1A0 altIntensity, +0x367 dirty byte.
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
    constexpr std::ptrdiff_t kPackSceneLightCallOffset = 0x1DB0;
    constexpr std::ptrdiff_t kPrepareReflectionProbeCallOffset = 0x1F72;
    constexpr std::ptrdiff_t kAllocPackedProbesCallOffset = 0x1F9B;
    constexpr std::ptrdiff_t kProbePackCallOffset = 0x2164;
    constexpr std::ptrdiff_t kBuildIndirectHeaderCallOffset = 0x2C79;
    constexpr std::ptrdiff_t kIndirectHeaderHasGiOffset = 0x8C;
    constexpr std::ptrdiff_t kIndirectHeaderGiCountOffset = 0x98;
    constexpr std::uint64_t kPrepareReflectionProbeId = 142258;
    constexpr std::ptrdiff_t kAllocProbeVramSlotCallOffset = 0x1668;
    constexpr std::uint64_t kRenderSceneSubGraphId = 834950;
    constexpr std::uint64_t kReflectionProbePassId = 835180;
    constexpr std::uint64_t kReflectionProbeDbId = 837387;
    constexpr std::uint64_t kReflectionProbeSettingsDbId = 837388;
    constexpr std::uint64_t kVolumeDbId = 837389;
    constexpr std::uint64_t kLightDbId = 837397;
    constexpr std::uint64_t kSceneDbId = 837401;
    constexpr std::uint64_t kInstantLightAdaptId = 933208;

    constexpr RE::TESFormID kPostEffectVolumeBaseId = 0x43u;
    constexpr std::uint32_t kHandleIndexMask = 0x00FFFFFFu;
    constexpr std::uint32_t kInvalidHandle = 0x00FFFFFFu;
    constexpr std::uint32_t kInvalidSlot = 0xFFFFFFFFu;
    constexpr std::uint32_t kMaxCowColumnSlot = 0x00400000u;  // 22-bit COW row-pool slot index (0x00810290).
    constexpr std::uint32_t kNoProbeResetFrame = 0xFFFFFFFFu;

    constexpr std::size_t kRenderScenePassStride = 0x88;
    constexpr std::size_t kLightingPassIndex = 36;
    constexpr std::size_t kTargetReflectionProbeIndex = 37;
    constexpr std::size_t kSourceReflectionProbeIndex = 100;

    constexpr std::ptrdiff_t kExtraLightPtrOffset = 0x18;
    constexpr std::ptrdiff_t kBsLightFadeOffset = 0x198;
    constexpr std::ptrdiff_t kBsLightBaseIntensityOffset = 0x19C;
    constexpr std::ptrdiff_t kBsLightAltIntensityOffset = 0x1A0;
    constexpr std::ptrdiff_t kBsLightDirtyByteOffset = 0x367;

    constexpr std::ptrdiff_t kReflectionProbeDbHandleOffset = 0x130;
    constexpr std::ptrdiff_t kReflectionProbeVolumeHandleOffset = 0x134;
    constexpr std::ptrdiff_t kReflectionProbeHalfExtentsOffset = 0x13C;
    constexpr std::ptrdiff_t kDiffuseProbeVolumeHandleOffset = 0x188;
    constexpr std::ptrdiff_t kDiffuseProbeHalfExtentsOffset = 0x194;

    constexpr std::uint32_t kVolumeDbCapacity = 0x800u;
    constexpr std::ptrdiff_t kVolumeDbGenerationsOffset = 0x10;
    constexpr std::ptrdiff_t kVolumeDbObbColOffset = 0xF0;
    constexpr std::size_t kVolumeDbObbStride = 0x28;

    constexpr std::ptrdiff_t kDbGenerationsOffset = 0x08;
    constexpr std::ptrdiff_t kDbCapacityOffset = 0xDC;
    constexpr std::ptrdiff_t kSceneDbPreExposureColOffset = 0xF8;
    constexpr std::ptrdiff_t kProbeSettingsDbColOffset = 0xF0;
    constexpr std::size_t kProbeSettingsRowStride = 0x3C;
    constexpr std::ptrdiff_t kDbColIndexToSlotOffset = 0x40;
    constexpr std::ptrdiff_t kDbColRowsOffset = 0x3C8;
    constexpr std::size_t kPreExposureRowStride = 0x20;

    constexpr std::ptrdiff_t kLightDbColorColOffset = 0x130;
    constexpr std::ptrdiff_t kLightDbFlagsColOffset = 0x140;
    constexpr std::size_t kLightDbRowStride = 0x18;
    constexpr float kExteriorLightIntensityThreshold = 500.0f;

    constexpr std::ptrdiff_t kProbeDbFlagsColOffset = 0x138;
    constexpr std::size_t kProbeFlagsRowStride = 3;
    constexpr std::ptrdiff_t kProbeDbRuntimeOffset = 0x160;
    constexpr std::ptrdiff_t kProbeRuntimeFadeStateOffset = 0x08;
    constexpr std::ptrdiff_t kProbeRuntimeCaptureCountOffset = 0x20;
    constexpr std::ptrdiff_t kProbeRuntimeCaptureJobOffset = 0x28;
    constexpr std::ptrdiff_t kProbeRuntimeStateOffset = 0x38;
    constexpr std::ptrdiff_t kProbeRuntimeVramSlotOffset = 0x40;
    constexpr std::ptrdiff_t kProbeRuntimeArrayDataOffset = 0x08;
    constexpr std::ptrdiff_t kSub30HandlesBeginOffset = 0x18;
    constexpr std::ptrdiff_t kSub30HandlesEndOffset = 0x20;
    constexpr std::ptrdiff_t kSub30FreeSlotsBeginOffset = 0x2430;
    constexpr std::ptrdiff_t kSub30FreeSlotsEndOffset = 0x2438;

    constexpr std::ptrdiff_t kViewSceneHandleOffset = 0x24;
    constexpr std::ptrdiff_t kProbeSettingsFastModeOffset = 0x14;
    constexpr std::ptrdiff_t kProbeSettingsResetFrameOffset = 0x18;
    constexpr std::ptrdiff_t kProbeSettingsFadeInHystOffset = 0x20;
    constexpr std::ptrdiff_t kProbeSettingsAltHystOffset = 0x24;
    constexpr std::ptrdiff_t kProbeSettingsFadeOutHystOffset = 0x28;
    constexpr std::ptrdiff_t kProbeSettingsHystLowBoundOffset = 0x30;

    constexpr std::array<RE::TESFormID, 3> kAirlockVolumeLocalIds{ 0x837u, 0x878u, 0x8B7u };
    constexpr float kMountedProbeHysteresis = 0.01f;
    constexpr std::int64_t kVolumeEntryFastProbeWindowMs = 2000;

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

    constexpr std::int64_t kExitImgsPreserveWindowMs = 500;
    constexpr std::int64_t kProbeResetPreserveWindowMs = 500;
    constexpr std::int64_t kVolumeEntryAdaptWindowMs = 5000;

    std::atomic<bool> g_taskPending{};
    std::atomic<bool> g_airlockMounted{};
    std::atomic<bool> g_playerInAirlock{};
    std::atomic<bool> g_renderGraphReordered{};
    std::atomic<RE::TESFormID> g_fixtureIndex{};
    std::atomic<RE::TESFormID> g_roomId{};
    std::atomic<RE::TESFormID> g_lastPlayerCell{};
    std::array<std::atomic<RE::TESFormID>, 2> g_endpointCells{};
    std::array<std::atomic<std::uint32_t>, 3> g_airlockProbeHandles{ kInvalidHandle, kInvalidHandle, kInvalidHandle };
    std::atomic<std::uint32_t> g_lastAirlockVramSlot{ kInvalidSlot };
    std::atomic<bool> g_airlockSlotClaimed{};
    std::atomic<std::uint32_t> g_lastActiveSceneHandle{ kInvalidHandle };
    std::atomic<std::int64_t> g_preserveExitImgsUntilMs{};
    std::atomic<std::int64_t> g_preserveProbesUntilMs{};
    std::atomic<std::int64_t> g_fastProbeUntilMs{};
    std::atomic<std::int64_t> g_instantAdaptUntilMs{};
    std::atomic<bool> g_loggedExitCellImgs{};
    std::atomic<bool> g_loggedProbePreserve{};
    std::atomic<bool> g_loggedGiSuppress{};
    std::atomic<bool> g_loggedExtLightFilter{};
    std::atomic<std::uint32_t> g_frame0PackedCount{};

    [[nodiscard]] std::int64_t NowMs() noexcept
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }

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

    struct LocalObb
    {
        RE::NiPoint3 center{};
        RE::NiPoint3 halfExtents{};
        float qx{};
        float qy{};
        float qz{};
        float qw{ 1.0f };
        bool fromVolumeDb{};
    };

    struct ProbeKindSpec
    {
        const char* name;
        GetProbeNodeFn getter;
        std::ptrdiff_t volumeHandleOffset;
        std::ptrdiff_t halfExtentsOffset;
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

    struct SavedProbeSettings
    {
        bool hysteresisApplied{};
        bool forcedFastMode{};
        std::uint8_t origFastMode{};
        float origFadeInHyst{ 0.98f };
        float origAltHyst{ 0.98f };
        float origFadeOutHyst{ 0.98f };
        float origLowBound{ 0.70f };
    };

    // Main-thread (TaskQueue drain) owned state only.
    std::array<EndpointState, 2> g_endpoints{};
    SavedProbeIni g_probeIni{};
    std::optional<std::uint8_t> g_savedInstantLightAdapt{};
    bool g_playerInEndpointVolume{};

    // Render-prep thread (PrepareReflectionProbeHook) owned state only.
    SavedProbeSettings g_savedProbeSettings{};

    template <class T>
    [[nodiscard]] T ReadField(const std::byte* base, std::ptrdiff_t offset) noexcept
    {
        T value{};
        std::memcpy(&value, base + offset, sizeof(T));
        return value;
    }

    template <class T>
    void WriteField(std::byte* base, std::ptrdiff_t offset, const T& value) noexcept
    {
        std::memcpy(base + offset, &value, sizeof(T));
    }

    [[nodiscard]] float Distance(const RE::NiPoint3& a, const RE::NiPoint3& b) noexcept
    {
        const float dx = a.x - b.x;
        const float dy = a.y - b.y;
        const float dz = a.z - b.z;
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }

    [[nodiscard]] RE::NiPoint3 RotateByConjugateQuat(const RE::NiPoint3& v, float qx, float qy, float qz, float qw) noexcept
    {
        const float lenSq = qx * qx + qy * qy + qz * qz + qw * qw;
        if (lenSq <= 1e-6f) {
            return v;
        }
        const float invLen = 1.0f / std::sqrt(lenSq);
        const float x = -qx * invLen;
        const float y = -qy * invLen;
        const float z = -qz * invLen;
        const float w = qw * invLen;

        // v' = v + 2 * w * (q_xyz x v) + 2 * (q_xyz x (q_xyz x v))
        const float tx = 2.0f * (y * v.z - z * v.y);
        const float ty = 2.0f * (z * v.x - x * v.z);
        const float tz = 2.0f * (x * v.y - y * v.x);
        return {
            v.x + w * tx + (y * tz - z * ty),
            v.y + w * ty + (z * tx - x * tz),
            v.z + w * tz + (x * ty - y * tx),
        };
    }

    [[nodiscard]] bool IsMountedEndpoint(RE::TESFormID cellId) noexcept
    {
        return cellId != 0 &&
               (cellId == g_endpointCells[0].load() || cellId == g_endpointCells[1].load());
    }

    // Move [100] ReflectionProbe to [37] (right after [36] Lighting) in RenderSceneSubGraph before
    // MainRenderGraph builds, so newly captured Frame-0 cubemaps + SH are blended BEFORE [41] Probe
    // and [43] Indirect consume ReflectionCubemapArray_Blended and ReflectionProbeSHAtlas_Blended.
    [[nodiscard]] bool ReorderReflectionProbeSubGraph() noexcept
    {
        const auto tableAddr = REL::ID(kRenderSceneSubGraphId).address();
        const auto rpAddr = REL::ID(kReflectionProbePassId).address();
        if (!tableAddr || !rpAddr || rpAddr != tableAddr + kSourceReflectionProbeIndex * kRenderScenePassStride) {
            REX::WARN("[Continuity] Unexpected RenderSceneSubGraph layout; skipping ReflectionProbe reorder");
            return false;
        }

        auto* table = reinterpret_cast<std::byte*>(tableAddr);
        const auto* lightingName = ReadField<const char*>(table + kLightingPassIndex * kRenderScenePassStride, 0);
        const auto* rpName = ReadField<const char*>(table + kSourceReflectionProbeIndex * kRenderScenePassStride, 0);
        if (!lightingName || !rpName || std::strcmp(lightingName, "Lighting") != 0 ||
            std::strcmp(rpName, "ReflectionProbe") != 0) {
            REX::WARN("[Continuity] RenderSceneSubGraph pass names did not match expected slots; skipping reorder");
            return false;
        }

        std::array<std::byte, kRenderScenePassStride> savedRp{};
        std::memcpy(savedRp.data(), table + kSourceReflectionProbeIndex * kRenderScenePassStride,
            kRenderScenePassStride);
        std::memmove(table + (kTargetReflectionProbeIndex + 1) * kRenderScenePassStride,
            table + kTargetReflectionProbeIndex * kRenderScenePassStride,
            (kSourceReflectionProbeIndex - kTargetReflectionProbeIndex) * kRenderScenePassStride);
        std::memcpy(table + kTargetReflectionProbeIndex * kRenderScenePassStride, savedRp.data(),
            kRenderScenePassStride);
        REX::INFO("[Continuity] Reordered RenderSceneSubGraph: moved ReflectionProbe [{}] -> [{}] (after Lighting)",
            kSourceReflectionProbeIndex, kTargetReflectionProbeIndex);
        return true;
    }

    void SetInstantLightAdaptActive(bool active) noexcept
    {
        const auto addr = REL::ID(kInstantLightAdaptId).address();
        if (!addr) {
            return;
        }
        auto* flag = reinterpret_cast<std::uint8_t*>(addr);
        if (active) {
            if (!g_savedInstantLightAdapt) {
                g_savedInstantLightAdapt = *flag;
                *flag = 1u;
            }
            return;
        }
        if (g_savedInstantLightAdapt) {
            *flag = *g_savedInstantLightAdapt;
            g_savedInstantLightAdapt.reset();
        }
    }

    struct PreExposureSync
    {
        std::uint32_t scenes{};
        float value{};
    };

    struct StaleExteriorLight
    {
        std::uint8_t type{};
        float intensity{};
    };

    struct ProbeOverlapInfo
    {
        RE::NiPoint3 worldHalfExtents{};
        bool fromVolumeDb{};
    };

    [[nodiscard]] std::byte* ResolveDbSingleton(std::uint64_t relId) noexcept
    {
        const auto addr = REL::ID(relId).address();
        return addr ? *reinterpret_cast<std::byte* const*>(addr) : nullptr;
    }

    // Resolve a COW DB column row for a validated table index. Copy-on-write column slots are
    // 22-bit row-pool indices (< kMaxCowColumnSlot), independent of the table's generation capacity.
    [[nodiscard]] std::byte* ResolveCowRow(const std::byte* db, std::ptrdiff_t colOffset,
        std::uint32_t idx, std::size_t rowStride) noexcept
    {
        const auto* col = db ? ReadField<const std::byte*>(db, colOffset) : nullptr;
        if (!col) {
            return nullptr;
        }
        const auto* indexToSlot = ReadField<const std::uint32_t*>(col, kDbColIndexToSlotOffset);
        auto* rows = ReadField<std::byte*>(col, kDbColRowsOffset);
        if (!indexToSlot || !rows) {
            return nullptr;
        }
        const auto slot = indexToSlot[idx];
        return slot < kMaxCowColumnSlot ? rows + static_cast<std::ptrdiff_t>(slot) * rowStride : nullptr;
    }

    [[nodiscard]] std::optional<std::uint32_t> ValidateDbHandle(const std::byte* db, std::uint32_t handle) noexcept
    {
        if (!db || handle == kInvalidHandle) {
            return std::nullopt;
        }
        const auto capacity = ReadField<std::uint32_t>(db, kDbCapacityOffset);
        const auto* generations = ReadField<const std::uint8_t*>(db, kDbGenerationsOffset);
        const auto idx = handle & kHandleIndexMask;
        const auto gen = static_cast<std::uint8_t>(handle >> 24);
        if (!generations || capacity == 0 || idx >= capacity || gen == 0 || generations[idx] != gen) {
            return std::nullopt;
        }
        return idx;
    }

    // Copy the departing scene's live PreExposure (*pPreExposure in SceneDB+0xF8) atomically to
    // every other live scene slot so Frame 0 of the destination scene starts at the exact same
    // adapted PreExposure instead of a cold or stale value from an earlier visit.
    [[nodiscard]] PreExposureSync SyncPreExposureAcrossScenes(std::uint32_t sourceHandle) noexcept
    {
        const auto* sceneDb = ResolveDbSingleton(kSceneDbId);
        if (!sceneDb) {
            return {};
        }
        const auto capacity = ReadField<std::uint32_t>(sceneDb, kDbCapacityOffset);
        const auto* generations = ReadField<const std::uint8_t*>(sceneDb, kDbGenerationsOffset);
        if (!generations || capacity == 0) {
            return {};
        }

        const auto limit = std::min<std::uint32_t>(capacity, 32u);
        auto resolvePtr = [&](std::uint32_t idx) noexcept -> LONG* {
            if (idx >= limit || generations[idx] == 0) {
                return nullptr;
            }
            const auto* row = ResolveCowRow(sceneDb, kSceneDbPreExposureColOffset, idx, kPreExposureRowStride);
            return row ? ReadField<LONG*>(row, 0) : nullptr;
        };

        const auto sourceIdx = ValidateDbHandle(sceneDb, sourceHandle);
        if (!sourceIdx || *sourceIdx >= limit) {
            return {};
        }
        auto* sourcePtr = resolvePtr(*sourceIdx);
        if (!sourcePtr) {
            return {};
        }
        const LONG sourceBits = ::InterlockedCompareExchange(sourcePtr, 0, 0);
        float sourceVal = 0.0f;
        std::memcpy(&sourceVal, &sourceBits, sizeof(sourceVal));
        if (!std::isfinite(sourceVal) || sourceVal <= 0.1f || sourceVal >= 500.0f) {
            return {};
        }

        std::uint32_t copied = 0;
        for (std::uint32_t i = 0; i < limit; ++i) {
            if (i == *sourceIdx) {
                continue;
            }
            if (auto* dst = resolvePtr(i)) {
                (void)::InterlockedExchange(dst, sourceBits);
                ++copied;
            }
        }
        return { copied, sourceVal };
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

    void RefreshAirlockProbeHandles(RE::TESFormID fixtureIndex) noexcept
    {
        if (!fixtureIndex) {
            return;
        }
        for (std::size_t i = 0; i < kAirlockVolumeLocalIds.size(); ++i) {
            auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(fixtureIndex + kAirlockVolumeLocalIds[i]);
            auto* probe = GetRefReflectionProbe(ref);
            const auto handle = probe
                ? ReadField<std::uint32_t>(reinterpret_cast<const std::byte*>(probe), kReflectionProbeDbHandleOffset)
                : kInvalidHandle;
            g_airlockProbeHandles[i].store(handle);
        }
    }

    [[nodiscard]] bool IsAirlockProbeHandle(std::uint32_t handle) noexcept
    {
        if (handle == kInvalidHandle) {
            return false;
        }
        for (const auto& entry : g_airlockProbeHandles) {
            if (entry.load() == handle) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool IsLocalProbeHandle(std::uint32_t handle) noexcept
    {
        const auto* probeDb = ResolveDbSingleton(kReflectionProbeDbId);
        const auto idx = ValidateDbHandle(probeDb, handle);
        const auto* row = idx ? ResolveCowRow(probeDb, kProbeDbFlagsColOffset, *idx, kProbeFlagsRowStride) : nullptr;
        return row && static_cast<std::uint8_t>(row[0]) == 0 && static_cast<std::uint8_t>(row[1]) == 0;
    }

    [[nodiscard]] std::byte* ResolveProbeSettingsRow() noexcept
    {
        const auto* settingsDb = ResolveDbSingleton(kReflectionProbeSettingsDbId);
        if (!settingsDb) {
            return nullptr;
        }
        const auto capacity = ReadField<std::uint32_t>(settingsDb, kDbCapacityOffset);
        const auto* generations = ReadField<const std::uint8_t*>(settingsDb, kDbGenerationsOffset);
        if (!generations || capacity == 0) {
            return nullptr;
        }
        const auto limit = std::min<std::uint32_t>(capacity, 32u);
        for (std::uint32_t i = 0; i < limit; ++i) {
            if (generations[i] != 0) {
                return ResolveCowRow(settingsDb, kProbeSettingsDbColOffset, i, kProbeSettingsRowStride);
            }
        }
        return nullptr;
    }

    // Mirror low probe hysteresis and transient fast-capture mode directly into both the live
    // ReflectionProbeSettingsDB row (read by BlendAllReflectionProbesRenderPass) and the per-frame
    // stack settings copy passed to PrepareReflectionProbe, because updating the Display INI alone
    // does not propagate into ReflectionProbeSettingsDB until SetFastCaptureMode runs.
    void SyncReflectionProbeSettings(std::byte* stackSettings) noexcept
    {
        const bool mounted = g_airlockMounted.load();
        auto* dbRow = ResolveProbeSettingsRow();
        if (mounted) {
            if (dbRow && !g_savedProbeSettings.hysteresisApplied) {
                g_savedProbeSettings.origFadeInHyst = ReadField<float>(dbRow, kProbeSettingsFadeInHystOffset);
                g_savedProbeSettings.origAltHyst = ReadField<float>(dbRow, kProbeSettingsAltHystOffset);
                g_savedProbeSettings.origFadeOutHyst = ReadField<float>(dbRow, kProbeSettingsFadeOutHystOffset);
                g_savedProbeSettings.origLowBound = ReadField<float>(dbRow, kProbeSettingsHystLowBoundOffset);
                g_savedProbeSettings.hysteresisApplied = true;
                REX::INFO("[Continuity] Applied ReflectionProbeSettingsDB hysteresis ({:.3f}/{:.3f}/{:.3f}/{:.3f} -> {:.3f})",
                    g_savedProbeSettings.origFadeInHyst, g_savedProbeSettings.origAltHyst,
                    g_savedProbeSettings.origFadeOutHyst, g_savedProbeSettings.origLowBound, kMountedProbeHysteresis);
            }
            auto applyHysteresis = [](std::byte* target) noexcept {
                if (!target) {
                    return;
                }
                WriteField(target, kProbeSettingsFadeInHystOffset, kMountedProbeHysteresis);
                WriteField(target, kProbeSettingsAltHystOffset, kMountedProbeHysteresis);
                WriteField(target, kProbeSettingsFadeOutHystOffset, kMountedProbeHysteresis);
                WriteField(target, kProbeSettingsHystLowBoundOffset, kMountedProbeHysteresis);
            };
            applyHysteresis(dbRow);
            applyHysteresis(stackSettings);

            const auto now = NowMs();
            const bool wantFastMode = now < g_fastProbeUntilMs.load() || now < g_preserveProbesUntilMs.load();
            if (wantFastMode) {
                if (!g_savedProbeSettings.forcedFastMode) {
                    g_savedProbeSettings.origFastMode = dbRow
                        ? ReadField<std::uint8_t>(dbRow, kProbeSettingsFastModeOffset)
                        : 0u;
                    g_savedProbeSettings.forcedFastMode = true;
                }
                if (dbRow) {
                    WriteField<std::uint8_t>(dbRow, kProbeSettingsFastModeOffset, 1u);
                }
                if (stackSettings) {
                    WriteField<std::uint8_t>(stackSettings, kProbeSettingsFastModeOffset, 1u);
                }
            } else if (g_savedProbeSettings.forcedFastMode) {
                if (dbRow) {
                    WriteField(dbRow, kProbeSettingsFastModeOffset, g_savedProbeSettings.origFastMode);
                }
                if (stackSettings) {
                    WriteField(stackSettings, kProbeSettingsFastModeOffset, g_savedProbeSettings.origFastMode);
                }
                g_savedProbeSettings.forcedFastMode = false;
            }
            return;
        }

        if (g_savedProbeSettings.forcedFastMode) {
            if (dbRow) {
                WriteField(dbRow, kProbeSettingsFastModeOffset, g_savedProbeSettings.origFastMode);
            }
            g_savedProbeSettings.forcedFastMode = false;
        }
        if (g_savedProbeSettings.hysteresisApplied) {
            if (dbRow) {
                WriteField(dbRow, kProbeSettingsFadeInHystOffset, g_savedProbeSettings.origFadeInHyst);
                WriteField(dbRow, kProbeSettingsAltHystOffset, g_savedProbeSettings.origAltHyst);
                WriteField(dbRow, kProbeSettingsFadeOutHystOffset, g_savedProbeSettings.origFadeOutHyst);
                WriteField(dbRow, kProbeSettingsHystLowBoundOffset, g_savedProbeSettings.origLowBound);
            }
            g_savedProbeSettings.hysteresisApplied = false;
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
                            const auto now = NowMs();
                            g_preserveExitImgsUntilMs = now + kExitImgsPreserveWindowMs;
                            g_preserveProbesUntilMs = now + kProbeResetPreserveWindowMs;
                            g_playerInAirlock = true;
                            g_airlockSlotClaimed = false;
                            g_instantAdaptUntilMs = 0;
                            g_loggedExitCellImgs = false;
                            g_loggedProbePreserve = false;
                            g_loggedExtLightFilter = false;
                            RefreshAirlockProbeHandles(g_fixtureIndex.load());
                            const auto sync = SyncPreExposureAcrossScenes(g_lastActiveSceneHandle.load());
                            REX::INFO("[Continuity] Preserved chamber IMGS+EnvData on exit to {:08X} (from {:08X}) syncedPreExp={:.3f} (scenes={})",
                                nextCellId, roomId, sync.value, sync.scenes);
                        }
                        return Original(roomCell);
                    }
                } else if (nextCellId == roomId && IsMountedEndpoint(prevCellId)) {
                    if constexpr (CallOffset == kMovePlayerCellImageSpaceCallOffset) {
                        const auto now = NowMs();
                        g_preserveProbesUntilMs = now + kProbeResetPreserveWindowMs;
                        g_playerInAirlock = true;
                        g_airlockSlotClaimed = false;
                        g_instantAdaptUntilMs = 0;
                        g_loggedProbePreserve = false;
                        g_loggedExtLightFilter = false;
                        RefreshAirlockProbeHandles(g_fixtureIndex.load());
                        const auto sync = SyncPreExposureAcrossScenes(g_lastActiveSceneHandle.load());
                        REX::INFO("[Continuity] Synced PreExposure on entry to {:08X} (from {:08X}) preExp={:.3f} (scenes={})",
                            roomId, prevCellId, sync.value, sync.scenes);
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
            if (untilMs != 0 && roomId != 0 && cell && cell->GetFormID() != roomId && NowMs() < untilMs) {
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

    struct ProbeRuntimeTables
    {
        std::uint32_t capacity{};
        const std::uint8_t* generations{};
        std::byte* fadeTable{};
        std::byte* countTable{};
        const std::byte* jobTable{};
        const std::byte* stateTable{};
        const std::byte* slotTable{};

        [[nodiscard]] bool Valid() const noexcept
        {
            return capacity != 0 && generations && fadeTable && countTable && jobTable && stateTable && slotTable;
        }
    };

    [[nodiscard]] ProbeRuntimeTables ResolveProbeRuntimeTables() noexcept
    {
        const auto* probeDb = ResolveDbSingleton(kReflectionProbeDbId);
        if (!probeDb) {
            return {};
        }
        const auto* runtime = ReadField<const std::byte*>(probeDb, kProbeDbRuntimeOffset);
        if (!runtime) {
            return {};
        }
        auto resolveTable = [&](std::ptrdiff_t fieldOffset) noexcept -> std::byte* {
            const auto* holder = ReadField<const std::byte*>(runtime, fieldOffset);
            return holder ? ReadField<std::byte*>(holder, kProbeRuntimeArrayDataOffset) : nullptr;
        };
        return {
            .capacity = ReadField<std::uint32_t>(probeDb, kDbCapacityOffset),
            .generations = ReadField<const std::uint8_t*>(probeDb, kDbGenerationsOffset),
            .fadeTable = resolveTable(kProbeRuntimeFadeStateOffset),
            .countTable = resolveTable(kProbeRuntimeCaptureCountOffset),
            .jobTable = resolveTable(kProbeRuntimeCaptureJobOffset),
            .stateTable = resolveTable(kProbeRuntimeStateOffset),
            .slotTable = resolveTable(kProbeRuntimeVramSlotOffset),
        };
    }

    // Track the converged VRAM cubemap/SH slot held by our active airlock probe outside handoff windows
    // so AllocVramSlotHook can hand that exact slot (with converged EV4 SH) to the arriving airlock probe.
    void RecordActiveAirlockVramSlot(const std::byte* sub30) noexcept
    {
        if (!sub30 || !g_airlockMounted.load() || NowMs() < g_preserveProbesUntilMs.load()) {
            return;
        }
        const auto tables = ResolveProbeRuntimeTables();
        if (!tables.Valid()) {
            return;
        }
        const auto* begin = ReadField<const std::uint32_t*>(sub30, kSub30HandlesBeginOffset);
        const auto* end = ReadField<const std::uint32_t*>(sub30, kSub30HandlesEndOffset);
        if (!begin || !end || end <= begin) {
            return;
        }

        const auto count = std::min<std::size_t>(static_cast<std::size_t>(end - begin), 256u);
        std::uint32_t soleLocalSlot = kInvalidSlot;
        std::size_t localCount = 0;
        for (std::size_t i = 0; i < count; ++i) {
            const auto handle = begin[i];
            if (handle == kInvalidHandle) {
                continue;
            }
            const auto idx = handle & kHandleIndexMask;
            const auto gen = static_cast<std::uint8_t>(handle >> 24);
            if (idx >= tables.capacity || gen == 0 || tables.generations[idx] != gen) {
                continue;
            }
            const auto captureCount = ReadField<std::uint32_t>(tables.countTable, static_cast<std::ptrdiff_t>(idx) * 8);
            const auto vramSlot = ReadField<std::uint32_t>(tables.slotTable, static_cast<std::ptrdiff_t>(idx) * 4);
            if (captureCount == 0 || vramSlot == kInvalidSlot) {
                continue;
            }
            if (IsAirlockProbeHandle(handle)) {
                g_lastAirlockVramSlot.store(vramSlot);
                return;
            }
            if (IsLocalProbeHandle(handle)) {
                ++localCount;
                soleLocalSlot = vramSlot;
            }
        }
        if (localCount == 1 && soleLocalSlot != kInvalidSlot) {
            g_lastAirlockVramSlot.store(soleLocalSlot);
        }
    }

    [[nodiscard]] std::optional<StaleExteriorLight> MatchStaleExteriorLight(std::uint32_t handle) noexcept
    {
        const auto* lightDb = ResolveDbSingleton(kLightDbId);
        const auto idx = ValidateDbHandle(lightDb, handle);
        if (!idx) {
            return std::nullopt;
        }
        const auto* flagsRow = ResolveCowRow(lightDb, kLightDbFlagsColOffset, *idx, kLightDbRowStride);
        const auto* colorRow = ResolveCowRow(lightDb, kLightDbColorColOffset, *idx, kLightDbRowStride);
        if (!flagsRow || !colorRow || ReadField<std::uint8_t>(flagsRow, 0x11) != 0) {
            return std::nullopt;
        }
        const auto fade = ReadField<float>(colorRow, 0x0C);
        const auto baseInt = ReadField<float>(colorRow, 0x10);
        const auto altInt = ReadField<float>(colorRow, 0x14);
        const auto effInt = (altInt > 0.0f && altInt < baseInt) ? altInt : baseInt;
        const auto scaled = fade * effInt;
        if (scaled <= kExteriorLightIntensityThreshold) {
            return std::nullopt;
        }
        return StaleExteriorLight{ ReadField<std::uint8_t>(flagsRow, 0x08), scaled };
    }

    // Skip packing stale non-EV-clamped high-intensity exterior space lights that transiently remain in
    // view->bindings->lightHandles on Frame 0 after exiting Chamber into a space-mounted station with
    // exterior models retained (e.g. The Eye exterior 0001285A -> ~4.57M lumens on Frame 0).
    struct PackSceneLightHook
    {
        static void Modified(const std::uint32_t* lightHandlePtr, void* packedList, void* viewCtx, void* arg4,
            std::uint32_t arg5, std::uint8_t arg6)
        {
            if (lightHandlePtr && g_airlockMounted.load() && NowMs() < g_preserveProbesUntilMs.load()) {
                if (const auto match = MatchStaleExteriorLight(*lightHandlePtr)) {
                    if (!g_loggedExtLightFilter.exchange(true)) {
                        REX::INFO("[Continuity] Filtered stale non-EV-clamped exterior light on handoff: handle={:08X} type={} intensity={:.1f}",
                            *lightHandlePtr, match->type, match->intensity);
                    }
                    return;
                }
            }
            Original(lightHandlePtr, packedList, viewCtx, arg4, arg5, arg6);
        }

        inline static REL::THook Original{ REL::ID(kSceneSetupPrepareId), kPackSceneLightCallOffset, Modified };
    };

    // Track the live scene handle from SceneSetupRenderPass_Prepare, synchronize ReflectionProbeSettingsDB
    // hysteresis/fast-capture settings, record the active airlock probe VRAM slot, and prevent
    // forceResetFrame (settings+0x18) from wiping warm probe cubemaps across airlock handoffs.
    struct PrepareReflectionProbeHook
    {
        static void Modified(void* sub30, std::uint32_t camArg, std::byte* settings, const std::byte* view)
        {
            if (view) {
                const auto sceneHandle = ReadField<std::uint32_t>(view, kViewSceneHandleOffset);
                if (sceneHandle != kInvalidHandle) {
                    g_lastActiveSceneHandle.store(sceneHandle);
                }
            }
            SyncReflectionProbeSettings(settings);
            if (settings) {
                const auto untilMs = g_preserveProbesUntilMs.load();
                if (untilMs != 0 && NowMs() < untilMs) {
                    const auto prevResetFrame = ReadField<std::uint32_t>(settings, kProbeSettingsResetFrameOffset);
                    if (prevResetFrame != kNoProbeResetFrame) {
                        WriteField(settings, kProbeSettingsResetFrameOffset, kNoProbeResetFrame);
                        if (!g_loggedProbePreserve.exchange(true)) {
                            REX::INFO("[Continuity] Suppressed reflection probe resetFrame={} across airlock handoff",
                                prevResetFrame);
                        }
                    }
                }
            }
            RecordActiveAirlockVramSlot(reinterpret_cast<const std::byte*>(sub30));
            Original(sub30, camArg, settings, view);
        }

        inline static REL::THook Original{ REL::ID(kSceneSetupPrepareId), kPrepareReflectionProbeCallOffset, Modified };
    };

    // ThinDeferredLighting unconditionally samples ReflectionProbeSHAtlas_Blended[vramSlot] during probe
    // capture (even on Frame 0). Steering the LIFO free-list [sub30+0x2430..+0x2438] so the Global probe
    // never steals the departing airlock probe's slot and the arriving airlock probe reuses it prevents
    // stale host-station SH contamination and seeds converged EV4 multi-bounce SH on Frame 0.
    struct AllocVramSlotHook
    {
        static void Modified(std::byte* sub30, const std::byte* probeEntry, std::uint8_t allocFlag)
        {
            if (allocFlag != 0 && sub30 && probeEntry && g_airlockMounted.load() && !g_airlockSlotClaimed.load()) {
                const auto preserveUntil = g_preserveProbesUntilMs.load();
                const auto targetSlot = g_lastAirlockVramSlot.load();
                if (preserveUntil != 0 && targetSlot != kInvalidSlot && NowMs() < preserveUntil) {
                    auto* begin = ReadField<std::uint32_t*>(sub30, kSub30FreeSlotsBeginOffset);
                    auto* end = ReadField<std::uint32_t*>(sub30, kSub30FreeSlotsEndOffset);
                    if (begin && end > begin && static_cast<std::size_t>(end - begin) <= 64u) {
                        const auto handle = ReadField<std::uint32_t>(probeEntry, 0);
                        if (!IsLocalProbeHandle(handle)) {
                            if (*(end - 1) == targetSlot && (end - begin) >= 2) {
                                std::swap(*(end - 1), *(end - 2));
                            }
                        } else if (auto* it = std::find(begin, end, targetSlot); it != end) {
                            std::swap(*it, *(end - 1));
                            g_airlockSlotClaimed = true;
                            REX::INFO("[Continuity] Reused converged airlock VRAM slot={} for handle={:08X} (exactMatch={})",
                                targetSlot, handle, IsAirlockProbeHandle(handle) ? 1 : 0);
                        }
                    }
                }
            }
            Original(sub30, probeEntry, allocFlag);
        }

        inline static REL::THook Original{ REL::ID(kPrepareReflectionProbeId), kAllocProbeVramSlotCallOffset, Modified };
    };

    struct Frame0ProbeInfo
    {
        std::uint32_t probeIdx{};
        std::uint32_t vramSlot{};
        std::uint32_t startFace{};
        std::uint32_t endFace{};
    };

    [[nodiscard]] std::optional<Frame0ProbeInfo> MatchFrame0CaptureProbe(
        const ProbeRuntimeTables& tables, std::uint32_t probeHandle) noexcept
    {
        if (probeHandle == kInvalidHandle) {
            return std::nullopt;
        }
        const auto probeIdx = probeHandle & kHandleIndexMask;
        const auto probeGen = static_cast<std::uint8_t>(probeHandle >> 24);
        if (probeIdx >= tables.capacity || probeGen == 0 || tables.generations[probeIdx] != probeGen) {
            return std::nullopt;
        }
        const auto countOff = static_cast<std::ptrdiff_t>(probeIdx) * 8;
        const auto jobOff = static_cast<std::ptrdiff_t>(probeIdx) * 12;
        const auto slotOff = static_cast<std::ptrdiff_t>(probeIdx) * 4;
        const auto captureCount = ReadField<std::uint32_t>(tables.countTable, countOff);
        const auto state = ReadField<std::uint8_t>(tables.stateTable, static_cast<std::ptrdiff_t>(probeIdx));
        const auto jobFlags = ReadField<std::uint32_t>(tables.jobTable, jobOff);
        const auto startFace = ReadField<std::uint32_t>(tables.jobTable, jobOff + 4);
        const auto endFace = ReadField<std::uint32_t>(tables.jobTable, jobOff + 8);
        const auto vramSlot = ReadField<std::uint32_t>(tables.slotTable, slotOff);
        if (captureCount == 0 && state == 0 && (jobFlags & 1u) != 0 &&
            startFace == 0 && endFace >= 5 && vramSlot != kInvalidSlot) {
            return Frame0ProbeInfo{ probeIdx, vramSlot, startFace, endFace };
        }
        return std::nullopt;
    }

    struct ThreadFrame0Alloc
    {
        std::array<std::uint32_t, 64> indices{};
        std::size_t count{};

        void Clear() noexcept { count = 0; }

        [[nodiscard]] bool Contains(std::uint32_t probeIdx) const noexcept
        {
            for (std::size_t i = 0; i < count; ++i) {
                if (indices[i] == probeIdx) {
                    return true;
                }
            }
            return false;
        }
    };

    thread_local ThreadFrame0Alloc g_frame0Alloc{};

    // AllocatePackedProbeBuffers (0x291EB90) counts probes with captureCount > 0 before ProbePack runs
    // to size the PackedProbeData GPU staging arrays ([out+0x40..0x70]). Temporarily mark qualifying
    // Frame-0 6-face probes as captureCount = 1 here so the exact matching slots are allocated before
    // ProbePack packs them, then restore captureCount = 0 immediately.
    struct AllocPackedProbesHook
    {
        static void* Modified(void* allocator, const std::byte* sub30)
        {
            g_frame0Alloc.Clear();
            if (!g_airlockMounted.load() || !g_renderGraphReordered.load() || !sub30) {
                return Original(allocator, sub30);
            }
            const auto tables = ResolveProbeRuntimeTables();
            if (!tables.Valid()) {
                return Original(allocator, sub30);
            }
            const auto* begin = ReadField<const std::uint32_t*>(sub30, kSub30HandlesBeginOffset);
            const auto* end = ReadField<const std::uint32_t*>(sub30, kSub30HandlesEndOffset);
            if (!begin || !end || end <= begin) {
                return Original(allocator, sub30);
            }

            const auto count = std::min<std::size_t>(static_cast<std::size_t>(end - begin), 256u);
            for (std::size_t i = 0; i < count && g_frame0Alloc.count < g_frame0Alloc.indices.size(); ++i) {
                if (const auto match = MatchFrame0CaptureProbe(tables, begin[i])) {
                    WriteField<std::uint32_t>(tables.countTable, static_cast<std::ptrdiff_t>(match->probeIdx) * 8, 1u);
                    g_frame0Alloc.indices[g_frame0Alloc.count++] = match->probeIdx;
                }
            }
            const REX::TScopeExit restore([&]() noexcept {
                for (std::size_t i = 0; i < g_frame0Alloc.count; ++i) {
                    WriteField<std::uint32_t>(
                        tables.countTable, static_cast<std::ptrdiff_t>(g_frame0Alloc.indices[i]) * 8, 0u);
                }
            });
            return Original(allocator, sub30);
        }

        inline static REL::THook Original{ REL::ID(kSceneSetupPrepareId), kAllocPackedProbesCallOffset, Modified };
    };

    // When RenderSceneSubGraph has moved ReflectionProbe ahead of Probe/Indirect, a freshly allocated
    // probe whose full 6 faces [0..5] are queued for capture this frame will be rendered and 100%-snapped
    // into ReflectionCubemapArray_Blended + ReflectionProbeSHAtlas_Blended BEFORE Indirect runs on Frame 0.
    // Temporarily satisfy ProbePack's captureCount > 0 check and fadeWeight = 1.0 ONLY for probes whose
    // buffer slot was reserved in AllocPackedProbesHook on this thread, then restore captureCount=0 and
    // fadeWeight=0.0 before returning so BlendAllReflectionProbes still treats it as a clean Frame-0 snap.
    struct ProbePackHook
    {
        static void Modified(void* packCtx, std::uint32_t probeHandle, std::uint32_t idx)
        {
            if (g_frame0Alloc.count == 0 || probeHandle == kInvalidHandle) {
                Original(packCtx, probeHandle, idx);
                return;
            }
            const auto probeIdx = probeHandle & kHandleIndexMask;
            if (!g_frame0Alloc.Contains(probeIdx)) {
                Original(packCtx, probeHandle, idx);
                return;
            }
            const auto tables = ResolveProbeRuntimeTables();
            const auto match = tables.Valid() ? MatchFrame0CaptureProbe(tables, probeHandle) : std::nullopt;
            if (match) {
                const auto countOff = static_cast<std::ptrdiff_t>(match->probeIdx) * 8;
                const auto origFade = ReadField<float>(tables.fadeTable, countOff + 4);
                WriteField<std::uint32_t>(tables.countTable, countOff, 1u);
                WriteField<float>(tables.fadeTable, countOff + 4, 1.0f);
                const REX::TScopeExit restore([&]() noexcept {
                    WriteField<std::uint32_t>(tables.countTable, countOff, 0u);
                    WriteField<float>(tables.fadeTable, countOff + 4, origFade);
                });
                const auto n = g_frame0PackedCount.fetch_add(1u) + 1u;
                if (n <= 16u) {
                    REX::INFO("[Continuity] Frame-0 immediate probe pack #{}: handle={:08X} slot={} faces={}..{}",
                        n, probeHandle, match->vramSlot, match->startFace, match->endFace);
                }
                Original(packCtx, probeHandle, idx);
                return;
            }

            Original(packCtx, probeHandle, idx);
        }

        inline static REL::THook Original{ REL::ID(kSceneSetupPrepareId), kProbePackCallOffset, Modified };
    };

    // Stations with baked precomputed GI grids (e.g. The Eye 0001285B, LightingDB+0xE8 byte 0 != 0)
    // occlude our dynamically mounted airlock in Indirect_s3_v0 because the station's baked GI predates
    // the passage geometry and lights. Clear bHasPrecomputedGI (+0x8C) and volume count (+0x98) ONLY
    // while inside the mounted airlock / handoff so Indirect uses our live local reflection probe just
    // like Chamber, leaving the rest of the host station's baked GI untouched.
    struct BuildIndirectHeaderHook
    {
        static std::byte* Modified(std::byte* outBuf, const std::byte* view, std::uint8_t mode, std::uint8_t flag)
        {
            auto* result = Original(outBuf, view, mode, flag);
            if (result && g_airlockMounted.load() &&
                (g_playerInAirlock.load() || NowMs() < g_preserveProbesUntilMs.load())) {
                const auto hasGi = ReadField<std::uint32_t>(result, kIndirectHeaderHasGiOffset);
                if (hasGi != 0) {
                    WriteField<std::uint32_t>(result, kIndirectHeaderHasGiOffset, 0u);
                    WriteField<std::uint32_t>(result, kIndirectHeaderGiCountOffset, 0u);
                    if (!g_loggedGiSuppress.exchange(true)) {
                        REX::INFO("[Continuity] Suppressed host baked GI grid (hasGi={}) inside mounted airlock", hasGi);
                    }
                }
            }
            return result;
        }

        inline static REL::THook Original{ REL::ID(kSceneSetupPrepareId), kBuildIndirectHeaderCallOffset, Modified };
    };

    // While the airlock is mounted, supply Cell_ShipInteriorCube.dds as the shared SceneNodeDB+0x138
    // Global IBL fallback cubemap across Ship, Chamber and Station.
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
            // Raise maxCaptures to 4 (32 VRAM slots; AllocatePackedProbeBuffers scales dynamically by
            // 6 * captureJobCount) so full-cell probe cycles settle in ~50-65 ms, and render all 6 faces
            // per capture with 0.01 fade-in hysteresis mirrored into ReflectionProbeSettingsDB.
            g_probeIni.maxCaptures = ApplyIniSetting<std::int32_t>("iReflectionProbesMaxCapturesPerFrame:Display", 4);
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
        WriteField(bsLight, kBsLightFadeOffset, 0.0f);
        WriteField(bsLight, kBsLightBaseIntensityOffset, 0.0f);
        WriteField(bsLight, kBsLightAltIntensityOffset, 0.0f);
        WriteField<std::uint8_t>(bsLight, kBsLightDirtyByteOffset, 1u);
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
            WriteField(bsLight, kBsLightFadeOffset, orig.fade);
            WriteField(bsLight, kBsLightBaseIntensityOffset, orig.baseIntensity);
            WriteField(bsLight, kBsLightAltIntensityOffset, orig.altIntensity);
            WriteField<std::uint8_t>(bsLight, kBsLightDirtyByteOffset, 1u);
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

    // Read a probe's local OBB from VolumeDB (matching BSReflectionProbe::GetOBB 0x2496F10 and
    // BSDiffuseProbe::UpdateWorldData 0x2482EA0), falling back to the inline halfExtents field.
    [[nodiscard]] LocalObb ReadProbeLocalObb(const RE::NiAVObject* probe, const ProbeKindSpec& spec) noexcept
    {
        const auto* raw = reinterpret_cast<const std::byte*>(probe);
        LocalObb obb{
            .center = {},
            .halfExtents = ReadField<RE::NiPoint3>(raw, spec.halfExtentsOffset),
            .qx = 0.0f,
            .qy = 0.0f,
            .qz = 0.0f,
            .qw = 1.0f,
            .fromVolumeDb = false,
        };

        const auto handle = ReadField<std::uint32_t>(raw, spec.volumeHandleOffset);
        if (handle == kInvalidHandle) {
            return obb;
        }
        const auto* volDb = ResolveDbSingleton(kVolumeDbId);
        if (!volDb) {
            return obb;
        }
        const auto idx = handle & kHandleIndexMask;
        const auto gen = static_cast<std::uint8_t>(handle >> 24);
        const auto* gens = ReadField<const std::uint8_t*>(volDb, kVolumeDbGenerationsOffset);
        if (idx >= kVolumeDbCapacity || gen == 0 || !gens || gens[idx] != gen) {
            return obb;
        }
        const auto* col = ReadField<const std::byte*>(volDb, kVolumeDbObbColOffset);
        const auto* inner = col ? ReadField<const std::byte*>(col, 0x08) : nullptr;
        const auto* rows = inner ? ReadField<const std::byte*>(inner, 0x08) : nullptr;
        if (!rows) {
            return obb;
        }
        const auto* entry = rows + static_cast<std::ptrdiff_t>(idx) * kVolumeDbObbStride;
        obb.center = ReadField<RE::NiPoint3>(entry, 0x00);
        obb.halfExtents = ReadField<RE::NiPoint3>(entry, 0x0C);
        obb.qx = ReadField<float>(entry, 0x18);
        obb.qy = ReadField<float>(entry, 0x1C);
        obb.qz = ReadField<float>(entry, 0x20);
        obb.qw = ReadField<float>(entry, 0x24);
        obb.fromVolumeDb = true;
        return obb;
    }

    // Test whether a BSReflectionProbe or BSDiffuseProbe's VolumeDB OBB overlaps the mounted airlock box.
    [[nodiscard]] std::optional<ProbeOverlapInfo> CheckProbeAirlockOverlap(
        const RE::NiAVObject* probe, const ProbeKindSpec& spec, std::size_t side, const EndpointFrame& frame) noexcept
    {
        const float scale = std::abs(probe->world.scale);
        const auto obb = ReadProbeLocalObb(probe, spec);
        if (scale <= 1e-4f || obb.halfExtents.x <= 0.0f || obb.halfExtents.y <= 0.0f || obb.halfExtents.z <= 0.0f) {
            return std::nullopt;
        }
        const float invScale = 1.0f / scale;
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
                    const auto nodeLocal = (invRot * (frame.ToWorld(cornerLocal) - p)) * invScale;
                    const auto obbLocal = RotateByConjugateQuat(nodeLocal - obb.center, obb.qx, obb.qy, obb.qz, obb.qw);
                    minX = std::min(minX, obbLocal.x);
                    minY = std::min(minY, obbLocal.y);
                    minZ = std::min(minZ, obbLocal.z);
                    maxX = std::max(maxX, obbLocal.x);
                    maxY = std::max(maxY, obbLocal.y);
                    maxZ = std::max(maxZ, obbLocal.z);
                }
            }
        }
        const float localMargin = kProbeOverlapMargin * invScale;
        if (maxX < -(obb.halfExtents.x + localMargin) || minX > (obb.halfExtents.x + localMargin) ||
            maxY < -(obb.halfExtents.y + localMargin) || minY > (obb.halfExtents.y + localMargin) ||
            maxZ < -(obb.halfExtents.z + localMargin) || minZ > (obb.halfExtents.z + localMargin)) {
            return std::nullopt;
        }
        return ProbeOverlapInfo{
            .worldHalfExtents = { obb.halfExtents.x * scale, obb.halfExtents.y * scale, obb.halfExtents.z * scale },
            .fromVolumeDb = obb.fromVolumeDb,
        };
    }

    void IsolateProbeKind(std::size_t side, EndpointState& state, const ProbeKindSpec& spec,
        std::unordered_map<RE::TESFormID, SavedProbe>& saved)
    {
        const auto airlockCenter = AirlockCenterWorld(side, state.frame);
        for (const auto id : state.candidateProbeRefs) {
            auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
            auto* probe = spec.getter(ref);
            if (!probe) {
                continue;
            }
            if (const auto it = saved.find(id); it != saved.end()) {
                if (probe->local.scale > kIsolatedProbeScale * 2.0f) {
                    ApplyProbeIsolation(probe, it->second);
                }
                continue;
            }
            const auto overlap = CheckProbeAirlockOverlap(probe, spec, side, state.frame);
            if (!overlap) {
                continue;
            }
            const float dist = Distance(probe->world.translate, airlockCenter);
            const SavedProbe orig{ probe->local, probe->flags };
            saved.emplace(id, orig);
            ApplyProbeIsolation(probe, orig);
            REX::INFO("[Continuity] Isolated foreign {} side={} cell={:08X} ref={:08X} dist={:.2f} half=({:.2f},{:.2f},{:.2f}) volDb={} origScale={:.3f}",
                spec.name, side, state.cellId, id, dist,
                overlap->worldHalfExtents.x, overlap->worldHalfExtents.y, overlap->worldHalfExtents.z,
                overlap->fromVolumeDb ? 1 : 0, orig.local.scale);
        }
    }

    void IsolateEndpointProbes(std::size_t side, EndpointState& state)
    {
        if (!state.frame.valid || state.candidateProbeRefs.empty()) {
            return;
        }
        static constexpr ProbeKindSpec kReflectionSpec{
            "ReflectionProbe", GetRefReflectionProbe, kReflectionProbeVolumeHandleOffset, kReflectionProbeHalfExtentsOffset
        };
        static constexpr ProbeKindSpec kDiffuseSpec{
            "DiffuseProbe", GetRefDiffuseProbe, kDiffuseProbeVolumeHandleOffset, kDiffuseProbeHalfExtentsOffset
        };
        IsolateProbeKind(side, state, kReflectionSpec, state.savedReflectionProbes);
        IsolateProbeKind(side, state, kDiffuseSpec, state.savedDiffuseProbes);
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
            SetInstantLightAdaptActive(false);
            SetProbeConvergenceActive(false);
            g_airlockMounted = false;
            g_playerInAirlock = false;
            g_loggedGiSuppress = false;
            g_preserveExitImgsUntilMs = 0;
            g_preserveProbesUntilMs = 0;
            g_fastProbeUntilMs = 0;
            g_instantAdaptUntilMs = 0;
            g_fixtureIndex = 0;
            g_roomId = 0;
            g_lastPlayerCell = 0;
            g_lastActiveSceneHandle = kInvalidHandle;
            g_lastAirlockVramSlot = kInvalidSlot;
            g_airlockSlotClaimed = false;
            for (auto& handle : g_airlockProbeHandles) {
                handle.store(kInvalidHandle);
            }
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
        RefreshAirlockProbeHandles(fixtureIndex);
        const bool anyMounted = g_endpointCells[0].load() != 0 || g_endpointCells[1].load() != 0;
        g_airlockMounted = anyMounted;
        SetProbeConvergenceActive(anyMounted);

        // Drive rapid GPU exposure convergence (bInstantLightAdapt = 1 -> 0.8/frame) when walking
        // from a bright/dark host interior into our fixed-EV4 airlock PostEffectVolume so PreExposure
        // finishes settling long before reaching the threshold or crossing into the chamber.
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
            const auto now = NowMs();
            g_instantAdaptUntilMs = now + kVolumeEntryAdaptWindowMs;
            g_fastProbeUntilMs = now + kVolumeEntryFastProbeWindowMs;
            SetInstantLightAdaptActive(true);
            REX::INFO("[Continuity] Entered airlock volume in cell={:08X}; enabled bInstantLightAdapt ({}ms) + fastProbe ({}ms)",
                playerCellId, kVolumeEntryAdaptWindowMs, kVolumeEntryFastProbeWindowMs);
        }
        g_playerInEndpointVolume = inEndpointVolume;
        g_playerInAirlock = anyMounted && (inEndpointVolume || playerCellId == roomId);

        if (const auto adaptUntil = g_instantAdaptUntilMs.load(); adaptUntil != 0) {
            if (anyMounted && inEndpointVolume && NowMs() < adaptUntil) {
                SetInstantLightAdaptActive(true);
            } else {
                g_instantAdaptUntilMs = 0;
                SetInstantLightAdaptActive(false);
            }
        } else {
            SetInstantLightAdaptActive(false);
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
        } catch (const std::exception& error) {
            g_taskPending = false;
            REX::ERROR("[Continuity] Failed to queue main-thread tick: {}", error.what());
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
        !CellImageSpace::Original.GetEnabled() || !PackSceneLightHook::Original.GetEnabled() ||
        !PrepareReflectionProbeHook::Original.GetEnabled() || !AllocVramSlotHook::Original.GetEnabled() ||
        !AllocPackedProbesHook::Original.GetEnabled() || !ProbePackHook::Original.GetEnabled() ||
        !BuildIndirectHeaderHook::Original.GetEnabled() || !SkyFallbackCubemapInterior::Original.GetEnabled() ||
        !SkyFallbackCubemapExterior::Original.GetEnabled() || !SkyFallbackCubemapDefault::Original.GetEnabled()) {
        REX::ERROR("[Continuity] Required continuity hooks failed to install");
        return false;
    }
    if (!REL::ID(kGetReflectionProbeNodeId).address() || !REL::ID(kGetDiffuseProbeNodeId).address() ||
        !REL::ID(kReflectionProbeDbId).address() || !REL::ID(kReflectionProbeSettingsDbId).address() ||
        !REL::ID(kVolumeDbId).address() || !REL::ID(kLightDbId).address() ||
        !REL::ID(kSceneDbId).address() || !REL::ID(kInstantLightAdaptId).address()) {
        REX::ERROR("[Continuity] Required engine addresses failed to resolve");
        return false;
    }
    const auto* messages = SFSE::GetMessagingInterface();
    if (!messages) {
        return false;
    }
    g_renderGraphReordered = ReorderReflectionProbeSubGraph();
    return messages->RegisterListener([](SFSE::MessagingInterface::Message* message) {
        if (message && message->type == SFSE::MessagingInterface::kPostPostDataLoad) {
            if (const auto* tasks = SFSE::GetTaskInterface()) {
                tasks->AddPermanentTask(Pump);
            }
        }
    });
}
