# The engine is free of Qt; reading and writing JSON, PNG and the libraries is not.
loom_add_module(textile
    SOURCES
        textile/ClothView.cpp textile/ClothView.h
        textile/CompoundWeave.cpp textile/CompoundWeave.h
        textile/CrossSection.cpp textile/CrossSection.h
        textile/FloatRepair.cpp textile/FloatRepair.h
        textile/Harness.cpp textile/Harness.h
        textile/HarnessLift.cpp textile/HarnessLift.h
        textile/JacquardExporter.cpp textile/JacquardExporter.h
        textile/JacquardJob.cpp textile/JacquardJob.h
        textile/LiftPlan.cpp textile/LiftPlan.h
        textile/LiftPlanBuilder.cpp textile/LiftPlanBuilder.h
        textile/PileCarpet.cpp textile/PileCarpet.h
        textile/PlanCheck.cpp textile/PlanCheck.h
        textile/PlanRenderer.cpp textile/PlanRenderer.h
        textile/TextileData.cpp textile/TextileData.h
        textile/ThreadSelection.cpp textile/ThreadSelection.h
        textile/WeaveTools.cpp textile/WeaveTools.h
        textile/Yarns.cpp textile/Yarns.h
        textile/WifExporter.cpp textile/WifExporter.h
        textile/WifReader.cpp textile/WifReader.h
    DEPENDS loom::operations loom::rendering loom::pattern_fill loom::color_operations)

loom_add_module(textile_files QT
    SOURCES
        textile/JacquardFiles.cpp textile/JacquardFiles.h
        textile/PileFiles.cpp textile/PileFiles.h
        textile/TextileJson.cpp textile/TextileJson.h
        textile/TextileLibrary.cpp textile/TextileLibrary.h
        textile/YarnFiles.cpp textile/YarnFiles.h
    DEPENDS loom::textile loom::database Qt6::Core Qt6::Gui)

# The caller adds loom::textile by itself, but does not know the second library.
set(feature_libraries ${feature_libraries} loom::textile_files PARENT_SCOPE)
