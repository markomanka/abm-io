# Experiment 5 of docs/LATENCY.md; see README.md. Off unless ABMIO_VELOC_TRIAL is set.
enable_language(C)
find_package(MPI REQUIRED COMPONENTS C CXX)  # VeloC's components need MPI::MPI_C
find_package(veloc REQUIRED)
add_executable(veloc_trial veloc_trial.cc)
target_link_libraries(veloc_trial PRIVATE abmio veloc::client MPI::MPI_CXX)
