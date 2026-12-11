cmake_minimum_required(VERSION 3.15)
set(version_inputs VERSION scripts/generate-version.ps1 src/resource.manifest.in)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${version_inputs})
set(version_dir "${CMAKE_CURRENT_BINARY_DIR}/version")
execute_process(
    COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass
        -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/generate-version.ps1" -OutputDirectory "${version_dir}"
    RESULT_VARIABLE version_result
)
if(NOT version_result STREQUAL "0")
    message(FATAL_ERROR "Could not generate LiteProcManager version information")
endif()
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" app_version)
string(STRIP "${app_version}" app_version)
project(LiteProcManager VERSION "${app_version}" LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/utf-8 /EHsc /W4 /sdl /guard:cf)
    add_link_options(/GUARD:CF /CETCOMPAT)
endif()

add_definitions(-DUNICODE -D_UNICODE -DNOMINMAX)

# Include directories available for subdirectories
include_directories(include "${version_dir}")

# Subdirectories for application source and unit tests
add_subdirectory(src)

enable_testing()
add_subdirectory(tests)
