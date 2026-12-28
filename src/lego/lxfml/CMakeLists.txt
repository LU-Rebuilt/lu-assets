target_sources(lu_assets PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/lxfml_reader.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/lxfml_writer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/lxfml_convert.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/lxfml_corrections.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/crt_number.cpp
)
target_sources(lu_assets PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/lxf_archive.cpp)
