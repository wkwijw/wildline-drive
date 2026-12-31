cmake_minimum_required(VERSION 3.22.1)

project(WildlandDrives LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(NATIVE_APP_GLUE
    "${CMAKE_ANDROID_NDK}/sources/android/native_app_glue"
)

add_library(
    native_app_glue
    STATIC
    "${NATIVE_APP_GLUE}/android_native_app_glue.c"
)

target_include_directories(
    native_app_glue
    PUBLIC
    "${NATIVE_APP_GLUE}"
)

add_library(
    wildland
    SHARED
    main.cpp
)

target_include_directories(
    wildland
    PRIVATE
    "${NATIVE_APP_GLUE}"
)

target_link_libraries(
    wildland
    native_app_glue
    android
    log
    EGL
    GLESv3
)