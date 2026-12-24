loom_add_module(curves
    SOURCES
        curves/CanvasMap.cpp curves/CanvasMap.h
        curves/Curve.cpp curves/Curve.h
        curves/PathTools.cpp
        curves/RegionPainter.cpp curves/RegionPainter.h
        curves/Shapes.cpp curves/Shapes.h
        curves/ShapeTools.cpp curves/ShapeTools.h
        curves/SpanRegion.cpp curves/SpanRegion.h
        curves/TilePaint.cpp curves/TilePaint.h
    DEPENDS loom::document loom::operations loom::tools)
