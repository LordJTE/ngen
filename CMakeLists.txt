cmake_minimum_required(VERSION 3.22)
project(Ngen VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(NGEN_BUILD_STUDIO "Build standalone SDL2/ImGui studio app" ON)
option(NGEN_BUILD_CLI "Build headless CLI tool" ON)
option(NGEN_BUILD_SHARED_CORE "Build ngen_core as a shared library (.so/.dll)" ON)

include(FetchContent)

FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(nlohmann_json)

set(NGEN_CORE_SOURCES
    src/core/live_core.cpp
    src/core/topology.cpp
    src/core/drivetrain.cpp
    src/core/cfd_dyno.cpp
    src/core/c_api.cpp
)

if(NGEN_BUILD_SHARED_CORE)
    add_library(ngen_core SHARED ${NGEN_CORE_SOURCES})
    target_compile_definitions(ngen_core PRIVATE NGEN_CORE_EXPORTS)
else()
    add_library(ngen_core STATIC ${NGEN_CORE_SOURCES})
endif()

add_library(ngen_core_static STATIC ${NGEN_CORE_SOURCES})

foreach(tgt ngen_core ngen_core_static)
    target_include_directories(${tgt}
        PUBLIC
            ${CMAKE_CURRENT_SOURCE_DIR}/include
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    target_link_libraries(${tgt} PRIVATE nlohmann_json::nlohmann_json)
    if(WIN32)
        target_compile_definitions(${tgt} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_options(${tgt} PRIVATE -static -static-libgcc -static-libstdc++)
    else()
        find_package(Threads REQUIRED)
        target_link_libraries(${tgt} PRIVATE Threads::Threads m)
    endif()
endforeach()

set_source_files_properties(src/core/live_core.cpp PROPERTIES
    COMPILE_OPTIONS "-O3;-march=x86-64-v2;-ffast-math;-fno-finite-math-only"
)

if(NGEN_BUILD_CLI)
    add_executable(ngen_cli src/cli/main.cpp)
    target_include_directories(ngen_cli PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(ngen_cli PRIVATE ngen_core_static)
    if(WIN32)
        target_link_options(ngen_cli PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
endif()

if(NGEN_BUILD_STUDIO)
    if(NOT WIN32)
        find_package(SDL2 QUIET)
    endif()
    if(NOT SDL2_FOUND)
        set(SDL_SHARED OFF CACHE BOOL "" FORCE)
        set(SDL_STATIC ON CACHE BOOL "" FORCE)
        set(SDL_TEST OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(
            SDL2
            GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
            GIT_TAG release-2.30.11
            GIT_SHALLOW TRUE
        )
        FetchContent_MakeAvailable(SDL2)
    endif()

    FetchContent_Declare(
        imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG v1.91.8
        GIT_SHALLOW TRUE
    )
    FetchContent_Declare(
        implot
        GIT_REPOSITORY https://github.com/epezent/implot.git
        GIT_TAG v0.16
        GIT_SHALLOW TRUE
    )
    FetchContent_Declare(
        miniaudio
        GIT_REPOSITORY https://github.com/mackron/miniaudio.git
        GIT_TAG 0.11.21
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(imgui implot miniaudio)

    add_library(imgui_implot STATIC
        ${imgui_SOURCE_DIR}/imgui.cpp
        ${imgui_SOURCE_DIR}/imgui_draw.cpp
        ${imgui_SOURCE_DIR}/imgui_tables.cpp
        ${imgui_SOURCE_DIR}/imgui_widgets.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl2.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
        ${implot_SOURCE_DIR}/implot.cpp
        ${implot_SOURCE_DIR}/implot_items.cpp
    )
    target_include_directories(imgui_implot PUBLIC
        ${imgui_SOURCE_DIR}
        ${imgui_SOURCE_DIR}/backends
        ${implot_SOURCE_DIR}
    )
    if(TARGET SDL2::SDL2-static)
        target_link_libraries(imgui_implot PUBLIC SDL2::SDL2-static)
    else()
        target_link_libraries(imgui_implot PUBLIC SDL2::SDL2)
    endif()

    add_executable(ngen_studio
        src/audio/audio_worker.cpp
        src/studio/main.cpp
        src/studio/studio_app.cpp
        src/studio/cutaway_view.cpp
        src/studio/part_builder.cpp
        src/studio/dyno_plots.cpp
    )
    target_include_directories(ngen_studio PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${miniaudio_SOURCE_DIR}
    )
    target_link_libraries(ngen_studio PRIVATE
        ngen_core_static
        imgui_implot
        nlohmann_json::nlohmann_json
    )

    if(WIN32)
        if(TARGET SDL2::SDL2main)
            target_link_libraries(ngen_studio PRIVATE SDL2::SDL2main)
        endif()
        target_link_libraries(ngen_studio PRIVATE opengl32 ole32)
        target_link_options(ngen_studio PRIVATE -static -static-libgcc -static-libstdc++)
    else()
        find_package(OpenGL REQUIRED)
        target_link_libraries(ngen_studio PRIVATE OpenGL::GL dl pthread m)
    endif()
endif()
