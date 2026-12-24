loom_add_module(database QT
    SOURCES database/Database.cpp database/Database.h
    DEPENDS loom::core Qt6::Core Qt6::Sql)
