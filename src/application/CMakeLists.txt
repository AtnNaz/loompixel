qt_add_executable(loompixel WIN32 MACOSX_BUNDLE main.cpp)
target_link_libraries(loompixel PRIVATE loom_options loom::ui)
target_compile_definitions(loompixel PRIVATE LOOM_VERSION="${PROJECT_VERSION}" QT_NO_CAST_FROM_ASCII)
set_target_properties(loompixel PROPERTIES OUTPUT_NAME "LoomPixel")

if(WIN32)
    configure_file("${PROJECT_SOURCE_DIR}/packaging/windows/loompixel.rc.in"
        "${CMAKE_CURRENT_BINARY_DIR}/loompixel.rc" @ONLY)
    target_sources(loompixel PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/loompixel.rc")
    if(MSVC)
        # Lists where every function is, so that addresses in a crash report can be read.
        target_link_options(loompixel PRIVATE "/MAP:$<TARGET_FILE_DIR:loompixel>/LoomPixel.map")
        # The linker merges this with the manifest it generates.
        target_sources(loompixel PRIVATE "${PROJECT_SOURCE_DIR}/packaging/windows/loompixel.manifest")
    endif()
elseif(APPLE)
    # Without an explicit target the compiler targets the build machine.
    set(LOOM_MACOS_MINIMUM "${CMAKE_OSX_DEPLOYMENT_TARGET}")
    if(NOT LOOM_MACOS_MINIMUM)
        execute_process(COMMAND sw_vers -productVersion
            OUTPUT_VARIABLE LOOM_MACOS_MINIMUM OUTPUT_STRIP_TRAILING_WHITESPACE)
    endif()
    set(icon "${PROJECT_SOURCE_DIR}/packaging/macos/LoomPixel.icns")
    target_sources(loompixel PRIVATE "${icon}")
    set_source_files_properties("${icon}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(loompixel PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST "${PROJECT_SOURCE_DIR}/packaging/macos/Info.plist.in"
        # Spotlight skips folders with this ending. Otherwise every build
        # directory adds another LoomPixel to the list of apps.
        RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/app.noindex")
else()
    set_target_properties(loompixel PROPERTIES OUTPUT_NAME "loompixel")
endif()
