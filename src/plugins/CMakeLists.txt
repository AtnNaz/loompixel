loom_add_module(plugins QT
    SOURCES
        plugins/Plugin.h
        plugins/PluginManager.cpp plugins/PluginManager.h
    DEPENDS loom::operations loom::textile loom::tools Qt6::Core)
