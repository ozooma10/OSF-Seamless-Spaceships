#pragma once

#include "LadderRoutes.h"

// Where the camera belongs while the player is on the ladder. The climb into a landed ship is outside, so the game keeps the
// camera out of everything in the bay, but not out of the inside of the ship. Engine-free.
namespace OSF::Seamless
{
    struct CameraPlace
    {
        float amount{ 0.0f };  // of the way from the game's own place to this one
        float meters{ 0.0f };  // from the neck
        float angle{ 0.0f };   // from straight behind the player to their right, in radians
    };

    // The room at the foot is the game's. On the way through the opening the camera is close behind the right shoulder, so that
    // it stays inside and the hands are in the picture. Up in the ship it backs off again, but not into what stands around the
    // hatch.
    [[nodiscard]] CameraPlace ComputeCameraPlace(float climbedMeters, const LadderShape& ladder) noexcept;

    // Third person looks at the player's neck, and what is in the way pulls the camera in along that line. This is the share
    // of the way that puts it into its place. The game never lets it closer than about 0.4 m.
    [[nodiscard]] float ComputeCameraShare(Vec3 playerPos, Vec3 cameraPos, const CameraPlace& place) noexcept;

    // How far to turn the camera around the neck for that angle. Nothing when it is there already, because the game has it to
    // the right by itself or the player looks that way. Never more than the angle either.
    [[nodiscard]] float ComputeCameraTurn(Vec3 playerPos, float playerHeading, Vec3 cameraPos, const CameraPlace& place) noexcept;

    // To the right around the neck, as far away as before.
    [[nodiscard]] Vec3 TurnCamera(Vec3 playerPos, Vec3 cameraPos, float turn) noexcept;

    // The camera as the player has it: x to their right, y ahead of them and z above their feet. So it stays the same when a
    // change of cells moves and turns everything.
    struct CameraPose
    {
        Vec3  pos{};
        float yaw{ 0.0f };    // of the view, to the right of where the player faces
        float pitch{ 0.0f };  // of the view, upwards
    };

    // The directions of the camera itself.
    struct CameraAxes
    {
        Vec3 right{};
        Vec3 ahead{};
        Vec3 up{};
    };

    [[nodiscard]] CameraPose ComputeCameraPose(Vec3 cameraPos, const CameraAxes& axes, Vec3 playerPos, float playerHeading) noexcept;
    [[nodiscard]] Vec3       ComputeCameraPos(const CameraPose& pose, Vec3 playerPos, float playerHeading) noexcept;
    // Turns the view up and then to the right.
    [[nodiscard]] CameraAxes TurnCameraAxes(const CameraAxes& axes, float yaw, float pitch) noexcept;

    enum class PlayerView : std::uint8_t
    {
        kNone,
        kFirstPerson,
        kThirdPerson
    };

    struct ViewFrame
    {
        PlayerView view{ PlayerView::kNone };
        bool       isClimbing{ false };

        bool operator==(const ViewFrame&) const = default;
    };

    // The game cuts to third person for a climb, and turns the view behind the player in one frame. This takes the camera
    // there from where it was, around the player. The way back to first person stays a cut, as after the game's own ladders:
    // the arms of that view are there at once, and a camera still on its way to the eyes would pass through them.
    class CameraGlide
    {
    public:
        // Starts when the view changes at a ladder. That is from where the camera was in the last frame.
        void Follow(const ViewFrame& last, const ViewFrame& now, const CameraPose& shown, double sinceLadderMs, double nowMs) noexcept;

        [[nodiscard]] bool       IsUnderWay(double nowMs) const noexcept;
        // Where to put the camera, when the game wants it there.
        [[nodiscard]] CameraPose ComputePose(const CameraPose& wanted, double nowMs) const noexcept;

    private:
        CameraPose m_from{};
        double     m_startedMs{ 0.0 };
        bool       m_isStarted{ false };
    };
}
