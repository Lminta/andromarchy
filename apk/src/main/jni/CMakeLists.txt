cmake_minimum_required(VERSION 3.18)
project(andromarchy_consumer C)

add_library(iso-owner SHARED ../../../native/iso-restore-owner.c)
target_link_options(iso-owner PRIVATE -nostdlib "-Wl,-z,max-page-size=16384")

set(ANDROMARCHY_CORE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/andromarchy_core)

add_library(andromarchy_consumer SHARED
    native_consumer.c
    native_audio.c
    camera_service.c
    ${ANDROMARCHY_CORE_DIR}/libdisplay_consumer/display_consumer.c
    ${ANDROMARCHY_CORE_DIR}/common/socket_utils.c
)

target_include_directories(andromarchy_consumer PRIVATE
    ${ANDROMARCHY_CORE_DIR}/libdisplay_consumer
    ${ANDROMARCHY_CORE_DIR}/common
)

target_compile_options(andromarchy_consumer PRIVATE -O3 -flto)
target_link_options(andromarchy_consumer PRIVATE -flto -fuse-ld=lld)

target_link_libraries(andromarchy_consumer
    android
    log
    dl
    aaudio
    camera2ndk
    mediandk
)

# Root helper for "connect with root" mode. Built as an executable but named
# lib*.so so the Android packager extracts it into the app's nativeLibraryDir
# with execute permission (requires useLegacyPackaging=true). Launched by the
# app via `su -c` to connect the daemon socket and pass the fd back.
add_executable(fdhelper
    fd_helper.c
    ${ANDROMARCHY_CORE_DIR}/common/socket_utils.c
)

target_include_directories(fdhelper PRIVATE
    ${ANDROMARCHY_CORE_DIR}/common
)

set_target_properties(fdhelper PROPERTIES
    PREFIX "lib"
    OUTPUT_NAME "fdhelper"
    SUFFIX ".so"
)

target_link_libraries(fdhelper log)

if(ANDROMARCHY_SURFACE_PROBE OR ANDROMARCHY_VIRGL_DESKTOP)
    add_library(andromarchy_gpu_probe SHARED ../../../../probes/android-egl.c)
    target_compile_definitions(andromarchy_gpu_probe PRIVATE ANDROMARCHY_SURFACE_PROBE)
    target_compile_options(andromarchy_gpu_probe PRIVATE -Wall -Wextra -Werror)
    target_include_directories(andromarchy_gpu_probe PRIVATE .)
    target_link_libraries(andromarchy_gpu_probe andromarchy_consumer android EGL GLESv3 log)
endif()
