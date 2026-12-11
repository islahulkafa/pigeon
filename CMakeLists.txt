cmake_minimum_required(VERSION 3.22)
project(pigeon VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(cmake/CompilerWarnings.cmake)
include(cmake/Sanitizers.cmake)

if(WIN32)
    if(ENABLE_ASAN)
        set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
    else()
        set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
    endif()
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(
        $<$<CONFIG:Release>:-flto=thin>
        $<$<CONFIG:Release>:-ffunction-sections>
        $<$<CONFIG:Release>:-fdata-sections>
    )
    if(WIN32)
        add_link_options($<$<CONFIG:Release>:-Wl,/OPT:REF,/OPT:ICF>)
    else()
        add_link_options($<$<CONFIG:Release>:-flto=thin> $<$<CONFIG:Release>:-Wl,--gc-sections>)
    endif()
endif()

if(NOT ANDROID)
    include(CTest)
endif()

include(cmake/Dependencies.cmake)

add_subdirectory(src)

if(NOT ANDROID AND BUILD_TESTING)
    add_subdirectory(tests)
endif()
