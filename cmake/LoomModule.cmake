# Compiler settings shared by every LoomPixel target.
add_library(loom_options INTERFACE)
if(MSVC)
    # C4458: a name hides a class member. Members are called m_..., so it only finds
    # private ones of Qt, such as QWidget::data.
    target_compile_options(loom_options INTERFACE /W4 /wd4458 /permissive- /utf-8 /Zc:__cplusplus)
    target_compile_definitions(loom_options INTERFACE NOMINMAX _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(loom_options INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        # GCC goes further with these than Clang: variables named like a member function,
        # members with a default value, and the macros of GoogleTest.
        target_compile_options(loom_options INTERFACE -Wno-shadow -Wno-missing-field-initializers -Wno-dangling-else)
    endif()
endif()
if(LOOM_WARNINGS_AS_ERRORS)
    target_compile_options(loom_options INTERFACE $<IF:$<CXX_COMPILER_ID:MSVC>,/WX,-Werror>)
endif()
if(LOOM_ENABLE_ASAN AND NOT MSVC)
    target_compile_options(loom_options INTERFACE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(loom_options INTERFACE -fsanitize=address,undefined)
endif()
if(LOOM_ENABLE_TSAN AND NOT MSVC)
    target_compile_options(loom_options INTERFACE -fsanitize=thread -fno-omit-frame-pointer)
    target_link_options(loom_options INTERFACE -fsanitize=thread)
endif()

# loom_add_module(<name> [QT] SOURCES ... [DEPENDS ...])
#
# Source paths are relative to src, wherever the call is.
#
# Adds the static library loom_<name> (alias loom::<name>). Modules declared
# without QT do not link Qt at all, so an accidental Qt include in the engine
# is a build error, not a review comment.
function(loom_add_module name)
    cmake_parse_arguments(ARG "QT" "" "SOURCES;DEPENDS" ${ARGN})
    set(target loom_${name})
    set(sources "")
    foreach(source IN LISTS ARG_SOURCES)
        cmake_path(ABSOLUTE_PATH source BASE_DIRECTORY "${PROJECT_SOURCE_DIR}/src") # keeps D:/... as it is
        list(APPEND sources "${source}")
    endforeach()
    add_library(${target} STATIC ${sources})
    add_library(loom::${name} ALIAS ${target})
    target_include_directories(${target} PUBLIC "${PROJECT_SOURCE_DIR}/src")
    target_link_libraries(${target} PUBLIC ${ARG_DEPENDS} PRIVATE loom_options)
    if(ARG_QT)
        set_target_properties(${target} PROPERTIES AUTOMOC ON)
        target_compile_definitions(${target} PRIVATE QT_NO_CAST_FROM_ASCII QT_NO_KEYWORDS)
    else()
        set_target_properties(${target} PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
    endif()
endfunction()
