loom_add_module(transforms
    SOURCES
        transforms/GridTransforms.cpp transforms/GridTransforms.h
        transforms/Matrix.cpp transforms/Matrix.h
        transforms/Placement.cpp transforms/Placement.h
        transforms/TileBuilder.h
        transforms/TransformBox.cpp transforms/TransformBox.h
        transforms/TransformOperations.cpp transforms/TransformOperations.h
        transforms/TransformTools.cpp transforms/TransformTools.h
    DEPENDS loom::document loom::operations loom::tools)
