find_package(GTest QUIET)
if(NOT GTest_FOUND)
    include(FetchContent)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(googletest
        URL https://github.com/google/googletest/archive/refs/tags/v1.17.0.tar.gz
        URL_HASH SHA256=65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c)
    FetchContent_MakeAvailable(googletest)
endif()
find_package(Qt6 REQUIRED COMPONENTS Test)
include(GoogleTest)

# The engine tests link no Qt, which also proves the engine does not need it.
file(GLOB unit_sources CONFIGURE_DEPENDS unit/*.cpp)
add_executable(loom_unit_tests ${unit_sources})
target_link_libraries(loom_unit_tests PRIVATE
    loom_options loom::rendering loom::tools GTest::gtest GTest::gtest_main)
foreach(module IN ITEMS layers selection transforms curves brushes pattern_fill color_operations image_processing
        colorway_engine textile production simulation)
    if(TARGET loom_${module})
        target_link_libraries(loom_unit_tests PRIVATE loom::${module})
    endif()
endforeach()
target_include_directories(loom_unit_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

file(GLOB integration_sources CONFIGURE_DEPENDS integration/*.cpp)
if(NOT TIFF_FOUND)
    list(FILTER integration_sources EXCLUDE REGEX "TiffTest")
endif()
add_executable(loom_integration_tests ${integration_sources})
target_link_libraries(loom_integration_tests PRIVATE
    loom_options loom::application loom::fileio loom::gpu Qt6::GuiPrivate Qt6::Network GTest::gtest)
foreach(module IN ITEMS database motifs macros reports plugins color_operations image_processing colorways
        textile textile_files production simulation)
    if(TARGET loom_${module})
        target_link_libraries(loom_integration_tests PRIVATE loom::${module})
    endif()
endforeach()
target_include_directories(loom_integration_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(loom_integration_tests PRIVATE
    LOOM_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data"
    LOOM_EXAMPLE_PLUGINS="$<TARGET_FILE_DIR:example_scanlines>")
add_dependencies(loom_integration_tests example_scanlines)

# Crashes on purpose, for CrashLogTest.
add_executable(loom_crash_helper integration/helper/Crash.cpp)
target_link_libraries(loom_crash_helper PRIVATE loom_options loom::application)
add_dependencies(loom_integration_tests loom_crash_helper)
target_compile_definitions(loom_integration_tests PRIVATE LOOM_CRASH_HELPER="$<TARGET_FILE:loom_crash_helper>")

# Installs a package over a program, for scripts/test-update-macos.sh and
# scripts/test-windows-package.ps1.
add_executable(loom_update_helper integration/helper/Update.cpp)
target_link_libraries(loom_update_helper PRIVATE loom_options loom::application)

if(LOOM_WITH_LIBTIFF AND TIFF_FOUND)
    target_link_libraries(loom_integration_tests PRIVATE TIFF::TIFF)
endif()

# One Qt Test executable per ui/*Test.cpp, each with its own QTEST_MAIN. They
# link the whole user interface and thereby every Qt module of the engine.
file(GLOB ui_test_sources CONFIGURE_DEPENDS ui/*Test.cpp)
set(ui_tests "")
foreach(source IN LISTS ui_test_sources)
    cmake_path(GET source STEM name)
    set(target "loom_ui_${name}")
    add_executable(${target} ${source} ui/UiTest.h)
    set_target_properties(${target} PROPERTIES AUTOMOC ON)
    target_link_libraries(${target} PRIVATE loom_options loom::ui Qt6::Network Qt6::Test)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_definitions(${target} PRIVATE LOOM_VERSION="${PROJECT_VERSION}")
    add_test(NAME ui.${name} COMMAND ${target})
    list(APPEND ui_tests ui.${name})
endforeach()

add_executable(loom_benchmark performance/Benchmark.cpp)
target_link_libraries(loom_benchmark PRIVATE loom_options loom::fileio loom::tools)
target_include_directories(loom_benchmark PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(loom_textile_benchmark performance/TextileBenchmark.cpp)
target_link_libraries(loom_textile_benchmark PRIVATE loom_options loom::production loom::simulation loom::textile loom::color_operations)
add_executable(loom_simulation_benchmark performance/SimulationBenchmark.cpp)
target_link_libraries(loom_simulation_benchmark PRIVATE loom_options loom::simulation Qt6::Gui)

if(WIN32)
    # Tests run from the build tree, so they need Qt's DLLs on the PATH.
    get_target_property(qt_core_location Qt6::Core LOCATION)
    cmake_path(GET qt_core_location PARENT_PATH qt_bin)
    set(qt_path "PATH=path_list_prepend:${qt_bin}")
    # The offscreen platform does not look for the fonts of Windows itself, and
    # without any font texts have no size and disappear from reports.
    cmake_path(CONVERT "$ENV{WINDIR}/Fonts" TO_CMAKE_PATH_LIST windows_fonts)
    set(offscreen "QT_QPA_PLATFORM=offscreen;QT_QPA_FONTDIR=${windows_fonts}")
else()
    set(offscreen "QT_QPA_PLATFORM=offscreen")
endif()

gtest_discover_tests(loom_unit_tests)
# One program, split into parts that run at the same time.
foreach(part RANGE 3)
    add_test(NAME integration.${part} COMMAND loom_integration_tests)
    set_tests_properties(integration.${part} PROPERTIES
        ENVIRONMENT "${offscreen};GTEST_TOTAL_SHARDS=4;GTEST_SHARD_INDEX=${part}"
        ENVIRONMENT_MODIFICATION "${qt_path}"
        TIMEOUT 120)
endforeach()
if(WIN32)
    # Reports once more with the fonts and the PDF text of the real platform.
    add_test(NAME integration.native_reports COMMAND loom_integration_tests --gtest_filter=Report*)
    set_tests_properties(integration.native_reports PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=windows"
        ENVIRONMENT_MODIFICATION "${qt_path}"
        TIMEOUT 120)
endif()
set_tests_properties(${ui_tests} PROPERTIES
    # On Windows, Qt Test writes to the debugger unless told there is a console.
    ENVIRONMENT "${offscreen};QT_ASSUME_STDERR_HAS_CONSOLE=1;QT_LOGGING_TO_CONSOLE=1"
    ENVIRONMENT_MODIFICATION "${qt_path}"
    TIMEOUT 120)
# Two screens of different sharpness, between which windows are moved. The path is
# relative, as the colon of a drive would end the name.
set_tests_properties(ui.ScreensTest PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/data"
    ENVIRONMENT_MODIFICATION "${qt_path};QT_QPA_PLATFORM=set:offscreen:configfile=two-screens.json")
# What depends on positions once more at 125 %, the usual scale of laptops.
foreach(name IN ITEMS Drawing MainWindow Seams Selection Simulation Textile Transform)
    add_test(NAME ui.scaled.${name} COMMAND loom_ui_${name}Test)
    set_tests_properties(ui.scaled.${name} PROPERTIES
        ENVIRONMENT "${offscreen};QT_SCALE_FACTOR=1.25;QT_ASSUME_STDERR_HAS_CONSOLE=1;QT_LOGGING_TO_CONSOLE=1"
        ENVIRONMENT_MODIFICATION "${qt_path}"
        TIMEOUT 120)
endforeach()
