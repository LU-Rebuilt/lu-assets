# gtest_discover_tests runs each test binary at build time to list its cases,
# with a 5 s default timeout. The macOS x86_64 CI job cross-compiles on an
# arm64 runner, so discovery runs under Rosetta, whose first launch of a large
# binary can exceed that and fail the build. Give discovery more headroom.
set(LU_ASSETS_GTEST_DISCOVERY_TIMEOUT 120)

if(MSVC)
    # UTF-8 source fixtures and the existing animation tests' math constants.
    add_compile_options(/utf-8)
    add_compile_definitions(_USE_MATH_DEFINES)
endif()

add_subdirectory(common)
add_subdirectory(netdevil)
add_subdirectory(gamebryo)
add_subdirectory(lego)
add_subdirectory(microsoft)
add_subdirectory(havok)
add_subdirectory(fmod)
add_subdirectory(forkparticle)
add_subdirectory(scaleform)

# USD translation tests are only built when the optional USD layer is.
if(LU_ASSETS_BUILD_USD)
    add_subdirectory(usd)
endif()

# Full client asset test (bulk parsing of all asset types)
add_executable(full_client_test full_client_test.cpp)
target_link_libraries(full_client_test PRIVATE lu_assets)

# Round-trip sweep (parse -> write -> byte-compare) over a real client tree
add_executable(roundtrip_sweep roundtrip_sweep.cpp)
target_link_libraries(roundtrip_sweep PRIVATE lu_assets)

# FMOD content audit (FEV/FSB fields beyond the byte round trip) over client trees
add_executable(fmod_audit fmod_audit.cpp)
target_link_libraries(fmod_audit PRIVATE lu_assets)
