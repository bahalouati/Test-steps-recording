cmake_minimum_required(VERSION 3.10)
project(StepRecorder VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

find_package(Qt5 5.10 REQUIRED COMPONENTS Widgets Concurrent)

set(SOURCES
    src/main.cpp
    src/MainWindow.cpp      src/MainWindow.h
    src/Recorder.cpp        src/Recorder.h
    src/Step.h
    src/GifEncoder.cpp      src/GifEncoder.h
    src/ReportExporter.cpp  src/ReportExporter.h
    src/Dialogs.cpp         src/Dialogs.h
    src/InputHook.h
    src/Platform.h
)

if(WIN32)
    list(APPEND SOURCES
        src/platform/InputHook_win.cpp
        src/platform/Platform_win.cpp)
elseif(UNIX AND NOT APPLE)
    find_package(X11 REQUIRED)
    if(NOT X11_Xtst_FOUND)
        message(FATAL_ERROR "libXtst (XRecord) is required: install libxtst-dev")
    endif()
    list(APPEND SOURCES
        src/platform/InputHook_x11.cpp
        src/platform/Platform_x11.cpp)
else()
    message(FATAL_ERROR "Unsupported platform: Windows and Linux/X11 are supported")
endif()

add_executable(StepRecorder WIN32 ${SOURCES})
target_include_directories(StepRecorder PRIVATE src)
target_link_libraries(StepRecorder PRIVATE Qt5::Widgets Qt5::Concurrent)
target_compile_definitions(StepRecorder PRIVATE PROJECT_VERSION="${PROJECT_VERSION}")

if(WIN32)
    target_compile_definitions(StepRecorder PRIVATE UNICODE _UNICODE NOMINMAX)
    if(MSVC)
        # Sources are UTF-8 (they contain characters such as \u2026 and \u2014).
        target_compile_options(StepRecorder PRIVATE /utf-8)
    endif()
    target_link_libraries(StepRecorder PRIVATE user32 gdi32 dwmapi ole32 oleaut32 oleacc)
else()
    target_include_directories(StepRecorder PRIVATE ${X11_INCLUDE_DIR})
    target_link_libraries(StepRecorder PRIVATE ${X11_LIBRARIES} ${X11_Xtst_LIB})
endif()

install(TARGETS StepRecorder RUNTIME DESTINATION bin)
