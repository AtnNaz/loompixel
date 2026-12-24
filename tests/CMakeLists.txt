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
add_executable(loom_unit_tests
    unit/ColorTest.cpp
    unit/CoreTest.cpp
    unit/DocumentTest.cpp
    unit/RenderingTest.cpp
    unit/TileGridTest.cpp
    unit/ToolTest.cpp)
target_link_libraries(loom_unit_tests PRIVATE
    loom_options loom::rendering loom::tools GTest::gtest GTest::gtest_main)
target_include_directories(loom_unit_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(loom_integration_tests
    integration/GpuRendererTest.cpp
    integration/ImageFileTest.cpp
    integration/main.cpp
    integration/ProjectFileTest.cpp)
target_link_libraries(loom_integration_tests PRIVATE
    loom_options loom::fileio loom::gpu Qt6::GuiPrivate GTest::gtest)
target_include_directories(loom_integration_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(loom_integration_tests PRIVATE
    LOOM_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")

if(LOOM_WITH_LIBTIFF AND TIFF_FOUND)
    target_sources(loom_integration_tests PRIVATE integration/TiffTest.cpp)
    target_link_libraries(loom_integration_tests PRIVATE TIFF::TIFF)
endif()

add_executable(loom_ui_tests integration/MainWindowTest.cpp)
set_target_properties(loom_ui_tests PROPERTIES AUTOMOC ON)
target_link_libraries(loom_ui_tests PRIVATE loom_options loom::ui Qt6::Test)

add_executable(loom_benchmark performance/Benchmark.cpp)
target_link_libraries(loom_benchmark PRIVATE loom_options loom::fileio loom::tools)
target_include_directories(loom_benchmark PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

if(WIN32)
    # Tests run from the build tree, so they need Qt's DLLs on the PATH.
    get_target_property(qt_core_location Qt6::Core LOCATION)
    cmake_path(GET qt_core_location PARENT_PATH qt_bin)
    set(qt_path "PATH=path_list_prepend:${qt_bin}")
endif()

gtest_discover_tests(loom_unit_tests)
add_test(NAME integration COMMAND loom_integration_tests)
add_test(NAME ui COMMAND loom_ui_tests)
set_tests_properties(integration ui PROPERTIES
    # On Windows, Qt Test writes to the debugger unless told there is a console.
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_ASSUME_STDERR_HAS_CONSOLE=1;QT_LOGGING_TO_CONSOLE=1"
    ENVIRONMENT_MODIFICATION "${qt_path}"
    TIMEOUT 300)
