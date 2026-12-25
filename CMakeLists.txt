cmake_minimum_required(VERSION 3.20)
project(SpaceHarrierRecomp LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(SH_BUILD_DESKTOP "Build Windows SDL2 desktop harness" ON)
option(SH_BUILD_TESTS "Build unit and differential tests" ON)
option(SH_BUILD_RECOMPILER "Build static 68k recompiler CLI" ON)
option(SH_USE_RECOMPILED "Compile generated 68k recompiled C++ files if present" OFF)

if(MSVC)
    add_compile_options(/W3 /utf-8 /permissive-)
else()
    add_compile_options(-Wall -Wextra -Wno-unused-parameter -Wno-unused-label)
endif()

find_package(ZLIB REQUIRED)

# Phase 1: Portable ROM loader & validator
add_library(sh_rom STATIC
    src/rom/zip_reader.cpp
    src/rom/rom_set.cpp
)
target_include_directories(sh_rom PUBLIC src)
target_link_libraries(sh_rom PUBLIC ZLIB::ZLIB)

# Phase 2 targets (added when sources exist)
if(EXISTS "${CMAKE_SOURCE_DIR}/src/m68k/m68k_decoder.cpp")
    add_library(sh_m68k STATIC
        src/m68k/m68k_decoder.cpp
        src/m68k/m68k_interpreter.cpp
    )
    target_include_directories(sh_m68k PUBLIC src)
endif()

set(SH_HAS_RECOMPILED FALSE)
if(SH_USE_RECOMPILED AND
   EXISTS "${CMAKE_SOURCE_DIR}/generated/main68k_recomp.cpp" AND
   EXISTS "${CMAKE_SOURCE_DIR}/generated/sub68k_recomp.cpp")
    add_library(sh_recomp_gen STATIC
        generated/main68k_recomp.cpp
        generated/sub68k_recomp.cpp
    )
    target_include_directories(sh_recomp_gen PUBLIC src generated)
    target_link_libraries(sh_recomp_gen PUBLIC sh_m68k)
    target_compile_definitions(sh_recomp_gen PUBLIC SH_HAS_RECOMPILED=1)
    # Generated C++ can be large; disable overly slow warnings
    if(NOT MSVC)
        target_compile_options(sh_recomp_gen PRIVATE -Wno-unused-variable -Wno-unused-but-set-variable -O2)
    endif()
    set(SH_HAS_RECOMPILED TRUE)
endif()

if(SH_BUILD_RECOMPILER AND EXISTS "${CMAKE_SOURCE_DIR}/src/recompiler/main.cpp")
    add_executable(sh_recomp
        src/recompiler/cfg_analyzer.cpp
        src/recompiler/cpp_emitter.cpp
        src/recompiler/main.cpp
    )
    target_link_libraries(sh_recomp PRIVATE sh_rom sh_m68k)
endif()

if(EXISTS "${CMAKE_SOURCE_DIR}/src/recompiler/disasm_cli.cpp")
    add_executable(sh_disasm
        src/recompiler/disasm_cli.cpp
    )
    target_link_libraries(sh_disasm PRIVATE sh_rom sh_m68k)
endif()

# Phase 3: Hardware runtime + Audio + Video
if(EXISTS "${CMAKE_SOURCE_DIR}/src/hardware/machine.cpp")
    set(SH_HW_SOURCES
        src/hardware/memory_map.cpp
        src/hardware/mcu_8751_hle.cpp
        src/hardware/machine.cpp
        src/hardware/video/palette.cpp
        src/hardware/video/tilemap.cpp
        src/hardware/video/road.cpp
        src/hardware/video/sprites.cpp
        src/hardware/video/video_renderer.cpp
        src/hardware/audio/z80_core.cpp
        src/hardware/audio/segapcm.cpp
        src/hardware/audio/ym2203_wrap.cpp
        third_party/ymfm/ymfm_opn.cpp
        third_party/ymfm/ymfm_ssg.cpp
        third_party/ymfm/ymfm_adpcm.cpp
    )
    add_library(sh_hardware STATIC ${SH_HW_SOURCES})
    target_include_directories(sh_hardware PUBLIC src third_party/ymfm)
    target_link_libraries(sh_hardware PUBLIC sh_rom sh_m68k)
    if(SH_HAS_RECOMPILED)
        target_link_libraries(sh_hardware PUBLIC sh_recomp_gen)
        target_compile_definitions(sh_hardware PUBLIC SH_HAS_RECOMPILED=1)
    endif()
endif()

# Desktop SDL2 harness
if(SH_BUILD_DESKTOP AND TARGET sh_hardware AND EXISTS "${CMAKE_SOURCE_DIR}/src/desktop/main.cpp")
    find_package(SDL2 QUIET)
    if(NOT SDL2_FOUND AND EXISTS "C:/msys64/mingw64/include/SDL2/SDL.h")
        set(SDL2_INCLUDE_DIRS "C:/msys64/mingw64/include/SDL2")
        set(SDL2_LIBRARIES "C:/msys64/mingw64/lib/libSDL2.dll.a")
        set(SDL2_FOUND TRUE)
    endif()
    if(SDL2_FOUND)
        add_executable(sh_desktop src/desktop/main.cpp)
        target_link_libraries(sh_desktop PRIVATE sh_hardware)
        if(TARGET SDL2::SDL2)
            target_link_libraries(sh_desktop PRIVATE SDL2::SDL2)
        else()
            target_include_directories(sh_desktop PRIVATE ${SDL2_INCLUDE_DIRS})
            target_link_libraries(sh_desktop PRIVATE ${SDL2_LIBRARIES})
        endif()
        if(WIN32 AND EXISTS "C:/msys64/mingw64/bin/SDL2.dll")
            add_custom_command(TARGET sh_desktop POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "C:/msys64/mingw64/bin/SDL2.dll" "$<TARGET_FILE_DIR:sh_desktop>"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "C:/msys64/mingw64/bin/zlib1.dll" "$<TARGET_FILE_DIR:sh_desktop>"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "C:/msys64/mingw64/bin/libgcc_s_seh-1.dll" "$<TARGET_FILE_DIR:sh_desktop>"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "C:/msys64/mingw64/bin/libstdc++-6.dll" "$<TARGET_FILE_DIR:sh_desktop>"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "C:/msys64/mingw64/bin/libwinpthread-1.dll" "$<TARGET_FILE_DIR:sh_desktop>"
            )
        endif()

        # Full Windows PC Port (Flightstick, CRT GL3.3, Mixer, Custom BGM via Media Foundation, Pause Menu)
        if(WIN32 AND EXISTS "${CMAKE_SOURCE_DIR}/src/pc/main.cpp")
            add_executable(sh_pc
                src/pc/pc_config.cpp
                src/pc/pc_bgm_player.cpp
                src/pc/pc_input.cpp
                src/pc/pc_renderer.cpp
                src/pc/pc_menu.cpp
                src/pc/main.cpp
            )
            target_link_libraries(sh_pc PRIVATE sh_hardware opengl32 comdlg32 mfplat mfreadwrite mfuuid ole32)
            if(TARGET SDL2::SDL2)
                target_link_libraries(sh_pc PRIVATE SDL2::SDL2)
            else()
                target_include_directories(sh_pc PRIVATE ${SDL2_INCLUDE_DIRS})
                target_link_libraries(sh_pc PRIVATE ${SDL2_LIBRARIES})
            endif()
            if(EXISTS "C:/msys64/mingw64/bin/SDL2.dll")
                add_custom_command(TARGET sh_pc POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "C:/msys64/mingw64/bin/SDL2.dll" "$<TARGET_FILE_DIR:sh_pc>"
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "C:/msys64/mingw64/bin/zlib1.dll" "$<TARGET_FILE_DIR:sh_pc>"
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "C:/msys64/mingw64/bin/libgcc_s_seh-1.dll" "$<TARGET_FILE_DIR:sh_pc>"
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "C:/msys64/mingw64/bin/libstdc++-6.dll" "$<TARGET_FILE_DIR:sh_pc>"
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "C:/msys64/mingw64/bin/libwinpthread-1.dll" "$<TARGET_FILE_DIR:sh_pc>"
                )
            endif()
        endif()
    endif()
endif()

# Tests
if(SH_BUILD_TESTS)
    enable_testing()
    set(SH_TEST_SOURCES tests/test_rom_loader.cpp)
    if(EXISTS "${CMAKE_SOURCE_DIR}/tests/test_m68k.cpp")
        list(APPEND SH_TEST_SOURCES tests/test_m68k.cpp)
    endif()
    add_executable(sh_tests ${SH_TEST_SOURCES})
    target_link_libraries(sh_tests PRIVATE sh_rom)
    if(TARGET sh_m68k)
        target_link_libraries(sh_tests PRIVATE sh_m68k)
        target_compile_definitions(sh_tests PRIVATE SH_TEST_M68K=1)
    endif()
    if(TARGET sh_hardware)
        target_link_libraries(sh_tests PRIVATE sh_hardware)
        target_compile_definitions(sh_tests PRIVATE SH_TEST_HARDWARE=1)
    endif()
    if(SH_HAS_RECOMPILED)
        target_link_libraries(sh_tests PRIVATE sh_recomp_gen)
        target_compile_definitions(sh_tests PRIVATE SH_HAS_RECOMPILED=1)
    endif()
    add_test(NAME sh_tests COMMAND sh_tests)
endif()
