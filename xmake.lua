includes("lib/commonlibsf")

local version = "0.4.0"

set_project("OSF Seamless Spaceships")
set_version(version)
set_license("GPL-3.0")
set_languages("c++23")
set_encodings("utf-8")
set_warnings("allextra")

add_rules("mode.debug", "mode.releasedbg")
add_rules("plugin.vsxmake.autoupdate")

-- The target has the same name as the mod folder under XSE_SF_MODS_PATH.
target("OSF Seamless Spaceships")
    add_rules("commonlibsf.plugin", {
        name = "OSF Seamless Spaceships",
        author = "ozooma10",
        description = "Board and leave your ship without loading screens",
        email = "",
        -- Leaves out the claim to work with any version that has the same struct layouts. SFSE then loads the plugin only on
        -- the version that src/EngineBindings.h was verified on, and tells the player why it does not on others.
        options = { layout_dependent = false }
    })

    add_files("src/**.cpp")
    add_headerfiles("src/**.h")
    add_includedirs("src", "include")
    set_pcxxheader("src/pch.h")
    add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN", 'OSF_SEAMLESS_VERSION_STR="' .. version .. '"')

    -- CommonLibSF otherwise runs `xmake install` after every relink, which would overwrite a customized INI.
    set_values("commonlib.plugin.install", false)
    add_installfiles("assets/OSF Seamless Spaceships.ini", { prefixdir = "SFSE/Plugins" })
    add_installfiles("assets/settings/*.json", { prefixdir = "SFSE/Plugins/OSF/Settings/schemas" })
    add_installfiles("assets/(translations/**)", { prefixdir = "SFSE/Plugins/OSF/Settings" })
    add_installfiles("assets/(Meshes/**)", "assets/(Geometries/**)")
    add_installfiles("assets/OSF Seamless Spaceships.esm")

    after_build(function(target)
        local modsroot = os.getenv("XSE_SF_MODS_PATH")
        local gameroot = os.getenv("XSE_SF_GAME_PATH")
        local datadir = nil

        if modsroot and #modsroot > 0 then
            datadir = path.join(modsroot, target:name())
        elseif gameroot and #gameroot > 0 then
            datadir = path.join(gameroot, "Data")
        else
            cprint("${yellow}[deploy] neither XSE_SF_MODS_PATH nor XSE_SF_GAME_PATH is set, so nothing was copied")
            return
        end

        local assets = path.join(os.projectdir(), "assets")
        local plugindir = path.join(datadir, "SFSE", "Plugins")
        os.mkdir(plugindir)
        os.cp(target:targetfile(), plugindir)
        os.cp(target:symbolfile(), plugindir)
        os.cp(path.join(assets, "Meshes"), datadir)
        os.cp(path.join(assets, "Geometries"), datadir)
        os.cp(path.join(assets, "OSF Seamless Spaceships.esm"), datadir)
        os.cp(path.join(assets, "settings", "seamlessspaceships.json"),
            path.join(plugindir, "OSF", "Settings", "schemas", "seamlessspaceships.json"))
        os.cp(path.join(assets, "translations"), path.join(plugindir, "OSF", "Settings"))

        -- Changed settings survive a rebuild.
        local ini = path.join(plugindir, "OSF Seamless Spaceships.ini")
        if not os.isfile(ini) then
            os.cp(path.join(assets, "OSF Seamless Spaceships.ini"), ini)
        end
        cprint("${green}[deploy] copied to %s", datadir)
    end)
target_end()

-- The build that tools/package-release.ps1 packages. It leaves the details out of the log and never deploys.
target("release")
    set_default(false)
    set_basename("OSF Seamless Spaceships")
    set_targetdir("build/release-dll")
    add_rules("commonlibsf.plugin", {
        name = "OSF Seamless Spaceships",
        author = "ozooma10",
        description = "Board and leave your ship without loading screens",
        email = "",
        options = { layout_dependent = false }
    })
    set_values("commonlib.plugin.install", false)
    add_files("src/**.cpp")
    add_headerfiles("src/**.h")
    add_includedirs("src", "include")
    set_pcxxheader("src/pch.h")
    add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN", "OSF_SEAMLESS_RELEASE", 'OSF_SEAMLESS_VERSION_STR="' .. version .. '"')
    add_cxxflags({ "/d1trimfile:" .. os.projectdir() }, { force = true, expand = false })
    add_shflags("/PDBALTPATH:%_PDB%", { force = true })
target_end()

-- Private build for tools/airlock-proof, which puts a rough room behind a docking door. It never ships and never deploys.
target("airlock-proof")
    set_default(false)
    set_basename("OSF Seamless Spaceships")
    set_targetdir("build/airlock-proof")
    add_rules("commonlibsf.plugin", {
        name = "OSF Seamless Spaceships",
        author = "ozooma10",
        description = "Private airlock test build",
        email = "",
        options = { layout_dependent = false }
    })
    set_values("commonlib.plugin.install", false)
    add_files("src/**.cpp", "tools/airlock-proof/*.cpp")
    add_headerfiles("src/**.h", "tools/airlock-proof/*.h")
    add_includedirs("src", "include", "tools/airlock-proof")
    set_pcxxheader("src/pch.h")
    add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN", "OSF_SEAMLESS_AIRLOCK_PROOF", 'OSF_SEAMLESS_VERSION_STR="' .. version .. '-airlock-proof"')
target_end()

-- Standalone observer for the native transition cell fixture. Never load the ship hooks in this test.
target("RoomObserver")
    set_default(false)
    set_targetdir("build/airlock-proof")
    add_rules("commonlibsf.plugin", {
        name = "RoomObserver", author = "ozooma10", options = { layout_dependent = false }
    })
    set_values("commonlib.plugin.install", false)
    add_files("tools/airlock-proof/observer/RoomObserver.cpp", "src/EngineBindings.cpp", "src/EngineDoorHelpers.cpp",
        "src/EnginePlayerHelpers.cpp", "src/EngineShipHelpers.cpp", "src/EngineAirlockHelpers.cpp",
        "src/DoorwayMath.cpp", "src/HatchMath.cpp")
    add_includedirs("src", "include")
    set_pcxxheader("src/pch.h")
    add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
target_end()

-- Optional readback for the private EV2 film. Keep the pinned RoomObserver binary intact.
target("RoomExposure")
    set_default(false)
    set_targetdir("build/airlock-proof")
    add_rules("commonlibsf.plugin", {
        name = "RoomExposure", author = "ozooma10", options = { layout_dependent = true }
    })
    set_values("commonlib.plugin.install", false)
    add_files("tools/airlock-proof/observer/RoomExposure.cpp")
    set_pcxxheader("src/pch.h")
    add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
target_end()

-- Optional full renderer scene-state readback for the private EV4 control film.
target("RoomRenderState")
    set_default(false)
    set_targetdir("build/airlock-proof")
    add_rules("commonlibsf.plugin", {
        name = "RoomRenderState", author = "ozooma10", options = { layout_dependent = true }
    })
    set_values("commonlib.plugin.install", false)
    add_files("tools/airlock-proof/observer/RoomRenderState.cpp")
    set_pcxxheader("src/pch.h")
    add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
target_end()

-- Optional private airlock continuity prototype (foreign light isolation, exit IMGS preservation, probe convergence).
target("RoomContinuity")
    set_default(false)
    set_targetdir("build/airlock-proof")
    add_rules("commonlibsf.plugin", {
        name = "RoomContinuity", author = "ozooma10", options = { layout_dependent = true }
    })
    set_values("commonlib.plugin.install", false)
    add_files("tools/airlock-proof/observer/RoomContinuity.cpp")
    set_pcxxheader("src/pch.h")
    add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
target_end()

-- Optional private transitionCell companion deferral fix (defers ID 61382 moves out of 63054 cell read lock).
target("RoomCompanion")
    set_default(false)
    set_targetdir("build/airlock-proof")
    add_rules("commonlibsf.plugin", {
        name = "RoomCompanion", author = "ozooma10", options = { layout_dependent = true }
    })
    set_values("commonlib.plugin.install", false)
    add_files("tools/airlock-proof/observer/RoomCompanion.cpp")
    set_pcxxheader("src/pch.h")
    add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
target_end()

-- Unit tests that need no game: `xmake test`
target("seamless-spaceships-tests")
    set_kind("binary")
    set_default(false)
    set_rundir(os.projectdir())
    add_files("tests/*.cpp", "src/DoorwayMath.cpp", "src/HatchMath.cpp", "src/HatchLid.cpp", "src/LadderRoutes.cpp",
        "src/LadderApproach.cpp", "src/LadderCamera.cpp", "src/DockedAirlockPolicy.cpp", "src/Config.cpp")
    add_headerfiles("tests/TestHarness.h")
    add_defines("OSF_SEAMLESS_ENGINE_FREE")
    add_includedirs("src", "tests")
    add_tests("default")
target_end()

-- Private helper of tools/Test-Languages.ps1. Never ships and never deploys.
target("SettingsProbe")
    set_default(false)
    add_rules("commonlibsf.plugin", {
        name = "SettingsProbe", author = "ozooma10", options = { layout_dependent = false }
    })
    set_values("commonlib.plugin.install", false)
    add_files("tools/profiling/SettingsProbe.cpp")
    set_pcxxheader("src/pch.h")
    add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
    add_syslinks("ole32")
target_end()

-- Private benchmark binaries. Neither participates in the normal build or deployment.
for _, name in ipairs({"ShipObserver", "ShipProfile"}) do
    target(name)
        set_default(false)
        add_rules("commonlibsf.plugin", {
            name = name, author = "ozooma10", options = { layout_dependent = false }
        })
        set_values("commonlib.plugin.install", false)
        add_includedirs("src", "include", "tools/profiling")
        set_pcxxheader("src/pch.h")
        add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN", 'OSF_SEAMLESS_VERSION_STR="' .. version .. '"')
        if name == "ShipObserver" then
            add_files("tools/profiling/Observer.cpp", "src/EngineAirlockHelpers.cpp", "src/EngineBindings.cpp", "src/EngineShipHelpers.cpp",
                "src/EngineDoorHelpers.cpp", "src/EnginePlayerHelpers.cpp", "src/DoorwayMath.cpp", "src/HatchMath.cpp")
            add_syslinks("dbghelp")
        else
            add_files("src/**.cpp")
            add_defines("OSF_SHIP_PROFILE")
        end
    target_end()
end
