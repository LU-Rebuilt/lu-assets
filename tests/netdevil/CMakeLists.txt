add_executable(test_netdevil
    test_binary_reader.cpp
    test_sd0.cpp
    test_pk.cpp
    test_fdb.cpp
    test_fdb_full.cpp
    test_luz.cpp
    test_lvl.cpp
    test_terrain.cpp
    test_lutriggers.cpp
    test_aud.cpp
    test_ndaudio.cpp
    test_seq.cpp
    test_evc.cpp
    test_hfv.cpp
    test_zal.cpp
    test_ast.cpp
    test_scm.cpp
    test_ldf.cpp
    test_locale.cpp
    test_pki.cpp
    test_pack_catalog.cpp
)

target_link_libraries(test_netdevil PRIVATE lu_assets GTest::gtest_main)
add_executable(test_modular test_modular.cpp)
target_link_libraries(test_modular PRIVATE lu_assets)
add_test(NAME modular_formats COMMAND test_modular)
gtest_discover_tests(test_netdevil DISCOVERY_TIMEOUT ${LU_ASSETS_GTEST_DISCOVERY_TIMEOUT})
