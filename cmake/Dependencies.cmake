if(NOT ANDROID)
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

set(PIGEON_HAS_SKIA FALSE)
set(PIGEON_HAS_SDL3 FALSE)
set(PIGEON_HAS_DBUS FALSE)

if(WIN32)
    set(PIGEON_SKIA_LIB "${PIGEON_SKIA_OUT}/skia.lib")
    if(EXISTS "${PIGEON_SKIA_LIB}")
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
        message(STATUS "Skia library not built yet (${PIGEON_SKIA_LIB}); GUI target deferred until scripts/bootstrap-skia.ps1 runs.")
    endif()
elseif(UNIX AND NOT ANDROID)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(DBUS QUIET IMPORTED_TARGET dbus-1)
        if(DBUS_FOUND)
            set(PIGEON_HAS_DBUS TRUE)
        endif()
    endif()

    find_package(SDL3 CONFIG QUIET)
    if(TARGET SDL3::SDL3)
        set(PIGEON_HAS_SDL3 TRUE)
    elseif(PkgConfig_FOUND)
        pkg_check_modules(SDL3 QUIET IMPORTED_TARGET sdl3)
        if(SDL3_FOUND)
            add_library(SDL3::SDL3 ALIAS PkgConfig::SDL3)
            set(PIGEON_HAS_SDL3 TRUE)
        endif()
    endif()

    set(PIGEON_SKIA_LIB "${PIGEON_SKIA_OUT}/libskia.a")
    if(EXISTS "${PIGEON_SKIA_LIB}" AND PIGEON_HAS_DBUS)
        find_package(OpenGL QUIET)
        pkg_check_modules(FONTCONFIG QUIET IMPORTED_TARGET fontconfig)
        pkg_check_modules(FREETYPE2 QUIET IMPORTED_TARGET freetype2)
        if(OpenGL_FOUND AND FONTCONFIG_FOUND AND FREETYPE2_FOUND)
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
                SK_GL
                SK_FONTMGR_FONTCONFIG_AVAILABLE
                $<$<CONFIG:Debug>:SK_DEBUG>
                $<$<NOT:$<CONFIG:Debug>>:SK_RELEASE>
            )
            set(_skia_group
                "${PIGEON_SKIA_LIB}"
            )
            foreach(_skia_dep liballocator_core.a liballocator_base.a libraw_ptr.a)
                if(EXISTS "${PIGEON_SKIA_OUT}/${_skia_dep}")
                    list(APPEND _skia_group "${PIGEON_SKIA_OUT}/${_skia_dep}")
                endif()
            endforeach()
            target_link_libraries(pigeon_skia INTERFACE
                "-Wl,--start-group"
                ${_skia_group}
                "-Wl,--end-group"
                OpenGL::GL
                PkgConfig::FONTCONFIG
                PkgConfig::FREETYPE2
                dl
                pthread
            )
            message(STATUS "Found Skia library at ${PIGEON_SKIA_LIB}")
        else()
            message(STATUS "OpenGL, fontconfig, or freetype2 missing; Linux GUI target deferred.")
        endif()
    else()
        message(STATUS "Skia library (${PIGEON_SKIA_LIB}) or dbus-1 missing; Linux GUI target deferred until ./scripts/bootstrap-skia.sh runs.")
    endif()
endif()
