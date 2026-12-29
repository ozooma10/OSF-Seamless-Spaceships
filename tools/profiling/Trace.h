#pragma once

// Private DLLs only. The host retains a handle through process exit and saves the
// completed buffer afterwards. No logging, allocation or file access per sample.
namespace Bench
{
    enum class Kind : std::uint32_t
    {
        kTick, kFrame, kWalk, kArrival, kScene, kApproach, kLandedScan, kDockedScan, kHull, kOpen, kTimer,
        kAutosave, kMenu, kHatch, kUseHatch, kClearWay, kClearBay, kSaveIdle,
        kPositionHook, kPositionEngine, kSwitchInterior, kFinalize, kDockedProbe,
        kExitReady, kAttachLoads, kExitSleep, kGameWait,
        kMoveToSwitch, kMoveToPaths, kMoveToLoads, kMoveToCamera, kMoveToEnd, kCellQueue,
        kPick, kHeldDoor, kVisualBoost
    };

    struct Event
    {
        std::int64_t start;
        std::uint32_t elapsed;
        Kind kind;
    };
    static_assert(sizeof(Event) == 16);

    // Read once on the game thread for each request, including in the control run.
    struct ShipLocation
    {
        std::uint32_t home, base, cell, occupantShip, partner;
        std::uint32_t inSpace, docked, landed, attached, player3D, home3D;
        float x, y, z;
        char name[256];
    };
    static_assert(offsetof(ShipLocation, name) == 56);

    struct Capture
    {
        LONG count;
        LONG request;
        std::uint32_t ship, base, outside, inside, cell;
        float x, y, z, yaw;
        std::uint32_t templateId;
        std::uint32_t camera, stackDepth, stackTop;
        std::uint32_t seat;
        Event samples[524288];
        ShipLocation location;
    };
    static_assert(offsetof(Capture, samples) == 64);
    static_assert(offsetof(Capture, location) == 64 + 524288 * 16);
    inline Capture* g_capture = nullptr;
    inline HANDLE g_mapping = nullptr;

    inline bool Start(const wchar_t* prefix) noexcept
    {
        wchar_t name[80];
        swprintf_s(name, L"Local\\%s-%lu", prefix, GetCurrentProcessId());
        const HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Capture), name);
        if (!map) {
            return false;
        }
        if (GetLastError() != ERROR_ALREADY_EXISTS) {
            g_capture = static_cast<Capture*>(MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, sizeof(Capture)));
        }
        if (g_capture) {
            // Keep the name open until the host has attached. Both mappings
            // live for the lifetime of the disposable game process.
            g_mapping = map;
        } else {
            CloseHandle(map);
        }
        return g_capture != nullptr;
    }

    inline std::int64_t Now() noexcept
    {
        LARGE_INTEGER stamp;
        QueryPerformanceCounter(&stamp);
        return stamp.QuadPart;
    }

    inline void Record(Event event) noexcept
    {
        if (g_capture) {
            const auto index = static_cast<unsigned long>(InterlockedIncrement(&g_capture->count) - 1);
            if (index < std::size(g_capture->samples)) {
                g_capture->samples[index] = event;
            }
        }
    }

    struct Scope
    {
        Kind kind;
        std::int64_t start = Now();

        ~Scope() noexcept
        {
            Record({ start, static_cast<std::uint32_t>(Now() - start), kind });
        }
    };

    // The parts of one move into an interior, each from the end of the part before it. Game thread only.
    inline std::int64_t g_partStart = 0;

    inline void StartParts() noexcept
    {
        g_partStart = Now();
    }

    inline void EndPart(Kind kind) noexcept
    {
        const auto now = Now();
        Record({ g_partStart, static_cast<std::uint32_t>(now - g_partStart), kind });
        g_partStart = now;
    }
}
