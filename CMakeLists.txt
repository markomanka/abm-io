# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20)
project(abmio VERSION 0.5.2 LANGUAGES CXX)
# PROJECT_IS_TOP_LEVEL arrives with CMake 3.21; this is the same test.
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  set(ABMIO_TOP_LEVEL ON)
else()
  set(ABMIO_TOP_LEVEL OFF)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(ABMIO_BUILD_TESTS "Build unit and physics tests" ON)
option(ABMIO_BUILD_BENCHMARKS "Build the benchmark and seed tools" ON)
option(ABMIO_BUILD_FUZZERS "Build fuzz harnesses (libFuzzer with Clang, replay driver otherwise)" OFF)
option(ABMIO_ENABLE_MPI "Build the multi-rank MPI test" OFF)
option(ABMIO_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(ABMIO_COVERAGE "Instrument for coverage" OFF)
option(ABMIO_BUILD_GENERATOR_TESTS "Test abm-gen (needs Python 3 with the libclang and PyYAML packages)" OFF)
option(ABMIO_RUST_CODEC "Build the Rust decoder and compare it with the C++ one (needs cargo); see rust/README.md" OFF)
option(ABMIO_HDF5 "Build what needs HDF5: the LZ4 filter now, the checkpoint container next" ON)
option(ABMIO_HIGHFIVE "Also build the HighFive side of the binding comparison (docs/RATIONALE.md entry 12)" OFF)
option(ABMIO_INSTALL "Install the library, its headers and its CMake package" ${ABMIO_TOP_LEVEL})
option(ABMIO_VELOC_TRIAL "Build the VeloC trial, docs/LATENCY.md experiment 5 (needs MPI and VeloC)" OFF)
set(ABMIO_SANITIZE "" CACHE STRING "Sanitizers, e.g. address,undefined or thread")

# --- LZ4: pkg-config first, plain search as fallback; the same file is
# installed with the package, so that projects finding abm-io resolve it alike
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/abmioLZ4.cmake)
if(NOT abmio_LZ4_FOUND)
  message(FATAL_ERROR "abm-io needs LZ4 (liblz4): neither pkg-config nor a plain search found it")
endif()

# --- HDF5, and HighFive for the binding comparison
if(ABMIO_HDF5)
  find_package(HDF5 REQUIRED COMPONENTS C)
  if(ABMIO_HIGHFIVE)
    find_package(HighFive REQUIRED)
  endif()
endif()

# --- the build step that runs abm-gen, abmio_generate_descriptions and
# abmio_biodynamo_descriptions (docs/GENERATOR.md); installed with the package
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/abmioGenerate.cmake)

# --- shared compile settings
add_library(abmio_flags INTERFACE)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(abmio_flags INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor)
  if(ABMIO_WARNINGS_AS_ERRORS)
    target_compile_options(abmio_flags INTERFACE -Werror)
  endif()
  if(ABMIO_SANITIZE)
    target_compile_options(abmio_flags INTERFACE -fsanitize=${ABMIO_SANITIZE} -fno-omit-frame-pointer -fno-sanitize-recover=all)
    target_link_options(abmio_flags INTERFACE -fsanitize=${ABMIO_SANITIZE})
  endif()
  if(ABMIO_COVERAGE)
    target_compile_options(abmio_flags INTERFACE --coverage -O0 -g)
    target_link_options(abmio_flags INTERFACE --coverage)
  endif()
  if(ABMIO_BUILD_FUZZERS AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(abmio_flags INTERFACE -fsanitize=fuzzer-no-link)
  endif()
endif()

# --- library
include(GNUInstallDirs)
add_library(abmio src/exchange.cc src/codec.cc src/generated.cc src/network.cc src/records.cc src/schema.cc
                  src/status.cc src/manifest.cc src/durable.cc src/store.cc src/save.cc src/find_newest.cc
                  src/tell.cc)
add_library(abmio::abmio ALIAS abmio)
target_include_directories(abmio PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                                        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
# abmio_flags carries this repository's warnings and instrumentation, which
# are not a consumer's business, so it stays out of the installed interface.
target_link_libraries(abmio PUBLIC abmio::lz4 PRIVATE $<BUILD_INTERFACE:abmio_flags>)
# Position-independent, so that the static library can be linked into a
# shared one, as a simulator's model library may be.
set_target_properties(abmio PROPERTIES POSITION_INDEPENDENT_CODE ON EXPORT_NAME abmio)
target_sources(abmio PRIVATE src/h5lz4_codec.cc)  # the filter's codec needs only LZ4
if(ABMIO_HDF5)
  target_sources(abmio PRIVATE src/h5lz4.cc)  # its registration with HDF5
  target_include_directories(abmio PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  # The checkpoint container lives in src/container: everything there needs
  # HDF5, and the fuzz build, which has none, compiles src/*.cc only.
  target_sources(abmio PRIVATE src/container/h5store.cc src/container/checkpoint_writer.cc src/container/checkpoint_reader.cc)
  target_link_libraries(abmio PUBLIC HDF5::HDF5)
endif()

# --- installation: the library, its public headers (the LZ4 filter's
# registration among them) and a CMake package, so that a simulator finds
# abm-io with find_package(abmio) and links abmio::abmio
if(ABMIO_INSTALL)
  include(CMakePackageConfigHelpers)
  set(ABMIO_CMAKE_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/abmio)
  install(TARGETS abmio EXPORT abmioTargets
          ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
          LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
          RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(DIRECTORY include/abmio DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} FILES_MATCHING PATTERN "*.h")
  install(EXPORT abmioTargets NAMESPACE abmio:: DESTINATION ${ABMIO_CMAKE_DIR})
  # abm-gen, its pinned Python packages and BioDynaMo's side file, for the
  # build step (cmake/abmioGenerate.cmake). abm-gen runs under the Python the
  # consumer names, so it is data here, not a program on the PATH.
  set(ABMIO_GEN_DIR ${CMAKE_INSTALL_DATADIR}/abmio/abm-gen)
  install(FILES tools/abm-gen/abm_gen.py tools/abm-gen/requirements.txt DESTINATION ${ABMIO_GEN_DIR})
  install(FILES tools/abm-gen/biodynamo/side.yaml DESTINATION ${ABMIO_GEN_DIR}/biodynamo)
  configure_package_config_file(cmake/abmioConfig.cmake.in ${CMAKE_CURRENT_BINARY_DIR}/abmioConfig.cmake
                                INSTALL_DESTINATION ${ABMIO_CMAKE_DIR} PATH_VARS ABMIO_GEN_DIR)
  # Before 1.0.0 a minor version may change formats and the API
  # (docs/VERSIONS.md), so a request for 0.3 accepts 0.3.x only.
  write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/abmioConfigVersion.cmake
                                   COMPATIBILITY SameMinorVersion)
  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/abmioConfig.cmake ${CMAKE_CURRENT_BINARY_DIR}/abmioConfigVersion.cmake
                cmake/abmioLZ4.cmake cmake/abmioGenerate.cmake
          DESTINATION ${ABMIO_CMAKE_DIR})
endif()

# --- the binding comparison: the same checkpoint writer and reader on the
# C API and, when asked, on HighFive, behind one interface (bench/h5binding)
if(ABMIO_HDF5 AND (ABMIO_BUILD_TESTS OR ABMIO_BUILD_BENCHMARKS))
  add_library(abmio_h5binding STATIC bench/h5binding/common.cc bench/h5binding/c_api.cc)
  target_include_directories(abmio_h5binding PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/bench)
  target_link_libraries(abmio_h5binding PUBLIC abmio PRIVATE abmio_flags)
  if(ABMIO_HIGHFIVE)
    target_sources(abmio_h5binding PRIVATE bench/h5binding/highfive.cc)
    target_compile_definitions(abmio_h5binding PUBLIC ABMIO_HAVE_HIGHFIVE)
    target_link_libraries(abmio_h5binding PRIVATE HighFive::HighFive)
  endif()
endif()

# --- tests
if(ABMIO_BUILD_TESTS)
  enable_testing()
  find_package(GTest REQUIRED)
  include(GoogleTest)
  add_executable(abmio_tests tests/exchange_test.cc tests/codec_test.cc tests/schema_test.cc
                           tests/visit_test.cc tests/traits_test.cc tests/records_test.cc
                           tests/manifest_test.cc tests/polymorphic_test.cc tests/enum_test.cc
                           tests/save_test.cc tests/find_newest_test.cc)
  # find_newest_test.cc replaces the clock, through src/find_newest.h.
  target_include_directories(abmio_tests PRIVATE src)
  target_include_directories(abmio_tests PRIVATE tests)
  target_link_libraries(abmio_tests PRIVATE abmio GTest::gtest_main abmio_flags)
  gtest_discover_tests(abmio_tests DISCOVERY_TIMEOUT 120 PROPERTIES LABELS unit)
  target_sources(abmio_tests PRIVATE tests/h5lz4_codec_test.cc)
  # A member type abm-io does not know is refused in abm-io's words, and not first
  # with an error from inside its headers. Built only by the test, which must fail to.
  add_library(abmio_no_shape OBJECT EXCLUDE_FROM_ALL tests/no_shape.cc)
  target_link_libraries(abmio_no_shape PRIVATE abmio)
  add_test(NAME schema.unknown_type_is_named
           COMMAND ${CMAKE_COMMAND} --build ${CMAKE_CURRENT_BINARY_DIR} --config $<CONFIG> --target abmio_no_shape)
  set_tests_properties(schema.unknown_type_is_named PROPERTIES LABELS unit TIMEOUT 300 RUN_SERIAL TRUE
                       PASS_REGULAR_EXPRESSION "abm-io cannot describe this member type"
                       FAIL_REGULAR_EXPRESSION "value_type")
  if(ABMIO_HDF5)
    add_executable(abmio_hdf5_tests tests/h5lz4_test.cc tests/h5binding_test.cc tests/h5store_test.cc
                                    tests/checkpoint_writer_test.cc tests/checkpoint_reader_test.cc
                                    tests/store_test.cc tests/resume_test.cc tests/network_test.cc
                                    tests/checkpoint_acceptance_test.cc tests/checkpoint_behaviours_test.cc
                                    tests/checkpoint_enum_test.cc tests/checkpoint_map_test.cc
                                    tests/checkpoint_declared_test.cc tests/checkpoint_solver_state_test.cc
                                    tests/checkpoint_tissue_grid_test.cc tests/notice_test.cc)
    target_include_directories(abmio_hdf5_tests PRIVATE src)
    target_link_libraries(abmio_hdf5_tests PRIVATE abmio abmio_h5binding GTest::gtest_main abmio_flags)
    gtest_discover_tests(abmio_hdf5_tests DISCOVERY_TIMEOUT 120 PROPERTIES LABELS container)
    # Writes that fail: a full disk, a failing fsync, one failed write. In a
    # program of their own, which replaces fsync and pwrite with its own.
    add_executable(abmio_disk_failure_tests tests/disk_failure_test.cc)
    target_include_directories(abmio_disk_failure_tests PRIVATE src)
    target_link_libraries(abmio_disk_failure_tests PRIVATE abmio GTest::gtest_main abmio_flags ${CMAKE_DL_LIBS})
    gtest_discover_tests(abmio_disk_failure_tests DISCOVERY_TIMEOUT 120 PROPERTIES LABELS container)
  endif()
  if(ABMIO_RUST_CODEC)
    # The Rust decoder of milestone R: built by cargo, linked as a static
    # library, and compared with the C++ decoder on the same inputs.
    find_program(ABMIO_CARGO cargo REQUIRED)
    set(ABMIO_RUST_DIR ${CMAKE_CURRENT_SOURCE_DIR}/rust)
    set(ABMIO_RUST_LIB ${CMAKE_CURRENT_BINARY_DIR}/rust/release/libabmio_codec.a)
    add_custom_command(
      OUTPUT ${ABMIO_RUST_LIB}
      COMMAND ${ABMIO_CARGO} build --release --locked --manifest-path ${ABMIO_RUST_DIR}/Cargo.toml
              --target-dir ${CMAKE_CURRENT_BINARY_DIR}/rust
      DEPENDS ${ABMIO_RUST_DIR}/src/lib.rs ${ABMIO_RUST_DIR}/src/lz4.rs
              ${ABMIO_RUST_DIR}/src/ffi.rs ${ABMIO_RUST_DIR}/Cargo.toml ${ABMIO_RUST_DIR}/Cargo.lock
      COMMENT "cargo: building the Rust decoder"
      VERBATIM)
    add_custom_target(abmio_rust_codec DEPENDS ${ABMIO_RUST_LIB})
    add_executable(abmio_rust_tests tests/rust/rust_codec_test.cc)
    add_dependencies(abmio_rust_tests abmio_rust_codec)
    target_include_directories(abmio_rust_tests PRIVATE ${ABMIO_RUST_DIR}/include)
    target_compile_definitions(abmio_rust_tests PRIVATE
                               ABMIO_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fuzz/corpus")
    target_link_libraries(abmio_rust_tests PRIVATE abmio ${ABMIO_RUST_LIB} GTest::gtest_main
                                                   abmio_flags ${CMAKE_DL_LIBS})
    gtest_discover_tests(abmio_rust_tests DISCOVERY_TIMEOUT 120 PROPERTIES LABELS rust)
  endif()

  if(ABMIO_BUILD_GENERATOR_TESTS)
    # abm-gen on the miniature BioDynaMo in tests/generator: the Python tests,
    # and a C++ test compiled against the generated header.
    # Through the build step a simulator uses, which takes the target's
    # include directories as the generator's.
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(ABMIO_GEN_TESTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/generator)
    add_executable(abmio_generator_tests tests/generator/generated_test.cc)
    target_include_directories(abmio_generator_tests PRIVATE ${ABMIO_GEN_TESTS})
    target_link_libraries(abmio_generator_tests PRIVATE abmio GTest::gtest_main abmio_flags)
    abmio_generate_descriptions(abmio_generator_tests
      HEADERS ${ABMIO_GEN_TESTS}/bdm_like.h ${ABMIO_GEN_TESTS}/my_model.h
      SIDE ${ABMIO_GEN_TESTS}/units.yaml
      INCLUDES bdm_like.h my_model.h bdm_adapter.h
      OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/generated/generated.h)
    gtest_discover_tests(abmio_generator_tests DISCOVERY_TIMEOUT 120 PROPERTIES LABELS generator)
    add_test(NAME abm_gen.python
             COMMAND ${Python3_EXECUTABLE} -m unittest discover -s ${ABMIO_GEN_TESTS} -p "test_*.py")
    set_tests_properties(abm_gen.python PROPERTIES LABELS generator)
  endif()

  add_executable(abmio_physics_tests tests/physics_test.cc)
  target_include_directories(abmio_physics_tests PRIVATE tests)
  target_link_libraries(abmio_physics_tests PRIVATE GTest::gtest_main abmio_flags)
  gtest_discover_tests(abmio_physics_tests DISCOVERY_TIMEOUT 120 PROPERTIES LABELS physics TIMEOUT 600)

  if(ABMIO_ENABLE_MPI)
    find_package(MPI REQUIRED COMPONENTS CXX)
    add_executable(abmio_mpi_test tests/mpi_exchange_test.cc)
    target_include_directories(abmio_mpi_test PRIVATE tests)
    target_link_libraries(abmio_mpi_test PRIVATE abmio MPI::MPI_CXX abmio_flags)
    set(ABMIO_MPI_RANKS 2 CACHE STRING "Ranks for the MPI test")
    add_test(NAME mpi_exchange
             COMMAND ${MPIEXEC_EXECUTABLE} ${MPIEXEC_NUMPROC_FLAG} ${ABMIO_MPI_RANKS} ${MPIEXEC_PREFLAGS}
                     $<TARGET_FILE:abmio_mpi_test> ${MPIEXEC_POSTFLAGS})
    set_tests_properties(mpi_exchange PROPERTIES LABELS mpi SKIP_RETURN_CODE 77 TIMEOUT 300)
  endif()
endif()

# --- benchmarks and seed generator
if(ABMIO_BUILD_BENCHMARKS)
  foreach(tool abmio_bench make_seeds)
    add_executable(${tool} bench/${tool}.cc)
    target_include_directories(${tool} PRIVATE tests)
    target_link_libraries(${tool} PRIVATE abmio abmio_flags)
  endforeach()
  # Straggler benchmark (docs/LATENCY.md, experiment 1). The test only checks
  # that it runs; its numbers mean something on a dedicated machine alone.
  find_package(Threads REQUIRED)
  add_executable(straggler_bench bench/straggler_bench.cc)
  target_include_directories(straggler_bench PRIVATE tests)
  target_link_libraries(straggler_bench PRIVATE abmio abmio_flags Threads::Threads)
  if(ABMIO_BUILD_TESTS)
    add_test(NAME straggler_bench.smoke COMMAND straggler_bench --quick)
    add_test(NAME straggler_bench.smoke_noise COMMAND straggler_bench --quick --pin --noise-unpinned)
    set_tests_properties(straggler_bench.smoke straggler_bench.smoke_noise PROPERTIES LABELS bench TIMEOUT 120)
  endif()
  if(ABMIO_HDF5)
    add_executable(abmio_h5binding_compare bench/h5binding/compare.cc)
    target_link_libraries(abmio_h5binding_compare PRIVATE abmio_h5binding abmio_flags)
    # The mock run of docs/STRUCTURES.md (#110): matrix layouts F, N3 and N1.
    # The test runs it small and checks that every layout reads back exactly
    # and that a resume matches the uninterrupted run.
    add_executable(matrix_mock bench/matrix_mock/matrix_mock.cc)
    target_link_libraries(matrix_mock PRIVATE abmio abmio_flags)
    if(ABMIO_BUILD_TESTS)
      add_test(NAME matrix_mock.smoke COMMAND matrix_mock --quick
               WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
      set_tests_properties(matrix_mock.smoke PROPERTIES LABELS bench TIMEOUT 120)
    endif()
    # Write-behind checkpoints (docs/LATENCY.md, experiment 3). The tests run
    # it small and check that every restore is exact, that the last checkpoint
    # asked for is published before the run ends, and that a run killed while
    # one is being written leaves a whole checkpoint; not its timings.
    add_executable(write_behind bench/write_behind.cc)
    target_link_libraries(write_behind PRIVATE abmio abmio_flags Threads::Threads)
    if(ABMIO_BUILD_TESTS)
      foreach(mode sync behind)
        add_test(NAME write_behind.smoke_${mode}
                 COMMAND ${CMAKE_COMMAND} -DBENCH=$<TARGET_FILE:write_behind> -DMODE=${mode}
                         -DDIR=${CMAKE_CURRENT_BINARY_DIR}/write_behind_${mode}
                         -P ${CMAKE_CURRENT_SOURCE_DIR}/bench/write_behind_smoke.cmake)
        set_tests_properties(write_behind.smoke_${mode} PROPERTIES LABELS bench TIMEOUT 120)
      endforeach()
    endif()
  endif()
endif()

# --- fuzz harnesses
if(ABMIO_BUILD_FUZZERS)
  foreach(f fuzz_unpack fuzz_delta fuzz_h5lz4 fuzz_manifest)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
      add_executable(${f} fuzz/${f}.cc)
      target_link_options(${f} PRIVATE -fsanitize=fuzzer)
    else()
      add_executable(${f} fuzz/${f}.cc fuzz/replay_main.cc)
    endif()
    target_link_libraries(${f} PRIVATE abmio abmio_flags)
  endforeach()
endif()

# Experiment 5 of docs/LATENCY.md: VeloC carrying a checkpoint file (bench/veloc/README.md)
if(ABMIO_VELOC_TRIAL)
  add_subdirectory(bench/veloc)
endif()
