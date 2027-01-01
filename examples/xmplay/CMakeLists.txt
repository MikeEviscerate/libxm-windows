cmake_minimum_required(VERSION 3.21)
include(CheckCCompilerFlag)

project(xmplay LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "This project only supports Windows (winmm).")
endif()

set(CMAKE_INTERPROCEDURAL_OPTIMIZATION TRUE)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF)


option(BUILD_SHARED_LIBS "Build using shared libraries" OFF)

set(XM_VERBOSE OFF CACHE BOOL "" FORCE)
add_subdirectory(../../src xm_build)

add_executable(xmplay xmplay.cpp)

target_link_libraries(xmplay PRIVATE xm)
target_link_libraries(xmplay PRIVATE winmm)
