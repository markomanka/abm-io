# SPDX-License-Identifier: Apache-2.0
# abm-gen on BioDynaMo's own classes through the build step the fork calls,
# abmio_biodynamo_descriptions (docs/GENERATOR.md), run by
# scripts/abm-gen-biodynamo.sh. Not part of abm-io's own build.
#
# A target standing in for one of bdm_add_executable's, with the include
# directories and definitions BioDynaMo's build gives it, has its types
# described; compile_check.cc is then compiled against the fork's headers with
# either declaration of abmio::TypeTraits first. Headers only: nothing links.
cmake_minimum_required(VERSION 3.20)
project(abmio_biodynamo_check LANGUAGES CXX)
set(BDM_DIR "" CACHE PATH "A checkout of the fork at FORK_COMMIT")
if(NOT EXISTS ${BDM_DIR}/src/core/agent/cell.h)
  message(FATAL_ERROR "BDM_DIR must be a checkout of the fork, not '${BDM_DIR}'")
endif()
set(ABMIO_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
include(${ABMIO_DIR}/cmake/abmioGenerate.cmake)

# The headers of BioDynaMo's current dependencies come from the conda environment.
function(bdm_like target)
  set_target_properties(${target} PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
  target_include_directories(${target} PRIVATE ${ABMIO_DIR}/include ${BDM_DIR}/src ${BDM_DIR}/third_party)
  target_include_directories(${target} SYSTEM PRIVATE $ENV{CONDA_PREFIX}/include)
  # As the fork's CMakeLists.txt defines them; USE_BOOST brings in RegulatoryNetwork.
  target_compile_definitions(${target} PRIVATE USE_BOOST USE_DICT LINUX BDM_REALT=double)
endfunction()

file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/model.cc "// stands in for a model's sources\n")
add_library(model OBJECT ${CMAKE_CURRENT_BINARY_DIR}/model.cc)
bdm_like(model)
# -nostdinc stops libclang adding the host's own include directories after the
# compiler's: the host's C library headers mixed with the conda sysroot's do
# not parse (seen on GitHub's Ubuntu 24.04 runner, 22 November 2026).
abmio_biodynamo_descriptions(model BIODYNAMO_INCLUDE_DIR ${BDM_DIR}/src FLAGS -nostdinc
                             OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/generated/abmio_descriptions.h)

foreach(order fork schema)
  add_library(check_${order} OBJECT compile_check.cc)
  bdm_like(check_${order})
  target_include_directories(check_${order} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
  add_dependencies(check_${order} model)
endforeach()
target_compile_definitions(check_schema PRIVATE ABMIO_SCHEMA_FIRST)
