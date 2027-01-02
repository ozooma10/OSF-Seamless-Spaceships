#pragma once

#include "BayAirlockPolicy.h"
#include "DockedAirlockPolicy.h"
#include "DoorwayMath.h"
#include "HatchLid.h"
#include "HatchMath.h"
#include "HatchPolicy.h"
#include "ShipPolicy.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <typeinfo>
#include <vector>

namespace OSF::Seamless
{
    [[nodiscard]] inline Vec3 ToVec3(const RE::NiPoint3& point) noexcept
    {
        return { point.x, point.y, point.z };
    }

    [[nodiscard]] inline RE::NiPoint3 ToNiPoint3(const Vec3& point) noexcept
    {
        return { point.x, point.y, point.z };
    }
}

namespace OSF::Seamless::Engine
{
    // Verified on Starfield 1.16.244.0 (Steam) with SFSE Address Library v21 (versionlib-1-16-244-0.bin).
    // The Address Library finds the functions in other versions too, but not the offsets and table slots inside them, so SFSE
    // loads the plugin on this version only (see xmake.lua). tools/audit-hygiene.py compares the IDs, and what the patched calls
    // and table slots below lead to, with the game's own files.
    static_assert(SFSE::RUNTIME_LATEST == SFSE::RUNTIME_SF_1_16_244,
        "CommonLibSF names its latest version as the one to load on. Verify everything below on it first.");

    namespace IDs
    {
        // Core engine globals, extra data, and teleport lookup
        inline constexpr std::uint64_t PendingLoaderGlobalA = 883707;               // RVA 0x5E758E8 (+0x54C flushState)
        inline constexpr std::uint64_t GlobalSkipLoadingScreen = 883329;            // RVA 0x5E60B1D (uint8_t)
        inline constexpr std::uint64_t GlobalLoadingScreenActive = 883330;          // RVA 0x5E60AFA (uint8_t)
        inline constexpr std::uint64_t GlobalLoadingMenuSpinnerOnly = 883628;       // RVA 0x5E71781 (uint8_t)
        inline constexpr std::uint64_t GlobalAllowDeferredHavokAdd = 883688;        // RVA 0x5E758AD (uint8_t)
        inline constexpr std::uint64_t GlobalInstantEyeAdaptReset = 883702;         // RVA 0x5E758DD (uint8_t)
        inline constexpr std::uint64_t RenderState_MainGlobals = 936470;            // RVA 0x5FB08E8 (+0x64 main view, +0x80 worldCam, +0x3D0 sceneId)
        inline constexpr std::uint64_t PlayerControlsPtr = 938464;                  // RVA 0x61E23E0
        inline constexpr std::uint64_t Camera1st3rdSwitchDelay = 925959;            // RVA 0x5F55448
        inline constexpr std::uint64_t Actor_SetPosition = 101055;                  // RVA 0x193B410
        inline constexpr std::uint64_t PlayerCameraResetRigidBody = 113416;         // RVA 0x1E8EA50
        inline constexpr std::uint64_t SnapCellFadeNodes = 62823;                   // RVA 0xB0C2D0
        inline constexpr std::uint64_t BGSLODManagerPtr = 937607;                   // RVA 0x5FD9C20 (+0xE9 loadingFlag)
        inline constexpr std::uint64_t EndLoadingScreen_QueueRenderCommit = 46154;  // RVA 0x5876D0
        inline constexpr std::uint64_t MainUpdateLighting = 99415;                  // RVA 0x188AD90
        inline constexpr std::uint64_t PushSceneLighting = 127249;                  // RVA 0x2431680
        inline constexpr std::uint64_t BlendImageSpaces = 127271;                   // RVA 0x2433D50
        inline constexpr std::uint64_t AssignColorGradeTables = 127265;             // RVA 0x2433360

        // Transition pipeline & empty-frame CreationRenderer pump
        inline constexpr std::uint64_t DoorTeleport = 61403;                        // RVA 0xA8F9D0
        inline constexpr std::uint64_t PositionPlayer = 102632;                     // RVA 0x1A20380
        inline constexpr std::uint64_t MainPositionPlayerCaller1 = 99386;           // RVA 0x18842A0 (+0x19 -> PositionPlayer)
        inline constexpr std::uint64_t MainPositionPlayerCaller2 = 99465;           // RVA 0x1895CC0 (+0x22C -> PositionPlayer)
        inline constexpr std::uint64_t MainUpdate = 99406;                          // RVA 0x1888410
        inline constexpr std::uint64_t MovePlayerToInteriorCell = 102642;           // RVA 0x1A25420
        inline constexpr std::uint64_t PlaceFollowersBehind = 100875;               // RVA 0x191C960
        inline constexpr std::uint64_t NavObstacles_Update = 39699;                 // RVA 0x3BF2F0
        inline constexpr std::uint64_t TES_UpdateCellQueue = 46021;                 // RVA 0x5774B0
        inline constexpr std::uint64_t SwitchExteriorGrid = 46038;                  // RVA 0x57B7F0
        inline constexpr std::uint64_t AttachFinishedLoads = 127113;                // RVA 0x24259F0 (within the time one frame has for it)
        inline constexpr std::uint64_t CreationRendererSubmitFrame = 140241;        // RVA 0x2912A90
        inline constexpr std::uint64_t CreationRendererNoopCallbackVtable = 482239; // RVA 0x4DA9748
        inline constexpr std::uint64_t CreationRendererNoopCallbackDtor = 37284;    // RVA 0x31A630
        inline constexpr std::uint64_t CreationRendererFrameSyncPtr = 937240;       // RVA 0x5FC2DA0
        inline constexpr std::uint64_t CreationRendererPtr = 939226;                // RVA 0x61EEDE8

        // Horizontal bay walk-through doors and DCSH close audio
        inline constexpr std::uint64_t DoorActivate = 61390;                        // RVA 0xA8C060
        inline constexpr std::uint64_t RefIsActivationBlocked = 63640;              // RVA 0xB6D970
        inline constexpr std::uint64_t DoorSendAnimGraphOpenClose = 47127;          // RVA 0x5CC380
        inline constexpr std::uint64_t DoorGetOpenState = 47134;                    // RVA 0x5CDC70
        inline constexpr std::uint64_t DoorSetOpenStateFlag = 63377;                // RVA 0xB47420
        inline constexpr std::uint64_t DoorClearOpenStateFlag = 63378;              // RVA 0xB475B0
        inline constexpr std::uint64_t DoorAnimInProgressRemove = 99959;            // RVA 0x18BCFB0
        inline constexpr std::uint64_t RefrAnimGraphHolderVtable = 413260;          // RVA 0x4B96970
        inline constexpr std::uint64_t AudioPlayParamsCtor = 37274;                 // RVA 0x319CA0
        inline constexpr std::uint64_t AudioPlaySound = 73478;                      // RVA 0xF20430
        inline constexpr std::uint64_t AudioPlayParamsFreeVec = 37286;              // RVA 0x31A780
        inline constexpr std::uint64_t BSFixedStringRelease = 139340;               // RVA 0x28CAEA0

        // The bay as an airlock
        inline constexpr std::uint64_t RefSetOpenState = 47129;                     // RVA 0x5CC6A0
        inline constexpr std::uint64_t ConditionIsTrue = 71422;                     // RVA 0xE466F0

        // Collision of doors and bay hulls
        inline constexpr std::uint64_t ExtraDataListGetHavokWorld = 44831;          // RVA 0x005105C0
        inline constexpr std::uint64_t ExteriorHavokWorldPtrPtr = 938080;           // RVA 0x061DF6E8

        // Ladder hatches: their collision, models and prompt
        inline constexpr std::uint64_t BhkNPGetBodyId = 125371;                     // RVA 0x02376C70
        inline constexpr std::uint64_t BhkNPGetCollisionFilter = 125373;            // RVA 0x02376F60
        inline constexpr std::uint64_t BhkNPSetCollisionFilter = 125374;            // RVA 0x023770D0
        inline constexpr std::uint64_t BhkNPGetTransform = 125389;                  // RVA 0x02378050
        inline constexpr std::uint64_t BhkNPSetTransform = 125390;                  // RVA 0x02378170
        inline constexpr std::uint64_t ActorGetCollisionFilter = 101035;            // RVA 0x01936090
        inline constexpr std::uint64_t EngineAllocate = 37205;                      // RVA 0x0316C00
        inline constexpr std::uint64_t BSFadeNodeConstruct = 126934;                // RVA 0x2418D70
        inline constexpr std::uint64_t ModelDBDemand = 127172;                      // RVA 0x2429820
        inline constexpr std::uint64_t NiObjectClone = 147157;                      // RVA 0x2BD0010
        inline constexpr std::uint64_t Player_UpdateCrosshairPick = 102684;         // RVA 0x1A34F30
        inline constexpr std::uint64_t Prompt_PlaceOnScreen = 86172;                // RVA 0x1468DB0
        inline constexpr std::uint64_t Prompt_GetChangeEventSource = 86098;         // RVA 0x1462930

        // The game's own ladder climbs, which it calls traversals
        inline constexpr std::uint64_t TraversalManagerPtr = 937620;                // RVA 0x5FD9C80
        inline constexpr std::uint64_t TraversalCheckRoute = 50110;                 // RVA 0x6CC3C0
        inline constexpr std::uint64_t TraversalFindRouteData = 50154;              // RVA 0x6D7B20
        inline constexpr std::uint64_t TraversalInsertRoute = 50169;                // RVA 0x6D8F00
        inline constexpr std::uint64_t TraversalUnregisterRef = 50104;              // RVA 0x6C9B00
        inline constexpr std::uint64_t ExtraDataListAddTraversal = 45167;           // RVA 0x535EF0
        inline constexpr std::uint64_t ExtraDataListRemove = 44741;                 // RVA 0x501450
        inline constexpr std::uint64_t PathingRefObjectCount = 884299;              // RVA 0x5E7A41C
        inline constexpr std::uint64_t PathingLocationBuilderPtr = 937453;          // RVA 0x5FD4368
        inline constexpr std::uint64_t PathingBuildLocation = 71888;                // RVA 0xE7D280
        inline constexpr std::uint64_t PathingResolveLocation = 133634;             // RVA 0x2675230
        inline constexpr std::uint64_t PathingDestroyLocation = 133599;             // RVA 0x2671980
        inline constexpr std::uint64_t NavMeshInfoMapsPtr = 937521;                 // RVA 0x5FD8180 (+0x78)
        inline constexpr std::uint64_t Player_ActivateRef = 102689;                 // RVA 0x1A368A0
        inline constexpr std::uint64_t Player_StartTraversal = 102664;              // RVA 0x1A2FE20
        inline constexpr std::uint64_t Actor_CancelTraversal = 101263;              // RVA 0x1958CF0
        inline constexpr std::uint64_t Actor_SetRestrained = 100871;                // RVA 0x191C2F0
        inline constexpr std::uint64_t PlayerCameraPopState = 113421;               // RVA 0x1E8F130
        inline constexpr std::uint64_t Ref_DisableUserEvents = 63646;               // RVA 0xB6E030
        inline constexpr std::uint64_t Ref_ReleaseUserEvents = 63647;               // RVA 0xB6E400
        inline constexpr std::uint64_t HUD_ShowClimbingLadder = 91179;              // RVA 0x15CA320
        inline constexpr std::uint64_t ThirdPersonPlaceCamera = 113493;             // RVA 0x1E964B0

        // Landed & docked spaceship helpers and sub-scene attach/detach
        inline constexpr std::uint64_t SpaceshipLookupByCellPtr = 1015271;          // RVA 0x0927020
        inline constexpr std::uint64_t SpaceshipIsShipInExterior = 1016823;         // RVA 0x211A000
        inline constexpr std::uint64_t Spaceship_GetDockedPartner = 120236;         // RVA 0x213A050
        inline constexpr std::uint64_t Player_GetHomeShip = 102957;                 // RVA 0x1A6BD50
        inline constexpr std::uint64_t IsSpaceshipExterior = 1015130;               // RVA 0x03FB7B0
        inline constexpr std::uint64_t SpaceCombatMgrPtr = 937526;                  // RVA 0x5FD81A8
        inline constexpr std::uint64_t IsPlayerInSpaceCombat = 120639;              // RVA 0x2168EE0
        inline constexpr std::uint64_t UIMenuShipLoadToCockpit = 86522;             // RVA 0x147DC40
        inline constexpr std::uint64_t TakeoffMenu_ExitShip_Travel = 93836;         // RVA 0x1675A50
        inline constexpr std::uint64_t TakeoffMenu_BoardDocked = 93838;             // RVA 0x1675CC0
        inline constexpr std::uint64_t Spaceship_AttachInteriorCell = 57041;        // RVA 0x0914D70
        inline constexpr std::uint64_t Spaceship_DetachInteriorCellByHandle = 57118;// RVA 0x0922EB0

        // Eviction & external RefMoveTo safety hooks
        inline constexpr std::uint64_t LoadedCellDB_Evict = 41045;                  // RVA 0x421B20
        inline constexpr std::uint64_t CacheEvictUnloadCell = 41074;                // RVA 0x422FA0
        inline constexpr std::uint64_t RefMoveToCaller1 = 66881;                    // RVA 0x00C6C500
        inline constexpr std::uint64_t RefMoveToCaller2 = 97931;                    // RVA 0x017E5F90
        inline constexpr std::uint64_t RefMoveToCallerConsole = 99963;              // RVA 0x018BD410
        inline constexpr std::uint64_t RefMoveToCallerTask1 = 100255;               // RVA 0x018CD370
        inline constexpr std::uint64_t RefMoveToCallerTask2 = 100342;               // RVA 0x018CEDA0

        // Native transitionCell airlocks & docked orbit/system preservation
        inline constexpr std::uint64_t TransitionCell_PrepareExit = 61385;          // RVA 0xA8B000
        inline constexpr std::uint64_t DoorHandleClose = 61402;                     // RVA 0xA8F410
        inline constexpr std::uint64_t TransitionCell_ExitVisitor = 61386;          // RVA 0xA8B970
        inline constexpr std::uint64_t TransitionCell_EntryVisitor = 61439;         // RVA 0xA93D40
        inline constexpr std::uint64_t MovePlayerToSpaceSystem = 102641;            // RVA 0x1A24550
        inline constexpr std::uint64_t RefMoveTo = 66148;                           // RVA 0xC37260
        inline constexpr std::uint64_t RefMoveToInternal = 66149;                   // RVA 0xC37E00
        inline constexpr std::uint64_t SpaceSceneSelector = 897433;                 // RVA 0x5ED6276
        inline constexpr std::uint64_t GalaxyCellPtr = 888029;                      // RVA 0x5E87008
        inline constexpr std::uint64_t TES_LeaveOrbit = 46099;                      // RVA 0x585580
        inline constexpr std::uint64_t SpaceModulePtr = 938414;                     // RVA 0x61E2288 (+0x58 view, its +0x50 star system)
        inline constexpr std::uint64_t HavokPickInit = 43094;                       // RVA 0x494960
        inline constexpr std::uint64_t HavokWorldCastRay = 125018;                  // RVA 0x2355D70
        inline constexpr std::uint64_t HavokReferencedObjectRelease = 156224;       // RVA 0x2E8F7A0

        // Where the game asks whether it may save, apart from the save itself
        inline constexpr std::uint64_t SaveMgr_CommitQuickSave = 98643;             // RVA 0x1841E80
        inline constexpr std::uint64_t SaveMgr_CommitAutoSave = 98645;              // RVA 0x1842340
        inline constexpr std::uint64_t PauseMenu_BuildList = 93641;                 // RVA 0x1669CB0
        inline constexpr std::uint64_t PauseMenu_QuitToMenu = 93646;                // RVA 0x166A790
        inline constexpr std::uint64_t PauseMenu_QuitToDesktop = 93647;             // RVA 0x166B160
        inline constexpr std::uint64_t Console_SaveAndQuit = 98706;                 // RVA 0x1852390

        inline constexpr std::uint64_t TaskQueue_DrainUntilEmpty = 99962;           // RVA 0x18BD310
        inline constexpr std::uint64_t MainThreadId = 883601;                       // RVA 0x5E71700 (set as the main loop starts)
    }

    namespace Offsets
    {
        inline constexpr std::size_t    kDoorHandleOpenVtableSlot = 3;              // ID 411721 slot 3 -> ID 61401 (DoorHandleOpen)
        inline constexpr std::size_t    kDoorActivateVtableSlot = 84;               // ID 411733 slot 84 -> ID 61390 (DoorActivate)
        inline constexpr std::ptrdiff_t kDoorActivateSetOpenStateCall = 0x0746;     // ID 61390 + 0x0746 -> ID 47130 (DoorSetOpenState)
        inline constexpr std::ptrdiff_t kPlayerActivateRefLockCall = 0x07F5;        // ID 102689 + 0x07F5 -> ID 63646 (Ref_DisableUserEvents)
        inline constexpr std::size_t    kLoadScreenPlayerMovedVtableSlot = 1;       // ID 435716 slot 1 -> ID 85280 (LoadScreenRendering_PlayerMoved)
        inline constexpr std::size_t    kAnimGraphCompInstantiateVtableSlot = 0;    // ID 393408 slot 0 -> ID 41167 (AnimGraphCompInstantiate)
        inline constexpr std::size_t    kFadeNodeUpdateVtableSlot = 73;             // ID 472039 slot 73 -> ID 126944 (FadeNode_Update)
        inline constexpr std::size_t    kFadeNodeUpdateMovingVtableSlot = 74;       // ID 472039 slot 74 -> ID 126942 (FadeNode_UpdateMoving)
        inline constexpr std::size_t    kFadeNodeUpdateRigidVtableSlot = 75;        // ID 472039 slot 75 -> ID 147188 (Node_UpdateRigid)
        inline constexpr std::uintptr_t kRefrAnimGraphHolderOffset = 0x60;
        inline constexpr std::size_t    kBhkCharProxyGetLinearVelocitySlot = 78;    // ID 471419 slot 78 -> ID 125855 (BhkCharProxyGetLinearVelocity)
        inline constexpr std::size_t    kBhkCharProxySetLinearVelocitySlot = 79;    // ID 471419 slot 79 -> ID 125854 (BhkCharProxySetLinearVelocity)
        inline constexpr std::uintptr_t kBhkCharCtrlFallStartZ = 0x348;             // field; written at ID 126402 + 0x0655, read for fall damage at ID 101218 + 0x0572

        inline constexpr std::ptrdiff_t kDoorTeleportSwapCall = 0x11B4;             // ID 61403 + 0x11B4 -> ID 102937 (SwapTeleportRequest)
        inline constexpr std::ptrdiff_t kMainUpdateWaitPumpCall = 0x030F;           // ID 99406 + 0x030F -> ID 99489 (MainWaitPumpMessages)
        inline constexpr std::ptrdiff_t kMainUpdateStartLoadingCall = 0x052C;       // ID 99406 + 0x052C -> ID 46055 (StartLoadingScreen)
        inline constexpr std::ptrdiff_t kMainCaller1PositionCall = 0x0019;          // ID 99386 + 0x0019 -> ID 102632 (PositionPlayer)
        inline constexpr std::ptrdiff_t kMainCaller2PositionCall = 0x022C;          // ID 99465 + 0x022C -> ID 102632 (PositionPlayer)
        inline constexpr std::ptrdiff_t kPosPlayerForceLoadExtCall = 0x0D3B;        // ID 102632 + 0x0D3B -> ID 102633 (PositionPlayer_ForceLoadingScreen)
        inline constexpr std::ptrdiff_t kPosPlayerMoveInteriorCall = 0x1EBB;        // ID 102632 + 0x1EBB -> ID 102642 (MovePlayerToInteriorCell)
        inline constexpr std::ptrdiff_t kPosPlayerMoveExteriorCall = 0x1E51;        // ID 102632 + 0x1E51 -> ID 102644 (MovePlayerToExteriorWorldSpace)
        inline constexpr std::ptrdiff_t kPosPlayerEndLoadingCall = 0x2ED5;          // ID 102632 + 0x2ED5 -> ID 46056 (EndLoadingScreen)
        inline constexpr std::ptrdiff_t kMoveIntSetAimPitchCall = 0x0676;           // ID 102642 + 0x0676 -> ID 101069 (Actor_SetAimPitch)
        inline constexpr std::ptrdiff_t kMoveIntSwitchCellCall = 0x124C;            // ID 102642 + 0x124C -> ID 46037 (SwitchInteriorCell)
        inline constexpr std::ptrdiff_t kNavObstaclesAddCall = 0x01D9;              // ID 39699 + 0x01D9 -> ID 39708 (NavObstacles_Add)
        inline constexpr std::ptrdiff_t kCellQueueFinishAllCall = 0x01E2;           // ID 46021 + 0x01E2 -> ID 48998 (CellAttachDetachQueue_Step)
        inline constexpr std::ptrdiff_t kSwitchExtLoadingWaitCall1 = 0x060D;        // ID 46038 + 0x060D -> ID 127112 (SyncStreamingFlush)
        inline constexpr std::ptrdiff_t kSwitchExtLoadingWaitCall2 = 0x064F;        // ID 46038 + 0x064F -> ID 127112 (SyncStreamingFlush)
        inline constexpr std::ptrdiff_t kMoveIntPathingWaitCall = 0x15DB;           // ID 102642 + 0x15DB -> ID 71779 (PathingManagerSyncFlush)
        inline constexpr std::ptrdiff_t kMoveIntLoadingWaitCall = 0x168C;           // ID 102642 + 0x168C -> ID 127112 (SyncStreamingFlush)
        inline constexpr std::ptrdiff_t kMoveIntFloorSnapSetPosCall = 0x1AF6;       // ID 102642 + 0x1AF6 -> ID 101055 (Actor_SetPosition)
        inline constexpr std::ptrdiff_t kMoveIntFallToGroundCall = 0x1BAC;          // ID 102642 + 0x1BAC -> ID 101338 (ActorFallToGround)
        inline constexpr std::ptrdiff_t kMoveIntFloorSnapSetPosCall2 = 0x1BC3;      // ID 102642 + 0x1BC3 -> ID 101055 (Actor_SetPosition)
        inline constexpr std::ptrdiff_t kMoveIntUpdateCameraCall = 0x1DB3;          // ID 102642 + 0x1DB3 -> ID 102683 (PlayerUpdateCamera)
        inline constexpr std::ptrdiff_t kMoveIntResetCamRigidBodyCall = 0x2134;     // ID 102642 + 0x2134 -> ID 113416 (PlayerCameraResetRigidBody)
        inline constexpr std::ptrdiff_t kPlaceFollowersCollectCall = 0x01D8;        // ID 100875 + 0x01D8 -> ID 100874 (CollectFollowers)
        inline constexpr std::ptrdiff_t kSaveMgrSaveInternalCall = 0x00CD;          // ID 98622 + 0x00CD -> ID 98623 (SaveLoadManagerSaveInternal)
        inline constexpr std::ptrdiff_t kUpdateLightingImageSpaceCall = 0x08D6;     // ID 99415 + 0x08D6 -> ID 127268 (ImageSpaceToSceneLighting)
        inline constexpr std::ptrdiff_t kPushLightingColorGradeCall = 0x078A;       // ID 127249 + 0x078A -> ID 127244 (PushColorGrade)

        // Ladder hatches and the climb
        inline constexpr std::ptrdiff_t kUpdateCrosshairPickCall = 0x02D8;          // ID 102684 + 0x02D8 -> ID 82620 (CrosshairPickData_Pick)
        inline constexpr std::size_t    kDoorPromptFillButtonVtableSlot = 8;        // ID 436911 slot 8 -> ID 86523 (DoorPrompt_FillButton)
        inline constexpr std::size_t    kDoorPromptPressButtonVtableSlot = 9;       // ID 436911 slot 9 -> ID 86522 (UIMenuShipLoadToCockpit)
        inline constexpr std::ptrdiff_t kPlacePromptToScreenCall = 0x03B6;          // ID 86172 + 0x03B6 -> ID 91184 (WorldToScreen)
        inline constexpr std::ptrdiff_t kCheckRouteDataCall = 0x0318;               // ID 50110 + 0x0318 -> ID 50111 (TraversalCheckRouteData)
        inline constexpr std::ptrdiff_t kPlaceCameraKeepClearCall = 0x03BF;         // ID 113493 + 0x03BF -> ID 113497 (ThirdPersonKeepClear)
        inline constexpr std::size_t    kFirstPersonUpdateVtableSlot = 12;          // ID 459617 slot 12 -> ID 113318 (FirstPersonState_Update)
        inline constexpr std::size_t    kThirdPersonUpdateVtableSlot = 12;          // ID 459751 slot 12 -> ID 113492 (ThirdPersonState_Update)

        // Ship boarding, docked boarding, and sub-scene offsets
        inline constexpr std::ptrdiff_t kCockpitBoardSwapReqCall = 0x0211;          // ID 86522 + 0x0211 -> ID 102937 (SwapTeleportRequest)
        inline constexpr std::ptrdiff_t kTakeoffExitSwapReqCall = 0x01A6;           // ID 93836 + 0x01A6 -> ID 102937 (SwapTeleportRequest)
        inline constexpr std::ptrdiff_t kDockedBoardDoorTeleportCall = 0x0380;      // ID 93838 + 0x0380 -> ID 61403 (DoorTeleport)
        inline constexpr std::ptrdiff_t kSwitchExtDetachShipCellCall = 0x00BF;      // ID 46038 + 0x00BF -> ID 57118 (Spaceship_DetachInteriorCellByHandle)

        // Eviction & RefMoveTo offsets
        inline constexpr std::ptrdiff_t kLoadedCellDBEvictDestroyCall = 0x008E;     // ID 41045 + 0x008E -> ID 46367 (TES_DestroyCell)
        inline constexpr std::ptrdiff_t kCacheEvictUnload3DCall = 0x001A;           // ID 41074 + 0x001A -> ID 62683 (TESCell_Unload3D)
        inline constexpr std::ptrdiff_t kRefMoveToCall1 = 0x04F8;                   // ID 66881 + 0x04F8 -> ID 66148 (RefMoveTo)
        inline constexpr std::ptrdiff_t kRefMoveToCall2 = 0x047C;                   // ID 97931 + 0x047C -> ID 66148 (RefMoveTo)
        inline constexpr std::ptrdiff_t kRefMoveToCallConsole = 0x022B;             // ID 99963 + 0x022B -> ID 66148 (RefMoveTo)
        inline constexpr std::ptrdiff_t kRefMoveToCallTask1 = 0x0021;               // ID 100255 + 0x0021 -> ID 66148 (RefMoveTo)
        inline constexpr std::ptrdiff_t kRefMoveToCallTask2 = 0x0026;               // ID 100342 + 0x0026 -> ID 66148 (RefMoveTo)

        // Native transitionCell airlocks & docked orbit/system preservation
        inline constexpr std::ptrdiff_t kTransitionExitForEachCall = 0x076A;        // ID 61385 + 0x076A -> ID 63054 (Cell_ForEachReference)
        inline constexpr std::ptrdiff_t kTransitionEntryForEachCall = 0x0547;       // ID 61402 + 0x0547 -> ID 63054 (Cell_ForEachReference)
        inline constexpr std::ptrdiff_t kTransitionExitMoveRefCall = 0x004E;        // ID 61386 + 0x004E -> ID 61382 (MoveRefAcrossTransition)
        inline constexpr std::ptrdiff_t kTransitionEntryMoveRefCall = 0x0050;       // ID 61439 + 0x0050 -> ID 61382 (MoveRefAcrossTransition)
        inline constexpr std::ptrdiff_t kTransitionExitFilterCall = 0x0034;         // ID 61386 + 0x0034 -> ID 61381 (TransitionCell_IsRefTransferable)
        inline constexpr std::ptrdiff_t kTransitionEntryBoundCall = 0x0033;         // ID 61439 + 0x0033 -> ID 61389 (TransitionCell_IsRefInBound)
        inline constexpr std::ptrdiff_t kDoorHandleCloseBoundCall = 0x00F0;         // ID 61402 + 0x00F0 -> ID 61389 (TransitionCell_IsRefInBound)
        inline constexpr std::ptrdiff_t kDoorHandleCloseSwapReqCall = 0x04E6;       // ID 61402 + 0x04E6 -> ID 102937 (SwapTeleportRequest)
        inline constexpr std::ptrdiff_t kDoorActivateTransitionSwapCall = 0x1746;   // ID 61390 + 0x1746 -> ID 102937 (SwapTeleportRequest)
        inline constexpr std::ptrdiff_t kMoveIntDockPlacementCall = 0x0D14;         // ID 102642 + 0x0D14 -> ID 57666 (Spaceship_ComputeDockPlacement)
        inline constexpr std::ptrdiff_t kMoveIntLeaveOrbitCall = 0x1234;            // ID 102642 + 0x1234 -> ID 46099 (TES_LeaveOrbit)
        inline constexpr std::ptrdiff_t kMoveSpaceChangeSystemCall = 0x035E;        // ID 102641 + 0x035E -> ID 97891 (SpaceSystem_ChangeSystem)
        inline constexpr std::ptrdiff_t kMoveIntSetWorldSpaceCall = 0x1422;         // ID 102642 + 0x1422 -> ID 46058 (TES_SetWorldSpace)
        inline constexpr std::ptrdiff_t kSaveGameMayCall = 0x0083;                  // ID 98622 + 0x0083 -> ID 98657 (SaveMgr_IsSavingAllowed)
        inline constexpr std::ptrdiff_t kCommitQuickSaveMayCall = 0x0017;           // ID 98643 + 0x0017 -> ID 98657 (SaveMgr_IsSavingAllowed)
        inline constexpr std::ptrdiff_t kCommitAutoSaveMayCall = 0x0029;            // ID 98645 + 0x0029 -> ID 98657 (SaveMgr_IsSavingAllowed)
        inline constexpr std::ptrdiff_t kPauseMenuListMayCall = 0x00CD;             // ID 93641 + 0x00CD -> ID 98657 (SaveMgr_IsSavingAllowed)
        inline constexpr std::ptrdiff_t kQuitToMenuMayCall1 = 0x0048;               // ID 93646 + 0x0048 -> ID 98657 (SaveMgr_IsSavingAllowed)
        inline constexpr std::ptrdiff_t kQuitToMenuMayCall2 = 0x0944;               // ID 93646 + 0x0944 -> ID 98657 (SaveMgr_IsSavingAllowed)
        inline constexpr std::ptrdiff_t kQuitToDesktopMayCall = 0x0054;             // ID 93647 + 0x0054 -> ID 98657 (SaveMgr_IsSavingAllowed)
        inline constexpr std::ptrdiff_t kConsoleSaveMayCall = 0x0012;               // ID 98706 + 0x0012 -> ID 98657 (SaveMgr_IsSavingAllowed)
    }

    // Verified layout of TESObjectDOOR::Activate parameter block (ID 61390)
    struct DoorActivateParamsView
    {
        RE::TESObjectREFR* doorRef;    // 00
        RE::TESObjectREFR* activator;  // 08
    };

    // Verified layout of TeleportRequest passed to SwapTeleportRequest (ID 102937)
    struct TeleportRequestView
    {
        RE::TESWorldSpace* worldSpace;          // 00
        RE::TESObjectCELL* interiorCell;        // 08
        std::byte          pad10[0x18];         // 10
        RE::NiPoint3       position;            // 28
        RE::NiPoint3       rotation;            // 34
        std::byte          pad40[0x20];         // 40
        void (*playCloseSound)(RE::TESObjectREFR* sourceDoorRef);  // 60, for the door on the other side; may be null
        RE::TESObjectREFR* sourceDoorRef;       // 68
        std::uint32_t      targetFurnHandle;    // 70
        std::byte          pad74[0x10];         // 74
        std::uint32_t      loadScreenType;      // 84
        std::uint8_t       flag88;              // 88
        std::uint8_t       allowTravelAutosave; // 89
        std::uint8_t       skipLoadingScreen;   // 8A
        std::uint8_t       flag8B;              // 8B
        std::byte          pad8C[0x4];          // 8C
        std::uint8_t       isLoadingScreenOnly; // 90, and nobody is moved
        std::byte          pad91[0x4];          // 91
        std::uint8_t       isPending;           // 95
        std::byte          pad96[0x2];          // 96
    };
    static_assert(offsetof(TeleportRequestView, interiorCell) == 0x08);
    static_assert(offsetof(TeleportRequestView, position) == 0x28);
    static_assert(offsetof(TeleportRequestView, playCloseSound) == 0x60);
    static_assert(offsetof(TeleportRequestView, sourceDoorRef) == 0x68);
    static_assert(offsetof(TeleportRequestView, targetFurnHandle) == 0x70);
    static_assert(offsetof(TeleportRequestView, loadScreenType) == 0x84);
    static_assert(offsetof(TeleportRequestView, allowTravelAutosave) == 0x89);
    static_assert(offsetof(TeleportRequestView, skipLoadingScreen) == 0x8A);
    static_assert(offsetof(TeleportRequestView, isPending) == 0x95);
    static_assert(sizeof(TeleportRequestView) == 0x98);

    // Verified context passed to PositionPlayer_ForceLoadingScreen (ID 102633) at PP+0x0D3B
    struct ForceLoadingScreenCtx
    {
        std::uint8_t*        flag52;     // 00 [rsp+0x52]
        TeleportRequestView* localReq;   // 08 [rbp-0x80]
        std::uint8_t*        faderFlag;  // 10 [rbp+0x9C8]
    };
    static_assert(sizeof(ForceLoadingScreenCtx) == 0x18);

    // What the crosshair is on. CrosshairPickData_Pick (ID 82620) writes it, and ID 82616 reads it.
    struct CrosshairPickView
    {
        std::byte           unk00[0x10];             // 00
        std::uint32_t       pickedHandle;            // 10
        std::byte           unk14[0x50 - 0x14];      // 14
        RE::BSReadWriteLock lock;                    // 50
    };
    static_assert(offsetof(CrosshairPickView, pickedHandle) == 0x10);
    static_assert(offsetof(CrosshairPickView, lock) == 0x50);

    // Which of the player's keys a button of the prompt is on. The game has a different input context for each.
    enum class PromptKey : std::int8_t
    {
        kActivate = 0,
        kReload = 1,
        kJump = 2,
        kSneak = 3
    };

    // A value that the game passes on to the HUD (TUIValue). It counts as changed until the game has read it once.
    template <class T>
    struct UIValueView
    {
        void*        vtable;     // 00
        void*        container;  // 08, null as long as the value belongs to nothing
        bool         isChanged;  // 10
        alignas(8) T value;      // 18
    };

    // A button of the prompt, which ID 86489 has a listener fill in. ID 86409 names these values for the HUD.
    struct PromptButtonView
    {
        UIValueView<RE::BSFixedStringCS> text;       // 00
        UIValueView<RE::BSFixedStringCS> holdText;   // 20
        UIValueView<std::int32_t>        key;        // 40
        UIValueView<bool>                canPress;   // 60
        UIValueView<bool>                canHold;    // 80
        UIValueView<bool>                isEnabled;  // A0
        UIValueView<bool>                isVisible;  // C0
    };
    static_assert(offsetof(PromptButtonView, isVisible) == 0xC0 && sizeof(PromptButtonView) == 0xE0);

    // The part of the prompt that is about doors (HUDRolloverActivationDoorListener)
    struct DoorPromptView
    {
        std::byte     unk00[0x48];  // 00
        std::uint32_t doorHandle;   // 48
    };
    static_assert(offsetof(DoorPromptView, doorHandle) == 0x48);

    // From a part of the prompt that has something else to show. The HUD's only sink (ID 86152) compares the pointer with the
    // part it shows now, without a look at what is there, and marks the prompt to be filled in again.
    struct PromptChangeEvent
    {
        const DoorPromptView* listener;       // 00
        bool                  isOtherTarget;  // 08, picks the part anew as well
    };
    static_assert(sizeof(PromptChangeEvent) == 0x10);

    struct DoorInfo
    {
        RE::TESObjectREFR*    doorRef{ nullptr };
        RE::DoorTeleportData* teleportData{ nullptr };
        RE::TESObjectCELL*    sourceCell{ nullptr };
        RE::TESObjectCELL*    destCell{ nullptr };
        RE::TESWorldSpace*    destWorldSpace{ nullptr };
        RE::TESObjectCELL*    transitionCell{ nullptr };
        RE::TESObjectCELL*    linkedDoorParentCell{ nullptr };
        std::uint32_t         doorFormId{ 0 };
        std::uint32_t         baseFormId{ 0 };
        std::uint32_t         sourceCellFormId{ 0 };
        std::uint32_t         destCellFormId{ 0 };
        std::uint32_t         destWorldSpaceFormId{ 0 };
        bool                  skipsLoadScreen{ false };
        std::uint32_t         linkedDoorHandle{ 0 };
        bool                  isBarred{ false };
        bool                  isExteriorDest{ false };
        InteriorCellKind      sourceCellKind{ InteriorCellKind::kUnknown };
        InteriorCellKind      destCellKind{ InteriorCellKind::kUnknown };
        RE::NiPoint3          doorPos{};
        RE::NiPoint3          doorRot{};
        RE::NiPoint3          destPos{};
    };

    // The two doors of a walk-in bay, paired at the seam between bay and cabin when possible
    struct PairedShipDoor
    {
        DoorwayFrame          frame{};
        std::uint32_t         linkedDoorFormId{ 0 };
        std::uint32_t         uncutOuterHullFormId{ 0 };
        HorizontalBayHullKind bayHullKind{ HorizontalBayHullKind::kUnknown };
    };

    // The two hatches of a landing bay's ladder
    struct HatchPair
    {
        HatchPlace    outside{};
        HatchPlace    inside{};
        std::uint32_t outsideFormId{ 0 };
        std::uint32_t insideFormId{ 0 };
        std::uint32_t outsideHandle{ 0 };
        std::uint32_t insideHandle{ 0 };
        std::uint32_t outsideCellFormId{ 0 };
        std::uint32_t insideCellFormId{ 0 };
        std::uint32_t worldSpaceFormId{ 0 };
        bool          isInsideLandingClear{ false };  // of the hole, where the game puts whoever comes in
    };

    struct ThirdPersonCameraSnapshot
    {
        bool         valid{ false };
        float        currentYaw{ 0.0f };
        float        targetYaw{ 0.0f };
        float        freeYaw{ 0.0f };
        float        collisionBoomScale{ 1.0f };
        float        collisionBoomSpeed{ 0.0f };
        bool         freeRotationEnabled{ false };
        bool         freeRotationIsAbsolute{ false };
        RE::NiPoint3 collisionOffset{};
        RE::NiPoint3 targetCollisionOffset{};
    };

    [[nodiscard]] inline float ReadRefScale(const RE::TESObjectREFR* ref) noexcept
    {
        if (!ref) {
            return 1.0f;
        }
        const auto raw = ref->scale;
        return (raw == 0u) ? 1.0f : (static_cast<float>(raw) * 0.01f);
    }

    // Memory & time
    [[nodiscard]] bool   ProbeReadable(std::uintptr_t addr, std::size_t size) noexcept;  // fast hot-path SEH probe
    [[nodiscard]] double NowMs() noexcept;

    enum class Menu : std::uint8_t
    {
        kConsole = 0,
        kDialogue,
        kFader,
        kLoading,
        kMain,
        kSpaceshipEditor
    };

    [[nodiscard]] bool IsMenuOpen(Menu menu);
    // The game cleans up by itself then, and touching its objects on top of that is not safe.
    [[nodiscard]] bool   IsWorldGoingAway();

    // THook also takes jumps and indirect calls. Every place this mod patches is a plain call (0xE8), or a table slot, so
    // anything else means that the game's code has moved.
    template <class Hook>
    [[nodiscard]] bool IsInstalled()
    {
        const auto type = Hook::Original.GetType();
        if (Hook::Original.GetEnabled() && (type == REL::EHookType::CALL5 || type == REL::EHookType::VFT)) {
            return true;
        }
        REX::ERROR("[Hook] No call to replace for {}", typeid(Hook).name());
        return false;
    }

    // Whether SFSE::Init has put in all of these hooks. One that is made from a template only exists once something names it,
    // so leaving it out here leaves it out of the game as well, without an error.
    template <class... Hook>
    [[nodiscard]] bool AreInstalled()
    {
        return (IsInstalled<Hook>() && ...);
    }

    [[nodiscard]] std::uint64_t QueryAvailablePhysicalMemoryMB() noexcept;

    // Cell classification
    [[nodiscard]] InteriorCellKind ClassifyInteriorCell(const RE::TESObjectCELL* cell) noexcept;
    void                           ComputeExteriorGridCoords(RE::TESWorldSpace* ws, const RE::NiPoint3& pos, std::int32_t& outGx, std::int32_t& outGy) noexcept;
    // The outdoor cells attached around the player, or none when they are in another world.
    [[nodiscard]] std::vector<RE::TESObjectCELL*> CollectAttachedGridCells(RE::TESWorldSpace* ws);
    [[nodiscard]] bool IsGridCellAttached(RE::TESWorldSpace* ws, std::int32_t x, std::int32_t y) noexcept;
    // Attached, with nothing of its own still loading.
    [[nodiscard]] bool IsCellFullyLoaded(const RE::TESObjectCELL* cell) noexcept;
    // The same for every outdoor cell within 50 m of a position. The world's persistent cell is not one of them.
    [[nodiscard]] bool AreCellsAroundFullyLoaded(RE::TESWorldSpace* ws, const RE::NiPoint3& pos);

    // Engine globals, autosave, combat/dialogue, and visual reset
    [[nodiscard]] RE::Setting* FindPapyrusPostLoadUpdateSetting() noexcept;
    // Whether a teleport waits, for up to 6 s, until the navigation data around the player has been built again.
    [[nodiscard]] RE::Setting* FindNavMeshWaitSetting() noexcept;
    [[nodiscard]] std::uint8_t ReadGlobalSkipLoadingScreen() noexcept;
    void                       WriteGlobalSkipLoadingScreen(std::uint8_t value) noexcept;
    [[nodiscard]] std::uint8_t ReadGlobalLoadingScreenActive() noexcept;
    void                       WriteGlobalLoadingScreenActive(std::uint8_t value) noexcept;
    [[nodiscard]] std::uint8_t ReadGlobalLoadingMenuSpinnerOnly() noexcept;
    void                       WriteGlobalLoadingMenuSpinnerOnly(std::uint8_t value) noexcept;
    [[nodiscard]] std::uint8_t ReadGlobalAllowDeferredHavokAdd() noexcept;
    void                       WriteGlobalAllowDeferredHavokAdd(std::uint8_t value) noexcept;
    [[nodiscard]] bool         ClearPlayerPendingTravelAutosaveBit(RE::PlayerCharacter* player) noexcept;
    [[nodiscard]] bool         IsSaveLoadManagerAutosavePending() noexcept;
    [[nodiscard]] bool         ClearSaveLoadManagerPendingAutosave() noexcept;
    [[nodiscard]] bool         QueueSaveLoadManagerAutosave(std::uint32_t delayFrames = 3u) noexcept;
    // The game's own check, which it also makes before an autosave.
    [[nodiscard]] bool         IsSavingAllowed() noexcept;
    [[nodiscard]] bool         IsPlayerInCombat(const RE::PlayerCharacter* player) noexcept;
    [[nodiscard]] bool         IsPlayerInDialogue() noexcept;
    [[nodiscard]] std::uint32_t GetMainWorldSceneId() noexcept;
    // Has the exposure jump to what the next picture needs instead of moving there. Loading screens end that way.
    void                       RestartExposure() noexcept;
    // Has what a cell just brought in show at once instead of fading in.
    void                       SnapFadeNodes() noexcept;
    void                       RunMinimalExteriorFinalizer() noexcept;

    // Camera continuity
    [[nodiscard]] ThirdPersonCameraSnapshot CaptureThirdPersonCameraSnapshot() noexcept;
    [[nodiscard]] bool                      SyncThirdPersonCameraForSeamlessArrival(
        RE::PlayerCharacter*             player,
        const ThirdPersonCameraSnapshot* continuousSnap = nullptr,
        float                            deltaYawRad = 0.0f) noexcept;
    [[nodiscard]] bool                      RestoreThirdPersonCameraAfterMoveInt(
        const ThirdPersonCameraSnapshot& snap,
        float                            deltaYawRad) noexcept;

    // Render pump during SyncStreamingFlush / synchronous ship PackIn hydration
    [[nodiscard]] bool IsSyncStreamingFlushWaiting() noexcept;
    [[nodiscard]] bool PumpCreationRendererEmptyFrame() noexcept;

    // Door inspection, animation, lock, audio, and visual hiding (EngineDoorHelpers.cpp)
    [[nodiscard]] bool                             InspectDoor(RE::TESObjectREFR* doorRef, DoorInfo& out);
    [[nodiscard]] bool                             ResolveBayDestination(RE::TESObjectREFR& door, RE::TESObjectCELL*& cell);
    // Whether the game turns away whoever uses the door: it is locked, on either side, or a quest has blocked it.
    [[nodiscard]] bool                             IsDoorBarred(const RE::TESObjectREFR& door);
    // What the E key does. False when the game does not let the player use it.
    [[nodiscard]] bool                             UseAsPlayer(RE::PlayerCharacter& player, RE::TESObjectREFR& ref);
    // Has the HUD fill in the buttons at a door again. Without effect once it shows something else. The listener may be gone.
    void RefreshDoorPrompt(const DoorPromptView* listener);
    [[nodiscard]] RE::NiPointer<RE::TESObjectREFR> ResolveLinkedDoor(std::uint32_t handle) noexcept;
    [[nodiscard]] DoorOpenState                    GetDoorOpenState(RE::TESObjectREFR* doorRef) noexcept;
    [[nodiscard]] bool                             HasDoorAnimGraph(RE::TESObjectREFR* doorRef) noexcept;
    [[nodiscard]] bool                             SetDoorOpenAnim(RE::TESObjectREFR* doorRef, bool open, bool instant) noexcept;
    // The game then no longer waits for the end of it, and the door counts as shut.
    bool                                           ClearDoorAnimInProgress(RE::TESObjectREFR* doorRef) noexcept;
    // A length that changes when any piece of the door moves within it, but not when the whole door does.
    [[nodiscard]] float                            MeasureDoorPose(RE::TESObjectREFR& door) noexcept;
    // The sound comes from the emitter, which is the door itself if there is none. On the player it outlasts a change of cells.
    void                                           PlayDoorOpenSound(RE::TESObjectREFR* doorRef, RE::TESObjectREFR* emitter = nullptr) noexcept;
    void                                           PlayDoorCloseSound(RE::TESObjectREFR* doorRef) noexcept;
    [[nodiscard]] bool                             SetRefVisualHidden(RE::TESObjectREFR* ref, bool hidden) noexcept;
    // Hides or shows what hangs directly below the root, one bit each, and returns what that changed. The root itself stays
    // as it is, because the game may stop animating an object whose root is hidden.
    [[nodiscard]] std::uint64_t                    SetRefPartsHidden(RE::TESObjectREFR* ref, bool hidden, std::uint64_t parts = ~0ull) noexcept;
    [[nodiscard]] RE::BGSOpenCloseForm*            GetDoorOpenCloseForm(RE::TESObjectREFR* doorRef) noexcept;
    // Resolves plugin-backed horizontal landing bay hulls once all plugins have loaded.
    void                                           InitModdedBayHulls();
    // 0 when the plugin is not installed, or has no such form. An empty name stands for the game's own plugins.
    [[nodiscard]] std::uint32_t                    ResolvePluginFormId(
        std::string_view pluginName, std::uint32_t localFormId, RE::FormType expectedType) noexcept;
    [[nodiscard]] std::optional<PairedShipDoor>    InspectPairedShipDoor(
        const DoorInfo&     doorInfo,
        const RE::NiPoint3& fallbackInteriorPointA,
        RE::TESWorldSpace*  expectedExitWs,
        std::uint32_t       shipFormId);

    // Collision and the cells around a landed ship (EngineDoorHelpers.cpp)
    [[nodiscard]] RE::bhkWorld*                    GetCellHavokWorldPtr(RE::TESObjectCELL* cell) noexcept;
    [[nodiscard]] RE::bhkWorld*                    GetExteriorHavokWorldPtr() noexcept;
    [[nodiscard]] RE::bhkWorld*                    ResolveRefHavokWorld(RE::TESObjectREFR* ref) noexcept;
    [[nodiscard]] bool                             IsValidHavokWorld(const RE::bhkWorld* world) noexcept;
    [[nodiscard]] bool                             SetRefCollisionSuppressed(RE::TESObjectREFR* ref, bool suppressed) noexcept;
    // Every attached exterior cell of ws, plus the ship's own cell, extraExtCell and the persistent cell. A landed ship
    // straddles 100 m cells and its parts live in the cell they stand in, not in the ship's.
    [[nodiscard]] std::vector<RE::TESObjectCELL*>  CollectLandedShipCells(
        RE::TESObjectREFR* homeShip,
        RE::TESWorldSpace* ws,
        RE::TESObjectCELL* extraExtCell = nullptr);

    [[nodiscard]] inline bool IsCompanion(const RE::Actor& actor)
    {
        return actor.boolBits.all(RE::Actor::BOOL_BITS::kPlayerTeammate);
    }

    // The bay as an airlock (EngineAirlockHelpers.cpp)
    struct BayRamp
    {
        std::uint32_t refFormId{ 0 };
        BayRampSpec   spec{};
        Vec3          doorPos{};  // of the outside door
        Vec3          rampPos{};
    };
    // Everyone alive except the player
    struct BayVisitors
    {
        struct Visitor
        {
            std::uint32_t formId;
            Vec3          pos;
        };

        std::vector<Visitor> onRamp;  // or below it, or right at its foot
        std::vector<Visitor> inBay;
    };
    [[nodiscard]] std::optional<BayRamp> FindBayRamp(const RE::TESObjectREFR& outsideDoor, RE::TESObjectREFR* ship);
    [[nodiscard]] BayVisitors            FindBayVisitors(const BayRamp& ramp);
    // As when the activator uses the door or a script opens it, with sound, events and pathing. It needs an animation graph.
    void                                 SetOpenState(RE::TESObjectREFR& ref, bool open, RE::TESObjectREFR* activator = nullptr);
    // Without the way there. The state follows with the next update of the ramp's animation.
    void                                 SetRampAtOnce(RE::TESObjectREFR& ramp, bool open);
    // What makes the game show the spacesuit, except that it does not ask whether that place is sealed.
    [[nodiscard]] bool                   IsAirUnsafeAt(RE::TESObjectREFR& outdoorRef);
    // The game keeps everyone who is inside an airlock in an alias of a quest, which gives them a keyword. That makes the
    // air around them safe. A script does it, so it takes a few frames.
    [[nodiscard]] bool                   IsInsideAirlock(RE::Actor& actor);
    void                                 SetInsideAirlock(RE::Actor& actor, bool isInside);
    // Someone restrained stands still, but still breathes and looks around. Saves keep it.
    [[nodiscard]] bool                   IsRestrained(const RE::Actor& actor);
    void                                 SetRestrained(RE::Actor& actor, bool isRestrained);
    // The player and their companions, as far as they count as inside an airlock while they are at a landing bay or aboard the
    // player's ship.
    [[nodiscard]] std::vector<std::uint32_t> FindLeftInsideAirlock(RE::PlayerCharacter& player);

    // Ladder hatches (EngineHatchHelpers.cpp). A collision without a name is that of the model's root. All of these are for
    // the game thread and return false when the ref has no 3D, or no such part.
    [[nodiscard]] std::optional<HatchPair>     InspectHatchPair(const DoorInfo& hatch, const RE::TESObjectREFR& ship);
    [[nodiscard]] bool                         SetNodeHidden(RE::TESObjectREFR* ref, std::string_view name, bool hidden);
    [[nodiscard]] bool                         SetNodeCollisionSuppressed(RE::TESObjectREFR* ref, std::string_view name, bool suppressed);
    [[nodiscard]] std::optional<std::uint32_t> GetCollisionFilter(RE::TESObjectREFR* ref, std::string_view name);
    [[nodiscard]] bool                         SetCollisionFilter(RE::TESObjectREFR* ref, std::string_view name, std::uint32_t filter);
    [[nodiscard]] std::uint32_t                GetActorCollisionFilter(const RE::Actor& actor);
    // Takes the lid out of the hole and leaves the ladder, which is the same body, where it is.
    [[nodiscard]] bool                         SetHatchLidAside(RE::TESObjectREFR* hatch, std::string_view collisionName, bool aside);
    // The game places the nodes of the lid from its own animation buffer, so this moves the pieces below them.
    [[nodiscard]] bool                         SetHatchLidPose(RE::TESObjectREFR* hatch, const HatchParts& parts, const HatchLidPose& pose);
    [[nodiscard]] bool                         SetHullOffset(RE::TESObjectREFR* hull, const RE::NiPoint3& offset);

    // The mod's own parts of an open hatch (EngineHatchParts.cpp): what the game's ladder lacks, two rungs that come up with
    // the lid, and the walls of the shaft. False when a model is missing.
    [[nodiscard]] bool AddHatchParts(RE::TESObjectREFR* insideHatch, float shaftMeters);
    void               RaiseLadderTop(RE::TESObjectREFR* insideHatch, float openShare);
    void               RemoveHatchParts(RE::TESObjectREFR* insideHatch);

    // The player's walking speed and place (EnginePlayerHelpers.cpp)
    [[nodiscard]] std::optional<Vec3>  GetActorVelocity(const RE::Actor& actor) noexcept;
    [[nodiscard]] bool                 SetActorVelocity(RE::Actor& actor, const Vec3& velocity) noexcept;
    // The height that somebody in the air fell from, which the game takes the damage of a landing from. Nothing when it has none.
    [[nodiscard]] std::optional<float> GetFallStartZ(const RE::Actor& actor) noexcept;
    void                               SetFallStartZ(RE::Actor& actor, float z) noexcept;
    // Moves the body along and stops the player where they are put.
    [[nodiscard]] bool                 SetActorPosition(RE::Actor* actor, const RE::NiPoint3& pos) noexcept;
    // The key that keeps the player walking the way they look.
    void                               SetPlayerAutoMove(bool isOn) noexcept;

    // Where the player looks from, and where to
    struct PlayerView
    {
        Vec3 camera{};
        Vec3 dir{};  // stays 0 without a camera
    };
    [[nodiscard]] PlayerView           GetPlayerView(RE::PlayerCharacter& player) noexcept;

    // Ship boarding, docked boarding, and sub-scene helpers (EngineShipHelpers.cpp)
    [[nodiscard]] bool                             IsCellSpaceshipExterior(const RE::TESObjectCELL* cell) noexcept;
    [[nodiscard]] bool                             IsShipInExteriorByCell(const RE::TESObjectCELL* cell) noexcept;
    [[nodiscard]] RE::TESObjectREFR*               GetDockedPartnerShipRef(const RE::TESObjectREFR* shipRef) noexcept;
    [[nodiscard]] bool                             IsStarstation(RE::TESObjectREFR& ship);
    [[nodiscard]] std::uint32_t                    LookupSpaceshipHandleByCellPtr(const RE::TESObjectCELL* cell) noexcept;
    // The ship or starstation that the cell is part of, which includes kSpaceshipDungeon
    [[nodiscard]] RE::NiPointer<RE::TESObjectREFR> GetShipOfCell(const RE::TESObjectCELL* cell) noexcept;
    [[nodiscard]] RE::NiPointer<RE::TESObjectREFR> GetPlayerHomeShipSafe(RE::PlayerCharacter* player) noexcept;
    [[nodiscard]] bool                             IsPlayerInSpaceCombatSafe() noexcept;
    // The game says no as soon as a ship starts to take off, before it has moved. True without a ship.
    [[nodiscard]] bool                             IsShipStillLanded(std::uint32_t shipFormId);
    [[nodiscard]] bool                             CellHasMountedSubScene(const RE::TESObjectCELL* cell) noexcept;
    [[nodiscard]] bool                             AttachSpaceshipInteriorCell(RE::TESObjectREFR* shipRef) noexcept;
    [[nodiscard]] bool                             DetachSpaceshipInteriorCellByHandle(std::uint32_t shipHandle) noexcept;
    // For a door that has its place on the ship. The ship's own place if that makes no sense.
    [[nodiscard]] RE::NiPoint3                     ShipPointToWorld(const RE::TESObjectREFR& ship, const RE::NiPoint3& point) noexcept;

    // The docked airlock (EngineDockHelpers.cpp)
    // The move that the game has been asked for and has not made yet.
    [[nodiscard]] const TeleportRequestView* GetPendingTeleport(const RE::PlayerCharacter& player) noexcept;
    // Where the vessel that the player is in waits while they are inside. The other one is in a cell in space.
    [[nodiscard]] RE::TESObjectCELL*         GetGalaxyCell() noexcept;
    // The star system that the game shows, or 0
    [[nodiscard]] std::uint32_t              GetActiveSystemId() noexcept;
    // Unloads what is around the vessels. Nothing happens when that has gone already.
    void                                     LeaveOrbit() noexcept;
    // Moves a ref into a cell, which need not be loaded. Only on the thread that runs the task queue, where its 3D goes at once,
    // and never during a visit to a cell's refs. False when it has not arrived.
    [[nodiscard]] bool                       MoveRefInto(RE::TESObjectREFR& ref, const Vec3& pos, float yaw, RE::TESObjectCELL& cell);
    // With a loading screen, to the pilot's seat. It needs no door and no docking. Only from a task, and false when the game does
    // not want to.
    [[nodiscard]] bool                       MoveIntoShip(RE::PlayerCharacter& player, RE::TESObjectREFR& ship);
    // What the game says about things that cannot be used right now. Only from a task, or as the player uses something.
    void                                     SayCannotUse();
    // Runs it on this thread as one of the game's tasks, after all others that are queued. The game itself empties its queue
    // like this before it saves or moves the player. False on a thread that is not for this.
    bool                                     RunTaskNow(void (*task)());
    // Shut at once, and without the game taking along a player who stands behind the door.
    void                                     ShutTransitionDoor(RE::TESObjectREFR& door) noexcept;

    enum class RayTarget : std::uint8_t
    {
        kFloor,  // what somebody can stand on
        kBody    // furniture and clutter as well
    };
    [[nodiscard]] RayResult                  CastRay(RE::bhkWorld& world, const Ray& ray, RayTarget target) noexcept;
}
