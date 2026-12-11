set(TEST_SOURCES
    lite_proc_manager_test.cc
    performance_formatter_test.cc
    cpu_performance_collector_test.cc
    memory_network_collector_test.cc
    performance_graph_renderer_test.cc
    performance_data_service_test.cc
    performance_view_test.cc
    ../src/performance_view.cc
    ../src/theme_manager.cc
    ../src/language_manager.cc
    ../src/icon_helper.cc
    ../src/process_snapshot_service.cc
    ../src/process_item.cc
    ../src/process_column.cc
    ../src/process_export.cc
    ../src/service_item.cc
    ../src/service_enumeration_helper.cc
    ../src/service_manager_service.cc
    ../src/monitor_rule.cc
    ../src/monitor_service.cc
    ../src/performance_data_service.cc
    ../src/performance_formatter.cc
    ../src/performance_graph_renderer.cc
    ../src/cpu_performance_collector.cc
    ../src/memory_network_collector.cc
    ../src/toast_window.cc
    ../src/app_settings.cc
    ../third_party/jsoncpp/src/jsoncpp.cpp
    ../src/resource.rc
)

option(LPM_REQUIRE_TESTS
    "Fail configuration when the Visual Studio C++ test framework or vstest.console.exe is missing" OFF)

if(MSVC)
    # Collect candidate Visual Studio installation roots. The generator
    # instance is authoritative for Visual Studio generators; the developer
    # environment and the compiler location are fallbacks.
    set(_vs_roots)
    if(CMAKE_GENERATOR_INSTANCE)
        list(APPEND _vs_roots "${CMAKE_GENERATOR_INSTANCE}")
    endif()
    if(DEFINED ENV{VSINSTALLDIR})
        list(APPEND _vs_roots "$ENV{VSINSTALLDIR}")
    endif()
    if(DEFINED ENV{VCINSTALLDIR})
        get_filename_component(_env_vc_root "$ENV{VCINSTALLDIR}/.." ABSOLUTE)
        list(APPEND _vs_roots "${_env_vc_root}")
    endif()
    # Walk up from cl.exe to the "VC" directory; its parent is the install root.
    set(_walk "${CMAKE_CXX_COMPILER}")
    foreach(_step RANGE 10)
        get_filename_component(_walk "${_walk}" DIRECTORY)
        get_filename_component(_leaf "${_walk}" NAME)
        if(_leaf STREQUAL "VC")
            get_filename_component(_compiler_root "${_walk}/.." ABSOLUTE)
            list(APPEND _vs_roots "${_compiler_root}")
            break()
        endif()
    endforeach()
    list(REMOVE_DUPLICATES _vs_roots)

    set(_unittest_include_hints)
    set(_unittest_lib_hints)
    set(_vstest_hints)
    foreach(_root IN LISTS _vs_roots)
        list(APPEND _unittest_include_hints "${_root}/VC/Auxiliary/VS/UnitTest/include")
        list(APPEND _unittest_lib_hints "${_root}/VC/Auxiliary/VS/UnitTest/lib/x64")
        list(APPEND _vstest_hints
            "${_root}/Common7/IDE/CommonExtensions/Microsoft/TestWindow")
    endforeach()

    find_path(VS_UNITTEST_INCLUDE_DIR "CppUnitTest.h" HINTS ${_unittest_include_hints})
    find_library(VS_UNITTEST_LIBRARY
        NAMES Microsoft.VisualStudio.TestTools.CppUnitTestFramework
        HINTS ${_unittest_lib_hints})
    find_program(VSTEST_CONSOLE_EXE NAMES vstest.console.exe HINTS ${_vstest_hints})
endif()

if(NOT VS_UNITTEST_INCLUDE_DIR OR NOT VS_UNITTEST_LIBRARY)
    if(LPM_REQUIRE_TESTS)
        message(FATAL_ERROR "Visual Studio CppUnitTestFramework not found (searched: ${_vs_roots}).")
    endif()
    message(WARNING "Visual Studio CppUnitTestFramework not found; skipping LiteProcManagerTests target.")
    return()
endif()

if(LPM_REQUIRE_TESTS AND NOT VSTEST_CONSOLE_EXE)
    message(FATAL_ERROR "vstest.console.exe not found (searched: ${_vs_roots}).")
endif()

add_library(LiteProcManagerTests SHARED ${TEST_SOURCES})

target_include_directories(LiteProcManagerTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../include
    ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/jsoncpp/include
    ${VS_UNITTEST_INCLUDE_DIR}
)

target_link_libraries(LiteProcManagerTests PRIVATE
    ${VS_UNITTEST_LIBRARY}
    comctl32
    version
    advapi32
    user32
    gdi32
    shell32
    dwmapi
    iphlpapi
    powrprof
    ws2_32
    msimg32
)

if(VSTEST_CONSOLE_EXE)
    add_test(
        NAME LiteProcManagerTests
        COMMAND "${VSTEST_CONSOLE_EXE}" "$<TARGET_FILE:LiteProcManagerTests>" "--logger:Console;verbosity=minimal"
    )
else()
    message(WARNING "vstest.console.exe not found; CTest test entry will not be registered.")
endif()
