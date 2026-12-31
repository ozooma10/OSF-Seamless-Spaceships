// Private Steam 1.16.244 airlock visual continuity prototype.
// Keeps the pinned EV4 control RoomObserver.dll untouched while testing:
//   1. Non-destructive muting of foreign host LIGHs overlapping mounted airlock passages
//      (zero TESForm / save mutation; sets BSLight runtime intensity/fade + dirty flag).
//   2. Preserving the chamber's fixed-EV4 IMGS across MovePlayerToInteriorCell exits
//      until the destination endpoint PostEffectVolume takes over (eliminates 2-frame auto flash).
//   3. Raising reflection/diffuse probe capture budgets so probes populate on Frame 0.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <optional>
#include <unordered_map>
#include <vector>

namespace
{
    using Queue = RE::BSService::TaskQueue;

    // Verified Steam 1.16.244.0 / Address Library v21 bindings (see OSF RE rendering.doorway_portals):
    //   - ID 102642 + 0x1F75: call TESObjectCELL::GetImageSpace(newCell) (0xAEEDA0) -> [ImageSpaceManager+8].
    //   - ID 102642 + 0x1F88: call TESCell_GetEnvData(newCell) (0xAEEE40, ID 62677) -> SetBaseImageSpace (+0x40).
    //   - ExtraLight (ExtraDataType::kLight = 0x27) + 0x18: BSLight* (verified at 0x0F9B0B6).
    //   - BSLight + 0x198 fade, + 0x19C baseIntensity, + 0x1A0 altIntensity, + 0x367 dirty byte,
    //     vtable + 0x278 UpdateDownwardPass(nullptr) -> 0x243A0E0 -> 0x243A120 commits LightDB+0x130 immediately.
    //   - Reflection probe capture pool (0x29B8790 / 0x29BA510) has bounded free-list slots and clamps faces per probe
    //     to 6 (0x29B8861); fade-in increments alpha by (1 - fReflectionProbeFadeInHysteresis) per frame (0x29BA372).
    constexpr std::uint64_t kMovePlayerToInteriorCellId = 102642;
    constexpr std::ptrdiff_t kMovePlayerCellImageSpaceCallOffset = 0x1F75;
    constexpr std::ptrdiff_t kMovePlayerCellEnvCallOffset = 0x1F88;

    constexpr std::ptrdiff_t kExtraLightPtrOffset = 0x18;
    constexpr std::ptrdiff_t kBsLightFadeOffset = 0x198;
    constexpr std::ptrdiff_t kBsLightBaseIntensityOffset = 0x19C;
    constexpr std::ptrdiff_t kBsLightAltIntensityOffset = 0x1A0;
    constexpr std::ptrdiff_t kBsLightDirtyByteOffset = 0x367;
    constexpr std::ptrdiff_t kBsLightUpdateVtableOffset = 0x278;

    constexpr float kDoorSillZ = -0.06f;

    std::atomic<bool> g_taskPending{};
    std::atomic<RE::TESFormID> g_fixtureIndex{};
    std::atomic<RE::TESFormID> g_roomId{};
    std::atomic<RE::TESFormID> g_lastPlayerCell{};
    std::atomic<RE::TESFormID> g_endpointCells[2]{};

    struct SavedLight
    {
        float fade{};
        float baseIntensity{};
        float altIntensity{};
    };

    struct SavedProbeIni
    {
        bool applied{};
        std::int32_t maxCaptures{ 1 };
        std::uint32_t minFaces{ 2u };
        std::uint32_t captureReq{ 2u };
        float fadeInHysteresis{ 0.98f };
    };

    struct EndpointLightState
    {
        RE::TESFormID cellId{};
        bool wasAttached{};
        bool scanned{};
        std::vector<RE::TESFormID> mutedRefs;
        std::unordered_map<RE::TESFormID, SavedLight> saved;
    };

    // Main-thread (TaskQueue drain) owned state only.
    std::array<EndpointLightState, 2> g_endpoints{};
    SavedProbeIni g_probeIni{};

    [[nodiscard]] bool IsMountedEndpoint(RE::TESFormID cellId) noexcept
    {
        return cellId != 0 &&
               (cellId == g_endpointCells[0].load() || cellId == g_endpointCells[1].load());
    }

    // Preserve the airlock chamber's fixed-EV4 Hable+Space LUT IMGS and EnvData on Room -> Endpoint exits
    // so MovePlayerToInteriorCell overwrites neither [ImageSpaceManager+8] (+0x1F75) nor [+0x40] (+0x1F88)
    // with the destination cell's auto-exposure XCIM during the 2 frames before the endpoint PostEffectVolume ticks.
    template <std::ptrdiff_t CallOffset>
    struct ExitCellEnv
    {
        static void* Modified(RE::TESObjectCELL* cell)
        {
            const auto roomId = g_roomId.load();
            if (roomId && cell && g_lastPlayerCell.load() == roomId && IsMountedEndpoint(cell->GetFormID())) {
                if (auto* roomCell = RE::TESForm::LookupByID<RE::TESObjectCELL>(roomId)) {
                    if constexpr (CallOffset == kMovePlayerCellImageSpaceCallOffset) {
                        REX::INFO("[Continuity] Preserved chamber IMGS+EnvData on exit to {:08X} (from {:08X})",
                            cell->GetFormID(), roomId);
                    }
                    return Original(roomCell);
                }
            }
            return Original(cell);
        }

        inline static REL::THook Original{ REL::ID(kMovePlayerToInteriorCellId), CallOffset, Modified };
    };

    using ExitCellImageSpace = ExitCellEnv<kMovePlayerCellImageSpaceCallOffset>;
    using ExitCellEnvData = ExitCellEnv<kMovePlayerCellEnvCallOffset>;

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

    [[nodiscard]] std::byte* GetRefBsLight(RE::TESObjectREFR* ref) noexcept
    {
        if (!ref || !ref->extraDataList) {
            return nullptr;
        }
        const auto* extra = ref->extraDataList->GetByType(RE::ExtraDataType::kLight);
        if (!extra) {
            return nullptr;
        }
        std::byte* bsLight = nullptr;
        std::memcpy(&bsLight, reinterpret_cast<const std::byte*>(extra) + kExtraLightPtrOffset, sizeof(bsLight));
        return bsLight;
    }

    void CommitBsLight(std::byte* bsLight) noexcept
    {
        using UpdateFn = void (*)(void*, void*);
        std::byte** vtable = nullptr;
        std::memcpy(&vtable, bsLight, sizeof(vtable));
        if (!vtable) {
            return;
        }
        UpdateFn update = nullptr;
        std::memcpy(&update, reinterpret_cast<const std::byte*>(vtable) + kBsLightUpdateVtableOffset, sizeof(update));
        if (update) {
            update(bsLight, nullptr);
        }
    }

    [[nodiscard]] bool MuteRefLight(RE::TESObjectREFR* ref, std::unordered_map<RE::TESFormID, SavedLight>& saved) noexcept
    {
        auto* bsLight = GetRefBsLight(ref);
        if (!bsLight) {
            return false;
        }
        float fade = 0.0f;
        float baseInt = 0.0f;
        float altInt = 0.0f;
        std::memcpy(&fade, bsLight + kBsLightFadeOffset, sizeof(fade));
        std::memcpy(&baseInt, bsLight + kBsLightBaseIntensityOffset, sizeof(baseInt));
        std::memcpy(&altInt, bsLight + kBsLightAltIntensityOffset, sizeof(altInt));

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
        CommitBsLight(bsLight);
        return true;
    }

    void RestoreEndpointLights(EndpointLightState& state) noexcept
    {
        for (const auto& [id, orig] : state.saved) {
            auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
            auto* bsLight = GetRefBsLight(ref);
            if (!bsLight) {
                continue;
            }
            constexpr std::uint8_t kDirty = 1u;
            std::memcpy(bsLight + kBsLightFadeOffset, &orig.fade, sizeof(orig.fade));
            std::memcpy(bsLight + kBsLightBaseIntensityOffset, &orig.baseIntensity, sizeof(orig.baseIntensity));
            std::memcpy(bsLight + kBsLightAltIntensityOffset, &orig.altIntensity, sizeof(orig.altIntensity));
            std::memcpy(bsLight + kBsLightDirtyByteOffset, &kDirty, sizeof(kDirty));
            CommitBsLight(bsLight);
        }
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
                RestoreEndpointLights(state);
            }
            g_endpointCells[side] = 0;
            return;
        }

        g_endpointCells[side] = cellId;
        if (state.cellId != cellId) {
            RestoreEndpointLights(state);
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
            const RE::NiPoint3 origin{ doorPos.x, doorPos.y, doorPos.z - kDoorSillZ };
            const float halfPi = std::numbers::pi_v<float> * 0.5f;
            const float yaw = std::remainder(door->GetAngleZ() + (side == 0 ? -halfPi : halfPi),
                2.0f * std::numbers::pi_v<float>);
            const float c = std::cos(yaw);
            const float s = std::sin(yaw);

            std::vector<RE::TESFormID> found;
            cell->ForEachReference([&](const RE::NiPointer<RE::TESObjectREFR>& ref) {
                if (!ref || ref->parentCell != cell || ref->IsDeleted() || ref->IsDisabled()) {
                    return RE::BSContainer::ForEachResult::kContinue;
                }
                const auto id = ref->GetFormID();
                if ((id & 0xFF000000u) == fixtureIndex) {
                    return RE::BSContainer::ForEachResult::kContinue;
                }
                const auto base = ref->GetBaseObject();
                if (!base || !base->Is(RE::FormType::kLIGH)) {
                    return RE::BSContainer::ForEachResult::kContinue;
                }
                const auto delta = ref->GetPosition() - origin;
                const RE::NiPoint3 local{
                    delta.x * c - delta.y * s,
                    delta.x * s + delta.y * c,
                    delta.z,
                };
                if (InAirlockIsolationBox(side, local)) {
                    found.push_back(id);
                }
                return RE::BSContainer::ForEachResult::kContinue;
            });

            state.mutedRefs = std::move(found);
            state.scanned = true;
            std::size_t applied = 0;
            for (const auto id : state.mutedRefs) {
                if (MuteRefLight(RE::TESForm::LookupByID<RE::TESObjectREFR>(id), state.saved)) {
                    ++applied;
                }
            }
            REX::INFO("[Continuity] Isolated side={} cell={:08X} foreignLights={} mutedNow={}",
                side, cellId, state.mutedRefs.size(), applied);
            return;
        }

        // Re-apply cheaply in case a light attached asynchronously or a flicker controller touched it.
        for (const auto id : state.mutedRefs) {
            (void)MuteRefLight(RE::TESForm::LookupByID<RE::TESObjectREFR>(id), state.saved);
        }
    }

    void TickMainThread()
    {
        const auto* main = RE::Main::GetSingleton();
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!main || main->quitGame || main->resetGame || !player || !player->parentCell) {
            SetProbeConvergenceActive(false);
            g_lastPlayerCell = 0;
            g_endpointCells[0] = 0;
            g_endpointCells[1] = 0;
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

        g_lastPlayerCell = player->parentCell->GetFormID();
        UpdateEndpoint(0, fixtureIndex);
        UpdateEndpoint(1, fixtureIndex);
        const bool anyMounted = g_endpointCells[0].load() != 0 || g_endpointCells[1].load() != 0;
        SetProbeConvergenceActive(anyMounted);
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
    if (!ExitCellImageSpace::Original.GetEnabled() || !ExitCellEnvData::Original.GetEnabled()) {
        REX::ERROR("[Continuity] ExitCellEnv hooks failed to install");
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
