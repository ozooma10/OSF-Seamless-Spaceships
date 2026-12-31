// Private Steam 1.16.244 EV4 control trace only. Read-only passthrough hooks
// capturing per-view renderer DB and SPerSceneConstants state across scenes.
// The runner reads the shared mapping after the game stops.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <new>

namespace
{
    constexpr std::uint32_t kHandleIndexMask = 0x00FFFFFFu;
    constexpr std::uint32_t kInvalidHandle = 0x00FFFFFFu;
    constexpr std::size_t kMaxSamples = 65536;
    constexpr std::size_t kMaxLightScan = 4096;
    constexpr std::ptrdiff_t kFoliageDeformOffset = 0xCBD0;

    enum ViewFlag : std::uint32_t
    {
        kFlagValidLighting = 1u << 0,
        kFlagValidLut = 1u << 1,
        kFlagValidHdrComposite = 1u << 2,
        kFlagValidHdrRow = 1u << 3,
        kFlagValidIbl = 1u << 4,
        kFlagValidConstants = 1u << 5,
        kFlagExposureMatched = 1u << 6,
        kFlagValidRenderSettings = 1u << 7,
    };

    struct TexKey
    {
        std::uint32_t fileHash;
        std::uint32_t ext;
        std::uint32_t dirHash;
    };
    static_assert(sizeof(TexKey) == 12);

    struct Sample
    {
        std::int64_t ticks;
        std::uint32_t thread;
        std::uint32_t scene;
        std::uint32_t lightingHandle;
        std::uint32_t sceneNodeHandle;
        std::uint32_t viewFlags;
        std::uint32_t lightCount;

        std::uint64_t renderSettingsFlags0;
        std::uint64_t renderSettingsFlags1;

        std::uint32_t hdrExposureMode;
        float hdrFixedEv;
        std::uint32_t tonemapper;
        std::uint32_t iblByteFlags;

        std::array<float, 4> tintColor;
        std::array<float, 4> fadeColor;
        float saturation;
        float brightness;
        float contrast;
        std::uint32_t compositePad;

        std::array<float, 4> lutWeights;
        std::array<TexKey, 4> lutKeys;
        std::array<std::uint32_t, 4> lutStateFlags;

        std::array<TexKey, 2> iblKeys;
        std::array<std::uint32_t, 2> iblStateFlags;

        std::uint32_t lightValidCount;
        std::uint32_t lightEvClampedCount;
        std::uint32_t lightShadowCount;
        std::uint32_t lightHandleHash;
        std::array<std::uint32_t, 4> lightTypeCounts;
        float lightMinClampEv;
        float lightMaxClampEv;
        float lightSumIntensity;
        std::uint32_t lightNonZeroIntensityCount;
        std::array<std::uint32_t, 8> firstLightHandles;

        std::array<float, 8> cameraExposure;
        std::array<std::uint32_t, 4> globalLightData;
        std::array<std::uint32_t, 12> reflectionProbeDesc;
        std::array<float, 8> probeExposureFirst4;
        std::uint32_t probeExposureNonZero;
        float probeExposureMin;
        float probeExposureMax;
        std::uint32_t probeExposurePad;
        std::array<std::uint32_t, 44> indirectHeader;
        std::array<std::uint32_t, 8> indirectTail;
        std::array<std::uint32_t, 12> probeVolumeHeads;
        std::array<std::uint32_t, 4> probeRenderTail;
        std::array<std::uint32_t, 28> tiledBinning;
        std::array<std::uint32_t, 8> volumetricApply;
        std::array<float, 7> tonemappingParams;
        std::uint32_t tonemappingFlags;
    };
    static_assert(sizeof(Sample) == 896);

    struct Trace
    {
        LONG count;
        DWORD pid;
        std::int64_t frequency;
        Sample samples[kMaxSamples];
    };
    static_assert(offsetof(Trace, samples) == 16);

    // Construct the mapping owner before the hooks. Each callback pair reserves
    // one slot on completion. No live reader, wraparound, or file I/O.
    struct Capture
    {
        HANDLE m_handle{};
        Trace* m_trace{};

        ~Capture()
        {
            if (m_trace) ::UnmapViewOfFile(m_trace);
            if (m_handle) ::CloseHandle(m_handle);
        }

        bool Start()
        {
            const auto pid = ::GetCurrentProcessId();
            wchar_t name[64];
            swprintf_s(name, L"Local\\OSFRoomRenderState-%lu", pid);
            m_handle = ::CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Trace), name);
            if (!m_handle || ::GetLastError() == ERROR_ALREADY_EXISTS) return false;
            auto* memory = ::MapViewOfFile(m_handle, FILE_MAP_WRITE, 0, 0, sizeof(Trace));
            if (!memory) return false;
            m_trace = ::new (memory) Trace;
            m_trace->count = 0;
            m_trace->pid = pid;
            m_trace->frequency = 0;
            return true;
        }

        void Commit(const Sample& sample) const
        {
            if (!m_trace) return;
            const auto index = static_cast<std::size_t>(::InterlockedIncrement(&m_trace->count) - 1);
            if (index >= kMaxSamples) return;
            m_trace->samples[index] = sample;
        }
    } g_capture;

    template <class T>
    T ReadField(const std::byte* base, std::ptrdiff_t offset)
    {
        T value{};
        std::memcpy(&value, base + offset, sizeof(T));
        return value;
    }

    const std::byte* ReadDbGlobal(std::uint64_t id)
    {
        const auto address = REL::ID(id).address();
        if (!address) return nullptr;
        return *reinterpret_cast<const std::byte* const*>(address);
    }

    bool CheckDbHandle(const std::byte* db, std::uint32_t handle, std::uint32_t& outIndex)
    {
        if (!db || handle == kInvalidHandle) return false;
        const auto index = handle & kHandleIndexMask;
        const auto generation = static_cast<std::uint8_t>(handle >> 24);
        const auto capacity = ReadField<std::uint32_t>(db, 0xDC);
        if (generation == 0 || index >= capacity) return false;
        const auto* generations = ReadField<const std::uint8_t*>(db, 0x08);
        if (!generations || generations[index] != generation) return false;
        outIndex = index;
        return true;
    }

    // Read-side column snapshot ([col+0x40] index->slot, [col+0x3C8] dense rows).
    // CreationRenderer swaps snapshots before render passes run, so reads during
    // SceneSetupRenderPass_Prepare do not race with main-thread DB writes.
    const std::byte* ReadDbRow(const std::byte* db, std::ptrdiff_t columnOffset, std::uint32_t index, std::size_t stride)
    {
        if (!db) return nullptr;
        const auto* column = ReadField<const std::byte*>(db, columnOffset);
        if (!column) return nullptr;
        const auto* indexToSlot = ReadField<const std::uint32_t*>(column, 0x40);
        const auto* rows = ReadField<const std::byte*>(column, 0x3C8);
        if (!indexToSlot || !rows) return nullptr;
        const auto slot = indexToSlot[index];
        return rows + static_cast<std::size_t>(slot) * stride;
    }

    void ReadTexIdentity(const std::byte* texObj, TexKey& outKey, std::uint32_t& outStateFlags)
    {
        if (!texObj) return;
        outKey.fileHash = ReadField<std::uint32_t>(texObj, 0x08);
        outKey.ext = ReadField<std::uint32_t>(texObj, 0x0C);
        outKey.dirHash = ReadField<std::uint32_t>(texObj, 0x10);
        outStateFlags = ReadField<std::uint32_t>(texObj, 0x14);
    }

    std::uint32_t MixHandle(std::uint32_t x)
    {
        x ^= x >> 16;
        x *= 0x7FEB352Du;
        x ^= x >> 15;
        x *= 0x846CA68Bu;
        x ^= x >> 16;
        return x;
    }

    struct Bindings
    {
        std::byte pad0[0x90];
        const std::uint32_t* lightHandles;
        std::uint64_t lightCount;
        std::byte pad1[0x60];
        const std::array<float, 8>* exposure;
    };
    static_assert(offsetof(Bindings, lightHandles) == 0x90);
    static_assert(offsetof(Bindings, lightCount) == 0x98);
    static_assert(offsetof(Bindings, exposure) == 0x100);

    struct View
    {
        std::byte pad0[0x24];
        std::uint32_t scene;
        void* allocator;
        const Bindings* bindings;
    };
    static_assert(offsetof(View, scene) == 0x24);
    static_assert(offsetof(View, bindings) == 0x30);

    struct PendingState
    {
        bool active{};
        bool hasPublishedExposure{};
        std::array<float, 8> publishedExposure{};
        Sample sample{};
    };
    thread_local PendingState t_pending{};

    void PopulateLights(const Bindings* bindings, Sample& sample)
    {
        if (!bindings || !bindings->lightHandles || bindings->lightCount == 0) return;
        sample.lightCount = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(bindings->lightCount, std::numeric_limits<std::uint32_t>::max()));
        const auto scanCount = static_cast<std::size_t>(std::min<std::uint64_t>(bindings->lightCount, kMaxLightScan));
        const auto* lightDb = ReadDbGlobal(837397);

        float minClampEv = std::numeric_limits<float>::infinity();
        float maxClampEv = -std::numeric_limits<float>::infinity();
        std::uint32_t handleHashSum = 0;
        std::size_t keptHandles = 0;

        for (std::size_t i = 0; i < scanCount; ++i) {
            const auto handle = bindings->lightHandles[i];
            handleHashSum += MixHandle(handle);

            if (keptHandles < sample.firstLightHandles.size()) {
                sample.firstLightHandles[keptHandles++] = handle;
                std::sort(sample.firstLightHandles.begin(), sample.firstLightHandles.begin() + keptHandles);
            } else if (handle < sample.firstLightHandles.back()) {
                sample.firstLightHandles.back() = handle;
                std::sort(sample.firstLightHandles.begin(), sample.firstLightHandles.end());
            }

            std::uint32_t lightIndex = 0;
            if (!CheckDbHandle(lightDb, handle, lightIndex)) continue;
            ++sample.lightValidCount;

            if (const auto* flagsRow = ReadDbRow(lightDb, 0x140, lightIndex, 0x18)) {
                const auto lightType = ReadField<std::uint8_t>(flagsRow, 0x08);
                const auto bucket = std::min<std::size_t>(lightType, sample.lightTypeCounts.size() - 1);
                ++sample.lightTypeCounts[bucket];
                if (ReadField<std::uint8_t>(flagsRow, 0x0E) != 0) {
                    ++sample.lightShadowCount;
                }
                if (ReadField<std::uint8_t>(flagsRow, 0x11) != 0) {
                    ++sample.lightEvClampedCount;
                    if (const auto* clampRow = ReadDbRow(lightDb, 0xF8, lightIndex, 0x3C)) {
                        const auto minEv = ReadField<float>(clampRow, 0x0C);
                        const auto maxEv = ReadField<float>(clampRow, 0x10);
                        if (minEv < minClampEv) minClampEv = minEv;
                        if (maxEv > maxClampEv) maxClampEv = maxEv;
                    }
                }
            }

            if (const auto* colorRow = ReadDbRow(lightDb, 0x130, lightIndex, 0x18)) {
                const auto fade = ReadField<float>(colorRow, 0x0C);
                const auto baseIntensity = ReadField<float>(colorRow, 0x10);
                const auto altIntensity = ReadField<float>(colorRow, 0x14);
                const auto effIntensity = (altIntensity > 0.0f && altIntensity < baseIntensity) ? altIntensity : baseIntensity;
                const auto scaled = fade * effIntensity;
                if (scaled > 0.0f) {
                    sample.lightSumIntensity += scaled;
                    ++sample.lightNonZeroIntensityCount;
                }
            }
        }

        sample.lightHandleHash = handleHashSum;
        if (sample.lightEvClampedCount > 0) {
            sample.lightMinClampEv = minClampEv;
            sample.lightMaxClampEv = maxClampEv;
        }
    }

    void PopulateSceneDbs(const View* view, Sample& sample)
    {
        const auto* sceneDb = ReadDbGlobal(837401);
        std::uint32_t sceneIndex = 0;
        if (!CheckDbHandle(sceneDb, view->scene, sceneIndex)) return;

        if (const auto* settingsRow = ReadDbRow(sceneDb, 0x108, sceneIndex, 0x210)) {
            sample.renderSettingsFlags0 = ReadField<std::uint64_t>(settingsRow, 0x00);
            sample.renderSettingsFlags1 = ReadField<std::uint64_t>(settingsRow, 0x08);
            sample.viewFlags |= kFlagValidRenderSettings;
        }

        if (const auto* nodeLinkRow = ReadDbRow(sceneDb, 0x120, sceneIndex, 0x1C)) {
            sample.sceneNodeHandle = ReadField<std::uint32_t>(nodeLinkRow, 0x00);
            const auto* sceneNodeDb = ReadDbGlobal(837375);
            std::uint32_t nodeIndex = 0;
            if (CheckDbHandle(sceneNodeDb, sample.sceneNodeHandle, nodeIndex)) {
                if (const auto* iblRow = ReadDbRow(sceneNodeDb, 0x138, nodeIndex, 0x18)) {
                    ReadTexIdentity(ReadField<const std::byte*>(iblRow, 0x00), sample.iblKeys[0], sample.iblStateFlags[0]);
                    ReadTexIdentity(ReadField<const std::byte*>(iblRow, 0x08), sample.iblKeys[1], sample.iblStateFlags[1]);
                    const auto b0 = ReadField<std::uint8_t>(iblRow, 0x10);
                    const auto b1 = ReadField<std::uint8_t>(iblRow, 0x11);
                    sample.iblByteFlags = static_cast<std::uint32_t>(b0) | (static_cast<std::uint32_t>(b1) << 8);
                    sample.viewFlags |= kFlagValidIbl;
                }
            }
        }

        const auto* lightLinkRow = ReadDbRow(sceneDb, 0x110, sceneIndex, 4);
        if (!lightLinkRow) return;
        sample.lightingHandle = ReadField<std::uint32_t>(lightLinkRow, 0x00);

        const auto* lightingDb = ReadDbGlobal(837403);
        std::uint32_t lightingIndex = 0;
        if (!CheckDbHandle(lightingDb, sample.lightingHandle, lightingIndex)) return;
        sample.viewFlags |= kFlagValidLighting;

        if (const auto* lutRow = ReadDbRow(lightingDb, 0x130, lightingIndex, 0x30)) {
            sample.lutWeights = ReadField<std::array<float, 4>>(lutRow, 0x00);
            for (std::size_t i = 0; i < 4; ++i) {
                const auto* texObj = ReadField<const std::byte*>(lutRow, 0x10 + static_cast<std::ptrdiff_t>(i * 8));
                ReadTexIdentity(texObj, sample.lutKeys[i], sample.lutStateFlags[i]);
            }
            sample.viewFlags |= kFlagValidLut;
        }

        if (const auto* compRow = ReadDbRow(lightingDb, 0x138, lightingIndex, 0x30)) {
            sample.tintColor = ReadField<std::array<float, 4>>(compRow, 0x00);
            sample.fadeColor = ReadField<std::array<float, 4>>(compRow, 0x10);
            sample.saturation = ReadField<float>(compRow, 0x20);
            sample.brightness = ReadField<float>(compRow, 0x24);
            sample.contrast = ReadField<float>(compRow, 0x28);
            sample.compositePad = ReadField<std::uint32_t>(compRow, 0x2C);
            sample.viewFlags |= kFlagValidHdrComposite;
        }

        if (const auto* hdrRow = ReadDbRow(lightingDb, 0x140, lightingIndex, 0x90)) {
            sample.hdrExposureMode = ReadField<std::uint32_t>(hdrRow, 0x14);
            sample.hdrFixedEv = ReadField<float>(hdrRow, 0x20);
            sample.tonemapper = ReadField<std::uint32_t>(hdrRow, 0x68);
            sample.viewFlags |= kFlagValidHdrRow;
        }
    }

    // Both hooks fire unconditionally on the same thread in SceneSetupRenderPass_Prepare:
    // +0x1CF4 gives view->scene, bindings, and DB state; +0x3789 fires after all
    // preceding SPerSceneConstants blocks (+0x0000..+0xCBCC) are populated.
    struct SceneSetupView
    {
        static void Modified(View* view)
        {
            if (view) {
                t_pending = PendingState{};
                t_pending.active = true;
                auto& sample = t_pending.sample;
                LARGE_INTEGER now{};
                ::QueryPerformanceCounter(&now);
                sample.ticks = now.QuadPart;
                sample.thread = ::GetCurrentThreadId();
                sample.scene = view->scene;
                if (view->bindings && view->bindings->exposure) {
                    t_pending.hasPublishedExposure = true;
                    t_pending.publishedExposure = *view->bindings->exposure;
                }
                PopulateSceneDbs(view, sample);
                PopulateLights(view->bindings, sample);
            }
            Original(view);
        }
        inline static REL::THook Original{ REL::ID(140411), 0x1CF4, Modified };
    };

    struct SceneSetupComplete
    {
        static void Modified(void* foliageOut, void* a2, void* a3, void* a4)
        {
            if (t_pending.active && foliageOut) {
                const auto* constants = static_cast<const std::byte*>(foliageOut) - kFoliageDeformOffset;
                auto& sample = t_pending.sample;

                sample.cameraExposure = ReadField<std::array<float, 8>>(constants, 0x1370);
                if (t_pending.hasPublishedExposure &&
                    std::memcmp(sample.cameraExposure.data(), t_pending.publishedExposure.data(),
                                sizeof(sample.cameraExposure)) == 0) {
                    sample.viewFlags |= kFlagExposureMatched;
                }

                sample.globalLightData = ReadField<std::array<std::uint32_t, 4>>(constants, 0x1390);
                sample.reflectionProbeDesc = ReadField<std::array<std::uint32_t, 12>>(constants, 0x1400);

                float minProbe = std::numeric_limits<float>::infinity();
                float maxProbe = -std::numeric_limits<float>::infinity();
                for (std::size_t i = 0; i < 32; ++i) {
                    const auto off = static_cast<std::ptrdiff_t>(0x1430 + i * 16);
                    const auto a = ReadField<float>(constants, off);
                    const auto b = ReadField<float>(constants, off + 4);
                    if (i < 4) {
                        sample.probeExposureFirst4[i * 2] = a;
                        sample.probeExposureFirst4[i * 2 + 1] = b;
                    }
                    if (a != 0.0f || b != 0.0f) {
                        ++sample.probeExposureNonZero;
                        if (a < minProbe) minProbe = a;
                        if (a > maxProbe) maxProbe = a;
                    }
                }
                if (sample.probeExposureNonZero > 0) {
                    sample.probeExposureMin = minProbe;
                    sample.probeExposureMax = maxProbe;
                }

                sample.indirectHeader = ReadField<std::array<std::uint32_t, 44>>(constants, 0x1630);
                sample.indirectTail = ReadField<std::array<std::uint32_t, 8>>(constants, 0xB6E0);
                for (std::size_t i = 0; i < 12; ++i) {
                    sample.probeVolumeHeads[i] =
                        ReadField<std::uint32_t>(constants, static_cast<std::ptrdiff_t>(0xB740 + i * 32));
                }
                sample.probeRenderTail = ReadField<std::array<std::uint32_t, 4>>(constants, 0xB8C0);
                sample.tiledBinning = ReadField<std::array<std::uint32_t, 28>>(constants, 0xB900);
                sample.volumetricApply = ReadField<std::array<std::uint32_t, 8>>(constants, 0xB9D0);
                sample.tonemappingParams = ReadField<std::array<float, 7>>(constants, 0xCB70);
                sample.tonemappingFlags = ReadField<std::uint32_t>(constants, 0xCB8C);
                sample.viewFlags |= kFlagValidConstants;

                g_capture.Commit(sample);
                t_pending.active = false;
            }
            Original(foliageOut, a2, a3, a4);
        }
        inline static REL::THook Original{ REL::ID(140411), 0x3789, Modified };
    };
}

SFSE_PLUGIN_LOAD(const SFSE::LoadInterface* sfse)
{
    if (sfse->RuntimeVersion() != SFSE::RUNTIME_SF_1_16_244 || !g_capture.Start()) return false;
    SFSE::Init(sfse, { .trampoline = true });
    if (SceneSetupView::Original.GetEnabled() && SceneSetupComplete::Original.GetEnabled()) {
        LARGE_INTEGER frequency{};
        ::QueryPerformanceFrequency(&frequency);
        g_capture.m_trace->frequency = frequency.QuadPart;
    } else {
        REX::ERROR("[RenderState] Incomplete renderer observation hooks");
    }
    return true;
}
