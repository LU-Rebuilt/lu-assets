add_executable(test_havok
    test_hk_classes.cpp
    test_hkx.cpp
    test_hkx_geometry.cpp
    test_hkx_packfile.cpp
    test_hkx_tagged.cpp
    test_hkx_unified.cpp
    test_hkai_navmesh.cpp
)

target_link_libraries(test_havok PRIVATE lu_assets GTest::gtest_main)
gtest_discover_tests(test_havok DISCOVERY_TIMEOUT ${LU_ASSETS_GTEST_DISCOVERY_TIMEOUT})

# Corpus check of packfiles against the client's class layouts (run by hand:
# hkx_corpus_check <hkx-corpus.tsv>).
add_executable(hkx_corpus_check hkx_corpus_check.cpp)
target_link_libraries(hkx_corpus_check PRIVATE lu_assets)
