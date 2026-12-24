# The mapping logic is a library of its own without Qt, so the build proves that
# it needs none. Files and the database use Qt.
loom_add_module(colorway_engine
    SOURCES
        colorways/ColorDifferenceLocal.h
        colorways/ColorIndexMap.cpp colorways/ColorIndexMap.h
        colorways/ColorVariations.cpp colorways/ColorVariations.h
        colorways/Colorway.cpp colorways/Colorway.h
        colorways/LibraryPalette.cpp colorways/LibraryPalette.h
    DEPENDS loom::operations loom::rendering)

loom_add_module(colorways QT
    SOURCES
        colorways/ColorwayExport.cpp colorways/ColorwayExport.h
        colorways/PaletteFile.cpp colorways/PaletteFile.h
        colorways/PaletteLibrary.cpp colorways/PaletteLibrary.h
    DEPENDS loom::colorway_engine loom::database loom::fileio Qt6::Core Qt6::Gui Qt6::Sql)
