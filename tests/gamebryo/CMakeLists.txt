add_executable(test_gamebryo
    test_nif.cpp
    test_nif_object.cpp
    test_nif_anim.cpp
    test_nif_scene_anim.cpp
    test_nif_texturing.cpp
    test_kfm.cpp
    test_nff.cpp
    test_settings.cpp
)

target_link_libraries(test_gamebryo PRIVATE lu_assets GTest::gtest_main)
gtest_discover_tests(test_gamebryo DISCOVERY_TIMEOUT ${LU_ASSETS_GTEST_DISCOVERY_TIMEOUT})

# Corpus check of NIF/KF files (run by hand: nif_corpus_check <nif-corpus.tsv> ...).
add_executable(nif_corpus_check nif_corpus_check.cpp)
target_link_libraries(nif_corpus_check PRIVATE lu_assets)

# Corpus check of KFM files (run by hand: kfm_corpus_check <kfm-corpus.tsv>).
add_executable(kfm_corpus_check kfm_corpus_check.cpp)
target_link_libraries(kfm_corpus_check PRIVATE lu_assets)

# Corpus check of .settings files (run by hand: settings_corpus_check <settings.tsv>).
add_executable(settings_corpus_check settings_corpus_check.cpp)
target_link_libraries(settings_corpus_check PRIVATE lu_assets)
