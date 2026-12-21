add_executable(test_lego
    test_connectivity.cpp
    test_lxfml.cpp
    test_brick_geometry.cpp
    test_brick_colors.cpp
)

target_link_libraries(test_lego PRIVATE lu_assets GTest::gtest_main)
gtest_discover_tests(test_lego DISCOVERY_TIMEOUT ${LU_ASSETS_GTEST_DISCOVERY_TIMEOUT})

add_executable(test_ldraw test_ldraw.cpp)
target_link_libraries(test_ldraw PRIVATE lu_assets)
add_test(NAME ldraw_formats COMMAND test_ldraw)

add_executable(test_brick_definition test_brick_definition.cpp)
target_link_libraries(test_brick_definition PRIVATE lu_assets)
add_test(NAME brick_definition COMMAND test_brick_definition)
