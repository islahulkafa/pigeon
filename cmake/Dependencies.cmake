if(NOT ANDROID)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/yoga/yoga/CMakeLists.txt")
        message(FATAL_ERROR "Missing third_party/yoga submodule. Run: git submodule update --init --recursive")
    endif()

    set(BUILD_TESTING_SAVED ${BUILD_TESTING})
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
    add_subdirectory(third_party/yoga/yoga EXCLUDE_FROM_ALL SYSTEM)
    set(BUILD_TESTING ${BUILD_TESTING_SAVED} CACHE BOOL "" FORCE)

    if(BUILD_TESTING)
        if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/googletest/CMakeLists.txt")
            message(FATAL_ERROR "Missing third_party/googletest submodule. Run: git submodule update --init --recursive")
        endif()
        set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
        set(BUILD_GMOCK ON CACHE BOOL "" FORCE)
        set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
        add_subdirectory(third_party/googletest EXCLUDE_FROM_ALL SYSTEM)
    endif()
endif()

set(PIGEON_SKIA_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/skia")
if(CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
    set(PIGEON_SKIA_OUT "${PIGEON_SKIA_ROOT}/out/Release")
else()
    set(PIGEON_SKIA_OUT "${PIGEON_SKIA_ROOT}/out/Debug")
endif()

set(PIGEON_SKIA_LIB "${PIGEON_SKIA_OUT}/skia.lib")
if(WIN32 AND EXISTS "${PIGEON_SKIA_LIB}")
    set(PIGEON_HAS_SKIA TRUE)
    add_library(pigeon_skia STATIC IMPORTED GLOBAL)
    set_target_properties(pigeon_skia PROPERTIES
        IMPORTED_LOCATION "${PIGEON_SKIA_LIB}"
    )
    target_include_directories(pigeon_skia SYSTEM INTERFACE
        "${PIGEON_SKIA_ROOT}"
        "${PIGEON_SKIA_ROOT}/include"
    )
    target_compile_definitions(pigeon_skia INTERFACE
        SK_GANESH
        SK_DIRECT3D
        $<$<CONFIG:Debug>:SK_DEBUG>
        $<$<NOT:$<CONFIG:Debug>>:SK_RELEASE>
    )
    target_link_libraries(pigeon_skia INTERFACE
        d3d12
        dxgi
        d3dcompiler
        dwrite
        usp10
        gdi32
        user32
        ole32
        oleaut32
        winmm
    )
    foreach(_skia_dep raw_ptr allocator_base allocator_core)
        if(EXISTS "${PIGEON_SKIA_OUT}/${_skia_dep}.lib")
            target_link_libraries(pigeon_skia INTERFACE "${PIGEON_SKIA_OUT}/${_skia_dep}.lib")
        endif()
    endforeach()
    message(STATUS "Found Skia library at ${PIGEON_SKIA_LIB}")
else()
    set(PIGEON_HAS_SKIA FALSE)
    if(WIN32)
        message(STATUS "Skia library not built yet (${PIGEON_SKIA_LIB}); GUI target deferred until scripts/bootstrap-skia.ps1 runs.")
    endif()
endif()
