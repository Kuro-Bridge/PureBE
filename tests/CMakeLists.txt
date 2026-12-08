foreach(test_name IN ITEMS test_protocol_versions test_bridge_runtime)
    add_executable(${test_name} ${test_name}.cpp)
    target_link_libraries(${test_name} PRIVATE kurobridge::purebe::core)
    target_compile_definitions(${test_name} PRIVATE
        PUREBE_FIXTURE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
    )
    purebe_apply_warnings(${test_name})
    add_test(NAME ${test_name} COMMAND ${test_name})
endforeach()
