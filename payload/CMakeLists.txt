# Payload: proxy VERSION.dll loaded by the Client (ADR 0006). Cross-compiled, 32-bit Windows.
cmake_minimum_required(VERSION 3.25)
project(tcg_payload VERSION 0.2.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(TCG_GENERATED "" CACHE PATH "Host build's generated headers (offsets.h)")

add_library(version SHARED src/proxy.cpp src/payload.cpp src/game.cpp src/version.def)
set_target_properties(version PROPERTIES PREFIX "" OUTPUT_NAME "version")
target_include_directories(version PRIVATE src ${TCG_GENERATED})
target_compile_options(version PRIVATE -Wall -Wextra -Werror -O2 -fno-exceptions -fno-rtti)
target_link_options(version PRIVATE -static -static-libgcc -static-libstdc++ -Wl,--enable-stdcall-fixup)
target_link_libraries(version PRIVATE ws2_32)
