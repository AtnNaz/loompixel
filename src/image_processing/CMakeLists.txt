loom_add_module(image_processing
    SOURCES
        image_processing/Adjust.cpp
        image_processing/Background.cpp
        image_processing/BlockFilter.cpp image_processing/BlockFilter.h
        image_processing/Edges.cpp
        image_processing/Filters.cpp
        image_processing/Groups.h
        image_processing/ImageOperations.cpp image_processing/ImageOperations.h
        image_processing/OpenCv.cpp image_processing/OpenCv.h
        image_processing/Straighten.cpp
    DEPENDS loom::document loom::operations)

# PRIVATE: no header that other modules may include mentions OpenCV. Its headers
# are system headers, so their warnings do not fail the build.
target_include_directories(loom_image_processing SYSTEM PRIVATE ${OpenCV_INCLUDE_DIRS})
target_link_libraries(loom_image_processing PRIVATE opencv_core opencv_imgproc opencv_photo)
