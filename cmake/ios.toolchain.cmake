# Bobcat (BOBCAT_1.0) — Minimal CMake iOS Cross-Compilation Toolchain
# Supports PLATFORM = OS64 (default), SIMULATORARM64, SIMULATOR64
# SPDX-License-Identifier: BSD-3-Clause

set(CMAKE_SYSTEM_NAME iOS)

if(NOT DEFINED PLATFORM OR "${PLATFORM}" STREQUAL "")
    set(PLATFORM "OS64")
endif()

if(NOT DEFINED DEPLOYMENT_TARGET OR "${DEPLOYMENT_TARGET}" STREQUAL "")
    set(DEPLOYMENT_TARGET "14.0")
endif()

if("${PLATFORM}" STREQUAL "OS64")
    set(_bobcat_ios_sdk "iphoneos")
    set(_bobcat_ios_arch "arm64")
    set(CMAKE_SYSTEM_PROCESSOR "arm64")
elseif("${PLATFORM}" STREQUAL "SIMULATORARM64")
    set(_bobcat_ios_sdk "iphonesimulator")
    set(_bobcat_ios_arch "arm64")
    set(CMAKE_SYSTEM_PROCESSOR "arm64")
elseif("${PLATFORM}" STREQUAL "SIMULATOR64")
    set(_bobcat_ios_sdk "iphonesimulator")
    set(_bobcat_ios_arch "x86_64")
    set(CMAKE_SYSTEM_PROCESSOR "x86_64")
else()
    message(FATAL_ERROR "Unsupported iOS PLATFORM='${PLATFORM}'. Expected OS64, SIMULATORARM64, or SIMULATOR64.")
endif()

set(CMAKE_OSX_ARCHITECTURES "${_bobcat_ios_arch}" CACHE STRING "Target iOS architecture" FORCE)
set(CMAKE_OSX_DEPLOYMENT_TARGET "${DEPLOYMENT_TARGET}" CACHE STRING "Minimum iOS deployment version" FORCE)

if(CMAKE_HOST_APPLE)
    execute_process(
        COMMAND xcrun --sdk "${_bobcat_ios_sdk}" --show-sdk-path
        OUTPUT_VARIABLE _bobcat_sdk_path
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE _bobcat_xcrun_rc
    )
    if(_bobcat_xcrun_rc EQUAL 0 AND EXISTS "${_bobcat_sdk_path}")
        set(CMAKE_OSX_SYSROOT "${_bobcat_sdk_path}" CACHE PATH "iOS SDK sysroot" FORCE)
    else()
        set(CMAKE_OSX_SYSROOT "${_bobcat_ios_sdk}" CACHE STRING "iOS SDK name" FORCE)
    endif()
else()
    set(CMAKE_OSX_SYSROOT "${_bobcat_ios_sdk}" CACHE STRING "iOS SDK name" FORCE)
endif()

list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES PLATFORM DEPLOYMENT_TARGET)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
