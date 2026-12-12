if(WIN32)
    set(PIGEON_PLATFORM_SOURCES
        platform/endpoint.cpp
        platform/socket_win32.cpp
        platform/poller_win32.cpp
        platform/file_win32.cpp
        platform/file_io.cpp
        platform/network_interface_win32.cpp
        platform/thread_pool.cpp
    )
else()
    set(PIGEON_PLATFORM_SOURCES
        platform/endpoint.cpp
        platform/socket_posix.cpp
        platform/poller_epoll.cpp
        platform/file_posix.cpp
        platform/file_io.cpp
        platform/network_interface_posix.cpp
        platform/thread_pool.cpp
    )
endif()

add_library(pigeon_platform STATIC ${PIGEON_PLATFORM_SOURCES})
target_compile_features(pigeon_platform PUBLIC cxx_std_23)
target_include_directories(pigeon_platform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(pigeon_platform
    PRIVATE
        pigeon_warnings
        pigeon_sanitizers
        $<$<BOOL:${WIN32}>:ws2_32>
        $<$<BOOL:${WIN32}>:iphlpapi>
)

add_library(pigeon_core STATIC
    core/version.cpp
    crypto/sha256.cpp
    crypto/hmac_hkdf.cpp
    crypto/chacha20_poly1305.cpp
    crypto/x25519.cpp
    crypto/random.cpp
    crypto/noise_xx.cpp
    protocol/secure_channel.cpp
    protocol/path_sanitizer.cpp
    protocol/manifest.cpp
    protocol/message_codec.cpp
    transfer/file_source.cpp
    transfer/file_sink.cpp
    transfer/sender.cpp
    transfer/receiver.cpp
    transfer/checkpoint_codec.cpp
    transfer/resume_store.cpp
    discovery/discovery_codec.cpp
    discovery/peer_registry.cpp
    discovery/discovery_service.cpp
    trust/identity_store.cpp
    trust/trust_store.cpp
    trust/pairing_code.cpp
    trust/connect_uri.cpp
    trust/qr_code.cpp
    session/settings.cpp
    session/history_store.cpp
    session/pending_queue_store.cpp
    session/session.cpp
    session/session_incoming.cpp
    session/session_pairing.cpp
    session/session_send.cpp
    web/cloudflare_tunnel.cpp
    web/http_codec.cpp
    web/web_share_html.cpp
    web/web_share_server.cpp
)
target_compile_features(pigeon_core PUBLIC cxx_std_23)
if(NOT MSVC)
    if(ENABLE_ASAN)
        set(PIGEON_CRYPTO_OPT_FLAG -O2)
    else()
        set(PIGEON_CRYPTO_OPT_FLAG -O3)
    endif()
    set_source_files_properties(
        crypto/sha256.cpp
        crypto/chacha20_poly1305.cpp
        crypto/x25519.cpp
        PROPERTIES COMPILE_OPTIONS "${PIGEON_CRYPTO_OPT_FLAG}"
    )
endif()
target_include_directories(pigeon_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(pigeon_core
    PUBLIC
        pigeon_platform
    PRIVATE
        pigeon_warnings
        pigeon_sanitizers
        $<$<BOOL:${WIN32}>:bcrypt>
        $<$<BOOL:${WIN32}>:crypt32>
        $<$<BOOL:${WIN32}>:shell32>
        $<$<BOOL:${WIN32}>:ole32>
        $<$<BOOL:${WIN32}>:winhttp>
)

if(ANDROID)
    add_library(pigeon SHARED
        jni/pigeon_jni.cpp
        jni/jni_json.cpp
    )
    target_compile_features(pigeon PRIVATE cxx_std_23)
    target_compile_options(pigeon PRIVATE $<$<CONFIG:Release>:-fvisibility=hidden>)
    target_include_directories(pigeon PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(pigeon
        PRIVATE
            pigeon_core
            pigeon_warnings
            log
    )
endif()

if(NOT ANDROID)
    add_executable(pigeon_cli
        cli/main.cpp
        cli/cli_bench.cpp
        cli/cli_web.cpp
    )
    target_link_libraries(pigeon_cli
        PRIVATE
            pigeon_core
            pigeon_warnings
            pigeon_sanitizers
    )

    add_library(pigeon_ui_layout STATIC
        ui/layout/theme.cpp
        ui/layout/ui_state.cpp
        ui/layout/widget_state.cpp
    )
    target_compile_features(pigeon_ui_layout PUBLIC cxx_std_23)
    target_include_directories(pigeon_ui_layout PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(pigeon_ui_layout
        PRIVATE
            pigeon_core
            pigeon_warnings
            pigeon_sanitizers
    )

    set(PIGEON_UI_COMMON_SOURCES
        ui/widgets/icons.cpp
        ui/widgets/widgets.cpp
        ui/dialogs/incoming_request_dialog.cpp
        ui/dialogs/pair_device_dialog.cpp
        ui/dialogs/add_device_dialog.cpp
        ui/dialogs/qr_code_dialog.cpp
        ui/dialogs/web_share_dialog.cpp
        ui/dialogs/send_files_dialog.cpp
        ui/dialogs/send_text_dialog.cpp
        ui/dialogs/settings_dialog.cpp
        ui/dialogs/about_dialog.cpp
        ui/app.cpp
        ui/app_render.cpp
        ui/app_input.cpp
        ui/app_dialogs.cpp
        ui/main.cpp
    )

    if(WIN32 AND PIGEON_HAS_SKIA)
        add_executable(pigeon WIN32
            ${PIGEON_UI_COMMON_SOURCES}
            ui/platform/win32_window.cpp
            ui/platform/win32_tray.cpp
            ui/platform/win32_shell.cpp
            ui/platform/d3d12_skia_backend.cpp
            ui/platform/windows_integration.cpp
            ui/platform/windows_toast.cpp
            ui/platform/win32_ui_adapter.cpp
            ui/pigeon.rc
        )
        target_compile_features(pigeon PRIVATE cxx_std_23)
        target_include_directories(pigeon PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
        target_link_libraries(pigeon
            PRIVATE
                pigeon_core
                pigeon_ui_layout
                pigeon_skia
                advapi32
                dwmapi
                dxguid
                propsys
                runtimeobject
                shell32
                uuid
                pigeon_warnings
                pigeon_sanitizers
        )
    elseif(UNIX AND NOT ANDROID AND PIGEON_HAS_SKIA AND PIGEON_HAS_SDL3 AND PIGEON_HAS_DBUS)
        add_executable(pigeon
            ${PIGEON_UI_COMMON_SOURCES}
            ui/platform/sdl_window.cpp
            ui/platform/gl_skia_backend.cpp
            ui/platform/linux_integration.cpp
            ui/platform/linux_dbus.cpp
        )
        target_compile_features(pigeon PRIVATE cxx_std_23)
        target_include_directories(pigeon PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
        target_link_libraries(pigeon
            PRIVATE
                pigeon_core
                pigeon_ui_layout
                pigeon_skia
                SDL3::SDL3
                PkgConfig::DBUS
                pigeon_warnings
                pigeon_sanitizers
        )
    endif()
endif()
