add_library(kurobridge_purebe_core STATIC
    src/protocol/frame.cpp
    src/server/ws_server.cpp
    src/business/bridge_runtime.cpp
)

add_library(kurobridge::purebe::core ALIAS kurobridge_purebe_core)

target_include_directories(kurobridge_purebe_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_definitions(kurobridge_purebe_core
    PUBLIC
        NOMINMAX
        WIN32_LEAN_AND_MEAN
)

purebe_apply_warnings(kurobridge_purebe_core)
