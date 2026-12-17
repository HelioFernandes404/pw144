# Header-only libraries vendored at pinned versions (ADR: deps). Marked SYSTEM so their
# warnings do not trip -Werror.
add_library(tomlplusplus INTERFACE)
target_include_directories(tomlplusplus SYSTEM INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/tomlplusplus)

add_library(nlohmann_json INTERFACE)
target_include_directories(nlohmann_json SYSTEM INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})

add_library(catch2 STATIC catch2/catch_amalgamated.cpp)
target_include_directories(catch2 SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/catch2)
target_compile_features(catch2 PUBLIC cxx_std_20)
