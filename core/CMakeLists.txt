find_package(Threads REQUIRED)

add_library(kurobridge_purebe_core STATIC
    src/protocol/frame_codec.cpp
    src/protocol/inbound_frames.cpp
    src/protocol/message_serialize.cpp
    src/protocol/outbound_frames.cpp
    src/server/client_connection.cpp
    src/server/command_output_chunker.cpp
    src/server/peer_session.cpp
    src/server/ws_codec.cpp
    src/server/ws_server.cpp
    src/business/admin_table.cpp
    src/business/bridge_relay.cpp
    src/business/bridge_runtime.cpp
    src/business/config_binding_store.cpp
    src/business/config_bootstrap.cpp
    src/business/config_jsonc.cpp
    src/business/config_loader.cpp
    src/business/config_reload_report.cpp
    src/business/config_sections.cpp
    src/business/forward_rules.cpp
    src/business/message_formatter.cpp
    src/business/whitelist_service.cpp
    src/business/whitelist_state.cpp
)

add_library(kurobridge::purebe::core ALIAS kurobridge_purebe_core)

target_include_directories(kurobridge_purebe_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_include_directories(kurobridge_purebe_core
    SYSTEM PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party"
)

target_compile_definitions(kurobridge_purebe_core
    PUBLIC
        NOMINMAX
        WIN32_LEAN_AND_MEAN
)

target_link_libraries(kurobridge_purebe_core
    PUBLIC
        Threads::Threads
)

if(WIN32)
    target_link_libraries(kurobridge_purebe_core PUBLIC ws2_32)
endif()

purebe_apply_warnings(kurobridge_purebe_core)
