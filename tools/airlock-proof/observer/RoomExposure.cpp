// Private Steam 1.16.244 film only. Observe the existing calls, leave all values
// and return paths intact. The runner reads the mapping after the game stops.
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <new>

namespace
{
    using Settings = RE::TESImageSpace::ImageSpaceSettings;
    static_assert(offsetof(Settings, Exposure) == 8);
    static_assert(offsetof(Settings::ExposureSettings, FixedValue) == 0xA8);
    enum class Stage : std::uint32_t { kCell = 1, kBase, kPush, kFixed, kCamera, kView };

    struct Sample
    {
        std::int64_t ticks;
        DWORD thread;
        Stage stage;
        std::uint32_t key;
        std::uint32_t mode;
        std::array<float, 8> values;
    };
    static_assert(sizeof(Sample) == 56);

    struct Trace
    {
        LONG count;
        DWORD pid;
        std::int64_t frequency;
        Sample samples[262144];
    };
    static_assert(offsetof(Trace, samples) == 16);

    // Construct the mapping owner before the hooks. Each callback reserves its
    // own slot. No live reader, wraparound, file I/O or deferred engine access.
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
            swprintf_s(name, L"Local\\OSFRoomExposure-%lu", pid);
            m_handle = ::CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Trace), name);
            if (!m_handle || ::GetLastError() == ERROR_ALREADY_EXISTS) return false;
            auto* memory = ::MapViewOfFile(m_handle, FILE_MAP_WRITE, 0, 0, sizeof(Trace));
            if (!memory) return false;
            m_trace = ::new (memory) Trace;
            m_trace->count = 0;
            m_trace->pid = pid;
            return true;
        }

        void Record(Stage stage, std::uint32_t key, std::uint32_t mode, std::array<float, 8> values) const
        {
            const auto index = static_cast<std::size_t>(::InterlockedIncrement(&m_trace->count) - 1);
            if (index >= std::size(m_trace->samples)) return;
            LARGE_INTEGER now;
            ::QueryPerformanceCounter(&now);
            m_trace->samples[index] = { now.QuadPart, ::GetCurrentThreadId(), stage, key, mode, values };
        }
    } g_capture;

    // Cell extras can be absent. A null result means the caller takes its fallback.
    struct CellImageSpace
    {
        static RE::TESImageSpace* Modified(RE::TESObjectCELL* cell)
        {
            auto* form = Original(cell);
            const auto* settings = form && form->Is<RE::TESImageSpace>() ? &form->settings : nullptr;
            g_capture.Record(Stage::kCell, cell->GetFormID(), form ? form->GetFormID() : 0,
                { settings ? settings->Exposure.FixedValue.value : 0.0f,
                  settings ? static_cast<float>(settings->Exposure.CameraExposureMode) : -1.0f });
            return form;
        }
        inline static REL::THook Original{ REL::ID(62677), 0x60, Modified };
    };

    struct BaseSettings
    {
        static void Modified(void* context, Settings* settings)
        {
            Original(context, settings);
            const auto& exposure = settings->Exposure;
            g_capture.Record(Stage::kBase, settings->UseOutdoorExposure, exposure.CameraExposureMode,
                { exposure.FixedValue.value, exposure.FixedValue.blendValue, settings->OverallBlendAmount,
                  exposure.AutoExposure.ExposureMin.value, exposure.AutoExposure.ExposureMax.value });
        }
        inline static REL::THook Original{ REL::ID(99415), 0xB4, Modified };
    };

    // Main_UpdateImageSpaceAndLighting builds this packed, post-blend input
    // to PushLighting. It is distinct from TESImageSpace::ImageSpaceSettings.
    struct Lighting
    {
        float down, up;
        std::byte other[0xC];
        float maximum, minimum;
        std::byte sky[0x64];
        float fixed, compensation, aperture, time, iso, unused;
        std::uint32_t mode;
    };
    static_assert(offsetof(Lighting, fixed) == 0x80 && offsetof(Lighting, mode) == 0x98);

    struct PushLighting
    {
        static void Modified(Lighting* input, std::uint32_t light, bool main)
        {
            g_capture.Record(Stage::kPush, light, input->mode, { input->fixed, input->compensation,
                input->minimum, input->maximum, input->down, input->up, input->aperture, input->iso });
            Original(input, light, main);
        }
        inline static REL::THook Original{ REL::ID(99415), 0x92F, Modified };
    };

    // The view builder has separate powf(2, EV) calls for the fixed and
    // physical camera branches. Record the actual operands and result.
    template <Stage Branch, std::ptrdiff_t Offset>
    struct ExposurePower
    {
        static float Modified(float base, float ev)
        {
            const float power = Original(base, ev);
            g_capture.Record(Branch, 0, 0, { base, ev, power });
            return power;
        }
        inline static REL::THook Original{ REL::ID(140411), Offset, Modified };
    };
    using Fixed = ExposurePower<Stage::kFixed, 0x1768>;
    using Camera = ExposurePower<Stage::kCamera, 0x1749>;

    // ID 140411+18A0 copies these 32 bytes to view constants +1370, then
    // +18AE publishes the same block through view->bindings. Borrow it only
    // during the following synchronous call on that view.
    struct Bindings
    {
        std::byte other[0x100];
        const std::array<float, 8>* exposure;
    };
    struct View
    {
        std::byte other[0x24];
        std::uint32_t scene;
        void* allocator;
        const Bindings* bindings;
    };
    static_assert(offsetof(View, bindings) == 0x30 && offsetof(Bindings, exposure) == 0x100);

    struct ViewConstants
    {
        static void Modified(View* view)
        {
            if (view->bindings && view->bindings->exposure) {
                g_capture.Record(Stage::kView, view->scene, 0, *view->bindings->exposure);
            }
            Original(view);
        }
        inline static REL::THook Original{ REL::ID(140411), 0x1CF4, Modified };
    };
}

SFSE_PLUGIN_LOAD(const SFSE::LoadInterface* sfse)
{
    if (sfse->RuntimeVersion() != SFSE::RUNTIME_SF_1_16_244 || !g_capture.Start()) return false;
    SFSE::Init(sfse, { .trampoline = true });
    if (CellImageSpace::Original.GetEnabled() && BaseSettings::Original.GetEnabled() &&
        PushLighting::Original.GetEnabled() && Fixed::Original.GetEnabled() &&
        Camera::Original.GetEnabled() && ViewConstants::Original.GetEnabled()) {
        LARGE_INTEGER frequency;
        ::QueryPerformanceFrequency(&frequency);
        g_capture.m_trace->frequency = frequency.QuadPart;
    } else {
        // Keep any installed predecessors alive. A zero frequency blocks the runner.
        REX::ERROR("[Exposure] Incomplete renderer observation hooks");
    }
    return true;
}
