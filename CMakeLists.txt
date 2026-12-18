cmake_minimum_required(VERSION 3.25)
project(tcg VERSION 0.4.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(TCG_WERROR "Treat warnings as errors" ON)

add_library(tcg_warnings INTERFACE)
target_compile_options(tcg_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
  -Wno-sign-conversion $<$<BOOL:${TCG_WERROR}>:-Werror>)

enable_testing()

add_subdirectory(third_party)
add_subdirectory(core)
