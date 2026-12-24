cmake_minimum_required(VERSION 3.22)
project(sharrier_native LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Repo root relative to android/app/src/main/cpp
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE)

set(SH_SOURCES
    "${REPO_ROOT}/src/rom/zip_reader.cpp"
    "${REPO_ROOT}/src/rom/rom_set.cpp"
    "${REPO_ROOT}/src/m68k/m68k_decoder.cpp"
    "${REPO_ROOT}/src/m68k/m68k_interpreter.cpp"
    "${REPO_ROOT}/src/hardware/memory_map.cpp"
    "${REPO_ROOT}/src/hardware/mcu_8751_hle.cpp"
    "${REPO_ROOT}/src/hardware/machine.cpp"
    "${REPO_ROOT}/src/hardware/video/palette.cpp"
    "${REPO_ROOT}/src/hardware/video/tilemap.cpp"
    "${REPO_ROOT}/src/hardware/video/road.cpp"
    "${REPO_ROOT}/src/hardware/video/sprites.cpp"
    "${REPO_ROOT}/src/hardware/video/video_renderer.cpp"
    "${REPO_ROOT}/src/hardware/audio/z80_core.cpp"
    "${REPO_ROOT}/src/hardware/audio/segapcm.cpp"
    "${REPO_ROOT}/src/hardware/audio/ym2203_wrap.cpp"
    "${REPO_ROOT}/third_party/ymfm/ymfm_opn.cpp"
    "${REPO_ROOT}/third_party/ymfm/ymfm_ssg.cpp"
    "${REPO_ROOT}/third_party/ymfm/ymfm_adpcm.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/jni_bridge.cpp"
)

set(SH_INCLUDES
    "${REPO_ROOT}/src"
    "${REPO_ROOT}/third_party/ymfm"
)

set(SH_DEFS "")

# Automatically link generated static 68k recompiled C++ if present (BYOR build)
if(EXISTS "${REPO_ROOT}/generated/main68k_recomp.cpp" AND
   EXISTS "${REPO_ROOT}/generated/sub68k_recomp.cpp")
    list(APPEND SH_SOURCES
        "${REPO_ROOT}/generated/main68k_recomp.cpp"
        "${REPO_ROOT}/generated/sub68k_recomp.cpp"
    )
    list(APPEND SH_INCLUDES "${REPO_ROOT}/generated")
    list(APPEND SH_DEFS "SH_HAS_RECOMPILED=1")
    message(STATUS "SpaceHarrierRecomp: linking statically recompiled 68k C++ code")
else()
    message(STATUS "SpaceHarrierRecomp: generated/ not found, building with interpreter fallback")
endif()

add_library(sharrier_native SHARED ${SH_SOURCES})
target_include_directories(sharrier_native PRIVATE ${SH_INCLUDES})
target_compile_definitions(sharrier_native PRIVATE ${SH_DEFS})
target_compile_options(sharrier_native PRIVATE -O3 -Wno-unused-parameter -Wno-unused-label -Wno-unused-variable -Wno-unused-but-set-variable)

target_link_libraries(sharrier_native
    z
    GLESv3
    log
    android
)
