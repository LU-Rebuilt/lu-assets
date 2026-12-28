add_executable(test_lego
    test_lxfml.cpp
    test_lxfml_versions.cpp
    test_lxfml_places.cpp
    test_brick_geometry.cpp
    test_brick_colors.cpp
    test_paxml.cpp
)

target_link_libraries(test_lego PRIVATE lu_assets GTest::gtest_main)
target_compile_definitions(test_lego PRIVATE LXFML_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/lxfml")
gtest_discover_tests(test_lego DISCOVERY_TIMEOUT ${LU_ASSETS_GTEST_DISCOVERY_TIMEOUT})

add_executable(test_ldraw test_ldraw.cpp)
target_link_libraries(test_ldraw PRIVATE lu_assets)
add_test(NAME ldraw_formats COMMAND test_ldraw)

add_executable(test_brick_definition test_brick_definition.cpp)
target_link_libraries(test_brick_definition PRIVATE lu_assets)
add_test(NAME brick_definition COMMAND test_brick_definition)

# The LXFML schemas against the small files, where xmllint is installed.
find_program(XMLLINT xmllint)
find_package(Python3 COMPONENTS Interpreter QUIET)
if(XMLLINT AND Python3_Interpreter_FOUND)
    add_test(NAME lxfml_schemas
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/lxfml_validate.py ${CMAKE_CURRENT_SOURCE_DIR}/lxfml)
endif()
