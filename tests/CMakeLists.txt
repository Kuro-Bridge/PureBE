foreach(test_name IN ITEMS test_protocol_versions test_fixtures_conformance test_bridge_runtime test_ws_server test_business)
    add_executable(${test_name} ${test_name}.cpp)
    target_link_libraries(${test_name} PRIVATE kurobridge::purebe::core)
    target_compile_definitions(${test_name} PRIVATE
        PUREBE_FIXTURE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
    )
    purebe_apply_warnings(${test_name})
    add_test(NAME ${test_name} COMMAND ${test_name})
endforeach()

if(PUREBE_BUILD_STANDALONE)
    add_executable(test_standalone test_standalone.cpp)
    target_link_libraries(test_standalone PRIVATE kurobridge::purebe::standalone_lib)
    purebe_apply_warnings(test_standalone)
    add_test(NAME test_standalone COMMAND test_standalone)

    add_test(
        NAME test_standalone_cli
        COMMAND $<TARGET_FILE:kurobridge_purebe_standalone> --version
    )
endif()
