cmake_minimum_required(VERSION 3.22)

cmake_policy(SET CMP0091 NEW)

project(Whispers
    VERSION 0.1.0
    LANGUAGES C
)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" CACHE STRING "" FORCE)
endif()

option(WHISPERS_FETCH_RAYLIB "Fetch the pinned raylib version for release builds" OFF)

if(NOT WHISPERS_FETCH_RAYLIB)
    find_package(raylib QUIET)
endif()

if(WHISPERS_FETCH_RAYLIB OR NOT raylib_FOUND)
    include(FetchContent)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(raylib
        GIT_REPOSITORY https://github.com/raysan5/raylib.git
        GIT_TAG 6.2
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(raylib)
endif()

add_executable(whispers
    src/main.c
    src/player/player.c
    src/world/world.c
    src/render/blur.c
    src/render/ascension.c
    src/ui/dialogue.c
    src/weapon/weapon.c
    src/enemy/enemy.c
)

target_include_directories(whispers
    PRIVATE
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(whispers
    PRIVATE
        raylib
)

add_custom_command(TARGET whispers POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${PROJECT_SOURCE_DIR}/assets"
            "$<TARGET_FILE_DIR:whispers>/assets"
    COMMENT "Copying game assets next to the executable"
)

install(TARGETS whispers
    RUNTIME DESTINATION bin
)
install(DIRECTORY assets DESTINATION bin)
install(FILES README.md LICENSE DESTINATION share/doc/Whispers)
if(WHISPERS_FETCH_RAYLIB)
    install(FILES "${raylib_SOURCE_DIR}/LICENSE"
            DESTINATION share/licenses/raylib)
endif()

if(UNIX AND NOT APPLE)
    target_link_libraries(whispers
        PRIVATE
            m
    )
endif()
