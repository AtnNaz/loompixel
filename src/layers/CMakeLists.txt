loom_add_module(layers
    SOURCES
        layers/LayerOperations.cpp layers/LayerOperations.h
        layers/LayerPixels.cpp layers/LayerPixels.h
        layers/LayerStack.cpp layers/LayerStack.h
    DEPENDS loom::document loom::operations loom::rendering)
