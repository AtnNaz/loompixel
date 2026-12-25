cmake_minimum_required(VERSION 3.25)

project(LoomPixel
    VERSION 0.5.0
    DESCRIPTION "Textile, carpet, rug and Jacquard design CAD"
    LANGUAGES CXX)

option(LOOM_BUILD_TESTS "Build unit, integration and performance tests" ON)
option(LOOM_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(LOOM_ENABLE_ASAN "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(LOOM_ENABLE_TSAN "Enable ThreadSanitizer" OFF)
option(LOOM_WITH_LIBTIFF "Use libtiff for TIFF files when it is available" ON)

# The plugins are shared libraries that contain parts of the engine.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(LoomModule)

# 6.8 is the first release with both QRhiWidget and QStyleHints::setColorScheme().
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Concurrent Network PrintSupport ShaderTools Sql Svg)
# QRhi lives in the semi-public GuiPrivate module (a package of its own since
# Qt 6.10). LoomPixel ships the exact Qt it was built with, so that is safe.
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 6.8 QUIET OPTIONAL_COMPONENTS GuiPrivate)
qt_standard_project_setup()

find_package(Threads REQUIRED)
if(LOOM_WITH_LIBTIFF)
    find_package(TIFF)
endif()

# Only the modules used by src/image_processing; see vcpkg.json.
find_package(OpenCV 4 REQUIRED COMPONENTS core imgproc photo)

add_subdirectory(src)

if(LOOM_BUILD_TESTS)
    enable_testing()
    add_subdirectory(examples)
    add_subdirectory(tests)
endif()

include(LoomPackaging)
