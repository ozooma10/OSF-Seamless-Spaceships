// Private fixture only. Leave travel decisions and all door data to the game.
#include "EngineBindings.h"

#include <format>

namespace
{
    using Queue = RE::BSService::TaskQueue;
    using namespace OSF::Seamless;
    std::atomic<bool> g_pending{};
    std::atomic<bool> g_positioning{};
    std::atomic<RE::TESFormID> g_roomId{};
    std::atomic<RE::TESFormID> g_fixtureCell{};

    // Record both native PositionPlayer calls. Keep the observer out of the swap itself.
    template <std::uint64_t Caller, std::ptrdiff_t Offset>
    struct PositionPlayer
    {
        static bool Modified(RE::PlayerCharacter* player)
        {
            const auto cell = g_fixtureCell.load();
            if (!cell || !player || !player->parentCell || player->parentCell->GetFormID() != cell) {
                return Original(player);
            }
            const auto start = Engine::NowMs();
            g_positioning = true;
            const bool result = Original(player);
            g_positioning = false;
            REX::INFO("[Room] PositionPlayer from={:08X} duration={:.2f}ms returned={}", cell, Engine::NowMs() - start, result);
            return result;
        }

        static inline REL::THook Original{ REL::ID(Caller), Offset, Modified };
    };

    // The link setup forces each inner door closed. If this fires another
    // close callback with the player still in the endpoint, a positive box
    // test would recursively start the same transfer. Record and fail it.
    struct CloseVolume
    {
        static bool Modified(RE::TESObjectREFR* player, RE::TESObjectREFR* door)
        {
            const bool inside = Original(player, door);
            const auto room = g_roomId.load();
            if (room && door && door->parentCell && door->parentCell->GetFormID() == room &&
                player && player->parentCell && player->parentCell != door->parentCell) {
                REX::INFO("[Room] Inner close door={:08X} playerCell={:08X} inside={}",
                    door->GetFormID(), player->parentCell->GetFormID(), inside);
                if (inside) {
                    REX::WARN("[Room] Prevented recursive close");
                    return false;
                }
            }
            return inside;
        }

        static inline REL::THook Original{ REL::ID(61402), 0xF0, Modified };
    };

    // Steam .244, Address Library v21. 63054 holds the cell read lock across
    // both visitors. A move from 61386+4E or 61439+50 tries to take that same
    // lock for writing in 62697+124. Both visitors exclude the player first.
    // Block other candidates in this test only. Any intervention fails the run.
    template <std::uint64_t Visitor, std::ptrdiff_t Offset>
    struct RoomTransfer
    {
        static bool Modified(RE::TESObjectREFR* ref)
        {
            const bool move = Original(ref);
            const auto room = g_roomId.load();
            if (!move || !room || !ref || !ref->parentCell) {
                return move;
            }
            const auto cell = ref->parentCell->GetFormID();
            if (cell >= room - 2 && cell <= room) {
                const auto base = ref->GetBaseObject();
                REX::WARN("[Room] Prevented move candidate ref={:08X} base={:08X} cell={:08X} visitor={}",
                    ref->GetFormID(), base ? base->GetFormID() : 0, cell, Visitor);
                return false;
            }
            return move;
        }

        static inline REL::THook Original{ REL::ID(Visitor), Offset, Modified };
    };

    // The test generator writes a full master. Resolve its index after loading game data.
    std::optional<RE::TESFormID> FixtureIndex()
    {
        const auto* data = RE::TESDataHandler::GetSingleton();
        if (!data) {
            return {};
        }
        const auto& files = data->compiledFileCollection.files;
        for (std::uint32_t i = 0; i < files.size() && i < 0xFD; ++i) {
            if (files[i] && REX::STR::IEQUALS(files[i]->fileName, "OSFTransitionRoom.esm")) {
                return i << 24;
            }
        }
        REX::ERROR("[Room] Missing OSFTransitionRoom.esm");
        return {};
    }

    struct Door
    {
        RE::TESFormID id{};
        DoorOpenState state{};
        RE::TESFormID linked{};
        RE::TESFormID room{};
        int inside{ -1 };

        bool operator==(const Door&) const = default;

        std::string Text() const
        {
            return std::format("{:08X}:{}:{:08X}:{:08X}:{}", id, std::to_underlying(state), linked, room, inside);
        }
    };

    Door ReadDoor(RE::TESFormID id, RE::TESObjectCELL* room, RE::PlayerCharacter& player)
    {
        auto* door = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
        if (!door || door->IsDeleted()) {
            return {};
        }
        const auto base = door->GetBaseObject();
        if (!base || !base->Is(RE::FormType::kDOOR)) {
            return {};
        }
        Door result{ .id = door->GetFormID() };
        if (door->parentCell == player.parentCell && player.parentCell->IsAttached()) {
            result.state = Engine::GetDoorOpenState(door);
        }
        const auto* extra = door->extraDataList ? door->extraDataList->GetByType<RE::ExtraTeleport>() : nullptr;
        const auto* data = extra ? extra->teleportData : nullptr;
        if (data) {
            if (const auto linked = data->linkedDoor.get()) {
                result.linked = linked->GetFormID();
            }
            if (room && data->transitionCell == room) {
                result.room = room->GetFormID();
                // Steam .244, Address Library v21, OSF RE world.seamless_transitions_core.
                // Mirror ObjectReference.IsRefInTransitionCell (118369) in the player's
                // current doorway. CommonLibSF has the field but no spatial predicate.
                static REL::Relocation<bool (*)(RE::TESObjectCELL*, bool)> loaded{ REL::ID(1015170) };
                static REL::Relocation<bool (*)(RE::TESObjectREFR*, RE::TESObjectREFR*)> inside{ REL::ID(61389) };
                if (door->parentCell == player.parentCell && loaded(room, false)) {
                    result.inside = inside(&player, door);
                }
            }
        }
        return result;
    }

    struct State
    {
        RE::TESFormID cell{};
        bool loading{};
        bool fader{};
        std::array<int, 3> cells{};
        std::array<Door, 4> doors{};

        bool operator==(const State&) const = default;
    };

    // An explicit request from the owner of this test starts one short walk. Stop at
    // the projected box or, in the other direction, once clear of the threshold.
    class Walk
    {
    public:
        bool Initialize()
        {
            wchar_t name[64]{};
            swprintf_s(name, L"Local\\OSFTransitionWalk-%lu", ::GetCurrentProcessId());
            m_trigger.reset(::CreateEventW(nullptr, FALSE, FALSE, name));
            return m_trigger != nullptr;
        }

        void Update(const State& state, RE::TESFormID index, float y, ULONGLONG now)
        {
            const bool a = state.cell == index + 0x800;
            const bool b = state.cell == index + 0x801;
            const auto& door = state.doors[b ? 1 : 0];
            const bool allowed = (a || b) && door.state == DoorOpenState::kOpen && !state.loading && !state.fader;
            if (m_cell) {
                if (!allowed || state.cell != m_cell || now >= m_deadline || m_heading * y >= m_distance) {
                    Engine::SetPlayerAutoMove(false);
                    m_cell = 0;
                    REX::INFO("[Room] Walk end y={:.3f} timeout={}", y, now >= m_deadline);
                }
            } else if (allowed && ::WaitForSingleObject(m_trigger.get(), 0) == WAIT_OBJECT_0 && std::abs(y) > 0.6f) {
                m_cell = state.cell;
                m_heading = y < 0 ? 1.f : -1.f;
                const bool goingIn = a == (m_heading > 0);
                m_distance = goingIn ? 1.15f : 1.55f;
                m_deadline = now + 5000;
                Engine::SetPlayerAutoMove(true);
                REX::INFO("[Room] Walk begin y={:.3f} target={:.3f}", y, m_heading * m_distance);
            }
        }

    private:
        std::unique_ptr<void, decltype(&::CloseHandle)> m_trigger{ nullptr, &::CloseHandle };
        RE::TESFormID m_cell{};
        ULONGLONG m_deadline{};
        float m_heading{};
        float m_distance{};
    };

    Walk g_walk;

    void Sample()
    {
        if (g_positioning.load()) {
            return;
        }
        const auto* main = RE::Main::GetSingleton();
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!main || main->quitGame || main->resetGame || !player || !player->parentCell) {
            return;
        }
        static const auto index = FixtureIndex();
        if (!index) {
            return;
        }
        g_roomId = *index + 0x802;
        State state{ .cell = player->parentCell->GetFormID() };
        g_fixtureCell = state.cell >= *index + 0x800 && state.cell <= *index + 0x802 ? state.cell : 0;
        if (const auto* ui = RE::UI::GetSingleton()) {
            static const RE::BSFixedString loading("LoadingMenu"), fader("FaderMenu");
            state.loading = ui->IsMenuOpen(loading);
            state.fader = ui->IsMenuOpen(fader);
        }
        RE::TESObjectCELL* room = nullptr;
        for (std::uint32_t i = 0; i < state.cells.size(); ++i) {
            auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(*index + 0x800 + i);
            state.cells[i] = cell ? cell->cellState.underlying() : -1;
            if (i == 2) {
                room = cell;
            }
        }
        for (std::uint32_t i = 0; i < state.doors.size(); ++i) {
            state.doors[i] = ReadDoor(*index + 0x810 + i, room, *player);
        }
        // Compare discrete events every drain. Coordinates accompany each event and heartbeat.
        const auto now = ::GetTickCount64();
        const auto pos = player->GetPosition();
        g_walk.Update(state, *index, pos.y, now);
        static State previous{};
        static ULONGLONG last{};
        if (previous == state && now - last < 1000) {
            return;
        }
        previous = state;
        last = now;
        REX::INFO("[Room] cell={:08X} x={:.3f} y={:.3f} z={:.3f} loading={} fader={} cells={},{},{} A={} B={} RA={} RB={} ms={}",
            state.cell, pos.x, pos.y, pos.z, int(state.loading), int(state.fader),
            state.cells[0], state.cells[1], state.cells[2], state.doors[0].Text(), state.doors[1].Text(),
            state.doors[2].Text(), state.doors[3].Text(), now);
    }

    void Observe() noexcept
    {
        auto* queue = Queue::GetSingleton();
        if (!queue || !Queue::IsQueueEnabled() || Queue::GetDrainOwnerThreadID() == ::GetCurrentThreadId() ||
            g_pending.exchange(true)) {
            return;
        }
        try {
            queue->AddTask([]() noexcept {
                if (Queue::GetDrainOwnerThreadID() == ::GetCurrentThreadId()) {
                    try {
                        Sample();
                    } catch (const std::exception& error) {
                        REX::ERROR("[Room] Sample failed: {}", error.what());
                    }
                }
                g_pending = false;
            });
        } catch (const std::bad_alloc&) {
            g_pending = false;
            REX::ERROR("[Room] Could not enqueue a sample");
        }
    }
}

SFSE_PLUGIN_LOAD(const SFSE::LoadInterface* sfse)
{
    SFSE::Init(sfse, { .trampoline = true });
    if (!g_walk.Initialize()) {
        REX::ERROR("[Room] Cannot create walk event");
        return false;
    }
    using namespace OSF::Seamless::Engine;
    if (!AreInstalled<PositionPlayer<IDs::MainPositionPlayerCaller1, Offsets::kMainCaller1PositionCall>,
                      PositionPlayer<IDs::MainPositionPlayerCaller2, Offsets::kMainCaller2PositionCall>,
                      RoomTransfer<61386, 0x34>, RoomTransfer<61439, 0x21>, CloseVolume>()) {
        return false;
    }
    const auto* messages = SFSE::GetMessagingInterface();
    return messages && messages->RegisterListener([](SFSE::MessagingInterface::Message* message) {
        if (message && message->type == SFSE::MessagingInterface::kPostPostDataLoad) {
            if (const auto* tasks = SFSE::GetTaskInterface()) {
                tasks->AddPermanentTask(Observe);
            }
        }
    });
}
