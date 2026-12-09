cmake_minimum_required(VERSION 3.13)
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

if(NOT WIN32)
    message(FATAL_ERROR "Step Recorder is a Windows application.")
endif()

list(APPEND SOURCES
    src/platform/InputHook_win.cpp
    src/platform/Platform_win.cpp)

add_executable(StepRecorder WIN32 ${SOURCES})
target_include_directories(StepRecorder PRIVATE src)
target_link_libraries(StepRecorder PRIVATE Qt5::Widgets Qt5::Concurrent)
target_compile_definitions(StepRecorder PRIVATE PROJECT_VERSION="${PROJECT_VERSION}")

target_compile_definitions(StepRecorder PRIVATE UNICODE _UNICODE NOMINMAX)
target_link_libraries(StepRecorder PRIVATE user32 gdi32 dwmapi ole32 oleaut32 oleacc)

if(MSVC)
    # Sources are UTF-8 (they contain characters such as \u2026 and \u2014).
    target_compile_options(StepRecorder PRIVATE /utf-8)
endif()

if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    # 32-bit build: allow up to 4 GB of address space on 64-bit Windows (instead of 2 GB).
    if(MSVC)
        target_link_options(StepRecorder PRIVATE /LARGEADDRESSAWARE)
    elseif(MINGW)
        target_link_options(StepRecorder PRIVATE -Wl,--large-address-aware)
    endif()
endif()

install(TARGETS StepRecorder RUNTIME DESTINATION bin)
