add_executable(test_forkparticle test_psb.cpp test_psb_simulator.cpp test_effect_file.cpp test_fcb.cpp test_frkpkg.cpp test_peb.cpp)
target_link_libraries(test_forkparticle PRIVATE lu_assets GTest::gtest_main)
target_compile_definitions(test_forkparticle PRIVATE
    TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
gtest_discover_tests(test_forkparticle DISCOVERY_TIMEOUT ${LU_ASSETS_GTEST_DISCOVERY_TIMEOUT})

# Corpus check of effect .txt files (run by hand: effect_corpus_check <effect-corpus.tsv>).
add_executable(effect_corpus_check effect_corpus_check.cpp)
target_link_libraries(effect_corpus_check PRIVATE lu_assets)

# Compares exported projects with the artists' own exports (run by hand).
add_executable(peb_export_check peb_export_check.cpp)
target_link_libraries(peb_export_check PRIVATE lu_assets)
