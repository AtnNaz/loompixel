loom_add_module(color_operations
    SOURCES
        color_operations/ColorCounting.cpp color_operations/ColorCounting.h
        color_operations/ColorOperations.cpp color_operations/ColorOperations.h
        color_operations/ColorReduction.cpp color_operations/ColorReduction.h
        color_operations/ColorTable.h
        color_operations/PixelRemap.cpp color_operations/PixelRemap.h
    DEPENDS loom::operations loom::rendering)
