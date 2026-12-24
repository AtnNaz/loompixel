loom_add_module(pattern_fill
    SOURCES
        pattern_fill/FillLayer.cpp pattern_fill/FillLayer.h
        pattern_fill/PatternOperations.cpp pattern_fill/PatternOperations.h
        pattern_fill/PatternTile.cpp pattern_fill/PatternTile.h
        pattern_fill/RapportOperations.cpp pattern_fill/RapportOperations.h
        pattern_fill/RepeatFinder.cpp pattern_fill/RepeatFinder.h
        pattern_fill/RepeatRender.cpp pattern_fill/RepeatRender.h
        pattern_fill/SeamAnalysis.cpp pattern_fill/SeamAnalysis.h
        pattern_fill/Structures.cpp pattern_fill/Structures.h
        pattern_fill/TileJobs.h
        pattern_fill/Weave.cpp pattern_fill/Weave.h
    DEPENDS loom::document loom::operations loom::rendering)
