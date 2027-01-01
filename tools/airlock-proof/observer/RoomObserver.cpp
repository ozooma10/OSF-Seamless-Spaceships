// Private fixture only. Leave travel decisions and all door data to the game.
#include "EngineBindings.h"
#include "Dock.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace
{
    using Queue = RE::BSService::TaskQueue;
    using namespace OSF::Seamless;
    std::atomic<bool> g_pending{};
    std::atomic<bool> g_positioning{};
    std::atomic<RE::TESFormID> g_roomId{};
    std::atomic<RE::TESFormID> g_fixtureCell{};
    std::atomic<RE::TESFormID> g_boarding{};

    // One chamber visit. A failed lookup must not disarm placement or LeaveOrbit.
    struct DockSystem
    {
        RE::TESFormID home{};
        RE::TESFormID partner{};
        RE::TESFormID system{};
    };
    std::atomic<DockSystem> g_dockSystem{};

    void EndCrossing()
    {
        g_boarding = 0;
        g_dockSystem.store({});
    }

    // The player still belongs to the departing interior here. Steam .244
    // RVAs 16E83AB and 16E83B7 resolve a system from the current body.
    DockSystem CaptureSystem(RE::PlayerCharacter& player, RE::TESFormID from)
    {
        const bool live = RE::PlayerCharacter::GetSingleton() == &player && !Engine::IsWorldGoingAway();
        const auto home = live ? Engine::GetPlayerHomeShipSafe(&player) : nullptr;
        const auto* partner = home && home->IsSpaceshipDocked() ? Engine::GetDockedPartnerShipRef(home.get()) : nullptr;
        DockSystem pair{ home ? home->GetFormID() : 0, partner ? partner->GetFormID() : 0 };
        RE::TESFormID body{};
        std::string_view status;
        if (!live) {
            status = "world-reset";
        } else if (!partner || partner->IsDisabled() || partner->IsDeleted()) {
            status = "no-partner";
        } else if (!Dock::MatchesPair(home.get(), partner) || !Dock::PortsMatch()) {
            status = "pair-changed";
        } else if (!Dock::OrbitAttached(Orbit::Observe())) {
            status = "orbit-detached";
        } else if ((from != Dock::g_ends[0].cell && from != Dock::g_ends[1].cell) ||
                   Engine::GetShipOfCell(player.parentCell).get() != (from == Dock::g_ends[0].cell ? home.get() : partner)) {
            status = "owner-mismatch";
        } else {
            body = RE::BGSPlanet::GetCurrentBodyFormID().value_or(0);
            const auto system = body ? RE::BSGalaxy::GetSystemFormID(body).value_or(0) : 0;
            const auto* star = system ? RE::TESForm::LookupByID(system) : nullptr;
            if (!system) {
                status = body ? "no-system" : "no-body";
            } else if (!star || !star->Is(RE::FormType::kSTDT) || star->IsDeleted()) {
                status = "invalid-star";
            } else {
                pair.system = system;
                status = "ready";
            }
        }
        REX::INFO("[Dock] systemCapture from={:08X} home={:08X} partner={:08X} body={:08X} system={:08X} status={}",
            from, pair.home, pair.partner, body, pair.system, status);
        return pair;
    }

    // A chamber has no vessel. The normal fallback at 102642+D14 can then
    // place the partner billions of metres from its docked ship. Keep the frame
    // of the docked pair, but let the game choose and move to its cell.
    struct DockPlacement
    {
        static void Modified(RE::TESObjectREFR* source, RE::TESObjectCELL** parent,
            RE::NiPoint3* position, RE::NiMatrix3* orientation, bool useParent)
        {
            Original(source, parent, position, orientation, useParent);
            if (!Dock::g_mounted.load() || !g_positioning.load() || useParent || !source || !position ||
                !orientation || !parent || !*parent) {
                return;
            }
            const auto origin = g_fixtureCell.load();
            const bool fromShip = origin == Dock::g_ends[0].cell;
            const auto& departing = Dock::g_ends[fromShip ? 0 : 1];
            if (origin != departing.cell || (*parent)->GetFormID() != departing.exterior ||
                !Dock::OrbitAttached(Orbit::Observe())) {
                return;
            }
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player || !player->parentCell || player->parentCell->GetFormID() != g_roomId.load()) {
                return;
            }
            const auto home = Engine::GetPlayerHomeShipSafe(player);
            const auto* partner = home && home->IsSpaceshipDocked() ? Engine::GetDockedPartnerShipRef(home.get()) : nullptr;
            if (!Dock::MatchesPair(home.get(), partner) || source != (fromShip ? home.get() : partner)) {
                return;
            }
            // The angle extractor following this call reads the transposed
            // basis on this fixture. Keep the game's cell and attachment path.
            *position = source->GetPosition();
            RE::NiQuaternion::EulerZXY(source->GetAngle()).ToMatrix(*orientation);
            *orientation = orientation->Transpose();
            g_boarding = (fromShip ? partner : home.get())->GetFormID();
            REX::INFO("[Dock] Preserved placement of {:08X} entering the chamber", source->GetFormID());
        }

        static inline REL::THook Original{ REL::ID(Engine::IDs::MovePlayerToInteriorCell), 0xD14, Modified };
    };

    // Use the same pair for the whole crossing. A different endpoint,
    // a lost partner or an unloaded orbit must take the ordinary path.
    struct LeaveOrbit
    {
        static void Modified(void* tes, std::uint32_t flags)
        {
            if (g_positioning.load() && g_boarding.load() && g_fixtureCell.load() != g_roomId.load() &&
                !flags && Orbit::Observe().attached) {
                REX::INFO("[Dock] Retaining orbit for the chamber");
                return;
            }
            Original(tes, flags);
        }

        static inline REL::THook Original{ REL::ID(Engine::IDs::MovePlayerToInteriorCell), 0x1234, Modified };
    };

    std::string_view CorrectReturn(RE::TESFormID& system, RE::TESFormID vessel)
    {
        const auto entry = g_dockSystem.load();
        if (!entry.system) {
            return "no-capture";
        }
        if (!vessel || vessel != entry.home || vessel != g_boarding.load()) {
            return "unexpected-vessel";
        }
        if (Engine::IsWorldGoingAway()) {
            return "world-reset";
        }
        if (!Dock::OrbitAttached(Orbit::Observe())) {
            return "orbit-detached";
        }
        const auto home = Engine::GetPlayerHomeShipSafe(RE::PlayerCharacter::GetSingleton());
        if (!home || home->GetFormID() != entry.home || !home->IsSpaceshipDocked()) {
            return "home-not-docked";
        }
        const auto* partner = Engine::GetDockedPartnerShipRef(home.get());
        if (!partner || partner->GetFormID() != entry.partner || partner->IsDisabled() || partner->IsDeleted()) {
            return "partner-changed";
        }
        if (!home->parentCell || home->parentCell->GetFormID() != Dock::g_ends[0].exterior) {
            return "parent-changed";
        }
        if (system == entry.system) {
            return "already-requested";
        }
        system = entry.system;
        return "corrected";
    }

    // 102641 calls 97891 on both branches. Observe the matching system
    // untouched at +BBB. Only +35E can change the argument on ship return.
    template <std::ptrdiff_t Offset>
    struct ChangeSystem
    {
        static void Modified(RE::TESFormID system, RE::TESFormID vessel)
        {
            if (Dock::g_mounted.load() && g_positioning.load() && g_fixtureCell.load() == g_roomId.load()) {
                const auto requested = system;
                std::string_view status = "observed";
                if constexpr (Offset == 0x35E) {
                    status = CorrectReturn(system, vessel);
                }
                REX::INFO("[Dock] systemCall site={:X} vessel={:08X} requested={:08X} applied={:08X} status={}",
                    Offset, vessel, requested, system, status);
            }
            Original(system, vessel);
        }

        static inline REL::THook Original{ REL::ID(102641), Offset, Modified };
    };

    // The engine requests a no-fade move but does not set the corresponding
    // global until PositionPlayer+D42. Main::Update can start a spinner first.
    // Only cover that window for this fixture. Do not change either request.
    std::atomic<double> g_skipUntil{};

    void EndSkip()
    {
        if (g_skipUntil.exchange(0) && !Engine::ReadGlobalLoadingScreenActive()) {
            Engine::WriteGlobalSkipLoadingScreen(0);
            Engine::WriteGlobalLoadingMenuSpinnerOnly(0);
            Engine::WriteGlobalAllowDeferredHavokAdd(1);
        }
    }

    template <std::uint64_t Caller, std::ptrdiff_t Offset>
    struct Request
    {
        static void Modified(void* slot, Engine::TeleportRequestView* request)
        {
            const auto cell = g_fixtureCell.load();
            const auto room = g_roomId.load();
            if (cell && room && request && request->skipLoadingScreen && request->interiorCell) {
                const auto target = request->interiorCell->GetFormID();
                if (((cell == room && Dock::IsEndpoint(target, room)) || (target == room && Dock::IsEndpoint(cell, room))) &&
                    !Engine::ReadGlobalLoadingScreenActive() && !Engine::ReadGlobalSkipLoadingScreen()) {
                    Engine::WriteGlobalSkipLoadingScreen(1);
                    g_skipUntil = Engine::NowMs() + 3000;
                    REX::INFO("[Room] Early skip from={:08X} to={:08X} requestedZ={:.4f}", cell, target, request->position.z);
                }
            }
            Original(slot, request);
        }

        static inline REL::THook Original{ REL::ID(Caller), Offset, Modified };
    };

    struct StartLoading
    {
        static void Modified(void* context, bool first, std::uint32_t type, bool second, bool third)
        {
            const bool armed = g_skipUntil.load() && Engine::ReadGlobalSkipLoadingScreen() && !Engine::ReadGlobalLoadingScreenActive();
            Original(context, first, type, second, third);
            if (armed && !Engine::ReadGlobalLoadingScreenActive()) {
                // Leave deferred Havok adds disabled until the move finishes.
                // The freshly attached floor must participate in placement.
                Engine::WriteGlobalLoadingMenuSpinnerOnly(0);
                REX::INFO("[Room] Early skip intercepted spinner");
            }
        }

        static inline REL::THook Original{ REL::ID(Engine::IDs::MainUpdate), Engine::Offsets::kMainUpdateStartLoadingCall, Modified };
    };

    // Record both native PositionPlayer calls. Keep the observer out of the swap itself.
    template <std::uint64_t Caller, std::ptrdiff_t Offset>
    struct PositionPlayer
    {
        static bool Modified(RE::PlayerCharacter* player)
        {
            const auto cell = g_fixtureCell.load();
            if (!cell || !player || !player->parentCell || player->parentCell->GetFormID() != cell) {
                EndCrossing();
                return Original(player);
            }
            g_positioning = true;
            if (cell != g_roomId.load()) {
                EndCrossing();
                if (Dock::g_mounted.load()) {
                    g_dockSystem.store(CaptureSystem(*player, cell));
                }
            }
            const auto start = Engine::NowMs();
            const bool result = Original(player);
            const auto duration = Engine::NowMs() - start;
            EndSkip();
            const auto* main = RE::Main::GetSingleton();
            auto* current = main && !main->quitGame && !main->resetGame ? RE::PlayerCharacter::GetSingleton() : nullptr;
            const auto destination = current && current->parentCell ? current->parentCell->GetFormID() : 0;
            const auto at = destination ? Dock::Local(destination, current->GetPosition()) : RE::NiPoint3{};
            if (!result || cell == g_roomId.load() || destination != g_roomId.load() || !g_boarding.load()) {
                EndCrossing();
            }
            g_positioning = false;
            if (destination) {
                REX::INFO("[Room] PositionPlayer from={:08X} duration={:.2f}ms returned={} to={:08X} z={:.4f} x={:.4f} y={:.4f}",
                    cell, duration, result, destination, at.z, at.x, at.y);
            } else {
                REX::INFO("[Room] PositionPlayer from={:08X} duration={:.2f}ms returned={}", cell, duration, result);
            }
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
    // Keep fixed lining in the chamber. Any other intervention fails the run.
    // Guard only the final predicate. 61439+21 is a broad candidate scan
    // including distant cargo and crew. Its +33 checks the actual volume.
    template <std::uint64_t Visitor, std::ptrdiff_t Offset, class... Args>
    struct RoomTransfer
    {
        static bool Modified(RE::TESObjectREFR* ref, Args... args)
        {
            const bool move = Original(ref, args...);
            const auto room = g_roomId.load();
            if (!move || !room || !ref || !ref->parentCell) {
                return move;
            }
            const auto cell = ref->parentCell->GetFormID();
            if (cell == room || Dock::IsEndpoint(cell, room)) {
                const auto base = ref->GetBaseObject();
                // 61381 selects even the fixed HopeTech tunnel mesh. Leave only
                // our named lining in place. Other candidates still fail unless
                // the companion deferral plugin owns actor transfers safely.
                if (cell == room && Dock::g_mounted.load() && ref->GetFormID() == room + 0x21 &&
                    base && base->Is(RE::FormType::kSTAT) && base->GetFormID() == 0x1E0501) {
                    REX::INFO("[Room] Held chamber lining ref={:08X}", ref->GetFormID());
                    return false;
                }
                static const bool companionDeferral = ::GetModuleHandleW(L"RoomCompanion.dll") != nullptr;
                if (companionDeferral && ref->Is(RE::FormType::kACHR)) {
                    REX::INFO("[Room] Delegating actor transfer ref={:08X} base={:08X} cell={:08X} visitor={}",
                        ref->GetFormID(), base ? base->GetFormID() : 0, cell, Visitor);
                    return true;
                }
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
            if (files[i] && REX::STR::IEQUALS(files[i]->fileName, "OSFDockedRoom.esm")) {
                Dock::g_enabled = true;
                return i << 24;
            }
            if (files[i] && REX::STR::IEQUALS(files[i]->fileName, "OSFTransitionRoom.esm")) {
                return i << 24;
            }
        }
        REX::ERROR("[Room] Missing transition room fixture");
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

        void Setup(RE::PlayerCharacter& player, RE::TESFormID index)
        {
            if (::WaitForSingleObject(m_trigger.get(), 0) != WAIT_OBJECT_0) {
                return;
            }
            const RE::BSFixedString notice("MessageBoxMenu");
            if (auto* ui = RE::UI::GetSingleton(); ui && ui->IsMenuOpen(notice)) {
                if (auto* queue = RE::UIMessageQueue::GetSingleton()) {
                    queue->AddMessage(notice, RE::UI_MESSAGE_TYPE::kHide);
                }
                return;
            }
            Dock::Mount(player, index);
        }

        void Update(const State& state, RE::TESFormID index, float y, ULONGLONG now)
        {
            const bool mounted = Dock::g_mounted.load();
            const bool a = state.cell == (mounted ? Dock::g_ends[0].cell : index + 0x800);
            const bool b = state.cell == (mounted ? Dock::g_ends[1].cell : index + 0x801);
            const auto& door = state.doors[b ? 1 : 0];
            const bool allowed = (a || b) && door.state == DoorOpenState::kOpen && !state.loading && !state.fader;
            if (m_cell) {
                if (!allowed || state.cell != m_cell || now >= m_deadline || m_heading * y >= m_distance) {
                    Engine::SetPlayerAutoMove(false);
                    m_cell = 0;
                    REX::INFO("[Room] Walk end y={:.3f} timeout={}", y, now >= m_deadline);
                }
            } else if (allowed && ::WaitForSingleObject(m_trigger.get(), 0) == WAIT_OBJECT_0 && std::abs(y) > 0.6f) {
                m_heading = y < 0 ? 1.f : -1.f;
                const bool goingIn = a == (m_heading > 0);
                if (mounted && goingIn && !Dock::PrepareDestination(a)) {
                    return;
                }
                m_cell = state.cell;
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

    // The private deck survey never requests a cell change. The ship walk
    // ends just past the sill, the station walk before the fixture door.
    void SampleDeckWalk(const State& state, const RE::PlayerCharacter& player, ULONGLONG now)
    {
        const bool ship = state.cell == Dock::g_ends[0].cell;
        const auto& end = Dock::g_ends[ship ? 0 : 1];
        const bool ready = end.cell && state.cell == end.cell && !state.loading && !state.fader &&
                           player.parentCell->IsAttached();
        static std::size_t count{};
        if (!ready && !count) {
            return;
        }
        // Only the survey creates this event, before discovering the dock.
        static const std::unique_ptr<void, decltype(&::CloseHandle)> trigger{ [] {
            wchar_t name[64]{};
            swprintf_s(name, L"Local\\OSFDeckWalk-%lu", ::GetCurrentProcessId());
            return ::OpenEventW(SYNCHRONIZE, FALSE, name);
        }(), &::CloseHandle };
        if (!trigger || (!count && ::WaitForSingleObject(trigger.get(), 0) != WAIT_OBJECT_0)) {
            return;
        }

        struct Point
        {
            ULONGLONG time;
            RE::NiPoint3 position;
        };
        static std::array<Point, 128> points{};
        static unsigned int sequence{};
        static RE::TESFormID startCell{};
        const auto pos = player.GetPosition();
        const auto local = end.ToLocal(pos);
        const bool mounted = Dock::g_mounted.load();
        const bool onPath = ready && std::abs(local.x) < .05f && std::abs(local.z) < .15f &&
                            (ship ? local.y > -1.85f && local.y < .75f &&
                                        (!mounted || state.doors[0].state == DoorOpenState::kOpen) :
                                    local.y > -3.6f);
        if (!count) {
            if (!onPath || local.y > (ship ? -1.55f : -2.6f) || !Dock::PortsMatch()) {
                REX::WARN("[Dock] Rejected deck walk outside the docked approach");
                return;
            }
            startCell = state.cell;
            points[count++] = { now, pos };
            Engine::SetPlayerAutoMove(true);
            return;
        }

        points[count++] = { now, pos };
        const bool valid = onPath && state.cell == startCell;
        const bool reached = valid && local.y >= (ship ? .4f : -1.95f);
        if (!reached && valid && now - points.front().time < 2500 && count < points.size()) {
            return;
        }
        Engine::SetPlayerAutoMove(false);
        const auto length = std::exchange(count, 0);
        std::string path;
        for (std::size_t i = 0; i < length; ++i) {
            const auto& [time, at] = points[i];
            std::format_to(std::back_inserter(path), "{}{},{:.5f},{:.5f},{:.6f}", i ? "|" : "",
                time - points.front().time, at.x, at.y, at.z);
        }
        REX::INFO("[Dock] deckWalk={} mounted={} reached={} cell={:08X} samples={} path={}",
            ++sequence, mounted, reached, state.cell, length, path);
    }

    // Track one visit at a time, including sub-centimetre motion between emitted rows.
    struct Height
    {
        RE::TESFormID cell{};
        RE::NiPoint3 emitted{};
        float low{};
        float high{};
        std::uint32_t row{};

        bool Sample(RE::TESFormID fixtureCell, const RE::NiPoint3& pos)
        {
            if (!fixtureCell || cell != fixtureCell) {
                *this = { fixtureCell, pos, pos.z, pos.z };
                return fixtureCell != 0;
            }
            low = std::min(low, pos.z);
            high = std::max(high, pos.z);
            // A later step on flat deck can hide beneath the running maximum
            // of a stock obstacle. Keep every distinct station position.
            if (Dock::g_mounted.load() && cell == Dock::g_ends[1].cell) {
                return pos != emitted;
            }
            constexpr float kFloorTolerance = 0.01f;  // Test-TransitionRoom.ps1
            return std::abs(pos.z - emitted.z) >= kFloorTolerance ||
                   (std::abs(pos.z) >= kFloorTolerance) != (std::abs(emitted.z) >= kFloorTolerance);
        }
    };

    void Sample()
    {
        if (g_positioning.load()) {
            return;
        }
        if (const auto until = g_skipUntil.load(); until && Engine::NowMs() > until) {
            EndSkip();
            EndCrossing();
            REX::WARN("[Room] Early skip expired");
        }
        static Height height{};
        const auto* main = RE::Main::GetSingleton();
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!main || main->quitGame || main->resetGame || !player || !player->parentCell) {
            height = {};
            g_fixtureCell = 0;
            EndCrossing();
            return;
        }
        static const auto index = FixtureIndex();
        if (!index) {
            return;
        }
        g_roomId = *index + 0x802;
        State state{ .cell = player->parentCell->GetFormID() };
        if (const auto* ui = RE::UI::GetSingleton()) {
            static const RE::BSFixedString loading("LoadingMenu"), fader("FaderMenu");
            state.loading = ui->IsMenuOpen(loading);
            state.fader = ui->IsMenuOpen(fader);
        }
        if (Dock::g_enabled && !state.loading && !state.fader && player->parentCell->IsAttached()) {
            Dock::Survey(*player);
            if (!Dock::g_mounted.load()) {
                g_walk.Setup(*player, *index);
            }
        }
        const auto roomId = *index + 0x802;
        const auto fixtureCell = state.cell == roomId || Dock::IsEndpoint(state.cell, roomId) ? state.cell : 0;
        g_fixtureCell = fixtureCell;
        if (g_boarding.load() && fixtureCell != roomId) {
            EndCrossing();
        }
        // COC briefly assigns the seed's old height before the first cell
        // attaches. Once sampling has started, include every handoff.
        if (!height.cell && fixtureCell && (!player->parentCell->IsAttached() || state.loading || state.fader)) {
            return;
        }
        RE::TESObjectCELL* room = nullptr;
        for (std::uint32_t i = 0; i < state.cells.size(); ++i) {
            const auto id = i < 2 && Dock::g_mounted.load() ? Dock::g_ends[i].cell : *index + 0x800 + i;
            auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(id);
            state.cells[i] = cell ? cell->cellState.underlying() : -1;
            if (i == 2) {
                room = cell;
            }
        }
        for (std::uint32_t i = 0; i < state.doors.size(); ++i) {
            state.doors[i] = ReadDoor(*index + 0x810 + i, room, *player);
        }
        // Compare height and discrete events every drain, including both walks.
        const auto now = ::GetTickCount64();
        const auto pos = Dock::Local(state.cell, player->GetPosition());
        if (Dock::g_enabled) {
            SampleDeckWalk(state, *player, now);
            // Horizontal crossings prepare their destination in Walk::Update when walking inward.
            // Vertical-shaft crossings ascend without auto-move, so prepare once in the elevated shaft.
            static bool preparedInShaft{};
            const bool onShip = Dock::g_mounted.load() && state.cell == Dock::g_ends[0].cell;
            const bool inOpenShaft = onShip && pos.z > 1.0f && !state.loading && !state.fader &&
                                     player->parentCell->IsAttached() &&
                                     state.doors[0].state == DoorOpenState::kOpen &&
                                     state.doors[0].inside == 1;
            if (!inOpenShaft) {
                preparedInShaft = false;
            } else if (!preparedInShaft) {
                preparedInShaft = true;
                const auto destId = Dock::g_ends[1].cell;
                if (const auto* dest = RE::TESForm::LookupByID<RE::TESObjectCELL>(destId);
                    dest && !Engine::CellHasMountedSubScene(dest)) {
                    (void)Dock::PrepareDestination(true);
                }
            }
        }
        g_walk.Update(state, *index, pos.y, now);
        static State previous{};
        static ULONGLONG last{};
        if (!height.Sample(fixtureCell, pos) && previous == state && now - last < 1000) {
            return;
        }
        height.emitted = pos;
        previous = state;
        last = now;
        REX::INFO("[Room] cell={:08X} x={:.4f} y={:.4f} z={:.4f} loading={} fader={} cells={},{},{} A={} B={} RA={} RB={} ms={} zMin={:.4f} zMax={:.4f} row={}",
            state.cell, pos.x, pos.y, pos.z, int(state.loading), int(state.fader),
            state.cells[0], state.cells[1], state.cells[2], state.doors[0].Text(), state.doors[1].Text(),
            state.doors[2].Text(), state.doors[3].Text(), now, height.low, height.high, ++height.row);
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
                      DockPlacement, LeaveOrbit, ChangeSystem<0x35E>, ChangeSystem<0xBBB>, CloseVolume,
                      RoomTransfer<61386, 0x34>, RoomTransfer<61439, 0x33, RE::TESObjectREFR*>,
                      Request<61402, 0x4E6>, Request<61390, 0x1746>, StartLoading>()) {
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
