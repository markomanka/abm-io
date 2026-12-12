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
