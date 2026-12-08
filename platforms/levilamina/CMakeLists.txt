# LeviLamina C++ 插件薄壳构建入口（Windows MSVC）。
# 走 LeviLamina 原生 C++ Mod 路线，零 LSE / QuickJS / Node.js 依赖。

if(NOT WIN32 OR NOT MSVC)
    message(FATAL_ERROR
        "LeviLamina 插件薄壳仅支持 Windows MSVC 工具链；仅构建核心层请使用 --preset core")
endif()

option(PUREBE_LEVILAMINA_WITH_SDK "链接本地已安装的 LeviLamina C++ SDK 并产出原生 DLL" OFF)

if(PUREBE_LEVILAMINA_WITH_SDK)
    find_package(LeviLamina CONFIG REQUIRED)

    add_library(kurobridge_purebe_levilamina SHARED
        src/levilamina_adapter.cpp
        src/plugin_main.cpp
    )

    target_include_directories(kurobridge_purebe_levilamina
        PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )

    target_compile_definitions(kurobridge_purebe_levilamina
        PRIVATE
            PUREBE_LEVILAMINA_WITH_SDK=1
    )

    target_link_libraries(kurobridge_purebe_levilamina
        PRIVATE
            kurobridge::purebe::core
            LeviLamina::LeviLamina
    )

    purebe_apply_warnings(kurobridge_purebe_levilamina)
else()
    # 未启用 LeviLamina SDK 时构建接口与生命周期骨架静态库，确保零告警独立编译。
    add_library(kurobridge_purebe_levilamina_adapter STATIC
        src/levilamina_adapter.cpp
        src/plugin_main.cpp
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
endif()
