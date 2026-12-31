# Standalone build for libe2sim_kpm.so: kpm_e2sm's own local E2SM-KPM ASN.1
# types + encode_kpm.{cpp,hpp} + kpm_bridge.{cpp,h}, compiled with hidden
# symbol visibility by default so none of the vendored ASN.1 runtime symbols
# (asn_DEF_*, generic BER/PER codec functions, etc.) leak into the process
# dynamic symbol table, where they could collide with the different,
# incompatible generation of the same-named symbols exported by
# libe2sim_shared.so (main e2sim). Only the plain kpm_bridge_* functions
# declared in kpm_bridge.h are exported (see the visibility attribute there
# -- default visibility is restored explicitly for that translation unit).
# See kpm_bridge.h for the full rationale.

cmake_minimum_required(VERSION 3.14)
project(e2sim_kpm_bridge C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(KPM_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src")

file(GLOB KPM_ASN1C_SOURCES "${KPM_SRC_DIR}/ASN1c/*.c")

add_library(e2sim_kpm SHARED
    ${KPM_ASN1C_SOURCES}
    ${KPM_SRC_DIR}/kpm/encode_kpm.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/kpm_bridge.cpp
)

target_include_directories(e2sim_kpm PRIVATE
    ${KPM_SRC_DIR}/ASN1c
    ${KPM_SRC_DIR}/kpm
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_compile_options(e2sim_kpm PRIVATE
    -fvisibility=hidden
    -fvisibility-inlines-hidden
    -Wno-parentheses-equality
)
