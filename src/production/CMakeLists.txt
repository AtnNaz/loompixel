loom_add_module(production
    SOURCES
        production/Json.cpp production/Json.h
        production/PileStorage.cpp production/PileStorage.h
        production/ProductionAnalysis.cpp production/ProductionAnalysis.h
        production/ProductionData.cpp production/ProductionData.h
    DEPENDS loom::document loom::operations loom::color_operations loom::textile)
