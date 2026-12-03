cmake_minimum_required(VERSION 3.20)
project(convolver_tuber LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)

# Plugin is a CLAP module. On Windows the file is convolver_tuber.clap.
add_library(convolver_tuber MODULE
    src/plugin.cpp
    src/ir_loader.cpp
    src/james/TwoStageFFTConvolver.c
    src/james/FFTConvolver.c
    src/james/codelet.c
    src/james/JamesVacuumTube.c
)

set_target_properties(convolver_tuber PROPERTIES
    PREFIX ""
    SUFFIX ".clap"
)

target_include_directories(convolver_tuber PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/clap/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/dr_wav
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/james
)

if(WIN32)
    target_sources(convolver_tuber PRIVATE src/gui_win32.cpp)
    target_link_libraries(convolver_tuber PRIVATE user32 gdi32 comdlg32)
    target_compile_definitions(convolver_tuber PRIVATE CT_ENABLE_GUI=1 _CRT_SECURE_NO_WARNINGS)
    if(NOT MSVC)
        target_link_options(convolver_tuber PRIVATE -static-libgcc -static-libstdc++ -static)
    endif()
else()
    target_compile_definitions(convolver_tuber PRIVATE CT_ENABLE_GUI=0)
endif()

if(MSVC)
    target_compile_options(convolver_tuber PRIVATE /W3)
else()
    target_compile_options(convolver_tuber PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
