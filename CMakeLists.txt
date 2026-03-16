cmake_minimum_required(VERSION 3.16)

project(SDLPopMod C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(SDLPOPMOD_BUILD_TESTS "Build SDLPopMod unit tests" ON)
option(SDLPOPMOD_BUILD_HOOK_PREVIEW "Build the SDLPoP hook preview shared library" ON)

find_package(PkgConfig REQUIRED)
find_package(CURL REQUIRED)
find_package(SQLite3 REQUIRED)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
pkg_check_modules(SDL2_IMAGE REQUIRED IMPORTED_TARGET SDL2_image)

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
        SQLite::SQLite3
)

if(UNIX)
    target_link_libraries(sdlpopmod_core PUBLIC m)
endif()

add_executable(sdlpopmod
    src/launcher.c
    src/ui.c
)

target_link_libraries(sdlpopmod PRIVATE
    sdlpopmod_core
    PkgConfig::SDL2
    PkgConfig::SDL2_IMAGE
)

target_compile_definitions(sdlpopmod PRIVATE SDLPOPMOD_STANDALONE=1)

if(SDLPOPMOD_BUILD_HOOK_PREVIEW)
    add_library(sdlpopmod_hook_preview SHARED
        src/sdlpopmod_hook.c
        src/ui.c
    )

    target_link_libraries(sdlpopmod_hook_preview PRIVATE
        sdlpopmod_core
        PkgConfig::SDL2
        PkgConfig::SDL2_IMAGE
    )

    if(UNIX AND NOT APPLE)
        target_link_libraries(sdlpopmod_hook_preview PRIVATE dl)
    endif()

    target_compile_definitions(sdlpopmod_hook_preview PRIVATE SDLPOPMOD_ENABLED=1)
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
