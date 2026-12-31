# Standalone build for libe2sim_rc.so: rc_e2sm's own local E2SM-RC ASN.1
# types + rc_bridge.cpp, compiled with hidden symbol visibility by default
# so none of the vendored ASN.1 runtime symbols leak into the process
# dynamic symbol table, where they could collide with the different,
# incompatible generation of the same-named symbols exported by
# libe2sim_shared.so (main e2sim) or libe2sim_kpm.so (kpm_e2sm). Only the
# plain rc_bridge_* functions declared in rc_bridge.h are exported (see the
# visibility attribute there). Mirrors kpm_e2sm/bridge/CMakeLists.txt.

cmake_minimum_required(VERSION 3.14)
project(e2sim_rc_bridge C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(RC_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src")

file(GLOB RC_ASN1C_SOURCES "${RC_SRC_DIR}/ASN1c/*.c")

add_library(e2sim_rc SHARED
    ${RC_ASN1C_SOURCES}
    ${CMAKE_CURRENT_SOURCE_DIR}/rc_bridge.cpp
)

target_include_directories(e2sim_rc PRIVATE
    ${RC_SRC_DIR}/ASN1c
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_compile_options(e2sim_rc PRIVATE
    -fvisibility=hidden
    -fvisibility-inlines-hidden
    -Wno-parentheses-equality
)
