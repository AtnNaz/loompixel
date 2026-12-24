loom_add_module(motifs QT
    SOURCES
        motifs/Motif.cpp motifs/Motif.h
        motifs/MotifArrange.cpp motifs/MotifArrange.h
        motifs/MotifLibrary.cpp motifs/MotifLibrary.h
        motifs/MotifLibraryThread.cpp motifs/MotifLibraryThread.h
        motifs/MotifPackage.cpp motifs/MotifPackage.h
        motifs/MotifTool.cpp motifs/MotifTool.h
        motifs/MotifTransform.cpp motifs/MotifTransform.h
    DEPENDS loom::database loom::fileio loom::operations loom::tools Qt6::Core Qt6::Gui Qt6::Sql)
