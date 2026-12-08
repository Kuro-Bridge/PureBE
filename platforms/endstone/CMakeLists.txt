# Endstone C++ 插件薄壳构建入口（跨 Windows / Linux）。
# Windows 下 Endstone 官方插件 ABI 要求 MSVC 或 clang-cl，且仅支持 Release / RelWithDebInfo。

set(PUREBE_ENDSTONE_MSVC_ABI OFF)
if(MSVC OR (CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC"))
    set(PUREBE_ENDSTONE_MSVC_ABI ON)
endif()

if(WIN32 AND NOT PUREBE_ENDSTONE_MSVC_ABI)
    message(FATAL_ERROR
        "Windows 下构建 Endstone 插件需要 clang-cl 或 MSVC；仅构建核心层请使用 --preset core")
endif()

# 后续接入真实 Endstone SDK 时通过 FetchContent 引入 EndstoneMC/endstone 并使用 endstone_add_plugin。
add_library(kurobridge_purebe_endstone_adapter STATIC
    src/endstone_adapter.cpp
)

target_include_directories(kurobridge_purebe_endstone_adapter
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(kurobridge_purebe_endstone_adapter
    PUBLIC
        kurobridge::purebe::core
)

purebe_apply_warnings(kurobridge_purebe_endstone_adapter)
