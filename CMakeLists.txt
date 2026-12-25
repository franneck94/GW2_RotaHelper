cmake_minimum_required(VERSION 3.20)

project(GW2RotaHelper_Addon)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED OFF)
set(CMAKE_CXX_EXTENSIONS ON)

include(FetchContent)
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.80
)
FetchContent_MakeAvailable(imgui)

FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(nlohmann_json)

FetchContent_Declare(
    miniz_source
    GIT_REPOSITORY https://github.com/richgel999/miniz.git
    GIT_TAG 3.1.1
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR cmake/unused
)
FetchContent_MakeAvailable(miniz_source)

add_library(miniz STATIC
    "${miniz_source_SOURCE_DIR}/miniz.c"
    "${miniz_source_SOURCE_DIR}/miniz_zip.c"
    "${miniz_source_SOURCE_DIR}/miniz_tinfl.c"
    "${miniz_source_SOURCE_DIR}/miniz_tdef.c"
)
include(GenerateExportHeader)
generate_export_header(miniz)
target_include_directories(miniz PUBLIC
    "${miniz_source_SOURCE_DIR}"
    "${CMAKE_CURRENT_BINARY_DIR}"
)
target_compile_definitions(miniz PRIVATE MINIZ_NO_ARCHIVE_WRITING_APIS)

add_library(third_party_libs STATIC)
target_include_directories(third_party_libs PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)
file(GLOB IMGUI_SOURCES
    ${imgui_SOURCE_DIR}/*.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
)
target_sources(third_party_libs PRIVATE ${IMGUI_SOURCES})

add_library(nexus INTERFACE
    "nexus/Nexus.h"
)
add_library(mumble INTERFACE
    "mumble/Mumble.h"
)
add_library(rtapi INTERFACE
    "rtapi/RTAPI.hpp"
)
add_library(arcdps INTERFACE
    "arcdps/ArcDPS.h"
)

target_link_libraries(third_party_libs PRIVATE
    d3d11
    d3dcompiler
    comdlg32
    nexus
    mumble
    rtapi
    arcdps
    nlohmann_json::nlohmann_json
    miniz
)
target_include_directories(third_party_libs PUBLIC
    "."
)

add_library(first_party_libs STATIC
    "src/Shared.cpp"
    "src/Settings.cpp"
    "src/Render.cpp"
    "src/LogData.cpp"
    "src/LogImport.cpp"
    "src/ArcEvents.cpp"
    "src/RtapiEvents.cpp"
    "src/Textures.cpp"
    "src/Rotation.cpp"
    "src/FileUtils.cpp"
    "src/TypesUtils.cpp"
    "src/MumbleUtils.cpp"
    "src/SkillData.cpp"
    "src/Builds.cpp"
    "src/KeyboardCapture.cpp"
    "src/RenderUtils.cpp"
    "src/OptionsRender.cpp"
    "src/RotationRender.cpp"
)
target_include_directories(first_party_libs PUBLIC
    "src"
    "resources"
)
target_link_libraries(first_party_libs PRIVATE
    third_party_libs
)

# Private submodule, only debug builds use it and everything else works without it.
# GW2ROTA_WITH_GW2_RE is only defined if it is there, all code that needs it is inside an #ifdef.
option(GW2ROTA_USE_GW2_RE "Use the private GW2_RE submodule if it is there" ON)
option(GW2ROTA_BUILD_TESTS "Build the skill cast tests, needs GW2_RE" OFF)
if(NOT GW2ROTA_USE_GW2_RE)
    message(STATUS "GW2_RE is turned off, debug builds have no skill cast tracking")
elseif(EXISTS "${CMAKE_SOURCE_DIR}/GW2_RE/CMakeLists.txt" AND EXISTS "${CMAKE_SOURCE_DIR}/GW2_RE/scanner/CMakeLists.txt")
    message(STATUS "GW2_RE found, debug builds have the skill cast tracking")
    add_subdirectory(GW2_RE)
    target_sources(first_party_libs PRIVATE
        "src/CombatLogCastTracker.cpp"
        "src/SkillCasts.cpp"
    )
    target_compile_definitions(first_party_libs PUBLIC
        $<$<CONFIG:Debug>:GW2ROTA_WITH_GW2_RE>
    )
    target_link_libraries(first_party_libs PRIVATE
        $<$<CONFIG:Debug>:gw2_re>
    )
    if(GW2ROTA_BUILD_TESTS)
        enable_testing()
        add_executable(skill_cast_tests "tests/cast_test.cpp" "src/CombatLogCastTracker.cpp")
        target_include_directories(skill_cast_tests PRIVATE "src")
        target_compile_definitions(skill_cast_tests PRIVATE GW2ROTA_WITH_GW2_RE)
        target_link_libraries(skill_cast_tests PRIVATE gw2_re)
        add_test(NAME skill_cast_tests COMMAND skill_cast_tests)
    endif()
else()
    message(STATUS "GW2_RE not found or incomplete, debug builds have no skill cast tracking. With access to it, run: git submodule update --init --recursive --checkout GW2_RE")
endif()

add_library(GW2RotaHelper SHARED
    "src/entry.cpp"
)
target_link_libraries(GW2RotaHelper PRIVATE
    third_party_libs
    first_party_libs
)
set_target_properties(GW2RotaHelper PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_SOURCE_DIR}/bin/debug"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_SOURCE_DIR}/bin/release"
)

set(LOWER_VERSION "4.4.0.0")

add_custom_command(TARGET GW2RotaHelper POST_BUILD
    COMMAND python "${CMAKE_SOURCE_DIR}/scripts/create_version_file.py" "--lower_version=${LOWER_VERSION}" "--header_path=${CMAKE_SOURCE_DIR}/src/Version.h"
    COMMENT "Creating version file"
)
add_custom_command(TARGET GW2RotaHelper POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/bin/$<CONFIG>"
        "D:/GW2/addons" || (exit 0)
    COMMENT "Copying dll."
)
add_custom_command(TARGET GW2RotaHelper POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/data"
        "D:/GW2/addons/GW2RotaHelper" || (exit 0)
    COMMENT "Copying data."
)
add_custom_command(TARGET GW2RotaHelper POST_BUILD
    COMMAND python "${CMAKE_SOURCE_DIR}/scripts/create_benchmark_excel.py"
    COMMENT "Creating Excel sheet"
)
