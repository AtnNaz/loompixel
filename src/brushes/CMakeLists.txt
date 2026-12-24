loom_add_module(brushes
    SOURCES
        brushes/DrawingTools.cpp brushes/DrawingTools.h
        brushes/FloodFill.cpp brushes/FloodFill.h
        brushes/MotifBrush.cpp brushes/MotifBrush.h
        brushes/PatternBrush.cpp brushes/PatternBrush.h
        brushes/SoftBrush.cpp brushes/SoftBrush.h
        brushes/StrokeWalker.h
        brushes/SymmetryPencil.cpp brushes/SymmetryPencil.h
    DEPENDS loom::curves loom::tools loom::document loom::operations loom::rendering)
