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

option(PUREBE_ENDSTONE_WITH_SDK "通过 FetchContent 拉取 Endstone v0.11 SDK 并产出插件产物" OFF)
set(PUREBE_ENDSTONE_GIT_TAG "v0.11" CACHE STRING "Endstone SDK 的 Git 分支或标签")

if(PUREBE_ENDSTONE_WITH_SDK)
    if(WIN32 AND CMAKE_BUILD_TYPE STREQUAL "Debug")
        message(FATAL_ERROR
            "Windows 下链接 Endstone SDK 不支持 Debug 构建（_ITERATOR_DEBUG_LEVEL ABI 约束），请改用 RelWithDebInfo 或 Release")
    endif()

    include(FetchContent)
    FetchContent_Declare(
        endstone
        GIT_REPOSITORY https://github.com/EndstoneMC/endstone.git
        GIT_TAG "${PUREBE_ENDSTONE_GIT_TAG}"
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(endstone)

    endstone_add_plugin(kurobridge_purebe_endstone
        src/endstone_adapter.cpp
        src/plugin_main.cpp
    )

    target_include_directories(kurobridge_purebe_endstone
        PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )

    target_compile_definitions(kurobridge_purebe_endstone
        PRIVATE
            PUREBE_ENDSTONE_WITH_SDK=1
    )

    target_link_libraries(kurobridge_purebe_endstone
        PRIVATE
            kurobridge::purebe::core
    )

    purebe_apply_warnings(kurobridge_purebe_endstone)
else()
    # 未启用 Endstone SDK 时构建薄壳接口与宿主静态库，确保无 SDK 环境下可独立编译校验。
    add_library(kurobridge_purebe_endstone_adapter STATIC
        src/endstone_adapter.cpp
        src/plugin_main.cpp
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
endif()
