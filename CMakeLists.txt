cmake_minimum_required(VERSION 3.28)

project(PaintByPencil VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Concurrent Test)
set(CMAKE_AUTOUIC ON)
qt_standard_project_setup(REQUIRES 6.4)

function(pencil_enable_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

add_library(pencil_core STATIC
    src/core/Types.h
    src/core/Validation.h
    src/core/Validation.cpp
    src/core/GrayImage.h
    src/core/GrayImage.cpp
    src/core/ColorImage.h
    src/core/ColorImage.cpp
    src/core/ImageLoader.h
    src/core/ImageLoader.cpp
    src/core/Segmenter.h
    src/core/Segmenter.cpp
    src/core/ColorSegmenter.h
    src/core/ColorSegmenter.cpp
    src/core/Labeler.h
    src/core/Labeler.cpp
    src/core/Vectorizer.h
    src/core/Vectorizer.cpp
    src/core/SheetLayout.h
    src/core/SheetLayout.cpp
    src/core/HtmlWriter.h
    src/core/HtmlWriter.cpp
    src/core/Pipeline.h
    src/core/Pipeline.cpp
)
target_include_directories(pencil_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(pencil_core PUBLIC Qt6::Core Qt6::Gui)
target_compile_features(pencil_core PUBLIC cxx_std_23)
pencil_enable_warnings(pencil_core)

qt_add_executable(paintbypencil WIN32 MACOSX_BUNDLE
    src/main.cpp
    src/app/AppSettings.h
    src/app/AppSettings.cpp
    src/app/PreviewController.h
    src/app/PreviewController.cpp
    src/app/PreviewFidelity.h
    src/app/PreviewPane.h
    src/app/PreviewPane.cpp
    src/app/PreviewPane.ui
    src/app/MainWindow.h
    src/app/MainWindow.cpp
    src/app/MainWindow.ui
)
target_link_libraries(paintbypencil PRIVATE pencil_core Qt6::Widgets Qt6::Concurrent)
target_compile_features(paintbypencil PRIVATE cxx_std_23)
pencil_enable_warnings(paintbypencil)

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

install(TARGETS paintbypencil
    BUNDLE DESTINATION .
    RUNTIME DESTINATION bin
)
