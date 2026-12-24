loom_add_module(macros QT
    SOURCES
        macros/BatchFiles.cpp macros/BatchFiles.h
        macros/BatchRunner.cpp macros/BatchRunner.h
        macros/Macro.cpp macros/Macro.h
        macros/MacroFile.cpp macros/MacroFile.h
        macros/MacroLibrary.cpp macros/MacroLibrary.h
        macros/MacroRecorder.cpp macros/MacroRecorder.h
        macros/MacroTemplates.cpp macros/MacroTemplates.h
    DEPENDS loom::application loom::database loom::fileio loom::operations Qt6::Core Qt6::Gui Qt6::Concurrent)
