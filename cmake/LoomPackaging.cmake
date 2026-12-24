include(GNUInstallDirs)

install(TARGETS loompixel
    BUNDLE DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

if(WIN32 OR APPLE)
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
else()
    install(FILES packaging/linux/loompixel.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES packaging/linux/loompixel-mime.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/mime/packages)
    install(FILES assets/app/loompixel.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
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
else()
    set(CPACK_GENERATOR DEB RPM)
    set(CPACK_PACKAGE_CONTACT "LoomPixel")
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
    set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
    set(CPACK_DEBIAN_PACKAGE_SECTION graphics)
    set(CPACK_RPM_PACKAGE_LICENSE "Proprietary")
endif()
include(CPack)
