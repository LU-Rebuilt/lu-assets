add_executable(test_fmod test_fev.cpp test_fsb.cpp test_fdp.cpp test_fmod_diff.cpp test_fev_restore.cpp test_fsb_swap.cpp test_fev_edit.cpp test_fev_game_check.cpp test_fdp_music_edit.cpp test_fmod_effects.cpp)
target_link_libraries(test_fmod PRIVATE lu_assets GTest::gtest_main)
gtest_discover_tests(test_fmod DISCOVERY_TIMEOUT ${LU_ASSETS_GTEST_DISCOVERY_TIMEOUT})
