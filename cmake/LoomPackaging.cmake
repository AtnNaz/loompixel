include(GNUInstallDirs)

install(TARGETS loompixel
    BUNDLE DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

# DEB and RPM bring their own Qt, because distributions ship older versions. It
# lives in /opt so that it cannot get in the way of the system's. The AppImage tool
# collects Qt itself and needs this off.
option(LOOM_LINUX_BUNDLE_QT "Install Qt next to the program on Linux" ON)

if(WIN32 OR APPLE OR LOOM_LINUX_BUNDLE_QT)
    # Runs windeployqt or macdeployqt at install time.
    set(deploy_options "")
    if(WIN32)
        # Direct3D and the CPU canvas make the 20 MB software OpenGL needless.
        set(deploy_options DEPLOY_TOOL_OPTIONS --no-opengl-sw)
    endif()
    qt_generate_deploy_app_script(
        TARGET loompixel
        OUTPUT_SCRIPT deploy_script
        NO_UNSUPPORTED_PLATFORM_ERROR
        NO_TRANSLATIONS
        ${deploy_options})
    install(SCRIPT ${deploy_script})
    if(APPLE)
        # Adding Qt breaks the signature that the linker made, and Qt 6.8 leaves it so.
        # macOS then calls a downloaded program damaged, and updates refuse it. This is
        # no signature of a known developer.
        install(CODE [[
            execute_process(COMMAND codesign --force --deep --sign - "${CMAKE_INSTALL_PREFIX}/LoomPixel.app"
                COMMAND_ERROR_IS_FATAL ANY)
            execute_process(COMMAND codesign --verify --deep --strict "${CMAKE_INSTALL_PREFIX}/LoomPixel.app"
                COMMAND_ERROR_IS_FATAL ANY)
        ]])
    endif()
endif()
if(UNIX AND NOT APPLE)
    set(share ${CMAKE_INSTALL_DATADIR})
    if(LOOM_LINUX_BUNDLE_QT)
        set(CPACK_PACKAGING_INSTALL_PREFIX "/opt/loompixel")
        set(share "/usr/share") # desktops look only there
        file(CREATE_LINK /opt/loompixel/bin/loompixel "${CMAKE_CURRENT_BINARY_DIR}/loompixel-link" SYMBOLIC)
        install(FILES "${CMAKE_CURRENT_BINARY_DIR}/loompixel-link" DESTINATION /usr/bin RENAME loompixel)
    endif()
    install(FILES packaging/linux/loompixel.desktop DESTINATION ${share}/applications)
    install(FILES packaging/linux/loompixel-mime.xml DESTINATION ${share}/mime/packages)
    install(FILES assets/app/loompixel.svg DESTINATION ${share}/icons/hicolor/scalable/apps)
endif()

if(WIN32 AND MSVC)
    # Put the Visual C++ runtime next to the executable.
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ${CMAKE_INSTALL_BINDIR})
    include(InstallRequiredSystemLibraries)
endif()

set(CPACK_PACKAGE_NAME "LoomPixel")
set(CPACK_PACKAGE_VENDOR "LoomPixel")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "LoomPixel")
set(CPACK_PACKAGE_EXECUTABLES "LoomPixel" "LoomPixel")
set(CPACK_RESOURCE_FILE_LICENSE "${PROJECT_SOURCE_DIR}/LICENSE.txt")
set(CPACK_VERBATIM_VARIABLES ON)

if(WIN32)
    set(CPACK_GENERATOR WIX)
    set(CPACK_WIX_VERSION 4) # WiX 4 and later use the "wix" command
    set(CPACK_SYSTEM_NAME "windows-x64")
    # Identifies the product across versions. Changing it breaks upgrades.
    set(CPACK_WIX_UPGRADE_GUID "6E2B0B5C-6E0F-4B52-9A0C-3C5B1C3D7F41")
    set(CPACK_WIX_PRODUCT_ICON "${PROJECT_SOURCE_DIR}/packaging/windows/loompixel.ico")
    set(CPACK_WIX_PATCH_FILE "${PROJECT_SOURCE_DIR}/packaging/windows/file-association.xml")
elseif(APPLE)
    set(CPACK_GENERATOR DragNDrop)
    set(CPACK_SYSTEM_NAME "macos-${CMAKE_SYSTEM_PROCESSOR}")
    set(CPACK_TOPLEVEL_TAG "${CPACK_SYSTEM_NAME}.noindex") # see src/application
else()
    set(CPACK_GENERATOR DEB RPM)
    set(CPACK_PACKAGE_CONTACT "LoomPixel")
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS_PRIVATE_DIRS "${QT6_INSTALL_PREFIX}/lib")
    # The bundled Qt must not be offered to, or asked from, other packages.
    set(CPACK_RPM_PACKAGE_AUTOPROV OFF)
    set(CPACK_RPM_SPEC_MORE_DEFINE "%global __requires_exclude ^libQt6|^libicu")
    set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
    set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
    set(CPACK_DEBIAN_PACKAGE_SECTION graphics)
    set(CPACK_RPM_PACKAGE_LICENSE "Proprietary")
endif()
include(CPack)
