# 独立原生验证宿主（零外部 SDK 依赖，支持任意 C++20 工具链）。

add_library(kurobridge_purebe_standalone_lib STATIC
    src/standalone_adapter.cpp
)

add_library(kurobridge::purebe::standalone_lib ALIAS kurobridge_purebe_standalone_lib)

target_include_directories(kurobridge_purebe_standalone_lib
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(kurobridge_purebe_standalone_lib
    PUBLIC
        kurobridge::purebe::core
)

purebe_apply_warnings(kurobridge_purebe_standalone_lib)

add_executable(kurobridge_purebe_standalone
    src/main.cpp
)

target_link_libraries(kurobridge_purebe_standalone
    PRIVATE
        kurobridge::purebe::standalone_lib
)

purebe_apply_warnings(kurobridge_purebe_standalone)
