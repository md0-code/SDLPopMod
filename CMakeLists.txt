cmake_minimum_required(VERSION 3.16)

project(SDLPopMod C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_FIND_PACKAGE_PREFER_CONFIG ON)

if(MSVC)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)
endif()

option(SDLPOPMOD_BUILD_TESTS "Build SDLPopMod unit tests" ON)
option(SDLPOPMOD_BUILD_SHARED "Build the standalone SDLPopMod shared library" ON)

find_package(CURL QUIET CONFIG)
if(NOT TARGET CURL::libcurl)
    find_package(CURL REQUIRED MODULE)
endif()

add_library(sdlpopmod_core
    src/util.c
    src/ini_manager.c
    src/scraper.c
    src/database.c
    src/downloader.c
    src/saves.c
)

set_target_properties(sdlpopmod_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_include_directories(sdlpopmod_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_definitions(sdlpopmod_core PUBLIC _POSIX_C_SOURCE=200809L)

target_link_libraries(sdlpopmod_core
    PUBLIC
        CURL::libcurl
)

if(UNIX)
    target_link_libraries(sdlpopmod_core PUBLIC m)
endif()

if(SDLPOPMOD_BUILD_SHARED)
    set(SDL2_TARGET "")
    set(SDL2_MAIN_TARGET "")

    find_package(SDL2 QUIET CONFIG)
    if(TARGET SDL2::SDL2)
        set(SDL2_TARGET SDL2::SDL2)
    elseif(TARGET SDL2::SDL2-static)
        set(SDL2_TARGET SDL2::SDL2-static)
    endif()
    if(TARGET SDL2::SDL2main)
        set(SDL2_MAIN_TARGET SDL2::SDL2main)
    endif()

    if(NOT SDL2_TARGET)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
        set(SDL2_TARGET PkgConfig::SDL2)
    endif()

    add_library(SDLPopMod SHARED
        src/hook_preview_stubs.c
        src/sdlpopmod_hook.c
        src/ui.c
    )

    target_link_libraries(SDLPopMod PRIVATE
        sdlpopmod_core
        ${SDL2_TARGET}
    )

    if(UNIX AND NOT APPLE)
        target_link_libraries(SDLPopMod PRIVATE dl)
    endif()

    target_compile_definitions(SDLPopMod PRIVATE SDLPOPMOD_ENABLED=1 SDLPOPMOD_HOOK_PREVIEW=1)
endif()

if(SDLPOPMOD_BUILD_TESTS)
    enable_testing()

    add_executable(test_phase1
        tests/test_phase1.c
    )

    target_link_libraries(test_phase1 PRIVATE sdlpopmod_core)

    target_compile_definitions(test_phase1 PRIVATE SDLPOPMOD_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

    add_test(NAME phase1_tests COMMAND test_phase1)
    set_tests_properties(phase1_tests PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
endif()
