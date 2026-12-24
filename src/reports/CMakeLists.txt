loom_add_module(reports QT
    SOURCES
        reports/ReportContent.cpp reports/ReportContent.h
        reports/ReportLayout.cpp reports/ReportLayout.h
        reports/ReportLibrary.cpp reports/ReportLibrary.h
        reports/ReportOutput.cpp reports/ReportOutput.h
        reports/ReportTemplate.cpp reports/ReportTemplate.h
        reports/ReportText.h
        reports/ReportWorkbook.cpp reports/ReportWorkbook.h
        reports/XlsxWriter.cpp reports/XlsxWriter.h
        reports/ZipWriter.cpp reports/ZipWriter.h
    DEPENDS loom::production loom::colorway_engine loom::database loom::fileio Qt6::Core Qt6::Gui Qt6::PrintSupport)
