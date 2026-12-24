loom_add_module(selection
    SOURCES
        selection/ColorSelection.cpp selection/ColorSelection.h
        selection/Content.cpp selection/Content.h
        selection/Mask.cpp selection/Mask.h
        selection/MaskEffects.cpp
        selection/MaskTiles.cpp selection/MaskTiles.h
        selection/Selection.h
        selection/SelectionOperations.cpp
        selection/SelectionTools.cpp
    DEPENDS loom::document loom::operations loom::tools loom::rendering)
