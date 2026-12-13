# SPDX-License-Identifier: Apache-2.0
# A project outside abm-io's build that finds the installed package, as a
# simulator would (docs/RATIONALE.md, decision 15). Built by CI against an
# installation; not part of abm-io's own build.
cmake_minimum_required(VERSION 3.20)
project(abmio_consumer LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(ABMIO_EXPECTED_VERSION "" CACHE STRING "The version find_package(abmio) must report")
find_package(abmio ${ABMIO_EXPECTED_VERSION} REQUIRED)
if(ABMIO_EXPECTED_VERSION AND NOT abmio_VERSION VERSION_EQUAL ABMIO_EXPECTED_VERSION)
  message(FATAL_ERROR "found abm-io ${abmio_VERSION}, expected ${ABMIO_EXPECTED_VERSION}")
endif()
message(STATUS "abm-io ${abmio_VERSION} from ${abmio_DIR}, HDF5: ${abmio_HDF5}")

add_executable(consumer consumer.cc)
target_link_libraries(consumer PRIVATE abmio::abmio)
if(abmio_HDF5)
  target_compile_definitions(consumer PRIVATE CONSUMER_HDF5=1)
endif()

enable_testing()
add_test(NAME consumer COMMAND consumer)

# The installed build step and abm-gen, on the miniature BioDynaMo in
# tests/generator (needs Python 3 with abm-gen's packages).
option(CONSUMER_GENERATOR "Run the installed abm-gen through abmio_generate_descriptions" OFF)
if(CONSUMER_GENERATOR)
  set(gen ${CMAKE_CURRENT_SOURCE_DIR}/../generator)
  add_executable(described described.cc)
  target_include_directories(described PRIVATE ${gen})
  target_link_libraries(described PRIVATE abmio::abmio)
  abmio_generate_descriptions(described HEADERS ${gen}/bdm_like.h ${gen}/my_model.h
                              SIDE ${gen}/units.yaml INCLUDES bdm_like.h my_model.h bdm_adapter.h
                              OUTPUT_VARIABLE described_header)
  message(STATUS "abm-gen ${ABMIO_GEN_SCRIPT} writes ${described_header}")
  add_test(NAME described COMMAND described)
endif()
