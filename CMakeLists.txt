cmake_minimum_required(VERSION 3.22)
project(Ngen VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(NGEN_BUILD_STUDIO "Build the desktop app" ON)
option(NGEN_BUILD_CLI "Build headless CLI tool" ON)
option(NGEN_BUILD_TESTS "Build the tests" ON)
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
    src/core/engine_step.cpp
    src/core/pipe_gas.cpp
    src/core/real_voice.cpp
    src/core/recordings.cpp
    src/core/turbo_sound.cpp
    src/core/car_sound.cpp
    src/core/topology.cpp
    src/core/engine_plan.cpp
    src/core/presets.cpp
    src/core/engine_body.cpp
    src/core/drivetrain.cpp
    src/core/cfd_dyno.cpp
    src/core/loops.cpp
    src/core/sound_pack.cpp
    src/core/c_api.cpp
)

if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64" AND NOT EMSCRIPTEN)
    list(APPEND NGEN_CORE_SOURCES src/core/pipe_gas_avx2.cpp)
endif()

if(EMSCRIPTEN)
    # A page has no use for the libraries, see ngen_web below.
elseif(NGEN_BUILD_SHARED_CORE)
    add_library(ngen_core SHARED ${NGEN_CORE_SOURCES})
    target_compile_definitions(ngen_core PRIVATE NGEN_CORE_EXPORTS INTERFACE NGEN_CORE_SHARED)
else()
    add_library(ngen_core STATIC ${NGEN_CORE_SOURCES})
endif()

set(NGEN_LIBRARIES)
if(NOT EMSCRIPTEN)
    add_library(ngen_core_static STATIC ${NGEN_CORE_SOURCES})
    set(NGEN_LIBRARIES ngen_core ngen_core_static)
endif()

foreach(tgt ${NGEN_LIBRARIES})
    target_include_directories(${tgt}
        PUBLIC
            ${CMAKE_CURRENT_SOURCE_DIR}/include
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    target_link_libraries(${tgt} PRIVATE nlohmann_json::nlohmann_json)
    target_compile_options(${tgt} PRIVATE -Wall -Wextra)
    # Only the C functions are for other programs.
    set_target_properties(${tgt} PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON POSITION_INDEPENDENT_CODE ON)
    if(WIN32)
        target_compile_definitions(${tgt} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_options(${tgt} PRIVATE -static -static-libgcc -static-libstdc++)
    else()
        find_package(Threads REQUIRED)
        target_link_libraries(${tgt} PRIVATE Threads::Threads m)
    endif()
endforeach()

if(WIN32 AND NGEN_BUILD_SHARED_CORE)
    # ngen_core.dll, without the lib in front.
    set_target_properties(ngen_core PROPERTIES PREFIX "")
endif()

if(EMSCRIPTEN)
    set(NGEN_CPU "-msimd128")
else()
    set(NGEN_CPU "-march=x86-64-v2")
endif()
set_source_files_properties(src/core/live_core.cpp PROPERTIES
    COMPILE_OPTIONS "-O3;${NGEN_CPU};-ffast-math;-fno-finite-math-only"
)
# The order of the sums is part of Gunkride's sound, so these never get -ffast-math, and nothing may be fused
# into one step either.
set(NGEN_EXACT -O3 -ffp-contract=off -fno-math-errno -fno-trapping-math)
set_source_files_properties(src/core/engine_step.cpp PROPERTIES COMPILE_OPTIONS "${NGEN_EXACT};${NGEN_CPU}")
set_source_files_properties(src/core/pipe_gas.cpp PROPERTIES COMPILE_OPTIONS "${NGEN_EXACT};${NGEN_CPU}")
if("src/core/pipe_gas_avx2.cpp" IN_LIST NGEN_CORE_SOURCES)
    # Eight cells at once instead of four, where the processor can.
    set_source_files_properties(src/core/pipe_gas.cpp PROPERTIES COMPILE_DEFINITIONS NGEN_AVX2)
    set(NGEN_WIDE "${NGEN_EXACT};${NGEN_CPU};-mavx2")
    if(WIN32)
        # GCC thinks that the stack is even enough for these on Windows, but it isn't.
        list(APPEND NGEN_WIDE -Wa,-muse-unaligned-vector-move)
    endif()
    set_source_files_properties(src/core/pipe_gas_avx2.cpp PROPERTIES COMPILE_OPTIONS "${NGEN_WIDE}")
endif()

if(EMSCRIPTEN)
    # For phones and other browsers. build_web.sh packs this and the page into one file.
    # The C functions stay out, because their dyno needs a thread.
    set(NGEN_WEB_SOURCES ${NGEN_CORE_SOURCES})
    list(REMOVE_ITEM NGEN_WEB_SOURCES src/core/c_api.cpp)
    add_executable(ngen_web src/web/bridge.cpp ${NGEN_WEB_SOURCES})
    target_include_directories(ngen_web PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(ngen_web PRIVATE nlohmann_json::nlohmann_json)
    target_compile_options(ngen_web PRIVATE -Wall -Wextra -fwasm-exceptions)
    target_link_options(ngen_web PRIVATE -fwasm-exceptions -sMODULARIZE=1 -sEXPORT_NAME=NgenCore
        -sSINGLE_FILE=1 -sSINGLE_FILE_BINARY_ENCODE=0 -sENVIRONMENT=web,worker,node -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1048576
        -sEXPORTED_RUNTIME_METHODS=ccall,cwrap,HEAPF32,HEAPU8 -sEXPORTED_FUNCTIONS=_malloc,_free --no-entry)
    return()
endif()

option(NGEN_BUILD_GODOT "Build the addon for Godot" OFF)
if(NGEN_BUILD_GODOT)
    # The oldest Godot that can load it. What is built for an old one also runs in all newer ones, and it is tested in 4.8.
    set(GODOTCPP_API_VERSION "4.3" CACHE STRING "" FORCE)
    set(GODOTCPP_TARGET "template_release" CACHE STRING "" FORCE)
    set(GODOTCPP_BUILD_PROFILE "${CMAKE_CURRENT_SOURCE_DIR}/src/godot/build_profile.json" CACHE PATH "" FORCE)
    FetchContent_Declare(
        godot_cpp
        GIT_REPOSITORY https://github.com/godotengine/godot-cpp.git
        GIT_TAG 7d69bf2
    )
    FetchContent_MakeAvailable(godot_cpp)
    add_library(ngen_godot SHARED src/godot/ngen_engine.cpp src/godot/ngen_plan.cpp src/godot/ngen_editor.cpp)
    target_include_directories(ngen_godot PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(ngen_godot PRIVATE ngen_core_static godot-cpp)
    set_target_properties(ngen_godot PROPERTIES PREFIX "" CXX_VISIBILITY_PRESET hidden)
    if(WIN32)
        target_link_options(ngen_godot PRIVATE -static -static-libgcc -static-libstdc++)
    else()
        # So that it runs on other Linuxes too.
        target_link_options(ngen_godot PRIVATE -static-libgcc -static-libstdc++)
    endif()
endif()

if(NGEN_BUILD_CLI)
    add_executable(ngen_cli src/cli/main.cpp)
    target_include_directories(ngen_cli PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(ngen_cli PRIVATE ngen_core_static nlohmann_json::nlohmann_json)
    if(WIN32)
        target_link_options(ngen_cli PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
endif()

if(NGEN_BUILD_TESTS)
    enable_testing()
    # Plain C against the shared library, like a game engine would use it.
    add_executable(ngen_c_api_test tests/c_api_test.c)
    target_link_libraries(ngen_c_api_test PRIVATE ngen_core)
    if(NOT WIN32)
        target_link_libraries(ngen_c_api_test PRIVATE Threads::Threads m)
    endif()
    add_test(NAME c_api COMMAND ngen_c_api_test)
    # The many cars of a big world.
    add_executable(ngen_nearby_test tests/nearby_test.cpp)
    target_link_libraries(ngen_nearby_test PRIVATE ngen_core)
    add_test(NAME nearby COMMAND ngen_nearby_test)
    add_executable(ngen_minimal_c_host examples/minimal_c_host.c)
    target_link_libraries(ngen_minimal_c_host PRIVATE ngen_core)
    add_test(NAME example COMMAND ngen_minimal_c_host subaru_impreza_wrx ${CMAKE_CURRENT_BINARY_DIR}/example.wav)
    if(NGEN_BUILD_CLI)
        add_test(NAME presets COMMAND ngen_cli --check)
        # Engines of one's own, from small to strange.
        add_test(NAME plan_twin COMMAND ngen_cli --plan [[{"shape":"v60","cylinders":2,"bore_mm":100,"stroke_mm":110,"redline_rpm":5500}]] --sound real --wav plan_twin.wav)
        add_test(NAME plan_v8 COMMAND ngen_cli --plan [[{"shape":"v90","cylinders":8,"bore_mm":101,"stroke_mm":88,"redline_rpm":6500}]] --wav plan_v8.wav)
        add_test(NAME plan_two_stroke COMMAND ngen_cli --plan [[{"strokes":2,"cylinders":2,"bore_mm":64,"stroke_mm":54,"redline_rpm":10000,"breathing":"trumpets"}]] --sound real --wav plan_two_stroke.wav)
        add_test(NAME plan_bus COMMAND ngen_cli --plan [[{"strokes":2,"fuel":"diesel","shape":"v60","cylinders":6,"bore_mm":108,"stroke_mm":127,"redline_rpm":2300,"breathing":"roots"}]] --wav plan_bus.wav)
        add_test(NAME plan_flat_turbo COMMAND ngen_cli --plan [[{"shape":"flat","cylinders":6,"breathing":"turbo","boost_bar":2,"uneven":1}]] --sound recorded --wav plan_flat.wav)
        add_test(NAME plan_twin_turbo COMMAND ngen_cli --plan [[{"cylinders":6,"breathing":"turbo","boost_bar":1.2,"turbo":"twin","valve":"none"}]] --sound recorded --turbo 0.6 --wav plan_twin_turbo.wav)
        add_test(NAME plan_wrong COMMAND ngen_cli --plan [[{"shape":]])
        set_tests_properties(plan_wrong PROPERTIES WILL_FAIL ON)
        add_test(NAME presets_real COMMAND ngen_cli --sound real --check)
        add_test(NAME presets_recorded COMMAND ngen_cli --sound recorded --check)
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(Python3_FOUND AND NOT WIN32)
            add_test(NAME loops COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/loops_test.py $<TARGET_FILE:ngen_cli>)
        endif()
        find_program(NGEN_NODE NAMES node nodejs)
        if(NGEN_NODE AND NOT WIN32)
            add_test(NAME web_rate COMMAND ${NGEN_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/web_rate_test.js)
        endif()
        # Gunkride's own scripts are not in the repository, so this only runs where they are.
        if(Python3_FOUND AND NOT WIN32 AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/reference/recipes.py)
            add_test(NAME recipe_parity COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/recipe_parity.py $<TARGET_FILE:ngen_cli> ${CMAKE_CURRENT_SOURCE_DIR}/reference)
        endif()
        # With -DNGEN_GUNKRIDE_DIR=<checkout> it also compares the cars with the game itself.
        if(Python3_FOUND AND NOT WIN32 AND NGEN_GUNKRIDE_DIR)
            add_test(NAME gunkride_parity COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/gunkride_parity.py $<TARGET_FILE:ngen_cli> ${NGEN_GUNKRIDE_DIR})
        endif()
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
        src/studio/engine_view.cpp
        src/studio/rotary_view.cpp
        src/studio/parts.cpp
        src/studio/downloads.cpp
        src/studio/explain.cpp
        src/studio/themes.cpp
        ${CMAKE_CURRENT_BINARY_DIR}/fonts.cpp
    )
    include(cmake/embed.cmake)
    embed(${CMAKE_CURRENT_BINARY_DIR}/fonts.cpp
        ngen_font_medium ${CMAKE_CURRENT_SOURCE_DIR}/src/studio/fonts/SairaCondensed-Medium.ttf
        ngen_font_bold ${CMAKE_CURRENT_SOURCE_DIR}/src/studio/fonts/SairaCondensed-Bold.ttf)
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
        target_link_libraries(ngen_studio PRIVATE opengl32 ole32 shell32 uuid)
        target_link_options(ngen_studio PRIVATE -static -static-libgcc -static-libstdc++)
    else()
        find_package(OpenGL REQUIRED)
        target_link_libraries(ngen_studio PRIVATE OpenGL::GL dl pthread m)
    endif()
endif()
