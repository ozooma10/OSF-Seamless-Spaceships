#pragma once

#include "DoorwayMath.h"
#include "ShipPolicy.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace OSF::Seamless::Engine
{
    // Verified on Starfield 1.16.244.0 (Steam) with SFSE Address Library v21 (versionlib-1-16-244-0.bin).
    // All hooks and helper wrappers fail closed if runtime != 1.16.244.0 or callsite bytes/targets mismatch.
    namespace IDs
    {
        // Core engine globals, extra data, and teleport lookup
        inline constexpr std::uint64_t DoorTeleportGetCell = 36223;                 // RVA 0x2CDFD0
        inline constexpr std::uint64_t DoorTeleportGetWorldSpace = 45858;           // RVA 0x566020
        inline constexpr std::uint64_t ExtraDataListGetByType = 37878;              // RVA 0x347170
        inline constexpr std::uint64_t PendingLoaderGlobalA = 883707;               // RVA 0x5E758E8 (+0x54C flushState)
        inline constexpr std::uint64_t GlobalSkipLoadingScreen = 883329;            // RVA 0x5E60B1D (uint8_t)
        inline constexpr std::uint64_t GlobalLoadingScreenActive = 883330;          // RVA 0x5E60AFA (uint8_t)
        inline constexpr std::uint64_t GlobalLoadingMenuSpinnerOnly = 883628;       // RVA 0x5E71781 (uint8_t)
        inline constexpr std::uint64_t GlobalAllowDeferredHavokAdd = 883688;        // RVA 0x5E758AD (uint8_t)
        inline constexpr std::uint64_t GlobalInstantEyeAdaptReset = 883702;         // RVA 0x5E758DD (uint8_t)
        inline constexpr std::uint64_t SaveLoadManagerPtr = 883588;                 // RVA 0x5E6D6E8
        inline constexpr std::uint64_t SaveLoadManagerSave = 98622;                 // RVA 0x183C590
        inline constexpr std::uint64_t SaveLoadManagerSaveInternal = 98623;         // RVA 0x183C830
        inline constexpr std::uint64_t MenuTopicManagerPtr = 938421;                // RVA 0x61E22B0 (+0xF8 active dialogue)
        inline constexpr std::uint64_t RenderState_MainGlobals = 936470;            // RVA 0x5FB08E8 (+0x64 main view, +0x80 worldCam, +0x3D0 sceneId)
        inline constexpr std::uint64_t PlayerCameraPtr = 937788;                    // RVA 0x61DD460
        inline constexpr std::uint64_t PlayerControlsPtr = 938464;                  // RVA 0x61E23E0
        inline constexpr std::uint64_t Camera1st3rdSwitchDelay = 925959;            // RVA 0x5F55448
        inline constexpr std::uint64_t Actor_SetPosition = 101055;                  // RVA 0x193B410
        inline constexpr std::uint64_t Actor_GetPitch = 101068;                     // RVA 0x193CC40
        inline constexpr std::uint64_t PlayerUpdateCamera = 102683;                 // RVA 0x1A34A50
        inline constexpr std::uint64_t PlayerCameraResetRigidBody = 113416;         // RVA 0x1E8EA50
        inline constexpr std::uint64_t SnapCellFadeNodes = 62823;                   // RVA 0xB0C2D0
        inline constexpr std::uint64_t BGSLODManagerPtr = 937607;                   // RVA 0x5FD9C20 (+0xE9 loadingFlag)
        inline constexpr std::uint64_t BGSPlanetManagerPtr = 937609;                // RVA 0x5FD9C30 (+0x168 sub-object)
        inline constexpr std::uint64_t EndLoadingScreen_QueueRenderCommit = 46154;  // RVA 0x5876D0
        inline constexpr std::uint64_t MainUpdateLighting = 99415;                  // RVA 0x188AD90
        inline constexpr std::uint64_t PushSceneLighting = 127249;                  // RVA 0x2431680
        inline constexpr std::uint64_t ImageSpaceToSceneLighting = 127268;          // RVA 0x2433580
        inline constexpr std::uint64_t PushColorGrade = 127244;                     // RVA 0x2430BE0
        inline constexpr std::uint64_t BlendImageSpaces = 127271;                   // RVA 0x2433D50
        inline constexpr std::uint64_t AssignColorGradeTables = 127265;             // RVA 0x2433360

        // Transition pipeline & empty-frame CreationRenderer pump
        inline constexpr std::uint64_t DoorOpenCloseVtable = 411721;                // RVA 0x4B86E70 (slot 1=OpenStart, 2=CloseStart, 3=HandleOpen)
        inline constexpr std::uint64_t DoorHandleOpen = 61401;                      // RVA 0xA8F090
        inline constexpr std::uint64_t DoorPrimaryVtable = 411733;                  // RVA 0x4B87210 (slot 84=Activate)
        inline constexpr std::uint64_t DoorActivate = 61390;                        // RVA 0xA8C060
        inline constexpr std::uint64_t DoorCloseStart = 61399;                      // RVA 0xA8ECF0
        inline constexpr std::uint64_t DoorTeleport = 61403;                        // RVA 0xA8F9D0
        inline constexpr std::uint64_t SwapTeleportRequest = 102937;                // RVA 0x1A67830
        inline constexpr std::uint64_t PositionPlayer = 102632;                     // RVA 0x1A20380
        inline constexpr std::uint64_t PositionPlayer_ForceLoadingScreen = 102633;  // RVA 0x1A234C0
        inline constexpr std::uint64_t MainPositionPlayerCaller1 = 99386;           // RVA 0x18842A0 (+0x19 -> PositionPlayer)
        inline constexpr std::uint64_t MainPositionPlayerCaller2 = 99465;           // RVA 0x1895CC0 (+0x22C -> PositionPlayer)
        inline constexpr std::uint64_t MainUpdate = 99406;                          // RVA 0x1888410
        inline constexpr std::uint64_t MainWaitPumpMessages = 99489;                // RVA 0x189DF20
        inline constexpr std::uint64_t StartLoadingScreen = 46055;                  // RVA 0x57F020
        inline constexpr std::uint64_t EndLoadingScreen = 46056;                    // RVA 0x57F430
        inline constexpr std::uint64_t LoadScreenRenderingMoveSinkVtable = 435716;  // RVA 0x4C553A0 (slot 1=PlayerMoved)
        inline constexpr std::uint64_t LoadScreenRendering_PlayerMoved = 85280;     // RVA 0x1433900
        inline constexpr std::uint64_t MovePlayerToInteriorCell = 102642;           // RVA 0x1A25420
        inline constexpr std::uint64_t MovePlayerToExteriorWorldSpace = 102644;     // RVA 0x1A278A0
        inline constexpr std::uint64_t PlaceFollowersBehind = 100875;               // RVA 0x191C960
        inline constexpr std::uint64_t ActorFallToGround = 101338;                  // RVA 0x1961A30
        inline constexpr std::uint64_t TES_UpdateCellQueue = 46021;                 // RVA 0x5774B0
        inline constexpr std::uint64_t SwitchInteriorCell = 46037;                  // RVA 0x57ABC0
        inline constexpr std::uint64_t SwitchExteriorGrid = 46038;                  // RVA 0x57B7F0
        inline constexpr std::uint64_t SyncStreamingFlush = 127112;                 // RVA 0x24256F0 (sleeps 50 ms at a time)
        inline constexpr std::uint64_t AttachFinishedLoads = 127113;                // RVA 0x24259F0 (within the time one frame has for it)
        inline constexpr std::uint64_t PathingManagerSyncFlush = 71779;             // RVA 0xE70170
        inline constexpr std::uint64_t AttachNewCellDB = 41041;                     // RVA 0x421730
        inline constexpr std::uint64_t CellAttachDetachQueue_Step = 48998;          // RVA 0x666C00
        inline constexpr std::uint64_t CreationRendererSubmitFrame = 140241;        // RVA 0x2912A90
        inline constexpr std::uint64_t CreationRendererFlushEmptyFrame = 140242;    // RVA 0x2912C50
        inline constexpr std::uint64_t CreationRendererNoopCallbackVtable = 482239; // RVA 0x4DA9748
        inline constexpr std::uint64_t CreationRendererNoopCallbackDtor = 37284;    // RVA 0x31A630
        inline constexpr std::uint64_t CreationRendererNoopCallbackInvoke = 35606;  // RVA 0x2B56D0
        inline constexpr std::uint64_t CreationRendererFrameSyncPtr = 937240;       // RVA 0x5FC2DA0
        inline constexpr std::uint64_t CreationRendererPtr = 939226;                // RVA 0x61EEDE8

        // Horizontal bay walk-through doors, locks, DCSH close audio, and SetAppCulled visual hiding
        inline constexpr std::uint64_t HandleGetSmartPointer = 35638;               // RVA 0x2B65E0
        inline constexpr std::uint64_t HandleManagerLookup = 139363;                // RVA 0x28CCC40
        inline constexpr std::uint64_t DoorSendAnimGraphOpenClose = 47127;          // RVA 0x5CC380
        inline constexpr std::uint64_t DoorSetOpenStateImpl = 47129;                // RVA 0x5CC6A0
        inline constexpr std::uint64_t DoorSetOpenState = 47130;                    // RVA 0x5CCC40
        inline constexpr std::uint64_t DoorGetOpenState = 47134;                    // RVA 0x5CDC70
        inline constexpr std::uint64_t DoorSetOpenStateFlag = 63377;                // RVA 0xB47420
        inline constexpr std::uint64_t DoorClearOpenStateFlag = 63378;              // RVA 0xB475B0
        inline constexpr std::uint64_t DoorAnimInProgressRemove = 99959;            // RVA 0x18BCFB0
        inline constexpr std::uint64_t DoorAnimTaskDtor = 100305;                   // RVA 0x18CE2B0
        inline constexpr std::uint64_t AnimGraphCompInterfaceVtable = 393408;       // RVA 0x4AFC0C8
        inline constexpr std::uint64_t AnimGraphCompInstantiate = 41167;            // RVA 0x428840
        inline constexpr std::uint64_t RefrAnimGraphHolderVtable = 413260;          // RVA 0x4B96970
        inline constexpr std::uint64_t RefrGetLock = 64290;                         // RVA 0xBA0610
        inline constexpr std::uint64_t AudioPlayParamsCtor = 37274;                 // RVA 0x319CA0
        inline constexpr std::uint64_t AudioPlaySound = 73478;                      // RVA 0xF20430
        inline constexpr std::uint64_t AudioPlaySoundImpl = 73479;                  // RVA 0xF20550
        inline constexpr std::uint64_t AudioPlayParamsFreeVec = 37286;              // RVA 0x31A780
        inline constexpr std::uint64_t BSFixedStringRelease = 139340;               // RVA 0x28CAEA0
        inline constexpr std::uint64_t NiAVObjectVtable = 497991;                   // RVA 0x4EEFED8
        inline constexpr std::uint64_t NiNodeVtable = 497979;                       // RVA 0x4EEFB60
        inline constexpr std::uint64_t BSFadeNodeVtable = 472039;                   // RVA 0x4D6A920
        inline constexpr std::uint64_t NiAVObjectSetAppCulled = 147242;             // RVA 0x2BD4FF0

        // Collision of doors and bay hulls
        inline constexpr std::uint64_t BhkNPCollisionObjectVtable = 471137;         // RVA 0x04D63478
        inline constexpr std::uint64_t BhkNPAsSelf = 37610;                         // RVA 0x003373A0
        inline constexpr std::uint64_t BhkNPAddToWorld = 125368;                    // RVA 0x023769A0
        inline constexpr std::uint64_t BhkNPRemoveFromWorld = 125369;               // RVA 0x02376B10
        inline constexpr std::uint64_t ExtraDataListGetHavokWorld = 44831;          // RVA 0x005105C0
        inline constexpr std::uint64_t AttachToSceneNode = 62768;                   // RVA 0x00B02C80
        inline constexpr std::uint64_t ExteriorHavokWorldPtrPtr = 938080;           // RVA 0x061DF6E8

        // The walking speed that carries on through a bay door
        inline constexpr std::uint64_t BhkCharProxyControllerVtable = 471419;       // RVA 0x04D65D60
        inline constexpr std::uint64_t BhkCharProxyGetLinearVelocity = 125855;      // RVA 0x023B9F50
        inline constexpr std::uint64_t BhkCharProxySetLinearVelocity = 125854;      // RVA 0x023B9F30

        // Landed & docked spaceship helpers and sub-scene attach/detach
        inline constexpr std::uint64_t SpaceshipLookupByCellFormID = 1015269;       // RVA 0x0922B30
        inline constexpr std::uint64_t SpaceshipLookupByCellPtr = 1015271;          // RVA 0x0927020
        inline constexpr std::uint64_t SpaceshipIsShipInExterior = 1016823;         // RVA 0x211A000
        inline constexpr std::uint64_t SpaceshipReference_IsLanded = 119909;        // RVA 0x2119F60
        inline constexpr std::uint64_t Spaceship_IsDocked = 120230;                 // RVA 0x2139810
        inline constexpr std::uint64_t Spaceship_GetDockedPartner = 120236;         // RVA 0x213A050
        inline constexpr std::uint64_t ExtraDataList_GetLinkedRefByKw = 44922;      // RVA 0x0517D60
        inline constexpr std::uint64_t Spaceship_HasDockedKeyword = 57340;          // RVA 0x092E830
        inline constexpr std::uint64_t IsInSpace = 63482;                           // RVA 0x0B58D50
        inline constexpr std::uint64_t Actor_GetSpaceship = 119881;                 // RVA 0x2116840
        inline constexpr std::uint64_t Player_GetHomeShip = 102957;                 // RVA 0x1A6BD50
        inline constexpr std::uint64_t Game_GetPlayerHomeSpaceShip = 117392;        // RVA 0x200BD20
        inline constexpr std::uint64_t TESObjectREFR_DecRef = 38742;                // RVA 0x0384600
        inline constexpr std::uint64_t IsSpaceshipExterior = 1015130;               // RVA 0x03FB7B0
        inline constexpr std::uint64_t Refr_GetParentWorldSpace = 63417;            // RVA 0x0B4EB40
        inline constexpr std::uint64_t SpaceCombatMgrPtr = 937526;                  // RVA 0x5FD81A8
        inline constexpr std::uint64_t IsPlayerInSpaceCombat = 120639;              // RVA 0x2168EE0
        inline constexpr std::uint64_t Cond_IsPlayerInSpaceCombat = 65691;          // RVA 0x0C096D0
        inline constexpr std::uint64_t BSReadWriteLock_LockRead = 123862;           // RVA 0x22CC350
        inline constexpr std::uint64_t UIMenuShipLoadToCockpit = 86522;             // RVA 0x147DC40
        inline constexpr std::uint64_t TakeoffMenu_ExitShip_Travel = 93836;         // RVA 0x1675A50
        inline constexpr std::uint64_t TakeoffMenu_BoardDocked = 93838;             // RVA 0x1675CC0
        inline constexpr std::uint64_t Spaceship_AttachInteriorCell = 57041;        // RVA 0x0914D70
        inline constexpr std::uint64_t Spaceship_DetachInteriorCell = 57049;        // RVA 0x0915A10
        inline constexpr std::uint64_t Spaceship_DetachInteriorCellByHandle = 57118;// RVA 0x0922EB0

        // Eviction & external RefMoveTo safety hooks
        inline constexpr std::uint64_t LoadedCellDB_Evict = 41045;                  // RVA 0x421B20
        inline constexpr std::uint64_t TES_DestroyCell = 46367;                     // RVA 0x596DD0
        inline constexpr std::uint64_t CacheEvictUnloadCell = 41074;                // RVA 0x422FA0
        inline constexpr std::uint64_t TESCell_Unload3D = 62683;                    // RVA 0xAEF650
        inline constexpr std::uint64_t RefMoveTo = 66148;                           // RVA 0x00C37260
        inline constexpr std::uint64_t RefMoveToCaller1 = 66881;                    // RVA 0x00C6C500
        inline constexpr std::uint64_t RefMoveToCaller2 = 97931;                    // RVA 0x017E5F90
        inline constexpr std::uint64_t RefMoveToCallerConsole = 99963;              // RVA 0x018BD410
        inline constexpr std::uint64_t RefMoveToCallerTask1 = 100255;               // RVA 0x018CD370
        inline constexpr std::uint64_t RefMoveToCallerTask2 = 100342;               // RVA 0x018CEDA0
    }

    namespace Offsets
    {
        inline constexpr std::size_t    kDoorCloseStartVtableSlot = 2;
        inline constexpr std::size_t    kDoorHandleOpenVtableSlot = 3;
        inline constexpr std::size_t    kDoorActivateVtableSlot = 84;
        inline constexpr std::size_t    kLoadScreenPlayerMovedVtableSlot = 1;
        inline constexpr std::size_t    kAnimGraphCompInstantiateVtableSlot = 0;
        inline constexpr std::uintptr_t kRefrAnimGraphHolderOffset = 0x60;
        inline constexpr std::size_t    kNiNodeGetAsNiNodeSlot = 3;
        inline constexpr std::size_t    kNiAVObjectSetAppCulledSlot = 61;
        inline constexpr std::size_t    kBhkNPAsSelfSlot = 39;
        inline constexpr std::size_t    kBhkNPAddToWorldSlot = 61;
        inline constexpr std::size_t    kBhkNPRemoveFromWorldSlot = 62;
        inline constexpr std::size_t    kBhkCharProxyGetLinearVelocitySlot = 78;
        inline constexpr std::size_t    kBhkCharProxySetLinearVelocitySlot = 79;

        inline constexpr std::ptrdiff_t kDoorTeleportSwapCall = 0x11B4;             // ID 61403 + 0x11B4 -> ID 102937
        inline constexpr std::ptrdiff_t kMainUpdateWaitPumpCall = 0x030F;           // ID 99406 + 0x030F -> ID 99489
        inline constexpr std::ptrdiff_t kMainUpdateStartLoadingCall = 0x052C;       // ID 99406 + 0x052C -> ID 46055
        inline constexpr std::ptrdiff_t kFlushEmptyFrameSubmitCall = 0x0087;        // ID 140242 + 0x0087 -> ID 140241
        inline constexpr std::ptrdiff_t kSubmitFrameSyncPtrLoad = 0x0039;           // ID 140241 + 0x0039 -> ID 937240
        inline constexpr std::ptrdiff_t kSubmitFrameRendererPtrLoad = 0x0084;       // ID 140241 + 0x0084 -> ID 939226
        inline constexpr std::ptrdiff_t kMainCaller1PositionCall = 0x0019;          // ID 99386 + 0x0019 -> ID 102632
        inline constexpr std::ptrdiff_t kMainCaller2PositionCall = 0x022C;          // ID 99465 + 0x022C -> ID 102632
        inline constexpr std::ptrdiff_t kPosPlayerForceLoadExtCall = 0x0D3B;        // ID 102632 + 0x0D3B -> ID 102633
        inline constexpr std::ptrdiff_t kPosPlayerMoveInteriorCall = 0x1EBB;        // ID 102632 + 0x1EBB -> ID 102642
        inline constexpr std::ptrdiff_t kPosPlayerMoveExteriorCall = 0x1E51;        // ID 102632 + 0x1E51 -> ID 102644
        inline constexpr std::ptrdiff_t kPosPlayerEndLoadingCall = 0x2ED5;          // ID 102632 + 0x2ED5 -> ID 46056
        inline constexpr std::ptrdiff_t kMoveIntSwitchCellCall = 0x124C;            // ID 102642 + 0x124C -> ID 46037
        inline constexpr std::ptrdiff_t kCellQueueFinishAllCall = 0x01E2;           // ID 46021 + 0x01E2 -> ID 48998
        inline constexpr std::ptrdiff_t kSwitchExtLoadingWaitCall1 = 0x060D;        // ID 46038 + 0x060D -> ID 127112
        inline constexpr std::ptrdiff_t kSwitchExtLoadingWaitCall2 = 0x064F;        // ID 46038 + 0x064F -> ID 127112
        inline constexpr std::ptrdiff_t kMoveIntPathingWaitCall = 0x15DB;           // ID 102642 + 0x15DB -> ID 71779
        inline constexpr std::ptrdiff_t kMoveIntLoadingWaitCall = 0x168C;           // ID 102642 + 0x168C -> ID 127112
        inline constexpr std::ptrdiff_t kMoveIntFloorSnapSetPosCall = 0x1AF6;       // ID 102642 + 0x1AF6 -> ID 101055
        inline constexpr std::ptrdiff_t kMoveIntFallToGroundCall = 0x1BAC;          // ID 102642 + 0x1BAC -> ID 101338
        inline constexpr std::ptrdiff_t kMoveIntFloorSnapSetPosOffset2 = 0x1BC3;    // ID 102642 + 0x1BC3 -> ID 101055
        inline constexpr std::ptrdiff_t kMoveIntUpdateCameraCall = 0x1DB3;          // ID 102642 + 0x1DB3 -> ID 102683
        inline constexpr std::ptrdiff_t kMoveIntResetCamRigidBodyCall = 0x2134;     // ID 102642 + 0x2134 -> ID 113416
        inline constexpr std::ptrdiff_t kMoveIntPlaceFollowersCall = 0x21DD;        // ID 102642 + 0x21DD -> ID 100875
        inline constexpr std::ptrdiff_t kPosPlayerPlaceFollowersCall = 0x23E4;      // ID 102632 + 0x23E4 -> ID 100875
        inline constexpr std::ptrdiff_t kSaveMgrSaveInternalCall = 0x00CD;          // ID 98622 + 0x00CD -> ID 98623
        inline constexpr std::ptrdiff_t kUpdateLightingImageSpaceCall = 0x08D6;     // ID 99415 + 0x08D6 -> ID 127268
        inline constexpr std::ptrdiff_t kPushLightingColorGradeCall = 0x078A;       // ID 127249 + 0x078A -> ID 127244

        // Door animation, lock, and audio verification offsets
        inline constexpr std::ptrdiff_t kGetSmartPtrLookupCall = 0x0046;            // ID 35638 + 0x0046 -> ID 139363
        inline constexpr std::ptrdiff_t kSetOpenStateGetStateCall = 0x0055;         // ID 47130 + 0x0055 -> ID 47134
        inline constexpr std::ptrdiff_t kSetOpenStateImplCall = 0x00A6;             // ID 47130 + 0x00A6 -> ID 47129
        inline constexpr std::ptrdiff_t kSetOpenStateImplAnimCall = 0x019B;         // ID 47129 + 0x019B -> ID 47127
        inline constexpr std::ptrdiff_t kSetOpenStateImplSetFlagCall = 0x01B4;      // ID 47129 + 0x01B4 -> ID 63377
        inline constexpr std::ptrdiff_t kSetOpenStateImplClrFlagCall = 0x01D2;      // ID 47129 + 0x01D2 -> ID 63378
        inline constexpr std::ptrdiff_t kDoorAnimTaskDtorRemoveCall = 0x001F;       // ID 100305 + 0x001F -> ID 99959
        inline constexpr std::ptrdiff_t kGetLockExtraLockCall = 0x0019;             // ID 64290 + 0x0019 -> ID 37878
        inline constexpr std::ptrdiff_t kGetLockExtraTeleportCall = 0x004B;         // ID 64290 + 0x004B -> ID 37878
        inline constexpr std::ptrdiff_t kGetLockLookup1Call = 0x009D;               // ID 64290 + 0x009D -> ID 139363
        inline constexpr std::ptrdiff_t kGetLockLookup2Call = 0x00EC;               // ID 64290 + 0x00EC -> ID 139363
        inline constexpr std::ptrdiff_t kGetLockPartnerExtraLockCall = 0x0112;      // ID 64290 + 0x0112 -> ID 37878
        inline constexpr std::uintptr_t kDoorCloseSoundOffset = 0x1F0;              // TESObjectDOOR::closeSound (+0x08 vs CommonLibSF)
        inline constexpr std::ptrdiff_t kDoorCloseStartParamsCtorCall = 0x00BB;     // ID 61399 + 0x00BB -> ID 37274
        inline constexpr std::ptrdiff_t kDoorCloseStartPlaySoundCall = 0x00DF;      // ID 61399 + 0x00DF -> ID 73478
        inline constexpr std::ptrdiff_t kAudioPlaySoundImplCall = 0x00E5;           // ID 73478 + 0x00E5 -> ID 73479

        // Ship boarding, docked boarding, and sub-scene offsets
        inline constexpr std::ptrdiff_t kDoorTeleportShipExtDecRefCall = 0x0D6A;    // ID 61403 + 0x0D6A -> ID 38742
        inline constexpr std::ptrdiff_t kDoorTeleportIsShipExtCall = 0x0D77;        // ID 61403 + 0x0D77 -> ID 1015130
        inline constexpr std::ptrdiff_t kDoorTeleportShipLookupPtrCall = 0x0D88;    // ID 61403 + 0x0D88 -> ID 1015271
        inline constexpr std::ptrdiff_t kDoorTeleportIsInSpaceCall = 0x0DDE;        // ID 61403 + 0x0DDE -> ID 63482
        inline constexpr std::ptrdiff_t kDoorTeleportGetParentWsCall = 0x0DF0;      // ID 61403 + 0x0DF0 -> ID 63417
        inline constexpr std::ptrdiff_t kShipIsInExtLookupPtrCall = 0x000E;         // ID 1016823 + 0x000E -> ID 1015271
        inline constexpr std::ptrdiff_t kShipIsInExtHandleLookupCall = 0x004F;      // ID 1016823 + 0x004F -> ID 139363
        inline constexpr std::ptrdiff_t kShipIsInExtDecRefCall = 0x007C;            // ID 1016823 + 0x007C -> ID 38742
        inline constexpr std::ptrdiff_t kShipIsLandedGetParentWs1Call = 0x007D;     // ID 119909 + 0x007D -> ID 63417
        inline constexpr std::ptrdiff_t kShipIsLandedGetParentWs2Call = 0x0088;     // ID 119909 + 0x0088 -> ID 63417
        inline constexpr std::ptrdiff_t kIsInSpaceLookupFormIdCall = 0x00E6;        // ID 63482 + 0x00E6 -> ID 1015269
        inline constexpr std::ptrdiff_t kActorGetShipLookupFormIdCall = 0x00C1;     // ID 119881 + 0x00C1 -> ID 1015269
        inline constexpr std::ptrdiff_t kGameHomeShipGetHomeCall = 0x001C;          // ID 117392 + 0x001C -> ID 102957
        inline constexpr std::ptrdiff_t kGameHomeShipDecRefCall = 0x003C;           // ID 117392 + 0x003C -> ID 38742
        inline constexpr std::ptrdiff_t kCondSpaceCombatMgrLoad = 0x0010;           // ID 65691 + 0x0010 -> ID 937526
        inline constexpr std::ptrdiff_t kCondSpaceCombatCall = 0x0017;              // ID 65691 + 0x0017 -> ID 120639
        inline constexpr std::ptrdiff_t kIsSpaceCombatLockReadCall = 0x0014;        // ID 120639 + 0x0014 -> ID 123862
        inline constexpr std::ptrdiff_t kCockpitBoardGetShipCall = 0x00D2;          // ID 86522 + 0x00D2 -> ID 119881
        inline constexpr std::ptrdiff_t kCockpitBoardSwapReqCall = 0x0211;          // ID 86522 + 0x0211 -> ID 102937
        inline constexpr std::ptrdiff_t kTakeoffExitGetShipCall = 0x0022;           // ID 93836 + 0x0022 -> ID 119881
        inline constexpr std::ptrdiff_t kTakeoffExitIsLandedCall = 0x0036;          // ID 93836 + 0x0036 -> ID 119909
        inline constexpr std::ptrdiff_t kTakeoffExitIsDockedCall = 0x0045;          // ID 93836 + 0x0045 -> ID 120230
        inline constexpr std::ptrdiff_t kTakeoffExitGetParentWsCall = 0x018B;       // ID 93836 + 0x018B -> ID 63417
        inline constexpr std::ptrdiff_t kTakeoffExitSwapReqCall = 0x01A6;           // ID 93836 + 0x01A6 -> ID 102937
        inline constexpr std::ptrdiff_t kTakeoffExitBoardDockedCall = 0x01F7;       // ID 93836 + 0x01F7 -> ID 93838
        inline constexpr std::ptrdiff_t kDockedBoardGetPlayerShipCall = 0x0026;     // ID 93838 + 0x0026 -> ID 119881
        inline constexpr std::ptrdiff_t kDockedBoardGetDestShipCall = 0x02A2;       // ID 93838 + 0x02A2 -> ID 119881
        inline constexpr std::ptrdiff_t kDockedBoardDoorTeleportCall = 0x0380;      // ID 93838 + 0x0380 -> ID 61403
        inline constexpr std::ptrdiff_t kShipIsDockedGetLinkedRefCall = 0x002B;     // ID 120230 + 0x002B -> ID 44922
        inline constexpr std::ptrdiff_t kShipGetDockedPartnerLinkedRefCall = 0x0024;// ID 120236 + 0x0024 -> ID 44922
        inline constexpr std::ptrdiff_t kShipGetDockedPartnerHasKwCall = 0x0034;    // ID 120236 + 0x0034 -> ID 57340
        inline constexpr std::ptrdiff_t kShipGetDockedPartnerGetShipJmp = 0x0047;   // ID 120236 + 0x0047 -> jmp ID 119881
        inline constexpr std::ptrdiff_t kSwitchIntAttachShipCellCall = 0x0A06;      // ID 46037 + 0x0A06 -> ID 57041
        inline constexpr std::ptrdiff_t kSwitchExtDetachShipCellCall = 0x00BF;      // ID 46038 + 0x00BF -> ID 57118
        inline constexpr std::ptrdiff_t kShipAttachInteriorAttachNewDbCall = 0x011C;// ID 57041 + 0x011C -> ID 41041
        inline constexpr std::ptrdiff_t kShipDetachByHandleDetachCall = 0x0062;     // ID 57118 + 0x0062 -> ID 57049
        inline constexpr std::ptrdiff_t kShipDetachByHandleDecRefJmp = 0x0075;      // ID 57118 + 0x0075 -> jmp ID 38742

        // Eviction & RefMoveTo offsets
        inline constexpr std::ptrdiff_t kLoadedCellDBEvictDestroyCall = 0x008E;     // ID 41045 + 0x008E -> ID 46367
        inline constexpr std::ptrdiff_t kCacheEvictUnload3DCall = 0x001A;           // ID 41074 + 0x001A -> ID 62683
        inline constexpr std::ptrdiff_t kRefMoveToCall1 = 0x04F8;                   // ID 66881 + 0x04F8 -> ID 66148
        inline constexpr std::ptrdiff_t kRefMoveToCall2 = 0x047C;                   // ID 97931 + 0x047C -> ID 66148
        inline constexpr std::ptrdiff_t kRefMoveToCallConsole = 0x022B;             // ID 99963 + 0x022B -> ID 66148
        inline constexpr std::ptrdiff_t kRefMoveToCallTask1 = 0x0021;               // ID 100255 + 0x0021 -> ID 66148
        inline constexpr std::ptrdiff_t kRefMoveToCallTask2 = 0x0026;               // ID 100342 + 0x0026 -> ID 66148

        // Havok world verification offsets
        inline constexpr std::ptrdiff_t kGetHavokWorldExtraDataCall = 0x0008;       // ID 44831 + 0x0008 -> ID 37878
        inline constexpr std::ptrdiff_t kAttachSceneNodeHavokWorldCall = 0x00D9;    // ID 62768 + 0x00D9 -> ID 44831
        inline constexpr std::ptrdiff_t kAttachSceneNodeExtHavokWorldLoad = 0x00E3; // ID 62768 + 0x00E3 -> ID 938080
    }

    inline constexpr std::uint8_t kTeleportFlagNoFade = 0x02u;

    // Verified layout of ExtraTeleport::DoorTeleportData on Starfield 1.16.244.0
    struct DoorTeleportDataRaw
    {
        RE::TESObjectCELL* transitionCell;    // 00
        std::uint32_t      linkedDoorHandle;  // 08
        RE::NiPoint3       position;          // 0C
        RE::NiPoint3       rotation;          // 18
        std::uint8_t       flags;             // 24 (bit 1 = 0x02 kNoFade / SkipLoadingScreen)
        std::uint8_t       pad25[3];          // 25
    };
    static_assert(offsetof(DoorTeleportDataRaw, transitionCell) == 0x00);
    static_assert(offsetof(DoorTeleportDataRaw, linkedDoorHandle) == 0x08);
    static_assert(offsetof(DoorTeleportDataRaw, position) == 0x0C);
    static_assert(offsetof(DoorTeleportDataRaw, rotation) == 0x18);
    static_assert(offsetof(DoorTeleportDataRaw, flags) == 0x24);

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
        std::byte          pad40[0x28];         // 40
        RE::TESObjectREFR* sourceDoorRef;       // 68
        std::uint32_t      targetFurnHandle;    // 70
        std::byte          pad74[0x10];         // 74
        std::uint32_t      loadScreenType;      // 84
        std::uint8_t       flag88;              // 88
        std::uint8_t       allowTravelAutosave; // 89
        std::uint8_t       skipLoadingScreen;   // 8A
        std::uint8_t       flag8B;              // 8B
    };
    static_assert(offsetof(TeleportRequestView, interiorCell) == 0x08);
    static_assert(offsetof(TeleportRequestView, position) == 0x28);
    static_assert(offsetof(TeleportRequestView, sourceDoorRef) == 0x68);
    static_assert(offsetof(TeleportRequestView, targetFurnHandle) == 0x70);
    static_assert(offsetof(TeleportRequestView, loadScreenType) == 0x84);
    static_assert(offsetof(TeleportRequestView, allowTravelAutosave) == 0x89);
    static_assert(offsetof(TeleportRequestView, skipLoadingScreen) == 0x8A);

    // Verified context passed to PositionPlayer_ForceLoadingScreen (ID 102633) at PP+0x0D3B
    struct ForceLoadingScreenCtx
    {
        std::uint8_t*        flag52;     // 00 [rsp+0x52]
        TeleportRequestView* localReq;   // 08 [rbp-0x80]
        std::uint8_t*        faderFlag;  // 10 [rbp+0x9C8]
    };
    static_assert(sizeof(ForceLoadingScreenCtx) == 0x18);

    struct DoorInfo
    {
        RE::TESObjectREFR*   doorRef{ nullptr };
        DoorTeleportDataRaw* teleportData{ nullptr };
        RE::TESObjectCELL*   sourceCell{ nullptr };
        RE::TESObjectCELL*   destCell{ nullptr };
        RE::TESWorldSpace*   destWorldSpace{ nullptr };
        RE::TESObjectCELL*   transitionCell{ nullptr };
        RE::TESObjectCELL*   linkedDoorParentCell{ nullptr };
        std::uint32_t        doorFormId{ 0 };
        std::uint32_t        baseFormId{ 0 };
        std::uint32_t        sourceCellFormId{ 0 };
        std::uint32_t        destCellFormId{ 0 };
        std::uint32_t        destWorldSpaceFormId{ 0 };
        std::uint8_t         flags{ 0 };
        std::uint32_t        linkedDoorHandle{ 0 };
        bool                 isLocked{ false };
        bool                 isExteriorDest{ false };
        InteriorCellKind     sourceCellKind{ InteriorCellKind::kUnknown };
        InteriorCellKind     destCellKind{ InteriorCellKind::kUnknown };
        RE::NiPoint3         doorPos{};
        RE::NiPoint3         doorRot{};
        RE::NiPoint3         destPos{};
    };

    struct ThirdPersonCameraSnapshot
    {
        bool         valid{ false };
        bool         hasWorldVectors{ false };
        float        currentYaw{ 0.0f };
        float        targetYaw{ 0.0f };
        float        freeRotX{ 0.0f };
        float        freeRotY{ 0.0f };
        float        collisionDistFrac{ 1.0f };
        float        lookPitch{ 0.0f };
        std::uint8_t freeRotEnabled{ 0 };
        std::uint8_t holsteredAbsYaw{ 0 };
        Vec3         prevCamWorldPos{};
        Vec3         uncollidedCamWorldPos{};
        Vec3         pushOffCurrent{};
        Vec3         pushOffTarget{};
    };

    [[nodiscard]] inline float ReadRefScale(const RE::TESObjectREFR* ref) noexcept
    {
        if (!ref) {
            return 1.0f;
        }
        const auto raw = ref->scale;
        return (raw == 0u) ? 1.0f : (static_cast<float>(raw) * 0.01f);
    }

    // Memory & verification utilities
    [[nodiscard]] bool           IsReadableRange(std::uintptr_t addr, std::size_t size) noexcept;  // init-time only
    [[nodiscard]] bool           ProbeReadable(std::uintptr_t addr, std::size_t size) noexcept;    // fast hot-path SEH probe
    [[nodiscard]] bool           VerifyCallRel32(std::uintptr_t callsite, std::uintptr_t expectedTarget, std::uintptr_t& outActualTarget) noexcept;
    [[nodiscard]] bool           VerifyVtableSlot(std::uintptr_t vtableAddr, std::size_t slot, std::uintptr_t expectedTarget, std::uintptr_t& outActualTarget) noexcept;
    [[nodiscard]] bool           VerifyRipTarget(const char* label, std::uint64_t funcId, std::ptrdiff_t offset, const std::uint8_t* expectedPrefix, std::size_t prefixLen, std::uint64_t expectedGlobalId) noexcept;
    [[nodiscard]] std::uintptr_t ToRva(std::uintptr_t addr) noexcept;
    [[nodiscard]] double         NowMs() noexcept;

    // Puts Hook::Modified in the place of a call, and the call it replaces in Hook::Original. When something else is called
    // there it changes nothing, and logs what goes on as before because of that.
    template <class Hook>
    void HookCall(std::uint64_t callerId, std::ptrdiff_t offset, std::uint64_t targetId, std::string_view otherwise)
    {
        const auto     callsite = REL::ID(callerId).address() + offset;
        const auto     target = REL::ID(targetId).address();
        std::uintptr_t actual = 0;
        if (!VerifyCallRel32(callsite, target, actual)) {
            REX::WARN("[Hook] ID {}+0x{:X} calls RVA 0x{:X} instead of 0x{:X}, so {}",
                callerId, offset, ToRva(actual), ToRva(target), otherwise);
            return;
        }
        Hook::Original = REL::GetTrampoline().write_call<5>(callsite, &Hook::Modified);
    }

    [[nodiscard]] std::uint64_t  QueryAvailablePhysicalMemoryMB() noexcept;

    // ExtraData & cell classification
    [[nodiscard]] RE::BSExtraData* GetExtraDataSafe(RE::ExtraDataList* list, RE::ExtraDataType type);
    [[nodiscard]] InteriorCellKind ClassifyInteriorCell(const RE::TESObjectCELL* cell) noexcept;
    void                           ComputeExteriorGridCoords(RE::TESWorldSpace* ws, const RE::NiPoint3& pos, std::int32_t& outGx, std::int32_t& outGy) noexcept;
    [[nodiscard]] std::uint8_t     ReadCellStateByteSafe(const RE::TESObjectCELL* cell) noexcept;
    // The outdoor cells attached around the player, or none when they are in another world.
    [[nodiscard]] std::vector<RE::TESObjectCELL*> CollectAttachedGridCells(RE::TESWorldSpace* ws);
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
    [[nodiscard]] bool         IsPlayerInCombat(const RE::PlayerCharacter* player) noexcept;
    [[nodiscard]] bool         IsPlayerInDialogue() noexcept;
    [[nodiscard]] std::uint32_t GetMainWorldSceneId() noexcept;
    // Has the exposure jump to what the next picture needs instead of moving there. Loading screens end that way.
    void                       RestartExposure() noexcept;
    // Has what a cell just brought in show at once instead of fading in.
    void                       SnapFadeNodes() noexcept;
    void                       RunMinimalExteriorFinalizer() noexcept;

    // Camera continuity
    [[nodiscard]] float                     GetActorPitch(RE::Actor* actor) noexcept;
    [[nodiscard]] ThirdPersonCameraSnapshot CaptureThirdPersonCameraSnapshot(RE::PlayerCharacter* player) noexcept;
    [[nodiscard]] bool                      SyncThirdPersonCameraForSeamlessArrival(
        RE::PlayerCharacter*             player,
        const ThirdPersonCameraSnapshot* continuousSnap = nullptr,
        float                            deltaYawRad = 0.0f,
        const DoorwayFrame*              frame = nullptr) noexcept;
    [[nodiscard]] bool                      RestoreThirdPersonCameraYawAfterMoveInt(
        const ThirdPersonCameraSnapshot& snap,
        float                            deltaYawRad) noexcept;

    // Render pump during SyncStreamingFlush / synchronous ship PackIn hydration
    [[nodiscard]] bool VerifyCreationRendererEmptyFramePump() noexcept;
    [[nodiscard]] bool IsSyncStreamingFlushWaiting() noexcept;
    [[nodiscard]] bool PumpCreationRendererEmptyFrame() noexcept;

    // Door inspection, animation, lock, audio, and visual hiding (EngineDoorHelpers.cpp)
    [[nodiscard]] bool                             VerifyDoorOpenHelpers() noexcept;
    [[nodiscard]] bool                             VerifyDoorLockHelper() noexcept;
    [[nodiscard]] bool                             VerifyDoorAudioHelpers() noexcept;
    [[nodiscard]] bool                             VerifyVisualHideHelpers() noexcept;
    [[nodiscard]] bool                             InspectDoor(RE::TESObjectREFR* doorRef, DoorInfo& out);
    [[nodiscard]] bool                             IsDoorLockedSafe(const RE::TESObjectREFR* doorRef);
    [[nodiscard]] RE::NiPointer<RE::TESObjectREFR> ResolveLinkedDoor(std::uint32_t handle) noexcept;
    [[nodiscard]] std::uint8_t                     GetDoorOpenState(RE::TESObjectREFR* doorRef) noexcept;
    [[nodiscard]] bool                             HasDoorAnimGraph(RE::TESObjectREFR* doorRef) noexcept;
    [[nodiscard]] bool                             SetDoorOpenAnim(RE::TESObjectREFR* doorRef, bool open, bool instant) noexcept;
    bool                                           ClearDoorAnimInProgress(RE::TESObjectREFR* doorRef) noexcept;
    [[nodiscard]] bool                             PlayDoorCloseSound(RE::TESObjectREFR* doorRef) noexcept;
    [[nodiscard]] bool                             SetRefVisualHidden(RE::TESObjectREFR* ref, bool hidden) noexcept;
    // Hides or shows what hangs directly below the root, one bit each, and returns what that changed. The root itself stays
    // as it is, because the game may stop animating an object whose root is hidden.
    [[nodiscard]] std::uint64_t                    SetRefPartsHidden(RE::TESObjectREFR* ref, bool hidden, std::uint64_t parts = ~0ull) noexcept;
    [[nodiscard]] void*                            ResolveDoorOpenCloseSelf(RE::TESObjectREFR* doorRef) noexcept;
    [[nodiscard]] bool                             InspectPairedShipDoor(
        const DoorInfo&     doorInfo,
        const RE::NiPoint3& fallbackInteriorPointA,
        RE::TESWorldSpace*  expectedExitWs,
        std::uint32_t       shipFormId,
        DoorwayFrame&       outFrame,
        std::uint32_t&      outLinkedDoorFormId);

    // Collision and the cells around a landed ship (EngineDoorHelpers.cpp)
    [[nodiscard]] bool                             VerifyHavokHelpers() noexcept;
    [[nodiscard]] void*                            GetCellHavokWorldPtr(RE::TESObjectCELL* cell) noexcept;
    [[nodiscard]] void*                            GetExteriorHavokWorldPtr() noexcept;
    [[nodiscard]] void*                            ResolveRefHavokWorld(RE::TESObjectREFR* ref) noexcept;
    [[nodiscard]] bool                             IsValidHavokWorld(void* bhkWorld) noexcept;
    [[nodiscard]] bool                             SetRefCollisionSuppressed(RE::TESObjectREFR* ref, bool suppressed) noexcept;
    // Every attached exterior cell of ws, plus the ship's own cell, extraExtCell and the persistent cell. A landed ship
    // straddles 100 m cells and its parts live in the cell they stand in, not in the ship's.
    [[nodiscard]] std::vector<RE::TESObjectCELL*>  CollectLandedShipCells(
        RE::TESObjectREFR* homeShip,
        RE::TESWorldSpace* ws,
        RE::TESObjectCELL* extraExtCell = nullptr);

    // The player's walking speed and place (EnginePlayerHelpers.cpp)
    [[nodiscard]] bool                VerifyPlayerMovementHelpers() noexcept;
    [[nodiscard]] std::optional<Vec3> GetActorVelocity(const RE::Actor& actor) noexcept;
    [[nodiscard]] bool                SetActorVelocity(RE::Actor& actor, const Vec3& velocity) noexcept;
    // Moves the body along and stops the player where they are put.
    [[nodiscard]] bool                SetPlayerPositionSafe(RE::PlayerCharacter* player, const RE::NiPoint3& pos) noexcept;

    // Ship boarding, docked boarding, and sub-scene helpers (EngineShipHelpers.cpp)
    [[nodiscard]] bool VerifyShipBoardingHelpers() noexcept;
    [[nodiscard]] bool IsShipBoardingHelpersVerified() noexcept;
    [[nodiscard]] bool VerifyShipSubSceneHelpers() noexcept;
    void               DecRefObjectRefr(RE::TESObjectREFR* ref) noexcept;

    struct ScopedRefrPtr
    {
        RE::TESObjectREFR* ptr{ nullptr };

        ScopedRefrPtr() noexcept = default;
        explicit ScopedRefrPtr(RE::TESObjectREFR* rawPtr) noexcept : ptr(rawPtr) {}
        ~ScopedRefrPtr() noexcept { Reset(); }
        ScopedRefrPtr(const ScopedRefrPtr&) = delete;
        ScopedRefrPtr& operator=(const ScopedRefrPtr&) = delete;
        ScopedRefrPtr(ScopedRefrPtr&& other) noexcept : ptr(other.ptr) { other.ptr = nullptr; }
        ScopedRefrPtr& operator=(ScopedRefrPtr&& other) noexcept
        {
            if (this != &other) {
                Reset();
                ptr = other.ptr;
                other.ptr = nullptr;
            }
            return *this;
        }
        void Reset() noexcept
        {
            if (ptr) {
                DecRefObjectRefr(ptr);
                ptr = nullptr;
            }
        }
        [[nodiscard]] RE::TESObjectREFR* get() const noexcept { return ptr; }
        [[nodiscard]] RE::TESObjectREFR* operator->() const noexcept { return ptr; }
        [[nodiscard]] explicit operator bool() const noexcept { return ptr != nullptr; }
    };

    [[nodiscard]] bool               IsCellSpaceshipExterior(const RE::TESObjectCELL* cell) noexcept;
    [[nodiscard]] bool               IsShipInExteriorByCell(const RE::TESObjectCELL* cell) noexcept;
    [[nodiscard]] bool               IsSpaceshipRefLanded(const RE::TESObjectREFR* shipRef) noexcept;
    [[nodiscard]] bool               IsSpaceshipRefDocked(const RE::TESObjectREFR* shipRef) noexcept;
    [[nodiscard]] RE::TESObjectREFR* GetDockedPartnerShipRef(const RE::TESObjectREFR* shipRef) noexcept;
    [[nodiscard]] bool               IsRefInSpace(const RE::TESObjectREFR* ref, bool includeRuntimeShipInt = true) noexcept;
    [[nodiscard]] RE::TESObjectREFR* GetActorSpaceshipRef(const RE::TESObjectREFR* ref, bool includeRuntimeShipInt = true) noexcept;
    [[nodiscard]] std::uint32_t      LookupSpaceshipHandleByCellPtr(const RE::TESObjectCELL* cell) noexcept;
    [[nodiscard]] ScopedRefrPtr      GetPlayerHomeShipSafe(RE::PlayerCharacter* player) noexcept;
    [[nodiscard]] RE::TESWorldSpace* GetRefParentWorldSpaceSafe(const RE::TESObjectREFR* ref) noexcept;
    [[nodiscard]] bool               IsPlayerInSpaceCombatSafe() noexcept;
    [[nodiscard]] bool               CellHasMountedSubScene(const RE::TESObjectCELL* cell) noexcept;
    [[nodiscard]] bool               AttachSpaceshipInteriorCell(RE::TESObjectREFR* shipRef) noexcept;
    [[nodiscard]] bool               DetachSpaceshipInteriorCellByHandle(std::uint32_t shipHandle) noexcept;
}
