# Engine modules: plain C++20, no Qt.
loom_add_module(core
    SOURCES
        core/Geometry.h
        core/Logger.cpp core/Logger.h
        core/Parallel.cpp core/Parallel.h
        core/Result.h
        core/Units.h
    DEPENDS Threads::Threads)

loom_add_module(colors
    SOURCES
        colors/Color.cpp colors/Color.h
        colors/ColorQuantizer.cpp colors/ColorQuantizer.h
        colors/ColorScience.cpp colors/ColorScience.h
        colors/Palette.cpp colors/Palette.h
        colors/PaletteTools.cpp colors/PaletteTools.h
    DEPENDS loom::core)

loom_add_module(raster
    SOURCES raster/PixelImage.h raster/TileGrid.cpp raster/TileGrid.h
    DEPENDS loom::core loom::colors)

loom_add_module(rapport
    SOURCES rapport/Rapport.cpp rapport/Rapport.h
    DEPENDS loom::core)

loom_add_module(document
    SOURCES
        document/Document.cpp document/Document.h
        document/DocumentChange.h
        document/DocumentState.cpp document/DocumentState.h
        document/UndoStack.cpp document/UndoStack.h
    DEPENDS loom::core loom::colors loom::raster loom::rapport)

loom_add_module(operations
    SOURCES
        operations/Operation.cpp operations/Operation.h
        operations/Parameters.cpp operations/Parameters.h
    DEPENDS loom::document)

loom_add_module(tools
    SOURCES
        tools/BrushStamp.cpp tools/BrushStamp.h
        tools/Tool.cpp tools/Tool.h
    DEPENDS loom::document loom::operations)

loom_add_module(rendering
    SOURCES
        rendering/Compositor.cpp rendering/Compositor.h
        rendering/SmallPicture.cpp rendering/SmallPicture.h
        rendering/SelectionOutline.cpp rendering/SelectionOutline.h
        rendering/SoftwareRenderer.cpp rendering/SoftwareRenderer.h
        rendering/TilePyramid.cpp rendering/TilePyramid.h
        rendering/ViewStyle.h
        rendering/ViewTransform.cpp rendering/ViewTransform.h
        rendering/VisibleTiles.cpp rendering/VisibleTiles.h
    DEPENDS loom::document loom::operations)

# Qt modules.
loom_add_module(gpu QT
    SOURCES gpu/GpuCanvasRenderer.cpp gpu/GpuCanvasRenderer.h
    DEPENDS loom::rendering Qt6::Gui)
target_link_libraries(loom_gpu PRIVATE Qt6::GuiPrivate) # rhi/qrhi.h
qt_add_shaders(loom_gpu "loom_shaders"
    PREFIX "/loompixel/shaders"
    BASE "gpu/shaders"
    FILES
        gpu/shaders/canvas.vert
        gpu/shaders/checker.frag
        gpu/shaders/grid.frag
        gpu/shaders/tile.frag)

add_subdirectory(files)

loom_add_module(fileio QT
    SOURCES
        fileio/Crc32.h
        fileio/ImageFile.cpp fileio/ImageFile.h
        fileio/ProjectFile.cpp fileio/ProjectFile.h
        fileio/TiffCodec.cpp fileio/TiffCodec.h
    DEPENDS loom::document loom::files loom::rendering Qt6::Core Qt6::Gui)
if(LOOM_WITH_LIBTIFF AND TIFF_FOUND)
    target_link_libraries(loom_fileio PRIVATE TIFF::TIFF)
    target_compile_definitions(loom_fileio PRIVATE LOOM_HAVE_LIBTIFF)
endif()

loom_add_module(application QT
    SOURCES
        application/ApplicationLog.cpp application/ApplicationLog.h
        application/Background.h
        application/CrashLog.cpp application/CrashLog.h
        application/DocumentSession.cpp application/DocumentSession.h
        application/EditorState.cpp application/EditorState.h
        application/FileTasks.cpp application/FileTasks.h
        application/OperationRunner.cpp application/OperationRunner.h
        application/Recovery.cpp application/Recovery.h
        application/SingleInstance.cpp application/SingleInstance.h
        application/Updates.cpp application/Updates.h
    DEPENDS loom::fileio loom::operations loom::tools Qt6::Core Qt6::Gui Qt6::Concurrent Qt6::Network)
qt_add_resources(loom_application "loom_update"
    PREFIX "/loompixel"
    BASE "${PROJECT_SOURCE_DIR}/assets"
    FILES "${PROJECT_SOURCE_DIR}/assets/update/install-macos.sh" "${PROJECT_SOURCE_DIR}/assets/update/install-windows.ps1")

# Feature modules. Each directory that has a CMakeLists.txt adds the library
# loom_<directory>, and the user interface links all of them.
set(LOOM_FEATURE_MODULES
    layers selection transforms curves brushes pattern_fill
    color_operations image_processing colorways
    database motifs macros textile production reports simulation plugins)
set(feature_libraries "")
foreach(module IN LISTS LOOM_FEATURE_MODULES)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${module}/CMakeLists.txt")
        add_subdirectory(${module})
        list(APPEND feature_libraries loom::${module})
    endif()
endforeach()

file(GLOB LOOM_UI_FEATURES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/ui/features/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/ui/features/*.h")
loom_add_module(ui QT
    SOURCES
        ui/ActionRegistry.cpp ui/ActionRegistry.h
        ui/CanvasDialogs.cpp ui/CanvasDialogs.h
        ui/CanvasSurface.cpp ui/CanvasSurface.h
        ui/CanvasView.cpp ui/CanvasView.h
        ui/ColorPanel.cpp ui/ColorPanel.h
        ui/DesignPanel.cpp ui/DesignPanel.h
        ui/EngineText.h
        ui/GeneratedNames.cpp ui/GeneratedNames.h
        ui/HelpWindow.cpp ui/HelpWindow.h
        ui/ScreenFit.cpp ui/ScreenFit.h
        ui/FeatureHost.h
        ui/Icons.cpp ui/Icons.h
        ui/MainWindow.cpp ui/MainWindow.h
        ui/OperationDialog.cpp ui/OperationDialog.h
        ui/ParamForm.cpp ui/ParamForm.h
        ui/PreferencesDialog.cpp ui/PreferencesDialog.h
        ui/ShortcutDialog.cpp ui/ShortcutDialog.h
        ui/Theme.cpp ui/Theme.h
        ui/ToolPanel.cpp ui/ToolPanel.h
        ui/Translation.cpp ui/Translation.h
        ${LOOM_UI_FEATURES}
    DEPENDS ${feature_libraries} loom::application loom::gpu loom::rendering Qt6::Widgets Qt6::Svg)
target_link_libraries(loom_ui PRIVATE Qt6::GuiPrivate)
target_compile_definitions(loom_ui PRIVATE LOOM_VERSION="${PROJECT_VERSION}")
file(GLOB LOOM_ICONS RELATIVE "${PROJECT_SOURCE_DIR}/assets" CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/assets/icons/*.svg")
list(TRANSFORM LOOM_ICONS PREPEND "${PROJECT_SOURCE_DIR}/assets/")
qt_add_resources(loom_ui "loom_icons"
    PREFIX "/loompixel"
    BASE "${PROJECT_SOURCE_DIR}/assets"
    FILES ${LOOM_ICONS} "${PROJECT_SOURCE_DIR}/assets/app/loompixel.svg" "${PROJECT_SOURCE_DIR}/assets/i18n/tr.json"
        "${PROJECT_SOURCE_DIR}/assets/help/guide.en.md" "${PROJECT_SOURCE_DIR}/assets/help/guide.tr.md")

add_subdirectory(application)
