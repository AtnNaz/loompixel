loom_add_module(simulation
    SOURCES
        simulation/CutPile.cpp
        simulation/DesignSource.cpp simulation/DesignSource.h
        simulation/LinearColor.cpp simulation/LinearColor.h
        simulation/Material.cpp simulation/Material.h
        simulation/Noise.h
        simulation/PlannedCloth.cpp simulation/PlannedCloth.h
        simulation/Relief.cpp simulation/Relief.h
        simulation/Shading.cpp simulation/Shading.h
        simulation/SurfaceSimulation.cpp simulation/SurfaceSimulation.h
        simulation/WovenCloth.h
        simulation/Yarns.cpp
    DEPENDS loom::document loom::operations loom::pattern_fill loom::rendering loom::textile)
