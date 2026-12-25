#pragma once

// Moving the player into another cell normally stops the game until everything it is loading anywhere has finished,
// which it only checks every 50 ms, until every path search has finished, and until the navigation data around the
// player has been built again. A ship transition only needs the place the player arrives in. Once that is fully loaded
// these waits are left out, and the rest carries on in the background as it does while walking. Outdoors that includes
// the world's persistent cell, which always loads during the exit, so that cell gets a short wait of its own. After
// boarding, the next frame also leaves out the wait for outdoor cells that are still being attached.
namespace OSF::Seamless::ArrivalWaits
{
    // Without the hooks a transition still works, but keeps the game's waits.
    void InstallHooks();

    // Covers one seamless ship transition, around the game's PositionPlayer call. Game thread only.
    class Scope
    {
    public:
        explicit Scope(bool seamlessShip);
        ~Scope();

        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;

    private:
        RE::Setting* m_navMeshWait{ nullptr };  // set while this scope has it switched off
    };

    // Where the player is about to arrive. Until one of these is called the game waits as usual.
    void ArriveInside(const RE::TESObjectCELL* ship);
    void ArriveOutside(RE::TESWorldSpace* worldSpace, const RE::NiPoint3& position);
}
