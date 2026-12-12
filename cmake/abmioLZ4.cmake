# SPDX-License-Identifier: Apache-2.0
# Finds LZ4 and defines the imported target abmio::lz4. Used by abm-io's own
# build and, installed beside abmioConfig.cmake, by every project that finds
# abm-io, so that both resolve LZ4 the same way: pkg-config first, a plain
# search as fallback. Sets abmio_LZ4_FOUND.
if(TARGET abmio::lz4)
  set(abmio_LZ4_FOUND TRUE)
  return()
endif()

find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(abmio_LZ4_PC QUIET IMPORTED_TARGET liblz4)
endif()

if(TARGET PkgConfig::abmio_LZ4_PC)
  add_library(abmio::lz4 INTERFACE IMPORTED)
  target_link_libraries(abmio::lz4 INTERFACE PkgConfig::abmio_LZ4_PC)
  set(abmio_LZ4_FOUND TRUE)
else()
  find_path(abmio_LZ4_INCLUDE_DIR lz4.h)
  find_library(abmio_LZ4_LIBRARY NAMES lz4)
  if(abmio_LZ4_INCLUDE_DIR AND abmio_LZ4_LIBRARY)
    add_library(abmio::lz4 INTERFACE IMPORTED)
    target_include_directories(abmio::lz4 INTERFACE ${abmio_LZ4_INCLUDE_DIR})
    target_link_libraries(abmio::lz4 INTERFACE ${abmio_LZ4_LIBRARY})
    set(abmio_LZ4_FOUND TRUE)
  else()
    set(abmio_LZ4_FOUND FALSE)
  endif()
endif()
