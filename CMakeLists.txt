cmake_minimum_required(VERSION 3.24)
project(TinyTinyZombies VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(TTZ_USE_SYSTEM_SDL "Use an installed SDL3 (find_package) instead of fetching it" OFF)
# Public release build (owner R21): sealed data.pak (HMAC-verified, no loose files), no dev / test hooks, stripped binary.
# Dev builds (OFF, the default) and every test are unchanged.
option(TTZ_PUBLIC_BUILD "Public release: sealed data.pak, no dev hooks, stripped binary" OFF)
set(TTZ_PACK_KEY_FILE "" CACHE FILEPATH "Public builds: a ttz_pack_key.h to use (packaging shares one key across a native packer and a cross build)")

include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

# ---- SDL3 (zlib) -------------------------------------------------------------
if(TTZ_USE_SYSTEM_SDL)
  find_package(SDL3 REQUIRED CONFIG)
else()
  set(SDL_SHARED OFF CACHE BOOL "" FORCE)
  set(SDL_STATIC ON CACHE BOOL "" FORCE)
  set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
  set(SDL_TESTS OFF CACHE BOOL "" FORCE)
  set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(SDL3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG release-3.4.20
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(SDL3)
endif()

# ---- Dear ImGui (MIT) ------------------------------------------------------------
FetchContent_Declare(imgui
  GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG v1.93.0
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(imgui)
add_library(imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/imgui_demo.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlgpu3.cpp)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui PUBLIC SDL3::SDL3)

# ---- cgltf (MIT, single header) + stb (MIT / public domain) --------------------------
FetchContent_Declare(cgltf
  GIT_REPOSITORY https://github.com/jkuhlmann/cgltf.git
  GIT_TAG v1.15
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(cgltf)
FetchContent_Declare(stb
  GIT_REPOSITORY https://github.com/nothings/stb.git
  GIT_TAG 6b5799bae8a1fe3792691ef4b72ae26434c3e799)
FetchContent_MakeAvailable(stb)

# ---- zstd (BSD-3-Clause): decoder only, for compressed city package sections (tools/city_lab/bake/FORMAT.md).
# SOURCE_SUBDIR points at a directory without a CMakeLists.txt, so zstd's own build is not added; we compile the
# decompression sources (C, no assembly) into a small static library.
FetchContent_Declare(zstd
  GIT_REPOSITORY https://github.com/facebook/zstd.git
  GIT_TAG v1.5.7
  GIT_SHALLOW TRUE
  SOURCE_SUBDIR no-cmake)
FetchContent_MakeAvailable(zstd)
file(GLOB TTZ_ZSTD_SOURCES ${zstd_SOURCE_DIR}/lib/common/*.c ${zstd_SOURCE_DIR}/lib/decompress/*.c)
add_library(ttz_zstd STATIC ${TTZ_ZSTD_SOURCES})
target_include_directories(ttz_zstd PUBLIC ${zstd_SOURCE_DIR}/lib)
target_compile_definitions(ttz_zstd PRIVATE ZSTD_DISABLE_ASM=1 ZSTD_LEGACY_SUPPORT=0 ZSTD_MULTITHREAD=0)
set_target_properties(ttz_zstd PROPERTIES POSITION_INDEPENDENT_CODE ON)

# ---- engine ----------------------------------------------------------------------
# Gameplay core (Phase 7B, docs/GAMEPLAY_ARCHITECTURE.md): CPU modules without App / ImGui / renderer dependencies,
# shared by the game and the headless self-test.
set(TTZ_GAME_CORE
  src/game/Config.cpp
  src/game/Economy.cpp
  src/game/Progression.cpp
  src/game/Soldiers.cpp
  src/game/NavGrid.cpp
  src/game/SoldierAnim.cpp
  src/game/SoldierAI.cpp
  src/game/Combat.cpp
  src/game/FakeHorde.cpp
  src/game/SoldierSelfTest.cpp
  src/game/SoldierAnimSelfTest.cpp
  src/game/SupplySelfTest.cpp
  src/game/Logistics.cpp
  src/game/Deploy.cpp
  src/game/Walls.cpp
  src/game/EngineerAI.cpp
  src/game/Territory.cpp
  src/game/FortSelfTest.cpp
  src/game/Reanimation.cpp
  src/game/Buildings.cpp
  src/game/BuildingPlay.cpp
  src/game/CorpseGas.cpp
  src/game/CorpseGasTest.cpp
  src/game/VehicleSim.cpp
  src/game/VehicleSimTest.cpp
  src/game/Vehicles.cpp
  src/game/VehiclesTurret.cpp
  src/game/FlameAI.cpp
  src/game/Structures.cpp
  src/game/FuelLogistics.cpp
  src/game/LotCars.cpp
  src/audio/GiantAudio.cpp   # [SOUND HOOK] giants: GiantFxEvent -> AudioCues (game side only, no audio engine dependency)
  src/lab/MilitaryAssets.cpp)
add_executable(ttz
  src/main.cpp
  src/app/App.cpp
  src/app/Bench.cpp
  src/app/SelfTest.cpp
  src/gpu/GpuContext.cpp
  src/render/Camera.cpp
  src/render/Renderer.cpp
  src/render/CharacterRenderer.cpp
  src/assets/Model.cpp
  src/assets/ThirdPartyImpl.cpp
  src/sim/CrowdSim.cpp
  src/sim/Sandbox.cpp
  src/sim/SimParams.cpp
  src/city/CityAsset.cpp
  src/city/CityAssetFormat.cpp
  src/city/CityRenderer.cpp
  src/city/CityWater.cpp
  src/city/CityWorld.cpp
  src/city/CityAmbient.cpp
  src/city/CitySimWindow.cpp
  src/city/CityVehicles.cpp
  src/city/CityProps.cpp
  src/debug/DebugUI.cpp
  src/debug/Profiler.cpp
  src/lab/MilitaryLab.cpp
  src/lab/MilitaryRenderer.cpp
  ${TTZ_GAME_CORE}
  src/game/GameWorld.cpp
  src/audio/Audio.cpp
  src/audio/GameAudioBridge.cpp
  src/audio/Music.cpp
  src/game/HordeBridge.cpp
  src/game/HordeBridgeTest.cpp
  src/game/HordeVertical.cpp
  src/game/HordeVerticalTest.cpp
  src/game/GameScript.cpp
  src/game/GameUI.cpp
  src/game/GameRender.cpp
  src/game/Fortify.cpp
  src/game/FortUI.cpp
  src/game/HudBar.cpp
  src/game/HudStyle.cpp   # [UI STYLE HOOK]
  src/game/HudMenus.cpp   # [UI STYLE HOOK]
  src/game/StructuresGame.cpp
  src/game/VehiclesGame.cpp
  src/game/GiantsGame.cpp   # [GIANT ASSETS] giants: converted models + baked clips, drawGiants, script verbs
  src/game/Abilities.cpp   # R20 abilities
  src/game/GiantFx.cpp
  src/game/GiantFxRender.cpp
  src/game/Structures.cpp
  src/game/FuelLogistics.cpp
  src/game/LotCars.cpp
  src/game/FortScript.cpp
  src/game/ProgressionScript.cpp
  src/game/BuildingGame.cpp
  src/game/VerticalScript.cpp
  src/game/RoofScript.cpp
  src/game/SoakScript.cpp   # QA soak
  src/game/SoldierZombieScript.cpp   # R19 #2
  src/game/Runners.cpp               # R20 runner zombies
  src/game/RunnerScript.cpp          # R20 runner test verbs / metrics
  src/game/GiantSystem.cpp           # Giants G1 core (registry, tick, steering)
  src/game/GiantNav.cpp              # Giants G1 per-tier pathfinding
  src/game/GiantScript.cpp           # Giants G1 verbs / metrics
  src/game/GiantRender.cpp           # Giants G1 debug draw (until D's drawGiants)
  src/game/GiantsWorld.cpp           # Giants G2 (horde plough, car shove)
  src/game/GiantsCombat.cpp          # Giants G3 (combat)
  src/game/GiantsSpawn.cpp           # Giants G3 (spawning)
  src/game/BuildingHorde.cpp
  src/game/CorpseGasRender.cpp
  src/game/TerritoryGpu.cpp)
target_include_directories(ttz PRIVATE src ${cgltf_SOURCE_DIR} ${stb_SOURCE_DIR})
target_link_libraries(ttz PRIVATE SDL3::SDL3 imgui ttz_zstd)
target_sources(ttz PRIVATE src/core/Vfs.cpp)
if(MSVC)
  target_compile_options(ttz PRIVATE /W4 /permissive-)
else()
  target_compile_options(ttz PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
endif()
if(NOT TTZ_PUBLIC_BUILD)
  target_compile_definitions(ttz PRIVATE TTZ_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
else()
  # ---- the pack key: one per build directory (random at the first configure), or TTZ_PACK_KEY_FILE; never in the repo.
  # Stored as two mixed arrays (ttzPackKey() derives the key), not one plain string.
  set(TTZ_GEN ${CMAKE_BINARY_DIR}/generated)
  if(TTZ_PACK_KEY_FILE)
    configure_file(${TTZ_PACK_KEY_FILE} ${TTZ_GEN}/ttz_pack_key.h COPYONLY)
  elseif(NOT EXISTS ${TTZ_GEN}/ttz_pack_key.h)
    string(RANDOM LENGTH 64 ALPHABET 0123456789abcdef TTZ_KA)
    string(RANDOM LENGTH 64 ALPHABET 0123456789abcdef TTZ_KB)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," TTZ_KA "${TTZ_KA}")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," TTZ_KB "${TTZ_KB}")
    file(WRITE ${TTZ_GEN}/ttz_pack_key.h "#pragma once\n// generated per build directory (CMake, TTZ_PUBLIC_BUILD); do not commit\n"
      "static const unsigned char kTzA[32] = {${TTZ_KA}};\nstatic const unsigned char kTzB[32] = {${TTZ_KB}};\n"
      "static inline void ttzPackKey(unsigned char k[32]) { for (int i = 0; i < 32; ++i) k[i] = (unsigned char)(kTzA[i] ^ kTzB[(i * 7 + 3) & 31] ^ (unsigned char)(i * 29 + 11)); }\n")
  endif()
  target_include_directories(ttz PRIVATE ${TTZ_GEN})
  # dev-only tools are not in the public executable (self-test, benchmarks)
  get_target_property(TTZ_SRCS ttz SOURCES)
  list(REMOVE_ITEM TTZ_SRCS src/app/SelfTest.cpp src/app/Bench.cpp)
  # no game scripts / test verbs / cheats ('cheat build', 'giant debugdraw', ...): the script engine is a stub
  list(FILTER TTZ_SRCS EXCLUDE REGEX "src/game/(GameScript|FortScript|GiantScript|ProgressionScript|RoofScript|RunnerScript|SoakScript|SoldierZombieScript|VerticalScript)\\.cpp$")
  list(APPEND TTZ_SRCS src/game/GameScriptStub.cpp)
  set_target_properties(ttz PROPERTIES SOURCES "${TTZ_SRCS}")
  target_compile_definitions(ttz PRIVATE TTZ_PUBLIC_BUILD=1 NDEBUG)
  if(WIN32)   # the app icon in ttz.exe (Explorer, taskbar, shortcuts)
    enable_language(RC)
    target_sources(ttz PRIVATE packaging/windows/ttz.rc)
  endif()
  if(NOT MSVC)
    # -O2, no source / build paths in the binary (__FILE__ in asserts), symbols stripped, static C / C++ runtime
    target_compile_options(ttz PRIVATE -O2 -ffile-prefix-map=${CMAKE_SOURCE_DIR}=. -ffile-prefix-map=${CMAKE_BINARY_DIR}=.)
    target_compile_options(imgui PRIVATE -ffile-prefix-map=${CMAKE_SOURCE_DIR}=. -ffile-prefix-map=${CMAKE_BINARY_DIR}=.)
    target_compile_options(ttz_zstd PRIVATE -ffile-prefix-map=${CMAKE_SOURCE_DIR}=. -ffile-prefix-map=${CMAKE_BINARY_DIR}=.)
    if(APPLE)
      target_link_options(ttz PRIVATE -Wl,-dead_strip)
    else()
      target_link_options(ttz PRIVATE -s -static-libgcc -static-libstdc++)
      if(MINGW)
        target_link_options(ttz PRIVATE -static)
      endif()
    endif()
  endif()
  # the packer runs on the build machine: not when cross-compiling (tools/package_public.sh packs with a native build)
  if(NOT CMAKE_CROSSCOMPILING)
    add_executable(ttz_pack tools/ttz_pack.cpp)
    target_include_directories(ttz_pack PRIVATE src ${TTZ_GEN})
    file(GLOB TTZ_ZSTDC_SOURCES ${zstd_SOURCE_DIR}/lib/common/*.c ${zstd_SOURCE_DIR}/lib/compress/*.c)
    add_library(ttz_zstd_compress STATIC ${TTZ_ZSTDC_SOURCES})   # the packer only (the game decompresses)
    target_include_directories(ttz_zstd_compress PUBLIC ${zstd_SOURCE_DIR}/lib)
    target_compile_definitions(ttz_zstd_compress PRIVATE ZSTD_DISABLE_ASM=1 ZSTD_LEGACY_SUPPORT=0 ZSTD_MULTITHREAD=0)
    target_link_libraries(ttz_pack PRIVATE ttz_zstd_compress)
    add_custom_target(ttz_datapak ALL
      COMMAND ttz_pack $<TARGET_FILE_DIR:ttz>/data.pak ${CMAKE_SOURCE_DIR}
      DEPENDS ttz_pack
      COMMENT "Sealing data.pak")
  endif()
endif()

# Runtime data next to the executable (pre-compiled shaders, assets, config). A separate always-run
# target, so shader or asset changes reach the build directory even when no C++ changed.
if(NOT TTZ_PUBLIC_BUILD)   # dev: loose runtime data next to the executable; public builds ship data.pak only
add_custom_target(ttz_runtime_data ALL
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/shaders/compiled $<TARGET_FILE_DIR:ttz>/shaders
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets $<TARGET_FILE_DIR:ttz>/assets
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/config $<TARGET_FILE_DIR:ttz>/config
  COMMENT "Syncing runtime data")
add_dependencies(ttz_runtime_data ttz)
endif()

# Optional: regenerate shaders from GLSL when the tools are available.
find_program(TTZ_GLSLANG glslangValidator)
find_program(TTZ_SHADERCROSS shadercross)
find_package(Python3 COMPONENTS Interpreter)
if(TTZ_GLSLANG AND TTZ_SHADERCROSS AND Python3_FOUND)
  add_custom_target(shaders
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/compile_shaders.py
            --glslang ${TTZ_GLSLANG} --shadercross ${TTZ_SHADERCROSS}
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    COMMENT "Compiling GLSL -> SPIR-V / MSL / JSON")
endif()

# Headless simulation self-test (no window, no renderer). Dev builds only.
if(NOT TTZ_PUBLIC_BUILD)
add_executable(ttz_selftest
  src/core/Vfs.cpp
  src/app/SelfTestMain.cpp
  src/app/SelfTest.cpp
  src/gpu/GpuContext.cpp
  src/render/CharacterRenderer.cpp
  src/sim/CrowdSim.cpp
  src/sim/Sandbox.cpp
  src/sim/SimParams.cpp
  src/city/CityAsset.cpp
  src/city/CityAssetFormat.cpp
  src/city/CityWorld.cpp
  src/city/CityAmbient.cpp
  src/city/CityVehicles.cpp
  src/game/HordeBridge.cpp
  src/game/HordeBridgeTest.cpp
  src/game/HordeVertical.cpp
  src/game/HordeVerticalTest.cpp
  ${TTZ_GAME_CORE})
target_include_directories(ttz_selftest PRIVATE src)
target_link_libraries(ttz_selftest PRIVATE SDL3::SDL3 ttz_zstd)
target_compile_definitions(ttz_selftest PRIVATE TTZ_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

enable_testing()
add_test(NAME selftest COMMAND ttz_selftest)
endif()
