# LeviLamina C++ 插件薄壳构建入口（Windows MSVC）。

if(NOT WIN32 OR NOT MSVC)
    message(FATAL_ERROR
        "LeviLamina 插件薄壳仅支持 Windows MSVC 工具链；仅构建核心层请使用 --preset core")
endif()

# 后续接入 LeviLamina SDK（lip / xmake 或 CMake 导出目标）后产出原生 DLL。
add_library(kurobridge_purebe_levilamina_adapter STATIC
    src/levilamina_adapter.cpp
)

target_include_directories(kurobridge_purebe_levilamina_adapter
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(kurobridge_purebe_levilamina_adapter
    PUBLIC
        kurobridge::purebe::core
)

purebe_apply_warnings(kurobridge_purebe_levilamina_adapter)
