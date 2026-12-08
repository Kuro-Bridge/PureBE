cmake_minimum_required(VERSION 3.29)

project(kurobridge_purebe
    VERSION 0.1.0
    DESCRIPTION "KuroBridge 纯基岩版（Bedrock Edition）原生 C++20 服务端实现"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerWarnings)

# ---- 平台薄壳与测试开关 ----
option(PUREBE_BUILD_TESTS "构建 core 单元测试" ON)
option(PUREBE_BUILD_STANDALONE "构建独立原生验证宿主（零外部 SDK 依赖）" ON)
option(PUREBE_BUILD_ENDSTONE "构建 Endstone C++ 插件薄壳（需 Endstone SDK 与对应 ABI）" OFF)
option(PUREBE_BUILD_LEVILAMINA "构建 LeviLamina C++ 插件薄壳（需 Windows MSVC 与 LeviLamina SDK）" OFF)

# ---- 零平台 API 核心静态库 ----
add_subdirectory(core)

# ---- 独立原生验证宿主（默认开启，任意 C++20 工具链可编译） ----
if(PUREBE_BUILD_STANDALONE)
    add_subdirectory(platforms/standalone)
endif()

# ---- 平台薄壳（仅在显式开启时纳入构建） ----
if(PUREBE_BUILD_ENDSTONE)
    add_subdirectory(platforms/endstone)
endif()

if(PUREBE_BUILD_LEVILAMINA)
    add_subdirectory(platforms/levilamina)
endif()

# ---- 单元测试 ----
if(PUREBE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
